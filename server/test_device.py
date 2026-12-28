import os
import pty
import select
from threading import Thread
import unittest
from unittest.mock import PropertyMock, patch

import serial

from server import device
from server.test_app_validation import module
from tools.hype import pack, studio_manifest


BANNER = b'S04 RAM 0.3\r\n'
ACK = b'OK\r\n> '
RUNNING = b'App: ASCII keys, q exit\r\n'
PROBE = b'\x1d'


class DeviceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.wasm = module()
        cls.blob = pack(studio_manifest('dice'), cls.wasm)
        cls.row = b'dice %d %s\r\n' % (len(cls.wasm), cls.blob[20:52].hex().encode())
        cls.other = b'other 100 ' + b'0' * 64 + b'\r\n'
        cls.upload = [(b'/begin\r', ACK)] + [
            (b'/chunk ' + cls.blob[pos:pos + 56].hex().encode() + b'\r', ACK)
            for pos in range(0, len(cls.blob), 56)
        ] + [(b'/install dice\r', ACK)]

    def exchange(self, transcript, error=None):
        master, slave = pty.openpty()
        failures = []

        def board():
            try:
                for expected, response in transcript:
                    received = bytearray()
                    while len(received) < len(expected):
                        if not select.select([master], [], [], 2)[0]:
                            raise AssertionError(f'expected {expected!r}, received {received!r}')
                        received.extend(os.read(master, len(expected) - len(received)))
                    self.assertEqual(received, expected)
                    if response:
                        os.write(master, response)
            except Exception as exc:
                failures.append(exc)

        thread = Thread(target=board, daemon=True)
        try:
            thread.start()
            with patch.object(device, '_TIMEOUT', .3):
                if error:
                    with self.assertRaises(device.DeviceError) as raised:
                        device.install(os.ttyname(slave), self.blob)
                    self.assertEqual(raised.exception.code, error)
                else:
                    device.install(os.ttyname(slave), self.blob)
            thread.join(3)
            self.assertFalse(thread.is_alive())
            if failures:
                raise failures[0]
            self.assertEqual(select.select([master], [], [], 0.02)[0], [], 'unexpected serial write')
        finally:
            os.close(slave)
            os.close(master)

    def test_exact_upload_verification_and_run_with_tail(self):
        with patch.object(serial.Serial, 'dtr', new_callable=PropertyMock) as dtr, \
                patch.object(serial.Serial, 'rts', new_callable=PropertyMock) as rts:
            self.exchange([(PROBE, BANNER + self.other + b'> '), *self.upload,
                           (PROBE, BANNER + self.row + self.other + b'> '),
                           (b'/run dice\r', RUNNING + b'optional tail')])
            dtr.assert_not_called()
            rts.assert_not_called()

    def test_already_installed_does_not_replace(self):
        self.exchange([(PROBE, BANNER + self.row + self.other + b'> '), (b'/run dice\r', RUNNING)])

    def test_no_write_after_bad_handshake(self):
        for response in (b'', b'> ', b'S04 RAM 0.3\n> ', BANNER + b'>', BANNER + b'> \r\n',
                         BANNER + self.row.upper() + b'> ', BANNER + self.row * 2 + b'> ',
                         BANNER + self.row + self.other + self.other.replace(b'other', b'third') + b'> '):
            with self.subTest(response=response):
                self.exchange([(PROBE, response)], 'DEVICE_NOT_S04')

    def test_conflict_or_full_does_not_begin(self):
        for rows, code in ((self.row[: -66] + b'f' * 64 + b'\r\n', 'DEVICE_CONFLICT'),
                           (self.row.replace(b'dice ', b'wrong '), 'DEVICE_CONFLICT'),
                           (self.other + b'third 101 ' + b'f' * 64 + b'\r\n', 'DEVICE_FULL')):
            with self.subTest(code=code, rows=rows):
                self.exchange([(PROBE, BANNER + rows + b'> ')], code)

    def test_bad_ack_or_post_install_identity_is_not_retried(self):
        empty = (PROBE, BANNER + b'> ')
        self.exchange([empty, (b'/begin\r', b'OK\n> ')], 'TRANSFER_REJECTED')
        self.exchange([empty, *self.upload[:-1], (self.upload[-1][0], b'ERR\r\n> ')], 'INSTALL_REJECTED')
        wrong_size = self.row.replace(b' %d ' % len(self.wasm), b' 8 ')
        wrong_digest = self.row[:-66] + b'f' * 64 + b'\r\n'
        for rows in (b'', wrong_size, wrong_digest, self.row.replace(b'dice ', b'wrong ')):
            self.exchange([empty, *self.upload, (PROBE, BANNER + rows + b'> ')], 'VERIFY_FAILED')
        self.exchange([(PROBE, BANNER + self.row + b'> '), (b'/run dice\r', ACK)], 'RUN_REJECTED')

    def test_exclusive_open(self):
        master, slave = pty.openpty()
        try:
            path = os.ttyname(slave)
            with serial.Serial(path, exclusive=True), patch.object(serial, 'Serial', wraps=serial.Serial) as factory:
                with self.assertRaises(device.DeviceError) as raised:
                    device.install(path, self.blob)
                self.assertEqual(raised.exception.code, 'SERIAL_ERROR')
                self.assertEqual(factory.call_args.args, (path, 115200))
                self.assertIs(factory.call_args.kwargs['exclusive'], True)
            self.assertEqual(select.select([master], [], [], 0)[0], [])
        finally:
            os.close(slave)
            os.close(master)

    def test_invalid_packages_never_open_serial(self):
        invalid_wasm = pack(studio_manifest('dice'), module(start=''))
        with patch.object(serial, 'Serial') as factory:
            for blob, code in ((b'not hype', 'PACKAGE_INVALID'), (invalid_wasm, 'VALIDATION_FAILED')):
                with self.assertRaises(device.DeviceError) as raised:
                    device.install('/never-opened', blob)
                self.assertEqual(raised.exception.code, code)
            factory.assert_not_called()
