import unittest

from tools.ram import progress


class TickTest(unittest.TestCase):
    first = b'T02 00000011 00000001 00000002\r\n'
    second = b'T02 00000021 00000002 00000003\r\n'

    def test_partial_usb_reads(self):
        for i in range(len(self.second)):
            self.assertFalse(progress(self.first + self.second[:i]))
        self.assertTrue(progress(self.first + self.second))

    def test_stalled_or_wrong_task(self):
        for fields in [b'00000011 00000002 00000003', b'00000021 00000001 00000003',
                       b'00000021 00000002 00000002', b'00000022 00000002 00000003']:
            with self.assertRaises(ValueError):
                progress(self.first + b'T02 ' + fields + b'\r\n')


if __name__ == '__main__':
    unittest.main()
