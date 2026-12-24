"""Integration tests for the offline build archive CLI."""

import hashlib
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
from tempfile import TemporaryDirectory
import unittest
from uuid import uuid4

from wasmtime import wat2wasm

from tools.hype import pack


REPO = Path(__file__).resolve().parents[1]
PROMPT = 'synthetic-request-do-not-print-918dcf'
ARTIFACTS = ('record.json', 'calc.c', 'calc.hype', 'build.log')
SOURCE = b'int add(int a, int b) { return a + b; }\n'
FLAGS = '-target wasm32-freestanding'
LOG = (f'compiler: zig 0.13.0\nflags: {FLAGS}\nimage: synthetic\nexit code: 0\n'
       'validation: calc package and examples passed\n').encode()
WAT = '''(module
  (memory (export "memory") 1 1)
  (func (export "app_start") (result i32) i32.const 0)
  (func (export "app_event") (param i32 i32) (result i32)
    local.get 1 i32.const 16 i32.shr_s
    local.get 1 i32.extend16_s
    i32.add)
  (func (export "app_stop")))'''


def sha256(data):
    return hashlib.sha256(data).hexdigest()


class BuildsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        raw = (REPO / 'sdk/examples/calc.json').read_bytes()
        cls.blob = pack(raw, bytes(wat2wasm(WAT)))

    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.temp = Path(temp.name)
        self.home = self.temp / 'home'
        self.home.mkdir()
        self.root = self.temp / 'archive'
        self.root.mkdir()
        self.dest = self.temp / 'export'
        self.uid, self.build, self.record = self.make_build(self.root)

    def make_build(self, root, *, legacy=False):
        uid = str(uuid4())
        build = root / uid
        build.mkdir(mode=0o700, parents=True)
        record = dict(id=uid, app='calc', revision=0, operations={'+': 'a + b'},
                      samples={'+': ['+', 6, 7, 13]}, sdk='0.1',
                      request=dict(prompt=PROMPT, parent=None, key='+', a=6, b=7,
                                   expected=13),
                      model='synthetic.gguf', model_sha256=sha256(b'synthetic model'),
                      usage=dict(prompt_tokens=10, completion_tokens=3, total_tokens=13),
                      compiler='zig 0.13.0', flags=FLAGS,
                      sha256=sha256(self.blob))
        (build / 'calc.c').write_bytes(SOURCE)
        (build / 'calc.hype').write_bytes(self.blob)
        if not legacy:
            (build / 'build.log').write_bytes(LOG)
            record.update(schema=1, source_sha256=sha256(SOURCE), log_sha256=sha256(LOG))
        self.write_record(build, record)
        return uid, build, record

    @staticmethod
    def write_record(build, record):
        (build / 'record.json').write_text(json.dumps(record, indent=2), encoding='utf-8')

    def cli(self, *args, success=True, root=True):
        command = [sys.executable, '-m', 'tools.builds']
        if root:
            command.extend(('--root', str(self.root)))
        command.extend(map(str, args))
        env = dict(os.environ, HOME=str(self.home),
                   XDG_STATE_HOME=str(self.home / '.local/state'), PYTHONDONTWRITEBYTECODE='1')
        result = subprocess.run(command, cwd=REPO, env=env, capture_output=True,
                                encoding='utf-8', errors='replace', timeout=15, umask=0o022)
        output = result.stdout + '\n' + result.stderr
        self.assertNotIn(PROMPT, output, f'{args[0]} printed the request prompt')
        self.assertNotIn('No module named tools.builds', output)
        if success:
            self.assertEqual(result.returncode, 0, output)
        else:
            self.assertNotEqual(result.returncode, 0, output)
        return result.stdout

    def test_list_and_verify(self):
        other_uid, _, _ = self.make_build(self.root)
        listing = self.cli('list')
        self.assertIn(self.uid, listing)
        self.assertIn(other_uid, listing)
        self.cli('verify', self.uid)

    def test_default_root_and_legacy_record(self):
        uid, _, _ = self.make_build(self.home / '.local/state/respectos', legacy=True)
        listing = self.cli('list', root=False)
        self.assertIn(uid, listing)
        self.assertNotIn(self.uid, listing)
        self.cli('verify', uid, root=False)
        self.cli('export', uid, self.dest, root=False)
        self.assertFalse((self.dest / 'build.log').exists())
        self.cli('check', self.dest, root=False)

    def test_verify_rejects_bad_record(self):
        record_path = self.build / 'record.json'
        for invalid in (b'{', b'[]', b'{"request": "' + PROMPT.encode() + b'"'):
            with self.subTest(invalid=invalid):
                record_path.write_bytes(invalid)
                self.cli('verify', self.uid, success=False)
        for field, value in (('id', str(uuid4())), ('sha256', 'not-a-hash'), ('schema', 2)):
            with self.subTest(field=field):
                self.write_record(self.build, self.record | {field: value})
                self.cli('verify', self.uid, success=False)

    def test_verify_rejects_corrupted_artifacts(self):
        for name in ('calc.hype', 'calc.c', 'build.log'):
            with self.subTest(name=name):
                path = self.build / name
                original = path.read_bytes()
                try:
                    path.write_bytes(original + b'corruption\n')
                    self.cli('verify', self.uid, success=False)
                finally:
                    path.write_bytes(original)

    def test_verify_validates_hype_not_only_record_hash(self):
        broken = self.blob[:-1]
        (self.build / 'calc.hype').write_bytes(broken)
        self.write_record(self.build, self.record | {'sha256': sha256(broken)})
        self.cli('verify', self.uid, success=False)
        self.cli('export', self.uid, self.dest, success=False)

    def test_export_copies_only_artifacts_and_check_is_standalone(self):
        (self.build / 'unrelated.txt').write_bytes(b'not for export\n')
        self.cli('export', self.uid, self.dest)
        self.assertTrue(self.dest.is_dir())
        self.assertFalse(self.dest.is_symlink())
        self.assertEqual(stat.S_IMODE(self.dest.stat().st_mode), 0o700)
        self.assertEqual({p.name for p in self.dest.iterdir()}, {*ARTIFACTS, 'SHA256SUMS'})

        expected = {}
        for name in ARTIFACTS:
            with self.subTest(name=name):
                exported = self.dest / name
                self.assertFalse(exported.is_symlink())
                original = self.build / name
                content = original.read_bytes()
                self.assertEqual(exported.read_bytes(), content)
                self.assertFalse(exported.samefile(original))
                expected[name] = sha256(content)
        lines = (self.dest / 'SHA256SUMS').read_text(encoding='ascii').splitlines()
        self.assertEqual(len(lines), len(expected))
        actual = {}
        for line in lines:
            digest, name = line.split(maxsplit=1)
            actual[name.removeprefix('*')] = digest
        self.assertEqual(actual, expected)

        self.root.rename(self.temp / 'offline-archive')
        self.cli('check', self.dest)

    def test_check_rejects_tampered_export(self):
        self.cli('export', self.uid, self.dest)
        for name in (*ARTIFACTS, 'SHA256SUMS'):
            with self.subTest(name=name):
                path = self.dest / name
                original = path.read_bytes()
                try:
                    path.write_bytes(b'corrupted export\n')
                    self.cli('check', self.dest, success=False)
                finally:
                    path.write_bytes(original)
        (self.dest / 'build.log').unlink()
        self.cli('check', self.dest, success=False)

    def test_export_refuses_existing_destination(self):
        self.dest.mkdir()
        self.cli('export', self.uid, self.dest, success=False)
        self.assertEqual(list(self.dest.iterdir()), [])

    def test_export_refuses_symlink_destination(self):
        target = self.temp / 'target'
        self.dest.symlink_to(target, target_is_directory=True)
        for exists in (False, True):
            with self.subTest(target_exists=exists):
                if exists:
                    target.mkdir()
                self.cli('export', self.uid, self.dest, success=False)
                self.assertTrue(self.dest.is_symlink())
                self.assertEqual(self.dest.readlink(), target)
                if exists:
                    self.assertEqual(list(target.iterdir()), [])
                else:
                    self.assertFalse(target.exists())

    def test_verify_and_export_refuse_symlink_artifact(self):
        path = self.build / 'calc.hype'
        target = path.rename(self.temp / 'outside.hype')
        path.symlink_to(target)
        self.cli('verify', self.uid, success=False)
        self.cli('export', self.uid, self.dest, success=False)

    def test_check_refuses_symlink_artifact(self):
        self.cli('export', self.uid, self.dest)
        path = self.dest / 'calc.c'
        target = path.rename(self.temp / 'outside.c')
        path.symlink_to(target)
        self.cli('check', self.dest, success=False)


if __name__ == '__main__':
    unittest.main()
