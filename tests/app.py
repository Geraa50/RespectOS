import json
from pathlib import Path
import unittest

import wasmtime as w

from tools.hype import pack, unpack


blob = Path('build/probe.hype').read_bytes()
raw = Path('sdk/examples/probe.json').read_bytes()
code = Path('build/probe.wasm').read_bytes()


class AppTest(unittest.TestCase):
    def test_lifecycle(self):
        meta, program = unpack(blob)
        self.assertEqual((meta, program), (json.loads(raw), code))
        store = w.Store()
        module = w.Module(store.engine, program)
        events = []

        def clear(color):
            events.append(color)
            return -2 if color == 7 else 0

        def present():
            events.append('present')
            return 0

        hosts = {'os_clear': clear, 'os_present': present}
        imports = [w.Func(store, item.type, hosts[item.name]) for item in module.imports]
        app = w.Instance(store, module, imports).exports(store)
        self.assertEqual(app['app_start'](store), 0)
        self.assertEqual(app['app_event'](store, 1, 65535), 0)
        self.assertEqual(app['app_event'](store, 1, 7), -2)
        app['app_stop'](store)
        self.assertEqual(app['app_event'](store, 1, 0), -1)
        self.assertEqual(events, [0, 'present', 65535, 'present', 7])

    def test_container(self):
        for bad in (blob[:51], blob[:-1], blob + b'x', blob[:4] + b'\x02' + blob[5:],
                    blob[:8] + b'\xff'*4 + blob[12:], blob[:52] + b'x' + blob[53:]):
            with self.assertRaises(ValueError):
                unpack(bad)

    def test_manifest(self):
        for changes in (dict(id='../test'), dict(permissions=['network']),
                        dict(memory_limit_kib=128), dict(sdk_version='1.0')):
            with self.assertRaises(ValueError):
                pack(json.dumps(json.loads(raw) | changes).encode(), code)
        with self.assertRaisesRegex(ValueError, 'duplicate'):
            pack(b'{"id":"probe",' + raw[1:], code)

    def test_imports(self):
        with self.assertRaisesRegex(ValueError, 'unknown function'):
            pack(raw, code.replace(b'os_clear', b'os_extra'))
        wrong = w.wat2wasm('(module (import "respect" "os_clear" (func (param f32))))')
        with self.assertRaisesRegex(ValueError, 'wrong ABI'):
            pack(raw, bytes(wrong))


if __name__ == '__main__':
    unittest.main()
