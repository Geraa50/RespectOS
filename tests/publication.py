import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import types
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))


def dependencies():
    fastapi = types.ModuleType('fastapi')
    class HTTPException(Exception):
        def __init__(self, status_code, detail):
            self.status_code = status_code
    class FastAPI:
        def __init__(self, **kwargs): pass
        def post(self, *args): return lambda f: f
        get = post
    fastapi.FastAPI, fastapi.HTTPException = FastAPI, HTTPException
    responses = types.ModuleType('fastapi.responses')
    responses.FileResponse = object
    pydantic = types.ModuleType('pydantic')
    class BaseModel:
        def __init__(self, **kwargs): self.__dict__.update(kwargs)
        def model_dump(self, **kwargs):
            return {k: str(v) if k == 'parent' and v else v for k, v in self.__dict__.items()}
    pydantic.BaseModel = BaseModel
    pydantic.ConfigDict = lambda **kwargs: kwargs
    pydantic.Field = lambda **kwargs: None
    ziglang = types.ModuleType('ziglang')
    ziglang.__path__ = ['/zig']
    return {'fastapi': fastapi, 'fastapi.responses': responses, 'pydantic': pydantic,
            'ziglang': ziglang, 'wasmtime': types.ModuleType('wasmtime')}


with patch.dict(sys.modules, dependencies()):
    from server import api, calculator


LOG = 'compiler: zig 0.13.0\nflags: test\nimage: test\nexit code: 0\nvalidation: passed\n'


class PublicationTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name) / 'root'
        self.root_patch = patch.object(api, 'ROOT', self.root)
        self.root_patch.start()
        self.addCleanup(self.root_patch.stop)
        self.op = api.Operation(prompt='private prompt', parent=None, key='+', a=1, b=2, expected=3)

    def test_both_apps_and_legacy_parent(self):
        self.root.mkdir()
        legacy = self.root / 'legacy'
        legacy.mkdir()
        (legacy / 'record.json').write_text(json.dumps({'revision': 0, 'operations': {'+': 'a + b'},
                                                        'samples': {'+': ['+', 1, 2, 3]}}))
        self.op.parent = 'legacy'
        with patch.object(api, 'generate', return_value=('a + b', {})), \
             patch.object(api, 'build', return_value=('source', b'blob', 'test', LOG)), \
             patch.object(api, 'build_game', return_value=('game', b'gameblob', 'test', 8, {}, LOG)):
            calc = api.publish('calc', self.op)
            snake = api.publish('snake', api.Prompt(prompt='private prompt'))
        self.assertEqual(calc['revision'], 1)
        for name, metadata in [('calc', calc), ('snake', snake)]:
            directory = self.root / metadata['id']
            self.assertEqual(directory.stat().st_mode & 0o777, 0o700)
            self.assertEqual(json.loads((directory / 'record.json').read_text()), metadata)
            self.assertEqual(metadata['schema'], 1)
            for filename, key in [(name + '.c', 'source_sha256'), (name + '.hype', 'sha256'),
                                  ('build.log', 'log_sha256')]:
                path = directory / filename
                self.assertEqual(path.stat().st_mode & 0o777, 0o600)
                self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(), metadata[key])
            self.assertNotIn('private prompt', (directory / 'build.log').read_text())
            self.assertEqual((directory / 'record.json').stat().st_mode & 0o777, 0o600)

    def test_failure_cleanup_and_visibility(self):
        with patch.object(api, 'calculate', return_value=('source', b'blob', 'test', {}, {}, LOG)), \
             patch.object(api.os, 'rename', side_effect=OSError('failure')):
            with self.assertRaises(api.HTTPException) as error:
                api.publish('calc', self.op)
        self.assertEqual(error.exception.status_code, 503)
        self.assertEqual(list(self.root.iterdir()), [])
        real_rename = os.rename
        def rename(src, dst):
            self.assertFalse(dst.exists())
            self.assertEqual(set(p.name for p in src.iterdir()), {'calc.c', 'calc.hype', 'record.json', 'build.log'})
            real_rename(src, dst)
        with patch.object(api, 'calculate', return_value=('source', b'blob', 'test', {}, {}, LOG)), \
             patch.object(api.os, 'rename', side_effect=rename):
            api.publish('calc', self.op)
        self.assertEqual(len(list(self.root.iterdir())), 1)

    def test_compiler_log_uses_actual_result(self):
        result = subprocess.CompletedProcess([], 0, b'wasm',
                                             b'docker warning\nRESPECTOS_ZIG_VERSION=0.13.0\n')
        with patch.object(calculator.subprocess, 'run', return_value=result):
            code, flags, log = calculator.compile_c('private source')
        self.assertEqual(code, b'wasm')
        self.assertIn('compiler: zig 0.13.0\n', log)
        self.assertIn('image: ' + calculator.IMAGE, log)
        self.assertIn('flags: ' + flags, log)
        self.assertIn('exit code: 0', log)
        self.assertNotIn('private source', log)
        for stderr in (b'RESPECTOS_ZIG_VERSION=invalid\n', b'docker warning\n',
                       b'RESPECTOS_ZIG_VERSION=0.13.0\nRESPECTOS_ZIG_VERSION=0.14.0\n',
                       b'RESPECTOS_ZIG_VERSION=0.13.0 extra\n'):
            result.stderr = stderr
            with patch.object(calculator.subprocess, 'run', return_value=result):
                with self.assertRaises(RuntimeError): calculator.compile_c('source')
        result.returncode = 1
        with patch.object(calculator.subprocess, 'run', return_value=result):
            with self.assertRaises(RuntimeError): calculator.compile_c('source')

    def test_write_and_validation_failure_do_not_publish(self):
        real_open = os.open
        def fail_file(path, *args, **kwargs):
            if str(path).endswith('calc.c'):
                raise OSError('write failed')
            return real_open(path, *args, **kwargs)
        with patch.object(api, 'calculate', return_value=('source', b'blob', 'test', {}, {}, LOG)), \
             patch.object(api.os, 'open', side_effect=fail_file):
            with self.assertRaises(api.HTTPException): api.publish('calc', self.op)
        self.assertEqual(list(self.root.iterdir()), [])
        with patch.object(api, 'calculate', side_effect=ValueError('validation failed')):
            with self.assertRaises(api.HTTPException) as error: api.publish('calc', self.op)
        self.assertEqual(error.exception.status_code, 422)
        self.assertEqual(list(self.root.iterdir()), [])


if __name__ == '__main__':
    unittest.main()
