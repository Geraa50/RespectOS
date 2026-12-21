"""Host-side HYPE 1.0 subset for foreground graphics probes."""
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

import wasmtime as w

HEADER = struct.Struct('<4sBBHIII')
PROFILE = dict(sdk_version='0.1', runtime='wasm32', entry='app_start',
               permissions=[], background=False, commands=[], assets=[])
IMPORTS = {'os_clear': (1, 1), 'os_present': (0, 1)}
EXPORTS = {'app_start': (0, 1), 'app_event': (2, 1), 'app_stop': (0, 0)}


def unique(pairs):
    result = dict(pairs)
    if len(result) != len(pairs):
        raise ValueError('duplicate manifest key')
    return result


def signature(func, name, catalog):
    if name not in catalog or not isinstance(func, w.FuncType):
        raise ValueError(f'unknown function: {name}')
    if ((len(func.params), len(func.results)) != catalog[name] or
            any(str(t) != 'i32' for t in func.params + func.results)):
        raise ValueError(f'wrong ABI: {name}')


def check_module(code, kib, grid=False):
    if not code.startswith(b'\0asm\x01\0\0\0'):
        raise ValueError('expected binary wasm32')
    module = w.Module(w.Engine(), code)
    seen = set()
    for item in module.imports:
        if item.module != 'respect' or item.name in seen:
            raise ValueError(f'invalid import: {item.module}.{item.name}')
        signature(item.type, item.name, {'os_grid': (1, 1)} if grid else IMPORTS)
        seen.add(item.name)
    if grid and seen != {'os_grid'}:
        raise ValueError('missing os_grid')
    exports = {item.name: item.type for item in module.exports}
    if exports.keys() != EXPORTS.keys() | {'memory'}:
        raise ValueError('invalid exports')
    for name in EXPORTS:
        signature(exports[name], name, EXPORTS)
    mem = exports['memory']
    if (not isinstance(mem, w.MemoryType) or mem.is_64 or
            mem.limits.max is None or mem.limits.max * 64 > kib):
        raise ValueError('invalid memory limit')


def validate(raw, code):
    if not (0 < len(raw) <= 8192 and 0 < len(code) <= 256 * 1024):
        raise ValueError('package size outside probe limits')
    meta = json.loads(raw.decode('utf-8'), object_pairs_hook=unique)
    fields = PROFILE.keys() | {'id', 'name', 'version', 'memory_limit_kib'}
    if not isinstance(meta, dict) or meta.keys() != fields:
        raise ValueError('invalid manifest fields')
    grid = meta['id'] == 'snake'
    profile = dict(PROFILE, sdk_version='0.2') if grid else PROFILE
    for key, value in profile.items():
        if type(meta[key]) is not type(value) or meta[key] != value:
            raise ValueError(f'unsupported {key}')
    for key, pattern in [('id', '[a-z][a-z0-9_]{0,47}'), ('name', '.{1,64}'),
                         ('version', r'[0-9]+\.[0-9]+\.[0-9]+')]:
        if not isinstance(meta[key], str) or not re.fullmatch(pattern, meta[key]):
            raise ValueError(f'invalid {key}')
    kib = meta['memory_limit_kib']
    if type(kib) is not int or not 64 <= kib <= 256:
        raise ValueError('invalid memory quota')
    check_module(code, kib, grid)
    if grid and raw != (Path(__file__).resolve().parents[1] / 'sdk/examples/snake.json').read_bytes():
        raise ValueError('invalid snake profile')
    if meta['id'] == 'calc':
        profile = (Path(__file__).resolve().parents[1] / 'sdk/examples/calc.json').read_bytes()
        if not re.fullmatch(r'0\.1\.[0-9]', meta['version']) or raw != profile.replace(
                b'0.1.0', meta['version'].encode()):
            raise ValueError('invalid calculator profile')
        if w.Module(w.Engine(), code).imports:
            raise ValueError('calculator imports forbidden')
    return meta


def pack(raw, code):
    validate(raw, code)
    prefix = HEADER.pack(b'HYPE', 1, 0, 0, len(raw), len(code), 0)
    body = raw + code
    return prefix + hashlib.sha256(prefix + body).digest() + body


def unpack(blob):
    if len(blob) < 52:
        raise ValueError('truncated header')
    magic, major, minor, flags, m, p, a = HEADER.unpack_from(blob)
    if (magic, major, minor, flags, a) != (b'HYPE', 1, 0, 0, 0):
        raise ValueError('unsupported HYPE header')
    if m > 8192 or p > 256 * 1024 or len(blob) != 52 + m + p:
        raise ValueError('invalid HYPE lengths')
    if hashlib.sha256(blob[:20] + blob[52:]).digest() != blob[20:52]:
        raise ValueError('damaged HYPE body')
    code = blob[52+m:]
    return validate(blob[52:52+m], code), code


if __name__ == '__main__':
    manifest, program, output = map(Path, sys.argv[1:])
    output.write_bytes(pack(manifest.read_bytes(), program.read_bytes()))
