import asyncio
import errno
import io
import os
import pty
import select
import tempfile
import termios
import unittest
from pathlib import Path
from unittest.mock import patch
from uuid import uuid4

from fastapi.testclient import TestClient

from server.studio import Bridge, Parser, SocketPeer, WS_QUEUE_SIZE, create_app, main, parse_probe, valid_text


class ParserTests(unittest.TestCase):
    def test_probe_recovery_boundaries_and_malformed(self):
        detail = dict(first='init', last='stop', preempted=True)
        for prefix, state, info in ((b'CardKB2: 0x5F ACK', 'ack', None),
                                    (b'CardKB2: 0x5F error init stop 1', 'error', detail)):
            for attempts, verified in ((1, 0), (1, 1), (4294967295, 0), (4294967295, 4294967295)):
                wire = prefix + f' clear {attempts} {verified}\r\n'.encode()
                with self.subTest(wire=wire):
                    self.assertEqual(parse_probe(wire), (state, info, dict(attempts=attempts, verified=verified)))
            for suffix in (b'0 0', b'01 0', b'1 00', b'1 2', b'4294967296 0',
                           b'4294967295 4294967296', b'-1 0', b'1 -1', b'+1 0',
                           b'1 +0', b'1', b'1 0 extra', b'1  0', b'1 0\n'):
                wire = prefix + b' clear ' + suffix + b'\r\n'
                with self.subTest(wire=wire):
                    self.assertEqual(parse_probe(wire), ('unknown', None, None))
        for prefix in (b'CardKB2: 0x5F error', b'CardKB2: 0x5F not polled'):
            self.assertEqual(parse_probe(prefix + b' clear 1 0\r\n'), ('unknown', None, None))

    def test_cli_probe_opt_in(self):
        for flag, expected in (([], False), (['--probe-cardkb2'], True)):
            with patch('sys.argv', ['studio', '--port', 'unused'] + flag), \
                    patch('uvicorn.run') as run:
                main()
                self.assertEqual(run.call_args.args[0].state.bridge.probe_cardkb2, expected)

    def test_fragment_noise_timeout_and_limits(self):
        p = Parser()
        frame = b'\x02ROSP/1 0123456789abcdef 1 AI_REQUEST ' + 'Привет'.encode() + b'\n'
        self.assertEqual(p.feed(b'noise\x1e' + frame[:20], 0), [])
        self.assertEqual(p.feed(frame[20:], .1), [frame[1:-1]])
        self.assertEqual(p.feed(b'\x02old', 1), [])
        self.assertEqual(p.feed(b'tail\n' + frame, 2), [frame[1:-1]])
        self.assertEqual(p.feed(b'\x02old', 3), [])
        self.assertEqual(p.feed(b'tail\n', 3.5), [])
        self.assertEqual(p.feed(b'\x02' + b'x' * 191 + b'\n' + frame, 3), [frame[1:-1]])
        self.assertTrue(valid_text('я' * 60))
        self.assertFalse(valid_text('я' * 61))
        self.assertFalse(valid_text('a\x1e'))


class PTYTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.master, self.slave = pty.openpty()
        self.bridge = Bridge(os.ttyname(self.slave))
        self.bridge.connect()
        os.set_blocking(self.master, False)
        self.read()

    async def asyncTearDown(self):
        self.bridge.disconnect()
        os.close(self.master)
        os.close(self.slave)

    def read(self):
        chunks = []
        while select.select([self.master], [], [], .01)[0]:
            try:
                chunks.append(os.read(self.master, 4096))
            except BlockingIOError:
                break
        return b''.join(chunks)

    async def send(self, ident, kind, body):
        payload = f'ROSP/1 {self.bridge.sid} {ident} {kind} {body}'.encode()
        os.write(self.master, b'\x02' + payload + b'\n')
        await asyncio.sleep(.01)
        data = os.read(self.bridge.fd, 4096)
        for frame in self.bridge.parser.feed(data):
            await self.bridge.frame(frame)

    async def pair(self):
        await self.send(0, 'HELLO', 'ready')
        await self.send(0, 'HELLO', 'confirm')
        self.assertIsNone(await self.bridge.message(dict(v=1, type='pair.confirm', sid=self.bridge.sid)))
        self.assertIn(b' HELLO paired\n', self.read())
        await self.send(0, 'HELLO', 'paired')
        await self.send(0, 'HELLO', 'mode AI')
        self.assertEqual(self.bridge.snapshot()['mode'], 'AI')

    async def test_pairing_snapshots_and_flag_publication(self):
        class Peer:
            def __init__(self):
                self.messages = []

            def send(self, msg):
                self.messages.append(msg)
                return True

        peer = Peer()
        self.bridge.sockets.add(peer)
        initial = self.bridge.snapshot()
        self.assertEqual(initial['pairing'], dict(ready=False, device_confirm=False,
                                                  user_confirm=False, remaining_ms=initial['pairing']['remaining_ms']))
        self.assertGreater(initial['pairing']['remaining_ms'], 0)
        self.assertLessEqual(initial['pairing']['remaining_ms'], 60000)
        with patch('server.studio.time.monotonic', return_value=self.bridge.pair_deadline + 1):
            self.assertEqual(self.bridge.snapshot()['pairing']['remaining_ms'], 0)
        await self.send(0, 'HELLO', 'ready')
        await self.send(0, 'HELLO', 'ready')
        await self.bridge.message(dict(v=1, type='pair.confirm', sid=self.bridge.sid))
        await self.bridge.message(dict(v=1, type='pair.confirm', sid=self.bridge.sid))
        await self.send(0, 'HELLO', 'confirm')
        self.assertEqual(len(peer.messages), 3)
        self.assertEqual([(m['pairing']['ready'], m['pairing']['device_confirm'],
                           m['pairing']['user_confirm']) for m in peer.messages],
                         [(True, False, False), (True, False, True), (True, True, True)])
        self.assertIn(b' HELLO paired\n', self.read())
        await self.send(0, 'HELLO', 'paired')
        self.assertNotIn('pairing', peer.messages[-1])
        self.assertNotIn('code', peer.messages[-1])

    async def test_offer_repeated_after_ready_until_device_confirm(self):
        sid, code, deadline = self.bridge.sid, self.bridge.code, self.bridge.pair_deadline
        await self.send(0, 'HELLO', 'ready')
        task = asyncio.create_task(self.bridge.run())
        try:
            for _ in range(2):
                self.bridge.hello_at = 0
                await asyncio.sleep(.04)
                self.assertEqual(self.read(), f'\x02ROSP/1 {sid} 0 HELLO offer {code}\n'.encode())
                self.assertEqual(self.bridge.pair_deadline, deadline)
            await self.bridge.frame(f'ROSP/1 {sid} 0 HELLO confirm'.encode())
            self.bridge.hello_at = 0
            await asyncio.sleep(.04)
            self.assertEqual(self.read(), b'')
            self.assertEqual(self.bridge.pair_deadline, deadline)
        finally:
            task.cancel()
            with self.assertRaises(asyncio.CancelledError):
                await task

    async def test_device_request_dedup_and_no_false_shown(self):
        await self.send(1, 'AI_REQUEST', 'hello')
        self.assertIn(b'NOT_PAIRED', self.read())
        await self.pair()
        await self.send(1, 'AI_REQUEST', 'Привет')
        wire = self.read()
        self.assertIn(b'AI_STATUS accepted', wire)
        self.assertIn(b'AI_STATUS done S01 OK #1', wire)
        self.assertEqual(self.bridge.statuses[1]['state'], 'done')
        await self.send(1, 'AI_REQUEST', 'different')
        self.assertIn(b'ID_CONFLICT', self.read())
        await self.send(1, 'AI_STATUS', 'shown')
        self.assertEqual(self.bridge.statuses[1]['state'], 'shown')
        await self.send(1, 'AI_REQUEST', 'Привет')
        self.assertIn(b'AI_STATUS done', self.read())

    async def test_browser_idempotence_and_snapshot(self):
        await self.pair()
        msg = dict(v=1, type='ai.request', sid=self.bridge.sid, client_id=str(uuid4()), text='hello')
        self.assertIsNone(await self.bridge.message(msg))
        self.assertIn(b' 2 AI_REQUEST hello', self.read())
        self.assertEqual((await self.bridge.message(msg))['state'], 'pending')
        self.assertEqual(self.read(), b'')
        self.assertEqual((await self.bridge.message(dict(msg, text='other')))['code'], 'ID_CONFLICT')
        await self.send(2, 'AI_STATUS', 'accepted')
        self.assertIn(b' 2 AI_STATUS done S01 OK #2', self.read())
        await self.send(2, 'AI_STATUS', 'shown')
        snapshot = self.bridge.snapshot()
        self.assertEqual(snapshot['statuses'][0]['state'], 'shown')
        self.assertNotIn('text', snapshot['statuses'][0])

    async def test_exclusive_owner(self):
        other = Bridge(os.ttyname(self.slave))
        with self.assertRaises(OSError):
            other.connect()

    async def test_optional_probe_before_hello_and_not_on_resume(self):
        self.bridge.disconnect()
        self.bridge = Bridge(os.ttyname(self.slave), probe_cardkb2=True)
        output = io.StringIO()
        replies = [b'CardKB2: 0x5F ACK clear 1 0\r\n', b'CardKB2: 0x5F error init stop 1 clear 2 2\r\n',
                   b'CardKB2: 0x5F not polled\r\n', b'CardKB2: 0x5F error init stop 2\r\n', b'']
        times = []
        with patch('sys.stderr', output):
            task = asyncio.create_task(self.bridge.run())
            try:
                for reply in replies:
                    while not select.select([self.master], [], [], 0)[0]:
                        await asyncio.sleep(.005)
                    times.append(asyncio.get_running_loop().time())
                    self.assertEqual(os.read(self.master, 4096), b'\x1e')
                    if reply:
                        os.write(self.master, reply[:4])
                        await asyncio.sleep(.01)
                        os.write(self.master, reply[4:])
                await asyncio.sleep(.5)
                self.assertTrue(all(.43 <= b - a < .65 for a, b in zip(times, times[1:])))
                self.assertIn(b' HELLO offer ', self.read())
                self.assertEqual(output.getvalue(), 'ACK=1 error=1 not_polled=1 unknown=2\n')
                self.bridge.paired = True
                self.bridge.disconnect()
                await asyncio.sleep(.1)
                self.assertIn(b' HELLO resume\n', self.read())
                self.assertEqual(output.getvalue(), 'ACK=1 error=1 not_polled=1 unknown=2\n')
            finally:
                task.cancel()
                with self.assertRaises(asyncio.CancelledError):
                    await task

    async def test_ws_probe_stream_concurrency_and_timeout(self):
        await self.pair()
        class Peer:
            def __init__(self):
                self.messages = []

            def send(self, msg):
                self.messages.append(msg)
                return True

        peer, other = Peer(), Peer()
        sid = self.bridge.sid
        probe = dict(v=1, type='cardkb2.probe', sid=sid)
        self.assertTrue(self.bridge.snapshot()['cardkb2_probe'])
        task = asyncio.create_task(self.bridge.run())
        try:
            self.assertIsNone(await self.bridge.message(probe, peer))
            self.assertEqual(self.read(), b'\x1e')
            self.assertEqual((await self.bridge.message(probe, other))['state'], 'busy')
            self.assertEqual((await self.bridge.message(probe, peer))['state'], 'busy')
            request = dict(v=1, type='ai.request', sid=sid, client_id=str(uuid4()), text='hello')
            await self.bridge.message(request)
            self.assertIn(b' 2 AI_REQUEST hello', self.read())
            os.write(self.master, f'\x02ROSP/1 {sid} 2 AI_STATUS accepted\n'.encode() +
                     b'CardKB2: 0x5F ACK\r\n')
            await asyncio.sleep(.55)
            self.assertEqual(peer.messages, [dict(v=1, type='cardkb2.result', sid=sid, state='ack')])
            self.assertEqual(other.messages, [])
            self.assertEqual(self.bridge.statuses[2]['state'], 'done')
            self.assertIn(b' AI_STATUS done ', self.read())
            self.assertEqual((await self.bridge.message(probe, peer))['state'], 'busy')
            self.bridge.active = None
            self.bridge.last_wire = None
            self.bridge.probe_last = 0
            await self.bridge.message(probe, peer)
            self.assertEqual(self.read(), b'\x1e')
            await asyncio.sleep(.55)
            self.assertEqual(peer.messages[-1]['state'], 'unknown')
            self.assertEqual(self.bridge.sid, sid)
            self.assertEqual(self.bridge.next_even, 4)
        finally:
            task.cancel()
            with self.assertRaises(asyncio.CancelledError):
                await task

    async def test_ws_probe_diagnostics_and_disconnect(self):
        await self.pair()
        class Peer:
            def __init__(self):
                self.messages = []

            def send(self, msg):
                self.messages.append(msg)
                return True

        peer = Peer()
        msg = dict(v=1, type='cardkb2.probe', sid=self.bridge.sid)
        for data, expected in ((b'CardKB2: 0x5F error\r\n', 'error'),
                               (b'CardKB2: 0x5F not polled\r\n', 'not_polled'),
                               (b'CardKB2: 0x5F ACK\r\nCardKB2: 0x5F ACK\r\n', 'unknown'),
                               (b'noiseCardKB2: 0x5F ACK\r\n', 'unknown'),
                               (b'CardKB2: 0x5F \x02frame\nACK\r\n', 'unknown'),
                               (b'\x02CardKB2: 0x5F ACK\r\n', 'unknown')):
            self.bridge.probe_last = 0
            await self.bridge.message(msg, peer)
            self.assertEqual(self.read(), b'\x1e')
            await self.bridge.process_data(data)
            self.bridge.finish_ws_probe()
            self.assertEqual(peer.messages[-1]['state'], expected)
        self.bridge.probe_last = 0
        await self.bridge.message(msg, peer)
        self.read()
        self.bridge.disconnect()
        self.assertEqual(peer.messages[-1]['state'], 'unknown')
        self.bridge.connect()
        self.assertIn(b' HELLO resume', self.read())
        self.assertNotIn(b'\x1e', self.read())

    async def test_ws_extended_error_over_pty(self):
        await self.pair()

        class Peer:
            def __init__(self):
                self.messages = []

            def send(self, msg):
                self.messages.append(msg)
                return True

        peer = Peer()
        msg = dict(v=1, type='cardkb2.probe', sid=self.bridge.sid)
        names = ('init', 'scl', 'sda', 'nack', 'release', 'stop')
        cases = []
        for first in names:
            for last in names:
                for tick in (0, 1):
                    wire = f'CardKB2: 0x5F error {first} {last} {tick}\r\n'.encode()
                    cases.append((wire, dict(first=first, last=last, preempted=bool(tick))))
        cases.extend((wire, None) for wire in (
            b'CardKB2: 0x5F error init stop 2\r\n',
            b'CardKB2: 0x5F error init stop 01\r\n',
            b'CardKB2: 0x5F error other stop 0\r\n',
            b'CardKB2: 0x5F error init other 0\r\n',
            b'CardKB2: 0x5F error init stop 0\n',
            b'CardKB2: 0x5F error  init stop 0\r\n',
            b'CardKB2: 0x5F error init stop 0\r\nextra',
            b'CardKB2: 0x5F error init stop 0\r\nCardKB2: 0x5F error init stop 0\r\n',
            b'CardKB2: 0x5F error init \x02frame\nstop 0\r\n',
        ))
        for wire, detail in cases:
            with self.subTest(wire=wire):
                self.bridge.probe_last = 0
                await self.bridge.message(msg, peer)
                self.assertEqual(self.read(), b'\x1e')
                for chunk in (wire[:7], wire[7:]):
                    os.write(self.master, chunk)
                    await asyncio.sleep(.001)
                    await self.bridge.process_data(os.read(self.bridge.fd, 4096))
                self.bridge.finish_ws_probe()
                expected = dict(v=1, type='cardkb2.result', sid=self.bridge.sid,
                                state='error' if detail is not None else 'unknown')
                if detail is not None:
                    expected['detail'] = detail
                self.assertEqual(peer.messages[-1], expected)

    async def test_ws_recovery_over_pty(self):
        await self.pair()

        class Peer:
            def __init__(self):
                self.messages = []

            def send(self, msg):
                self.messages.append(msg)
                return True

        peer = Peer()
        msg = dict(v=1, type='cardkb2.probe', sid=self.bridge.sid)
        cases = (
            (b'CardKB2: 0x5F ACK clear 1 0\r\n', 'ack', None, (1, 0)),
            (b'CardKB2: 0x5F error scl nack 1 clear 4294967295 4294967295\r\n',
             'error', dict(first='scl', last='nack', preempted=True), (4294967295, 4294967295)),
            (b'CardKB2: 0x5F ACK clear 01 0\r\n', 'unknown', None, None),
            (b'CardKB2: 0x5F error clear 1 0\r\n', 'unknown', None, None),
            (b'CardKB2: 0x5F ACK clear 1 0\r\nnoise', 'unknown', None, None),
            (b'CardKB2: 0x5F ACK clear 1 \x02frame\n0\r\n', 'unknown', None, None),
        )
        for wire, state, detail, recovery in cases:
            with self.subTest(wire=wire):
                self.bridge.probe_last = 0
                await self.bridge.message(msg, peer)
                self.assertEqual(self.read(), b'\x1e')
                for chunk in (wire[:9], wire[9:]):
                    os.write(self.master, chunk)
                    await asyncio.sleep(.001)
                    await self.bridge.process_data(os.read(self.bridge.fd, 4096))
                self.bridge.finish_ws_probe()
                expected = dict(v=1, type='cardkb2.result', sid=self.bridge.sid, state=state)
                if detail is not None:
                    expected['detail'] = detail
                if recovery is not None:
                    expected['recovery'] = dict(attempts=recovery[0], verified=recovery[1])
                self.assertEqual(peer.messages[-1], expected)

    async def test_probe_deadline_overflow_and_bulk_feed(self):
        await self.pair()
        class Peer:
            def __init__(self):
                self.messages = []

            def send(self, msg):
                self.messages.append(msg)
                return True

        peer = Peer()
        msg = dict(v=1, type='cardkb2.probe', sid=self.bridge.sid)
        data = b'noise\x02incomplete'
        with patch.object(self.bridge.parser, 'feed', wraps=self.bridge.parser.feed) as feed:
            await self.bridge.process_data(data)
            feed.assert_called_once_with(data)
        self.bridge.parser = Parser()
        await self.bridge.message(msg, peer)
        self.read()
        self.bridge.ws_probe['deadline'] = 0
        await self.bridge.process_data(b'CardKB2: 0x5F ACK\r\n')
        self.assertEqual(peer.messages[-1]['state'], 'unknown')
        self.bridge.probe_last = 0
        await self.bridge.message(msg, peer)
        self.read()
        await self.bridge.process_data(b'\x02' + b'x' * 191 + b'CardKB2: 0x5F ACK\r\n')
        self.bridge.finish_ws_probe()
        self.assertEqual(peer.messages[-1]['state'], 'unknown')
        self.bridge.probe_last = 0
        await self.bridge.process_data(b'\x02' + b'x' * 191)
        await self.bridge.message(msg, peer)
        self.read()
        await self.bridge.process_data(b'CardKB2: 0x5F ACK\r\n')
        self.bridge.finish_ws_probe()
        self.assertEqual(peer.messages[-1]['state'], 'unknown')

    async def test_probe_cancel_and_error_release_fd(self):
        for fail in (False, True):
            self.bridge.disconnect()
            self.bridge = Bridge(os.ttyname(self.slave), probe_cardkb2=True)
            if fail:
                context = patch.object(self.bridge, 'probe', side_effect=OSError(errno.EIO, 'test'))
            else:
                context = patch.object(self.bridge, 'probe', side_effect=asyncio.Event().wait)
            with context:
                task = asyncio.create_task(self.bridge.run())
                await asyncio.sleep(.05)
                task.cancel()
                with self.assertRaises(asyncio.CancelledError):
                    await task
                self.assertIsNone(self.bridge.fd)

    async def test_resume_preserves_request(self):
        await self.pair()
        msg = dict(v=1, type='ai.request', sid=self.bridge.sid, client_id=str(uuid4()), text='hello')
        await self.bridge.message(msg)
        self.read()
        sid = self.bridge.sid
        self.bridge.disconnect()
        self.bridge.connect()
        self.assertIn(b' HELLO resume', self.read())
        await self.send(0, 'HELLO', 'resumed')
        self.assertEqual(self.bridge.sid, sid)
        self.assertEqual(self.bridge.active, 2)
        self.assertEqual(self.bridge.usb, 'paired')

    async def test_resume_rejects_stale_paired_ack_and_not_paired_restarts(self):
        await self.pair()
        msg = dict(v=1, type='ai.request', sid=self.bridge.sid, client_id=str(uuid4()), text='hello')
        await self.bridge.message(msg)
        self.read()
        sid = self.bridge.sid
        self.bridge.disconnect()
        self.bridge.connect()
        self.read()
        await self.send(0, 'HELLO', 'paired')
        self.assertEqual(self.bridge.usb, 'pairing')
        await self.send(0, 'ERROR', 'NOT_PAIRED')
        self.assertNotEqual(self.bridge.sid, sid)
        self.assertEqual(self.bridge.usb, 'pairing')
        self.assertFalse(self.bridge.paired)
        self.assertIsNone(self.bridge.active)
        self.assertIsNone(self.bridge.last_wire)
        self.assertIn(b' HELLO offer ', self.read())
        await self.send(0, 'HELLO', 'paired')
        self.assertEqual(self.bridge.usb, 'pairing')

    async def test_error_codes_and_version_do_not_cause_error_loops(self):
        await self.pair()
        msg = dict(v=1, type='ai.request', sid=self.bridge.sid, client_id=str(uuid4()), text='hello')
        await self.bridge.message(msg)
        self.read()
        await self.bridge.frame(f'ROSP/2 {self.bridge.sid} 2 ERROR BAD_FRAME'.encode())
        self.assertEqual(self.read(), b'')
        await self.bridge.frame(f'ROSP/2 {self.bridge.sid} 2 HELLO test'.encode())
        self.assertIn(b'ERROR BAD_VERSION', self.read())
        await self.send(2, 'ERROR', 'UNSPECIFIED')
        self.assertEqual(self.bridge.statuses[2]['state'], 'pending')
        self.assertEqual(self.bridge.active, 2)
        await self.send(2, 'ERROR', 'TIMEOUT')
        self.assertEqual(self.bridge.statuses[2]['state'], 'unknown')
        self.assertIsNone(self.bridge.active)
        self.assertIsNone(self.bridge.last_wire)
        self.assertEqual(self.read(), b'')

    async def test_hupcl_cleared_on_connect(self):
        self.bridge.disconnect()
        attrs = termios.tcgetattr(self.slave)
        attrs[2] |= termios.HUPCL
        termios.tcsetattr(self.slave, termios.TCSANOW, attrs)
        self.bridge.connect()
        self.assertFalse(termios.tcgetattr(self.bridge.fd)[2] & termios.HUPCL)

    async def test_failed_first_write_keeps_run_alive(self):
        self.bridge.disconnect()
        actual_write = os.write
        calls = 0

        def fail_once(fd, data):
            nonlocal calls
            calls += 1
            if calls == 1:
                raise OSError(errno.EIO, 'simulated')
            return actual_write(fd, data)

        with patch('server.studio.os.write', side_effect=fail_once):
            task = asyncio.create_task(self.bridge.run())
            try:
                await asyncio.sleep(.1)
                self.assertFalse(task.done())
                self.assertGreaterEqual(calls, 2)
                self.assertIsNotNone(self.bridge.fd)
                self.assertIn(b' HELLO offer ', self.read())
            finally:
                task.cancel()
                with self.assertRaises(asyncio.CancelledError):
                    await task

    async def test_slow_websocket_cannot_block_usb_or_other_clients(self):
        await self.pair()

        class FakeSocket:
            def __init__(self, blocked=False):
                self.blocked = blocked
                self.started = asyncio.Event()
                self.messages = []

            async def send_json(self, msg):
                self.started.set()
                if self.blocked:
                    await asyncio.Event().wait()
                self.messages.append(msg)

        slow, fast = FakeSocket(True), FakeSocket()
        slow_peer, fast_peer = SocketPeer(slow), SocketPeer(fast)
        self.bridge.sockets.update((slow_peer, fast_peer))
        try:
            await self.bridge.broadcast({'type': 'start'})
            await asyncio.wait_for(slow.started.wait(), .2)
            await asyncio.wait_for(self.send(1, 'AI_REQUEST', 'hello'), .2)
            wire = self.read()
            self.assertIn(b'AI_STATUS accepted', wire)
            self.assertIn(b'AI_STATUS done', wire)
            await self.send(1, 'AI_STATUS', 'shown')
            await asyncio.sleep(.02)
            self.assertTrue(any(m.get('state') == 'shown' for m in fast.messages))
            for i in range(WS_QUEUE_SIZE + 1):
                await self.bridge.broadcast({'type': 'extra', 'i': i})
                await asyncio.sleep(0)
            self.assertNotIn(slow_peer, self.bridge.sockets)
            self.assertIn(fast_peer, self.bridge.sockets)
            self.assertTrue(slow_peer.writer.done())
        finally:
            for peer in (slow_peer, fast_peer):
                self.bridge.sockets.discard(peer)
                peer.writer.cancel()
            await asyncio.gather(slow_peer.writer, fast_peer.writer, return_exceptions=True)

    async def test_retry_limit_never_invents_shown(self):
        await self.pair()
        msg = dict(v=1, type='ai.request', sid=self.bridge.sid, client_id=str(uuid4()), text='hello')
        await self.bridge.message(msg)
        self.read()
        task = asyncio.create_task(self.bridge.run())
        try:
            for attempt in (1, 2):
                self.bridge.retry_at = 0
                await asyncio.sleep(.04)
                self.assertEqual(self.bridge.retries, attempt)
                self.assertIn(b' 2 AI_REQUEST hello', self.read())
            self.bridge.retry_at = 0
            await asyncio.sleep(.04)
            self.assertEqual(self.bridge.statuses[2]['state'], 'unknown')
            self.assertIsNone(self.bridge.active)
        finally:
            task.cancel()
            with self.assertRaises(asyncio.CancelledError):
                await task


class WSTests(unittest.TestCase):
    def test_custom_ui_root_host_and_origin(self):
        master, slave = pty.openpty()
        try:
            with tempfile.TemporaryDirectory() as root:
                Path(root, 'index.html').write_text('test ui', encoding='utf-8')
                app = create_app(os.ttyname(slave), ui_port=18765, ui_root=root)
                with TestClient(app, base_url='http://127.0.0.1:18765') as client:
                    self.assertEqual(client.get('/').text, 'test ui')
                    self.assertEqual(client.get('/', headers={'host': '127.0.0.1:8765'}).status_code, 400)
                    headers = {'host': '127.0.0.1:18765', 'origin': 'http://127.0.0.1:18765'}
                    with client.websocket_connect('/studio/ws', headers=headers) as ws:
                        self.assertEqual(ws.receive_json()['type'], 'snapshot')
                    for bad in (dict(headers, host='127.0.0.1:8765'),
                                dict(headers, origin='http://127.0.0.1:8765'),
                                dict(headers, origin='http://localhost:18765')):
                        with self.assertRaises(Exception):
                            with client.websocket_connect('/studio/ws', headers=bad):
                                pass
        finally:
            os.close(master)
            os.close(slave)

    def test_paired_probe_two_websockets(self):
        master, slave = pty.openpty()
        app = create_app(os.ttyname(slave))
        try:
            with TestClient(app, base_url='http://127.0.0.1:8765') as client:
                async def paired():
                    while app.state.bridge.fd is None:
                        await asyncio.sleep(.01)
                    bridge = app.state.bridge
                    bridge.paired, bridge.usb = True, 'paired'
                    return bridge.sid

                sid = client.portal.call(paired)
                os.set_blocking(master, False)
                os.read(master, 4096)
                headers = {'host': '127.0.0.1:8765', 'origin': 'http://127.0.0.1:8765'}
                with client.websocket_connect('/studio/ws', headers=headers) as a, \
                     client.websocket_connect('/studio/ws', headers=headers) as b:
                    self.assertTrue(a.receive_json()['cardkb2_probe'])
                    b.receive_json()
                    msg = dict(v=1, type='cardkb2.probe', sid=sid)
                    a.send_json(msg)
                    self.assertTrue(select.select([master], [], [], 1)[0])
                    self.assertEqual(os.read(master, 4096), b'\x1e')
                    b.send_json(msg)
                    self.assertEqual(b.receive_json()['state'], 'busy')
                    a.send_json(msg)
                    self.assertEqual(a.receive_json()['state'], 'busy')
                    os.write(master, b'CardKB2: 0x5F ACK\r\n')
                    self.assertEqual(a.receive_json(), dict(v=1, type='cardkb2.result', sid=sid, state='ack'))
                    b.send_json(msg)
                    self.assertEqual(b.receive_json()['state'], 'busy')
        finally:
            os.close(master)
            os.close(slave)

    def test_origin_and_initial_snapshot(self):
        master, slave = pty.openpty()
        try:
            with TestClient(create_app(os.ttyname(slave)), base_url='http://127.0.0.1:8765') as client:
                with client.websocket_connect('/studio/ws', headers={'host': '127.0.0.1:8765', 'origin': 'http://127.0.0.1:8765'}) as ws:
                    snapshot = ws.receive_json()
                    self.assertEqual(snapshot['type'], 'snapshot')
                    self.assertTrue(snapshot['cardkb2_probe'])
                    ws.send_json({'v': 1, 'type': 'cardkb2.probe', 'sid': '0123456789abcdef'})
                    self.assertEqual(ws.receive_json(), dict(v=1, type='cardkb2.result', sid='0123456789abcdef', state='not_paired'))
                    ws.send_json({'v': 1, 'type': 'ai.request', 'sid': 'wrong'})
                    self.assertEqual(ws.receive_json()['code'], 'NOT_PAIRED')
                    ws.close()
                    self.assertEqual(ws.receive(), {'type': 'websocket.close', 'code': 1013, 'reason': ''})
                with self.assertRaises(Exception):
                    with client.websocket_connect('/studio/ws', headers={'host': '127.0.0.1:8765', 'origin': 'http://evil.example'}):
                        pass
        finally:
            os.close(master)
            os.close(slave)


if __name__ == '__main__':
    unittest.main()
