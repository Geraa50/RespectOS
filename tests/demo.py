"""Exercise the local API, USB update and server-free requests in one RAM session."""
import os
from pathlib import Path
import signal
import subprocess
import sys
import time

import httpx
import serial
from tools.chat import Chat, OFFER
from tools.send import install, request
from tests.snake import play


def build(port, key, prompt, a, b, answer, parent=None):
    args = [sys.executable, '-m', 'tools.calc', key, prompt, str(a), str(b), str(answer),
            '--install', port]
    if parent:
        args.extend(['--parent', parent])
    output = subprocess.check_output(args, text=True)
    print(output, end='', flush=True)
    return output.splitlines()[1].split()[0]


def chat_test(api, port):
    with serial.Serial(port, 115200, timeout=5, write_timeout=3) as stream:
        chat = Chat(stream, api)
        print(chat.submit('/ai 6 + 7 = 13 Создай калькулятор со сложением a и b'))
        request(stream, '/begin', b'ERR package')
        print(chat.submit('/yes'))
        request(stream, '/calc 6 + 7', b'13')
        update = '/ai 7 ^ 2 = 49 Добавь возведение a в квадрат'
        print(chat.submit(update))
        _, candidate, _ = chat.pending
        print(chat.submit('/no'))
        request(stream, '/calc 7 ^ 2', b'ERR calc')
        request(stream, '/offer ' + '00' * 32, OFFER)
        request(stream, '/yes')
        install(stream, candidate, b'ERR package')
        request(stream, '/calc 7 ^ 2', b'ERR calc')
        request(stream, '/calc 6 + 7', b'13')
        print(chat.submit(update))
        print(chat.submit('/yes'))
        request(stream, '/calc 7 ^ 2', b'49')
        print(chat.submit('/ai snake Создай змейку, начальная координата X = 12'))
        print(chat.submit('/yes'))
        play(stream, 12)
        request(stream, '/calc 7 ^ 2', b'49')


def check(port, chat=False):
    socket = Path.home() / '.local/state/respectos/api.sock'
    if socket.exists():
        raise RuntimeError('stop the existing API first')
    process = subprocess.Popen(['make', '-s', 'server'], start_new_session=True)
    try:
        for _ in range(600):
            if process.poll() is not None:
                raise RuntimeError('server startup failed')
            if socket.exists():
                break
            time.sleep(.1)
        with httpx.Client(transport=httpx.HTTPTransport(uds=str(socket)),
                          base_url='http://localhost', timeout=60) as api:
            bad = dict(key='+', prompt='Sum of a and b', a=5, b=8, expected=999)
            if api.post('/calc', json=bad).status_code != 422:
                raise RuntimeError('wrong example accepted')
            if chat:
                chat_test(api, port)
        if not chat:
            uid = build(port, '+', 'Sum of a and b', 6, 7, 13)
            with serial.Serial(port, 115200, timeout=5) as stream:
                request(stream, '/calc 8 * 9', b'ERR calc')
            build(port, '*', 'Multiply a by b', 8, 9, 72, uid)
    finally:
        if process.poll() is None:
            os.killpg(process.pid, signal.SIGINT)
            process.wait(timeout=15)
    if socket.exists():
        raise RuntimeError('API socket still present')
    with serial.Serial(port, 115200, timeout=5) as stream:
        request(stream, '/calc 22 + 41', b'63')
        if chat:
            play(stream, 12)
            request(stream, '/calc -13 ^ 2', b'169')
        else:
            request(stream, '/calc -13 * 17', b'-221')
        request(stream, '/calc 6 + 7', b'13')
    print('Server stopped; 22 + 41 = 63, 6 + 7 = 13,', '-13 squared = 169' if chat else '-13 * 17 = -221')


if __name__ == '__main__':
    check(sys.argv[1], '--chat' in sys.argv)
