"""Restore known local builds into empty RAM slots over USB."""
from argparse import ArgumentParser
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
from uuid import UUID

import serial
from tools.send import install, request


ROOT = Path.home() / '.local/state/respectos'


@dataclass(frozen=True)
class Slot:
    version: str
    size: int
    digest: str


def inventory(port):
    data = request(port, '/apps', None).decode('ascii').split('\r\n')
    if len(data) != 4 or data[0] != 'RAM apps | WASM bytes':
        raise ValueError('expected RespectOS RAM terminal in EN mode')
    slots = {}
    for name, line in zip(('probe', 'calc', 'snake'), data[1:]):
        if line == name + ' -':
            slots[name] = None
            continue
        match = re.fullmatch(name + r' (0\.1\.[0-9]) ([1-9][0-9]{0,3}) ([a-f0-9]{64})', line)
        if not match:
            raise ValueError('invalid slot information')
        slots[name] = Slot(match[1], int(match[2]), match[3])
    return slots


def local_build(name, uid, root=ROOT):
    from tools.hype import unpack
    if name not in ('calc', 'snake'):
        raise ValueError('unsupported RAM profile')
    directory = root / str(UUID(str(uid)))
    info = json.loads((directory / 'record.json').read_text())
    with (directory / f'{name}.hype').open('rb') as f:
        blob = f.read(4097)
    if (len(blob) > 4096 or info['id'] != str(uid) or info.get('app', 'calc') != name or
            hashlib.sha256(blob).hexdigest() != info['sha256']):
        raise ValueError(f'{name}: build record mismatch')
    manifest, code = unpack(blob)
    if (manifest['id'] != name or manifest['sdk_version'] != info['sdk'] or
            manifest['version'] != f"0.1.{info['revision']}"):
        raise ValueError(f'{name}: wrong profile or version')
    return Slot(manifest['version'], len(code), blob[20:52].hex()), blob


def restore(port, builds):
    slots = inventory(port)
    for name, (slot, _) in builds.items():
        if slots[name] is not None and slots[name] != slot:
            raise ValueError(f'{name}: different build already installed')
    for name, (slot, blob) in builds.items():
        if slots[name] == slot:
            print(name, slot.version, 'already installed')
            continue
        install(port, blob)
        slots[name] = slot
        if inventory(port) != slots:
            raise RuntimeError(f'{name}: unexpected RAM inventory after install')
        print(name, slot.version, slot.digest[:8], 'restored')


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument('port')
    parser.add_argument('--calc', type=UUID)
    parser.add_argument('--snake', type=UUID)
    args = parser.parse_args()
    builds = {name: local_build(name, uid) for name, uid in
              [('calc', args.calc), ('snake', args.snake)] if uid}
    with serial.Serial(args.port, 115200, timeout=6, write_timeout=3, exclusive=True) as port:
        if builds:
            restore(port, builds)
        else:
            for name, slot in inventory(port).items():
                print(name, slot or '-')


if __name__ == '__main__':
    main()
