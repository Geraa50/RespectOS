from functools import reduce
from hashlib import sha256
from operator import xor
from pathlib import Path
from struct import pack_into, unpack_from
from subprocess import check_output
import sys
import unittest

from tests.image import decode, word, base, end
from tools.pack_kernel import pack


def require(ok, message):
    if not ok:
        raise ValueError(message)


def check_image(data, layout, boot_entry, payload_range, kernel_entry, expected):
    offset, limit, sector = layout
    require(offset == 0 and offset + (len(data) + sector - 1) // sector
            * sector <= limit, 'boot area')
    require(len(data) >= 24 and data[0] == 0xe9 and 0 < data[1] <= 16
            and data[2:4] == bytes((2, 0x30))
            and unpack_from('<H', data, 12)[0] == 9 and data[23] == 1,
            'ESP32-S3 image header')
    require(unpack_from('<I', data, 4)[0] == boot_entry, 'boot entry')
    pos, checksum = 24, 0xef
    executable, payload = False, None
    start, stop = payload_range
    ranges = []
    for _ in range(data[1]):
        require(pos + 8 <= len(data), 'truncated segment header')
        addr, size = unpack_from('<II', data, pos)
        pos += 8
        last = addr + size
        iram = 0x40378000 <= addr < last <= 0x403e0000
        dram = 0x3fc88000 <= addr < last <= 0x3fd00000
        require((iram or dram) and size % 4 == 0 and pos + size <= len(data),
                'invalid RAM segment')
        require(all(last <= low or addr >= high for low, high in ranges),
                'overlapping segments')
        ranges.append((addr, last))
        segment = data[pos:pos + size]
        checksum = reduce(xor, segment, checksum)
        executable |= iram and addr <= boot_entry < last
        if dram and addr <= start < stop <= last:
            payload = segment[start - addr:stop - addr]
        pos += size
    require(executable, 'boot entry outside IRAM')
    check = pos | 15
    require(check + 33 == len(data) and not any(data[pos:check])
            and data[check] == checksum, 'image checksum or length')
    require(sha256(data[:check + 1]).digest() == data[check + 1:], 'image digest')
    require(payload is not None, 'missing RSK1')
    out = (word * 3)()
    require(decode(payload, len(payload), base, end, out), 'invalid RSK1')
    require(out[1] == kernel_entry, 'kernel entry')
    require(payload == expected, 'RSK1 differs from build artifact')


def elf_symbols(nm, file):
    elf = file.read_bytes()
    require(elf[:6] == b'\x7fELF\x01\x01', 'expected little-endian ELF32')
    symbols = {}
    for line in check_output([nm, '--defined-only', str(file)], text=True).splitlines():
        fields = line.split()
        if len(fields) == 3 and fields[2] in ('_start', 'image_start', 'image_end'):
            symbols[fields[2]] = int(fields[0], 16)
            if fields[2] == '_start':
                require(fields[1] == 'T', '_start outside text')
    require(symbols['_start'] == unpack_from('<I', elf, 24)[0], 'ELF entry')
    return symbols


def main(nm):
    build = Path('build')
    data = (build / 'respect-flash.bin').read_bytes()
    boot = elf_symbols(nm, build / 'boot.elf')
    kernel = elf_symbols(nm, build / 'kernel.elf')
    layout = tuple(map(int, check_output([str(build / 'boot-layout')]).split()))
    payload = (build / 'kernel.rsk').read_bytes()
    args = (layout, boot['_start'], (boot['image_start'], boot['image_end']),
            kernel['_start'], payload)

    class FlashImageTest(unittest.TestCase):
        def test_candidate(self):
            check_image(data, *args)

        def test_bad_container(self):
            bad_entry = bytearray(data)
            pack_into('<I', bad_entry, 4, boot['_start'] + 4)
            cases = [(data[:-1], 'checksum or length'),
                     (data[:-1] + bytes([data[-1] ^ 1]), 'digest'),
                     (bad_entry, 'boot entry'),
                     (data.ljust(layout[1] + 1, b'\0'), 'boot area')]
            for image, error in cases:
                with self.subTest(error=error), self.assertRaisesRegex(ValueError, error):
                    check_image(image, *args)

        def test_wrong_kernel_entry_with_valid_checksums(self):
            load, entry = unpack_from('<II', payload, 4)
            changed = pack(load, entry + 4, payload[20:])
            self.assertEqual(data.count(payload), 1)
            image = bytearray(data.replace(payload, changed)[:-32])
            image[-1] ^= reduce(xor, payload + changed, 0)
            image.extend(sha256(image).digest())
            with self.assertRaisesRegex(ValueError, 'kernel entry'):
                check_image(bytes(image), *args)

    result = unittest.TextTestRunner(verbosity=2).run(
        unittest.defaultTestLoader.loadTestsFromTestCase(FlashImageTest))
    if result.wasSuccessful():
        print(f'{len(data)} bytes, SHA-256 {sha256(data).hexdigest()}')
        print(f'Flash offset {layout[0]:#x}, boot {boot["_start"]:#x}, '
              f'kernel {kernel["_start"]:#x}')
    return not result.wasSuccessful()


if __name__ == '__main__':
    sys.exit(main(sys.argv[1]))
