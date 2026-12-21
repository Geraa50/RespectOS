from argparse import ArgumentParser
import hashlib
from pathlib import Path
import httpx
import serial
from tools.send import install, request


def main():
    parser = ArgumentParser()
    parser.add_argument('key')
    parser.add_argument('prompt')
    parser.add_argument('a', type=int)
    parser.add_argument('b', type=int)
    parser.add_argument('expected', type=int)
    parser.add_argument('--parent')
    parser.add_argument('--install', metavar='PORT')
    args = parser.parse_args()
    socket = Path.home() / '.local/state/respectos/api.sock'
    transport = httpx.HTTPTransport(uds=str(socket))
    with httpx.Client(transport=transport, base_url='http://localhost', timeout=90) as api:
        print('Requesting local generation and build...', flush=True)
        response = api.post('/calc', json={k: v for k, v in vars(args).items() if k != 'install'})
        response.raise_for_status()
        meta = response.json()
        print(meta['id'], meta['revision'], meta['operations'], meta['sha256'])
        if not args.install:
            return
        response = api.get('/calc/' + meta['id'])
        response.raise_for_status()
        if hashlib.sha256(response.content).hexdigest() != meta['sha256']:
            raise RuntimeError('download checksum')
        with serial.Serial(args.install, 115200, timeout=5, write_timeout=3) as port:
            install(port, response.content)
            expression = f'{args.a} {args.key} {args.b}'
            request(port, '/calc ' + expression, str(args.expected).encode())
            print('RAM install OK:', expression, '=', args.expected)


if __name__ == '__main__':
    main()
