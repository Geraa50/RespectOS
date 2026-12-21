"""Measure ten complete WASM lifetimes, without replacing the installed game."""
import re
import sys
import serial
from tools.send import request


def usage(port):
    data = request(port, '/vmem', None)
    fields = re.fullmatch(rb'WASM owner 1 \| bytes\r\nArena: (\d+)\r\nLive: (\d+)'
                          rb'\r\nBlocks: (\d+)\r\nPeak: (\d+)\r\nFree: (\d+)'
                          rb'\r\nLargest: (\d+)\r\nReclaimed: (\d+)', data)
    if not fields:
        raise RuntimeError('invalid /vmem response')
    return tuple(map(int, fields.groups()))


def check(port):
    size, live, blocks, peak, free, largest, forced = usage(port)
    if live or blocks or free != largest or free != size - 16:
        raise RuntimeError('arena not empty at baseline')
    print(f'baseline free={free} largest={largest} forced={forced}')
    for cycle in range(1, 11):
        request(port, '/snake', b'Snake: a/d turn, r restart, q exit')
        try:
            request(port, 'd')
            capacity, live, blocks, high, available, big, reclaimed = usage(port)
            if not (capacity == size and 65536 <= live <= high <= size and blocks and
                    high >= peak and big <= available <= free - live and reclaimed == forced):
                raise RuntimeError('unexpected active allocation')
        finally:
            request(port, 'q', b'Snake stopped')
        after = usage(port)
        if after != (size, 0, 0, after[3], free, largest, forced) or after[3] < high:
            raise RuntimeError(f'leak or fragmentation: {after}')
        peak = after[3]
        print(f'{cycle}: live={live} blocks={blocks} peak={peak} after={after[1]} free={after[4]}')


if __name__ == '__main__':
    with serial.Serial(sys.argv[1], 115200, timeout=6, write_timeout=3) as port:
        check(port)
