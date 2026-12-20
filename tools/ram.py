import sys
import time
from argparse import Namespace
from pathlib import Path
from struct import unpack_from

import esptool
import serial
from esptool.targets.esp32s3 import ESP32S3ROM


class BootPort(serial.Serial):
    # The final SLIP response and the first log line can share a USB read.
    def inWaiting(self):
        return min(super().inWaiting(), 1)


def main(port):
    image = Path('build/kernel.rsk').read_bytes()
    load, entry, size = unpack_from('<III', image, 4)
    expected = (f'RespectOS: stage2 v1\r\n{load:08x}-{load+size:08x} '
                f'entry={entry:08x}\r\nRespectOS: kernel entered\r\n').encode()
    with BootPort(port, 115200, timeout=1) as stream:
        chip = ESP32S3ROM(stream)
        chip.connect(mode='no_reset', attempts=2)
        esptool.cmds.load_ram(chip, Namespace(filename='build/respect.bin'))
        stream.timeout = 0.1
        deadline = time.monotonic() + 4
        trace = bytearray()
        while time.monotonic() < deadline:
            trace.extend(stream.read(128))
            if expected in trace:
                print(trace.decode(errors='replace'), end='')
                return
        raise SystemExit(f'Incomplete RAM boot trace: {trace[-256:]!r}')


if __name__ == '__main__':
    main(sys.argv[1])
