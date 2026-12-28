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
    info = (rb'RespectOS dev  \[1/3\]\r\nStickS3 / ESP32-S3\r\nCPU Hz: [1-9]\d*'
            rb'\r\nUptime s: (\d+)\r\nActive cores: 1 \| USB Serial/JTAG'
            rb'\r\nWi-Fi: off \| Battery: n/a\r\nFS: n/a \| WASM: Wasm3 RAM'
            rb'\r\ninfo 2: tasks  info 3: heap')
    tasks = (rb'Tasks  \[2/3\]\r\nTasks: 2\r\nSwitches: (\d+)\r\nA counter: (\d+)'
             rb'\r\nB terminal: (\d+)\r\nStack A: 2048 B: 16384')
    heap = (rb'Heap bytes  \[3/3\]\r\nArena: 4096\r\nFree: 4080\r\nLargest: 4080'
            rb'\r\nProbe owner 1 peak: 2048\r\nProbe owner 1 live: 0\r\nPSRAM: not initialized')
    first = request('/info', info)
    before = request('info 2', tasks)
    request('/info 3', heap)
    request('info 4', b'ERR info: 1-3')
    for prefix in ('', '/'):
        request(prefix + 'help', (rb'help clear echo info add color\r\nreboot halt'
                                  rb'\r\n/studio-apps \| /run <id>'))
        request(prefix + 'clear', re.escape(b'\x1b[2J\x1b[H'))
        request(prefix + 'echo RespectOS', b'RespectOS')
        for arg in (' 0', ' 10', ' 15'):
            request(prefix + 'color' + arg, b'OK')
        for arg in (' 99', ' x', ''):
            request(prefix + 'color' + arg, b'ERR color')
        request(prefix + 'add 6 7', b'13')
        request(prefix + 'add 0 0', b'0')
        for arg in ('6', '6 z', '1 2 3', '999999999999999 1'):
            request(prefix + 'add ' + arg, b'ERR add')
        for cmd in ('halt', 'reboot'):
            request(prefix + cmd + ' extra', b'ERR command')
    request('/echo Приветя\b', 'Привет'.encode())
    request('echo \x07ignored\x1b\x0bGhbdtnz\b\x0b!', 'Привет!'.encode())
    request('/add 2147483647 1', b'ERR add')
    request('/mem', heap)
    time.sleep(1.1)
    after = request('/ps', tasks)
    for a, b in zip(re.match(tasks, before).groups(), re.match(tasks, after).groups()):
        if not 0 < (int(b) - int(a)) % (1 << 32) < (1 << 31):
            raise SystemExit('Task counter did not advance')
    last = request('info', info)
    if int(re.match(info, last)[1]) <= int(re.match(info, first)[1]):
        raise SystemExit('Uptime did not advance')


def cardkb2_test(stream):
    attempts = 5
    for attempt in range(attempts):
        stream.write(b'\x1e')
        reply = stream.read_until(b'\r\n', size=128)
        if reply == b'CardKB2: 0x5F ACK\r\n':
            print(reply.decode(), end='')
            return
        if attempt + 1 < attempts:
            time.sleep(0.4)
    last_reply = repr(reply) if reply else 'no USB response'
    raise SystemExit(f'CardKB2: no ACK from I2C address 0x5F after {attempts} attempts '
                     f'(last result: {last_reply})')


def main(port, t02=False, heap=False, lcd=False, shell=False, cardkb2=False):
    image = Path('build/kernel.rsk').read_bytes()
    load, entry, size = unpack_from('<III', image, 4)
    expected = (f'RespectOS: stage2 v1\r\n{load:08x}-{load+size:08x} '
                f'entry={entry:08x}\r\nRespectOS: kernel entered\r\n').encode()
    filename = 'build/cardkb2.bin' if cardkb2 else 'build/respect.bin'
    with BootPort(port, 115200, timeout=1) as stream:
        chip = ESP32S3ROM(stream)
        chip.connect(mode='no_reset', attempts=2)
        esptool.cmds.load_ram(chip, Namespace(filename=filename))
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
            if (shell or cardkb2) and not after.endswith(b'\r\n> '):
                continue
            if marker and (not heap or memory_ok) and (not t02 or progress(after)):
                print(trace.decode(errors='replace'), end='')
                if cardkb2:
                    if b'Grove PWR_CFG verified' not in trace:
                        raise SystemExit('CardKB2: boot trace lacks Grove PWR_CFG verified')
                    cardkb2_test(stream)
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
    parser.add_argument('--cardkb2', action='store_true', help='load build/cardkb2.bin')
    main(**vars(parser.parse_args()))
