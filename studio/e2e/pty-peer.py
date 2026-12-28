"""Synthetic ROSP/1 device for the browser + real bridge acceptance test."""

import json
import os
import pty
import select
import socket
import subprocess
import sys
import time
import tty
from pathlib import Path


UI_ADDRESS = ('127.0.0.1', 18765)
BRIDGE = '''
import socket
import sys
from pathlib import Path

import uvicorn
from server.studio import create_app

fd, pty_path, ui_root = sys.argv[1:]
with socket.socket(fileno=int(fd)) as listener:
    host, port = listener.getsockname()
    app = create_app(pty_path, ui_port=port, ui_root=Path(ui_root))
    config = uvicorn.Config(app, host=host, port=port, access_log=False, workers=1)
    uvicorn.Server(config).run(sockets=[listener])
'''


def run(master):
    buffer = bytearray()
    sid = None

    def frame(timeout):
        deadline = time.monotonic() + timeout
        while b'\n' not in buffer:
            if not select.select([master], [], [], max(0, deadline - time.monotonic()))[0]:
                return None
            buffer.extend(os.read(master, 4096))
        line, _, rest = buffer.partition(b'\n')
        buffer[:] = rest
        header, session, ident, kind, body = line.decode().split(' ', 4)
        if header != '\x02ROSP/1':
            raise RuntimeError('invalid frame header')
        return [session, int(ident), kind, body]

    for line in sys.stdin:
        try:
            cmd = json.loads(line)
            op = cmd['op']
            result = None
            if op == 'read':
                result = frame(3)
                if result and sid is None and result[1:3] == [0, 'HELLO']:
                    sid = result[0]
            elif op == 'send' and sid:
                data = f'\x02ROSP/1 {sid} {cmd["id"]} {cmd["kind"]} {cmd["body"]}\n'.encode()
                if cmd.get('split'):
                    os.write(master, data[:63])
                    time.sleep(.04)
                    data = data[63:]
                os.write(master, data)
            elif op == 'probe':
                if buffer or not select.select([master], [], [], 3)[0]:
                    raise RuntimeError('expected a single CardKB2 probe byte')
                data = os.read(master, 4096)
                if data != b'\x1e':
                    raise RuntimeError(f'unexpected probe bytes: {data!r}')
                reply = {
                    'ack': b'CardKB2: 0x5F ACK\r\n',
                    'ack_clear': b'CardKB2: 0x5F ACK clear 2 1\r\n',
                    'error': b'CardKB2: 0x5F error nack stop 1\r\n',
                }[cmd['state']]
                os.write(master, reply)
                result = data.hex()
            elif op == 'quiet':
                if buffer or select.select([master], [], [], cmd.get('timeout', .3))[0]:
                    raise RuntimeError('unexpected PTY traffic')
            else:
                raise RuntimeError('invalid PTY command')
            print(json.dumps({'result': result}), flush=True)
        except Exception as exc:
            print(json.dumps({'error': type(exc).__name__}), flush=True)


def serve(listener, repo, ui_root):
    master, slave = pty.openpty()
    try:
        tty.setraw(slave)
        fd = listener.fileno()
        bridge = subprocess.Popen(
            [sys.executable, '-B', '-c', BRIDGE, str(fd), os.ttyname(slave), str(ui_root)],
            cwd=repo, pass_fds=(fd,), stdin=subprocess.DEVNULL, stdout=sys.stderr,
        )
        try:
            host, port = listener.getsockname()
            print(json.dumps({'result': f'http://{host}:{port}/'}), flush=True)
            run(master)
        finally:
            if bridge.poll() is None:
                bridge.terminate()
                try:
                    bridge.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    bridge.kill()
                    bridge.wait()
    finally:
        os.close(master)
        os.close(slave)


if __name__ == '__main__':
    repo = Path(__file__).resolve().parents[2]
    ui_root = Path(os.environ.get('STUDIO_TEST_DIST', repo / 'studio' / 'dist')).resolve()
    with socket.socket() as listener:
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        # Keep the actual listener open for the entire test; no check/rebind gap.
        listener.bind(UI_ADDRESS)
        listener.listen()
        serve(listener, repo, ui_root)
