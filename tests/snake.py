from pathlib import Path
import re
import sys
import time
import serial
from tools.send import install, request


def frame(port):
    reply = request(port, '?', None)
    match = re.fullmatch(rb'Frame: (\d+) x: (\d+) y: (\d+)', reply)
    if not match:
        raise RuntimeError('missing head')
    print(reply.decode())
    return tuple(map(int, match.groups()))


def play(port, initial_x=8):
    request(port, '/snake', b'Snake: a/d turn, r restart, q exit')
    start, first_x, _ = frame(port)
    if first_x != (initial_x + start - 1) % 30:
        raise RuntimeError('wrong initial X')
    time.sleep(1.2)
    moving, x, y = frame(port)
    if moving <= start or y != 7:
        raise RuntimeError('timer')
    request(port, 'a')
    time.sleep(.8)
    turned, _, next_y = frame(port)
    if turned <= moving or next_y == y:
        raise RuntimeError('left turn')
    request(port, 'r')
    if frame(port)[2] != 7:
        raise RuntimeError('restart')
    request(port, 'q', b'Snake stopped')
    request(port, 'add 6 7', b'13')


if __name__ == '__main__':
    with serial.Serial(sys.argv[1], 115200, timeout=6, write_timeout=3) as stream:
        install(stream, Path('build/snake.hype').read_bytes())
        play(stream)
        play(stream)
