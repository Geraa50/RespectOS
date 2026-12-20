import ctypes as c
from pathlib import Path
from struct import unpack_from
import unittest

from tools.pack_kernel import pack


decode = c.CDLL('build/image.so').decode_image
word = c.c_uint32
decode.argtypes = [c.c_char_p, c.c_size_t, word, word, c.POINTER(word)]
base = 0x403b0000
end = base + 0x1c000
image = Path('build/kernel.rsk').read_bytes()


class ImageTest(unittest.TestCase):
    def check(self, data, expected=None, low=base, high=end):
        out = (word * 3)(1, 2, 3)
        result = decode(data, len(data), low, high, out)
        self.assertEqual(result, int(expected is not None))
        self.assertEqual(tuple(out), expected or (1, 2, 3))

    def test_kernel(self):
        elf = Path('build/kernel.elf').read_bytes()
        self.assertEqual(elf[:6], b'\x7fELF\x01\x01')
        entry, = unpack_from('<I', elf, 24)
        self.check(image, (base, entry, len(image) - 20))

    def test_corruption(self):
        for i in sorted(set(range(21)) | set(range(21, len(image), 19)) | {len(image)-1}):
            self.check(image[:i])
            self.check(image[:i] + bytes([image[i] ^ 1]) + image[i+1:])
        self.check(image + b'\0')

    def test_bounds_with_valid_crc(self):
        self.check(pack(end-4, end-4, bytes(4)), (end-4, end-4, 4))
        for load, entry, size in [(base, base, 0), (base, base, 3),
                                  (base-4, base, 8), (end-4, end-4, 8),
                                  (base, base+4, 4), (base, base-4, 4),
                                  (base, base+2, 4), (base+1, base+4, 8)]:
            self.check(pack(load, entry, bytes(size)))
        self.check(pack(0xfffffff8, 0xfffffff8, bytes(16)), high=0xffffffff)


if __name__ == '__main__':
    unittest.main()
