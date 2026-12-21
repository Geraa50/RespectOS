"""Send a local HYPE probe to a running RAM terminal in EN mode."""
from argparse import ArgumentParser
from pathlib import Path
import serial


def request(port, line, expected=b'OK'):
    data = line.encode('utf-8')
    if len(data) > 127 or any(c < 32 or c == 127 for c in data):
        raise ValueError('invalid terminal line')
    port.write(data + b'\r\n')
    reply = port.read_until(b'\r\n> ', size=512)
    if line in ('/begin', '/apps') or line.startswith('/ai '):
        reply = reply.removeprefix(b'> ')
    if not reply.endswith(b'\r\n> ') or (expected is not None and reply[:-4] != expected):
        raise RuntimeError('unexpected terminal response')
    return reply[:-4]


def install(port, data, expected=b'OK'):
    if not 0 < len(data) <= 4096:
        raise ValueError('RAM package limit: 4096 bytes')
    request(port, '/begin')
    for i in range(0, len(data), 56):
        request(port, '/chunk ' + data[i:i+56].hex())
    request(port, '/install', expected)


if __name__ == '__main__':
    parser = ArgumentParser()
    parser.add_argument('port')
    parser.add_argument('package', type=Path)
    parser.add_argument('--value', type=int, default=2016)
    args = parser.parse_args()
    with serial.Serial(args.port, 115200, timeout=5, write_timeout=3) as port:
        install(port, args.package.read_bytes())
        print('RAM install OK')
        print(request(port, f'/run {args.value}', None).decode())
