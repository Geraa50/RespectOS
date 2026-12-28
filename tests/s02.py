"""Exercise the RAM loader independently of the Python packer's rejection path."""
import hashlib
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

import wasmtime
from tools import hype

COUNTER = Path('build/counter.hype')
HOST = 'build/test-s02'
OTHER = 'z' + '1_' * 23 + '9'


def module(start='', event='', stop='', *, imports='', declarations='', memory='1 1',
           clear='(param i32)', first='i32.const 42 call $clear drop'):
    return bytes(wasmtime.wat2wasm(f'''(module
      (import "respect" "os_clear" (func $clear {clear} (result i32)))
      (import "respect" "os_present" (func $present (result i32)))
      {imports}
      (memory (export "memory") {memory})
      (func (export "app_start") (result i32)
        {first} {start} call $present drop i32.const 0)
      (func (export "app_event") (param i32 i32) (result i32) {event} i32.const 0)
      (func (export "app_stop") {stop})
      {declarations})'''))


def seal(raw, wasm):
    prefix = hype.HEADER.pack(b'HYPE', 1, 0, 0, len(raw), len(wasm), 0)
    return prefix + hashlib.sha256(prefix + raw + wasm).digest() + raw + wasm


def main():
    meta, counter = hype.unpack(COUNTER.read_bytes())
    raw = json.dumps(dict(id='counter', name='counter', version='0.1.0', sdk_version='0.3',
                          runtime='wasm32', entry='app_start', permissions=[], background=False,
                          commands=[], assets=[], memory_limit_kib=64), separators=(',', ':')).encode()
    assert raw == hype.studio_manifest(meta['id'])
    assert COUNTER.read_bytes() == seal(raw, counter)
    valid = module()
    text = '(import "respect" "os_text" (func $text (param i32 i32 i32) (result i32)))'
    number = '(import "respect" "os_number" (func $num (param i32 i32) (result i32)))'
    other = module('i32.const 0 i32.const 65512 i32.const 24 call $text drop '
                   'i32.const 7 i32.const -2147483648 call $num drop',
                   event='local.get 1 i32.const 120 i32.eq if unreachable end',
                   imports=text + number,
                   declarations='(data (i32.const 65512) " !~ABCDEF0123456789xyz!?")')

    def reject_packer(manifest, wasm):
        try:
            hype.pack(manifest, wasm)
        except (ValueError, wasmtime.WasmtimeError):
            return
        raise AssertionError('packer accepted an invalid S02 profile')

    with TemporaryDirectory() as temp:
        root = Path(temp)
        second, update = root / 'second.hype', root / 'update.hype'
        second.write_bytes(hype.pack(hype.studio_manifest(OTHER), other))
        update.write_bytes(hype.pack(raw, valid))
        bad = []

        def candidate(label, blob):
            path = root / f'{label}.hype'
            path.write_bytes(blob)
            bad.append(path)

        candidate('digest', COUNTER.read_bytes()[:-1] + bytes([counter[-1] ^ 1]))
        candidate('truncated', COUNTER.read_bytes()[:-1])
        candidate('full', hype.pack(hype.studio_manifest('a'), valid))
        subprocess.run([HOST, 'check', root / 'full.hype'], check=True, timeout=10)
        candidate('oversize', b'\0' * 4097)
        for i, invalid in enumerate((raw + b'\n', raw.replace(b':', b': ', 1),
                raw.replace(b'"id":"counter","name":"counter"', b'"name":"counter","id":"counter"'),
                raw.replace(b'counter', b'calc'), raw.replace(b'counter', b'snake'),
                raw.replace(b'counter', b'probe'), raw.replace(b'counter', b'a' * 49),
                raw.replace(b'"permissions":[]', b'"permissions":["network"]'),
                raw.replace(b'"name":"counter"', b'"name":"wrong"'))):
            reject_packer(invalid, valid)
            candidate(f'manifest-{i}', seal(invalid, valid))
        for i, wasm in enumerate((module(memory='1 2'), module(memory='1'),
                module(declarations='(func $init) (start $init)'),
                module(declarations='(table 1 funcref)'),
                module(imports='(import "other" "unused" (func))'),
                module(imports='(import "respect" "os_clear" (func (param i32) (result i32)))'),
                module(clear='(param i64)', first='i64.const 42 call $clear drop'),
                bytes(wasmtime.wat2wasm('''(module
                  (import "respect" "os_present" (func (result i32)))
                  (memory (export "memory") 1 1)
                  (func (export "app_start") (result i32) i32.const 0)
                  (func (export "app_event") (param i32 i32) (result i32) i32.const 0)
                  (func (export "app_stop")))''')))):
            reject_packer(raw, wasm)
            candidate(f'wasm-{i}', seal(raw, wasm))

        for i, wasm in enumerate((module(first=''), module(start='unreachable'),
                module(start='return'),  # returns no i32: rejected by Wasm3 validation
                module(event='loop $forever br $forever end'), module(stop='unreachable'),
                module(start='i32.const 8 i32.const 0 call $num drop', imports=number),
                *(module(start=f'i32.const {row} i32.const {ptr} i32.const {length} call $text drop',
                         imports=text) for row, ptr, length in
                  ((8, 0, 1), (0, 0, 0), (0, 0, 25), (0, 65535, 2), (0, -1, 1), (0, 0, 1))))):
            candidate(f'trial-{i}', seal(raw, wasm))

        subprocess.run([HOST, 'suite', COUNTER, second, OTHER, update, *bad], check=True, timeout=30)
        subprocess.run([HOST, 'check', COUNTER], check=True, timeout=10)


if __name__ == '__main__':
    main()
