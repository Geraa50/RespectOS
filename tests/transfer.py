"""Run only on a dedicated, already running RespectOS RAM session."""
import hashlib
from pathlib import Path
import sys
import serial
from wasmtime import wat2wasm
from tools.hype import pack, unpack
from tools.send import install, request


def variant(body):
    code = wat2wasm('''(module
      (import "respect" "os_clear" (func $clear (param i32) (result i32)))
      (import "respect" "os_present" (func $present (result i32)))
      (memory (export "memory") 1 4)
      (func (export "app_start") (result i32) i32.const 0)
      (func (export "app_event") (param i32 i32) (result i32)
        ''' + body + ''')
      (func (export "app_stop")))''')
    return pack(Path('sdk/examples/probe.json').read_bytes(), bytes(code))


def check(port):
    original = Path('build/probe.hype').read_bytes()
    unpack(original)
    install(port, original)
    for i in range(10):
        value = 7101 * i
        request(port, f'/run {value}', f'WASM present: 2 RGB565: {value}'.encode())
    print('10 launches OK')
    updated = variant('local.get 1 i32.const 65535 i32.xor call $clear drop call $present')
    install(port, updated)
    expected = b'WASM present: 1 RGB565: 63519'
    request(port, '/run 2016', expected)
    print('replacement OK')
    forbidden = bytearray(original.replace(b'os_clear', b'os_write'))
    forbidden[20:52] = hashlib.sha256(forbidden[:20] + forbidden[52:]).digest()
    for name, bad in [
        ('digest', original[:-1] + bytes([original[-1] ^ 1])),
        ('truncated', original[:-1]),
        ('version', original[:4] + b'\x02' + original[5:]),
        ('size', original[:12] + b'\xff'*4 + original[16:]),
        ('import', forbidden),
        ('trial', variant('i32.const -1')),
        ('loop', variant('(loop br 0) i32.const 0')),
    ]:
        install(port, bad, b'ERR package')
        request(port, '/run 2016', expected)
        print(name, 'rejected; previous OK')
    install(port, original)
    request(port, '/run 2016', b'WASM present: 2 RGB565: 2016')
    print('original restored')
    raw = Path('sdk/examples/calc.json').read_bytes()
    code = bytes(wat2wasm('''(module
      (memory (export "memory") 1 1)
      (func (export "app_start") (result i32) i32.const 0)
      (func (export "app_event") (param i32 i32) (result i32)
        local.get 1 i32.const 16 i32.shr_s
        local.get 1 i32.const 16 i32.shl i32.const 16 i32.shr_s i32.add)
      (func (export "app_stop")))'''))
    install(port, pack(raw, code))
    request(port, '/calc -32768 + 7', b'-32761')
    request(port, '/calc 32768 + 0', b'ERR calc')
    request(port, '/calc 6 +', b'ERR calc')
    request(port, '/run 31', b'WASM present: 2 RGB565: 31')
    request(port, '/calc 123 + 45', b'168')
    print('independent calculator slot OK')


if __name__ == '__main__':
    with serial.Serial(sys.argv[1], 115200, timeout=5, write_timeout=3) as port:
        check(port)
