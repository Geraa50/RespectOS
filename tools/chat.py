"""Owner-operated USB bridge for the RespectOS calculator demonstration."""
import hashlib
from pathlib import Path
import re
import sys

import httpx
import serial
from tools.send import install, request


OFFER = b'Calculator | RAM | no permissions\r\nInstall? /yes or /no'


def example(text):
    match = re.fullmatch(r'(-?\d+) ([+/*%&^|\-]) (-?\d+) = (-?\d+) (.+)', text)
    if not match:
        raise ValueError('/ai 6 + 7 = 13 Создай калькулятор со сложением a и b')
    a, key, b, answer, prompt = match.groups()
    return dict(a=int(a), key=key, b=int(b), expected=int(answer), prompt=prompt)


class Chat:
    def __init__(self, port, api):
        self.port = port
        self.api = api
        self.parent = None
        self.pending = None

    def propose(self, line):
        payload = example(line[4:].strip())
        message = request(self.port, line, None).decode()
        if message != 'AI ' + line[4:].lstrip():
            raise RuntimeError('check EN mode and empty terminal input')
        print('StickS3 → FastAPI: запрос принят по USB', flush=True)
        reply = self.api.post('/calc', json={**example(message[3:].strip()), 'parent': self.parent})
        reply.raise_for_status()
        meta = reply.json()
        file = self.api.get('/calc/' + meta['id'])
        file.raise_for_status()
        blob = file.content
        if not 52 < len(blob) <= 4096 or hashlib.sha256(blob).hexdigest() != meta['sha256']:
            raise RuntimeError('invalid package download')
        print('Qwen:', meta['operations'][payload['key']], '| Zig → WASM → HYPE:',
              len(blob), 'bytes | 0.1.' + str(meta['revision']), meta['id'])
        request(self.port, '/offer ' + blob[20:52].hex(), OFFER)
        self.pending = meta['id'], blob
        return OFFER.decode()

    def submit(self, line):
        if line == '/no':
            request(self.port, line)
            self.pending = None
            return 'Отменено'
        if line == '/yes':
            if not self.pending:
                raise ValueError('Нет предложения установки')
            uid, blob = self.pending
            self.pending = None
            request(self.port, line)
            install(self.port, blob)
            self.parent = uid
            return 'Установлено в RAM: ' + uid
        if self.pending:
            raise ValueError('/yes или /no')
        if line.startswith('/ai '):
            return self.propose(line)
        if line.strip().split(' ', 1)[0] in ('/begin', '/chunk', '/install', '/offer', '/yes', '/no'):
            raise ValueError('Служебная команда')
        return request(self.port, line, None).decode()


def main(port):
    socket = Path.home() / '.local/state/respectos/api.sock'
    transport = httpx.HTTPTransport(uds=str(socket))
    with httpx.Client(transport=transport, base_url='http://localhost', timeout=90) as api, \
            serial.Serial(port, 115200, timeout=5, write_timeout=3) as stream:
        chat = Chat(stream, api)
        print('RespectOS USB | EN | /ai 6 + 7 = 13 Создай калькулятор со сложением a и b')
        while True:
            try:
                print(chat.submit(input('> ')))
            except httpx.HTTPStatusError as exc:
                print('FastAPI:', exc.response.status_code, 'пакет не установлен')
            except httpx.HTTPError:
                print('Сервер недоступен. Команды устройства работают локально.')
            except (ValueError, RuntimeError) as exc:
                print(exc)
            except (EOFError, KeyboardInterrupt):
                if chat.pending:
                    chat.submit('/no')
                return


if __name__ == '__main__':
    main(sys.argv[1])
