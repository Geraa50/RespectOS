import re
import time
from argparse import ArgumentParser, Namespace
from pathlib import Path
from struct import unpack_from

import esptool
import serial
from esptool.targets.esp32s3 import ESP32S3ROM


class BootPort(serial.Serial):
    # The final SLIP response and the first log line can share a USB read.
    def inWaiting(self):
        return min(super().inWaiting(), 1)


def progress(trace):
    samples = re.findall(rb'^T02 ([0-9a-f]{8}) ([0-9a-f]{8}) ([0-9a-f]{8})\r\n',
                         trace, re.MULTILINE)
    if len(samples) < 2:
        return False
    previous = (0, 0, 0)
    for fields in samples:
        current = tuple(int(field, 16) for field in fields)
        if not current[0] & 1 or any(a <= b for a, b in zip(current, previous)):
            raise ValueError(f'Invalid T02 counters: {previous} -> {current}')
        previous = current
    return True


def shell_test(stream):
    def request(command, pattern):
        stream.write(command.encode() + b'\r\n')
        reply = stream.read_until(b'\r\n> ', size=256)
        if not re.fullmatch(pattern + rb'\r\n> ', reply):
            raise SystemExit(f'Unexpected response for {command!r}: {reply!r}')
        print(reply.decode(), end='')
        return reply

    stream.timeout = 2
    info = rb'RespectOS dev \| CPU=1 tasks=2 switches=0x([0-9a-f]{8})'
    before = request('/info', info)
    request('color 0', b'OK')
    request('/color 10', b'OK')
    for arg in (' 99', ' x', ''):
        request('color' + arg, b'ERR color')
    request('color 15', b'OK')
    request('add 6 7', b'13')
    request('/echo Приветя\b', 'Привет'.encode())
    request('echo \x07ignored\x1b\x0bGhbdtnz\b\x0b!', 'Привет!'.encode())
    request('/add 2147483647 1', b'ERR add')
    time.sleep(0.1)
    after = request('info', info)
    if int(re.match(info, after)[1], 16) <= int(re.match(info, before)[1], 16):
        raise SystemExit('Switch counter did not advance')


def main(port, t02=False, heap=False, lcd=False, shell=False):
    image = Path('build/kernel.rsk').read_bytes()
    load, entry, size = unpack_from('<III', image, 4)
    expected = (f'RespectOS: stage2 v1\r\n{load:08x}-{load+size:08x} '
                f'entry={entry:08x}\r\nRespectOS: kernel entered\r\n').encode()
    with BootPort(port, 115200, timeout=1) as stream:
        chip = ESP32S3ROM(stream)
        chip.connect(mode='no_reset', attempts=2)
        esptool.cmds.load_ram(chip, Namespace(filename='build/respect.bin'))
        stream.timeout = 0.1
        deadline = time.monotonic() + 8
        trace = bytearray()
        while time.monotonic() < deadline:
            trace.extend(stream.read(128))
            _, marker, after = trace.partition(expected)
            memory_ok = after.startswith(b'HEAP 0000000a 00000800 00000000 00000ff0\r\n')
            if lcd and b'LCD: M5PM1 error' in after:
                raise SystemExit('LCD power setup failed')
            if lcd and b'LCD: 240x135 sent\r\n' not in after:
                continue
            if shell and not after.endswith(b'\r\n> '):
                continue
            if marker and (not heap or memory_ok) and (not t02 or progress(after)):
                print(trace.decode(errors='replace'), end='')
                if shell:
                    shell_test(stream)
                return
        raise SystemExit(f'Incomplete RAM boot trace: {trace[-256:]!r}')


if __name__ == '__main__':
    parser = ArgumentParser()
    parser.add_argument('port')
    parser.add_argument('--t02', action='store_true')
    parser.add_argument('--heap', action='store_true')
    parser.add_argument('--lcd', action='store_true')
    parser.add_argument('--shell', action='store_true')
    main(**vars(parser.parse_args()))
