import sys
import time
from argparse import Namespace
from pathlib import Path
from struct import unpack_from

import esptool
from esptool.targets.esp32s3 import ESP32S3ROM


def main(port):
    image = Path('build/kernel.rsk').read_bytes()
    load, entry, size = unpack_from('<III', image, 4)
    expected = (f'RespectOS: stage2 v1\r\n{load:08x}-{load+size:08x} '
                f'entry={entry:08x}\r\nRespectOS: kernel entered\r\n').encode()
    chip = ESP32S3ROM(port)
    serial = chip._port
    try:
        chip.connect(mode='no_reset', attempts=2)
        esptool.cmds.load_ram(chip, Namespace(filename='build/respect.bin'))
        serial.timeout = 0.1
        deadline = time.monotonic() + 4
        trace = bytearray()
        while time.monotonic() < deadline:
            trace.extend(serial.read(128))
            if expected in trace:
                print(expected.decode(), end='')
                return
        raise SystemExit(f'Incomplete RAM boot trace: {trace[-256:]!r}')
    finally:
        serial.close()


if __name__ == '__main__':
    main(sys.argv[1])
