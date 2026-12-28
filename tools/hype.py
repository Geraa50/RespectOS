"""Host-side HYPE 1.0 packer for foreground Wasm apps."""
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
STUDIO_IMPORTS = dict(IMPORTS, os_text=(3, 1), os_number=(2, 1))
EXPORTS = {'app_start': (0, 1), 'app_event': (2, 1), 'app_stop': (0, 0)}
RESERVED = {'probe', 'calc', 'snake'}


def studio_manifest(app_id):
    if (not isinstance(app_id, str) or not re.fullmatch('[a-z][a-z0-9_]{0,47}', app_id)
            or app_id in RESERVED):
        raise ValueError('invalid SDK 0.3 ID')
    return json.dumps(dict(id=app_id, name=app_id, version='0.1.0', sdk_version='0.3',
                           runtime='wasm32', entry='app_start', permissions=[], background=False,
                           commands=[], assets=[], memory_limit_kib=64),
                      separators=(',', ':')).encode()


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


def leb32(code, pos):
    value = shift = 0
    while True:
        byte = code[pos]
        pos += 1
        value |= (byte & 127) << shift
        shift += 7
        if byte < 128:
            return value, pos


def studio_sections(code, imports):
    # Called after Wasmtime validates the section encodings and their lengths.
    pos = 8
    while pos < len(code):
        section = code[pos]
        size, pos = leb32(code, pos + 1)
        end = pos + size
        if section not in {0, 1, 2, 3, 5, 6, 7, 10, 11, 12}:
            raise ValueError('unsupported SDK 0.3 Wasm section')
        if section == 5:
            values = []
            while pos < end:
                value, pos = leb32(code, pos)
                values.append(value)
            if values not in ([1, 1, 0, 1], [1, 1, 1, 1]):
                raise ValueError('expected one bounded wasm32 memory')
        elif section == 7:
            count, pos = leb32(code, pos)
            for _ in range(count):
                length, pos = leb32(code, pos)
                kind = code[pos + length]
                index, pos = leb32(code, pos + length + 1)
                if kind == 0 and index < imports:
                    raise ValueError('lifecycle must be defined by the app')
        pos = end


def check_module(code, kib, grid=False, studio=False):
    if not code.startswith(b'\0asm\x01\0\0\0'):
        raise ValueError('expected binary wasm32')
    module = w.Module(w.Engine(), code)
    catalog = {'os_grid': (1, 1)} if grid else STUDIO_IMPORTS if studio else IMPORTS
    seen = set()
    for item in module.imports:
        if item.module != 'respect' or item.name in seen:
            raise ValueError(f'invalid import: {item.module}.{item.name}')
        signature(item.type, item.name, catalog)
        seen.add(item.name)
    if grid and seen != {'os_grid'}:
        raise ValueError('missing os_grid')
    if studio and not IMPORTS.keys() <= seen:
        raise ValueError('SDK 0.3 requires os_clear and os_present')
    if studio:
        studio_sections(code, len(seen))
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
    if meta['sdk_version'] == '0.3':
        if raw != studio_manifest(meta['id']):
            raise ValueError('noncanonical SDK 0.3 manifest')
        if 52 + len(raw) + len(code) > 4096:
            raise ValueError('SDK 0.3 package exceeds 4096 bytes')
        check_module(code, 64, studio=True)
        return meta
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
    if len(sys.argv) == 5 and sys.argv[1] == '--studio-id':
        raw = studio_manifest(sys.argv[2])
        program, output = map(Path, sys.argv[3:])
    else:
        manifest, program, output = map(Path, sys.argv[1:])
        raw = manifest.read_bytes()
    output.write_bytes(pack(raw, program.read_bytes()))
