from pathlib import Path
import unittest
from unittest.mock import patch

from tools.session import Slot, inventory, restore


class SessionTests(unittest.TestCase):
    def setUp(self):
        self.snake = Path('build/snake.hype').read_bytes()
        self.slot = Slot('0.1.0', int.from_bytes(self.snake[12:16], 'little'), self.snake[20:52].hex())
        self.empty = {'calc': None, 'snake': None, 'probe': None}

    @patch('tools.session.request', return_value=b'RAM apps | WASM bytes\r\nprobe -\r\ncalc -')
    def test_partial_reply_not_empty(self, _):
        with self.assertRaises(ValueError):
            inventory(None)

    @patch('tools.session.install')
    @patch('tools.session.inventory')
    def test_later_conflict_prevents_first_write(self, read, send):
        read.return_value = self.empty | {'snake': Slot('0.1.0', self.slot.size, '0'*64)}
        with self.assertRaises(ValueError):
            restore(None, {'calc': (Slot('0.1.1', 42, '1'*64), b'calc'), 'snake': (self.slot, self.snake)})
        send.assert_not_called()

    @patch('tools.session.install')
    @patch('tools.session.inventory')
    def test_lost_ack_and_retry(self, read, send):
        read.side_effect = [self.empty.copy(), self.empty | {'snake': self.slot}]
        send.side_effect = RuntimeError('lost ACK')
        builds = {'snake': (self.slot, self.snake)}
        with self.assertRaises(RuntimeError):
            restore(None, builds)
        restore(None, builds)
        send.assert_called_once()

    @patch('tools.session.install')
    @patch('tools.session.inventory')
    def test_ack_without_install(self, read, send):
        read.side_effect = [self.empty.copy(), self.empty.copy()]
        with self.assertRaises(RuntimeError):
            restore(None, {'snake': (self.slot, self.snake)})
