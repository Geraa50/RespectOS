"""Local Studio bridge with optional S03 application builds."""
import argparse
import asyncio
import errno
import fcntl
import os
from pathlib import Path
import re
import secrets
import sys
import termios
import time
import tty
import unicodedata
from uuid import UUID

from fastapi import FastAPI, Request, WebSocket
from fastapi.responses import FileResponse

ROOT = Path(__file__).resolve().parent.parent / 'studio' / 'dist'
ORIGIN = 'http://127.0.0.1:8765'
HEADER = re.compile(rb'ROSP/1 ([0-9a-f]{16}) (0|[1-9][0-9]{0,9}) ([A-Z_]+)(?: (.*))?\Z')
ERROR_CODES = frozenset(('BAD_VERSION', 'BAD_FRAME', 'NOT_PAIRED', 'BUSY',
                         'ID_CONFLICT', 'STALE', 'TIMEOUT'))
WS_QUEUE_SIZE = 64
PROBE_TIMEOUT = .45
PROBE_INTERVAL = 1.0
PROBE_RESPONSE = re.compile(
    rb'CardKB2: 0x5F (ACK|error (init|scl|sda|nack|release|stop) '
    rb'(init|scl|sda|nack|release|stop) ([01]))'
    rb'(?: clear ([1-9][0-9]{0,9}) (0|[1-9][0-9]{0,9}))?\r\n\Z')


def parse_probe(data):
    state = {b'CardKB2: 0x5F ACK\r\n': 'ack',
             b'CardKB2: 0x5F error\r\n': 'error',
             b'CardKB2: 0x5F not polled\r\n': 'not_polled'}.get(data)
    if state is not None:
        return state, None, None
    match = PROBE_RESPONSE.fullmatch(data)
    if match:
        response, first, last, tick, attempts, verified = match.groups()
        recovery = None
        if attempts is not None:
            attempts, verified = int(attempts), int(verified)
            if attempts > 0xffffffff or verified > attempts:
                return 'unknown', None, None
            recovery = dict(attempts=attempts, verified=verified)
        detail = None if first is None else dict(first=first.decode(), last=last.decode(), preempted=tick == b'1')
        return ('ack' if response == b'ACK' else 'error'), detail, recovery
    return 'unknown', None, None


def valid_text(text):
    try:
        return bool(text) and len(text.encode('utf-8')) <= 120 and all(unicodedata.category(c) != 'Cc' for c in text)
    except UnicodeEncodeError:
        return False


class Parser:
    def __init__(self):
        self.buf = None
        self.started = 0
        self.discarding = False

    def feed(self, data, now=None):
        now = time.monotonic() if now is None else now
        frames = []
        if self.buf is not None and now - self.started >= .5:
            self.buf = None
        for b in data:
            if b == 2:
                self.buf, self.started = bytearray(), now
                self.discarding = False
            elif self.buf is not None:
                if b == 10:
                    frames.append(bytes(self.buf))
                    self.buf = None
                elif len(self.buf) >= 190:
                    self.buf = None
                    self.discarding = b != 10
                else:
                    self.buf.append(b)
            elif self.discarding and b == 10:
                self.discarding = False
        return frames


class SocketPeer:
    def __init__(self, ws):
        self.ws = ws
        self.queue = asyncio.Queue(maxsize=WS_QUEUE_SIZE)
        self.writer = asyncio.create_task(self._write())

    def send(self, msg):
        if self.writer.done():
            return False
        try:
            self.queue.put_nowait(msg)
            return True
        except asyncio.QueueFull:
            self.writer.cancel()
            return False

    async def _write(self):
        while True:
            await self.ws.send_json(await self.queue.get())


class Bridge:
    def __init__(self, port, probe_cardkb2=False):
        self.port = port
        self.probe_cardkb2 = probe_cardkb2
        self.probe_attempted = False
        self.fd = None
        self.parser = Parser()
        self.sid = None
        self.usb = 'disconnected'
        self.mode = None
        self.code = None
        self.ready = self.device_confirm = self.user_confirm = False
        self.pair_sent = False
        self.paired = False
        self.pair_deadline = 0
        self.hello_at = 0
        self.statuses = {}
        self.clients = {}
        self.last_odd = 0
        self.next_even = 2
        self.active = None
        self.retry_at = 0
        self.retries = 0
        self.last_wire = None
        self.sockets = set()
        self.task = None
        self.port_error = None
        self.ws_probe = None
        self.probe_last = 0

    def snapshot(self):
        result = dict(v=1, type='snapshot', sid=self.sid, usb=self.usb,
                      mode=self.mode, cardkb2_probe=True, statuses=[self.public(x) for x in self.statuses.values()])
        if self.usb == 'pairing' and self.code is not None:
            result['code'] = self.code
            result['pairing'] = dict(ready=self.ready, device_confirm=self.device_confirm,
                                     user_confirm=self.user_confirm,
                                     remaining_ms=max(0, int((self.pair_deadline - time.monotonic()) * 1000)))
        return result

    @staticmethod
    def public(item):
        return {k: v for k, v in item.items() if k not in ('text',)}

    async def broadcast(self, msg):
        for peer in list(self.sockets):
            if not peer.send(msg):
                self.sockets.discard(peer)

    async def snapshot_all(self):
        await self.broadcast(self.snapshot())

    def write(self, ident, kind, body, retry=False):
        frame = f'\x02ROSP/1 {self.sid} {ident} {kind} {body}\n'.encode()
        if len(frame) > 192:
            return False
        if retry:
            self.last_wire = (ident, kind, body)
            self.retries = 0
            self.retry_at = time.monotonic() + 2
        if self.fd is None:
            return False
        try:
            view = memoryview(frame)
            while view:
                n = os.write(self.fd, view)
                if not n:
                    raise OSError(errno.EIO, 'short write')
                view = view[n:]
        except OSError:
            self.disconnect()
            return False
        return True

    def disconnect(self):
        self.finish_ws_probe('unknown')
        if self.fd is not None:
            try:
                fcntl.ioctl(self.fd, termios.TIOCNXCL)
            except OSError:
                pass
            os.close(self.fd)
            self.fd = None
        self.usb = 'disconnected'
        self.mode = None
        self.parser = Parser()

    def finish_ws_probe(self, state=None):
        probe, self.ws_probe = self.ws_probe, None
        if probe is None:
            return
        detail = recovery = None
        if state is None:
            state, detail, recovery = parse_probe(bytes(probe['data']))
            if probe['ambiguous']:
                state, detail, recovery = 'unknown', None, None
        result = dict(v=1, type='cardkb2.result', sid=probe['sid'], state=state)
        if detail is not None:
            result['detail'] = detail
        if recovery is not None:
            result['recovery'] = recovery
        probe['peer'].send(result)

    async def process_data(self, data):
        if self.ws_probe is None:
            for frame in self.parser.feed(data):
                await self.frame(frame)
            return
        for b in data:
            probe = self.ws_probe
            if probe is not None and time.monotonic() >= probe['deadline']:
                self.finish_ws_probe()
                probe = None
            if probe is not None and b == 2 and probe['data'] and not probe['data'].endswith(b'\r\n'):
                probe['ambiguous'] = True
            if probe is not None and self.parser.buf is None and not self.parser.discarding and b != 2:
                if len(probe['data']) < 128:
                    probe['data'].append(b)
                else:
                    probe['ambiguous'] = True
            frames = self.parser.feed(bytes((b,)))
            for frame in frames:
                await self.frame(frame)

    def new_session(self):
        self.sid = secrets.token_hex(8)
        self.code = f'{secrets.randbelow(1000000):06d}'
        self.ready = self.device_confirm = self.user_confirm = self.pair_sent = False
        self.paired = False
        self.statuses.clear()
        self.clients.clear()
        self.last_odd, self.next_even, self.active = 0, 2, None
        self.last_wire = None
        self.retries = 0
        self.pair_deadline = time.monotonic() + 60
        self.hello_at = time.monotonic() + 2
        self.usb = 'pairing'
        self.write(0, 'HELLO', 'offer ' + self.code)

    def connect(self, defer_session=False):
        fd = os.open(self.port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
            fcntl.ioctl(fd, termios.TIOCEXCL)
            tty.setraw(fd, termios.TCSANOW)
            attrs = termios.tcgetattr(fd)
            attrs[2] &= ~termios.HUPCL
            termios.tcsetattr(fd, termios.TCSANOW, attrs)
        except BaseException:
            os.close(fd)
            raise
        self.fd = fd
        self.parser = Parser()
        if defer_session:
            return
        self.start_session()

    def start_session(self):
        self.usb = 'pairing'
        if self.paired:
            self.pair_deadline = time.monotonic() + 60
            self.hello_at = time.monotonic() + 2
            self.write(0, 'HELLO', 'resume')
        else:
            self.new_session()

    async def probe(self):
        counts = dict(ACK=0, error=0, not_polled=0, unknown=0)
        loop = asyncio.get_running_loop()
        for _ in range(5):
            if os.write(self.fd, b'\x1e') != 1:
                raise OSError(errno.EIO, 'short write')
            deadline = loop.time() + .45
            data = bytearray()
            overflow = False
            while True:
                remaining = deadline - loop.time()
                if remaining <= 0:
                    break
                await asyncio.sleep(min(.01, remaining))
                try:
                    chunk = os.read(self.fd, 4096)
                    if not chunk:
                        raise OSError(errno.EIO, 'disconnected')
                    if len(data) + len(chunk) > 4096:
                        overflow = True
                    else:
                        data.extend(chunk)
                except BlockingIOError:
                    pass
            state = parse_probe(bytes(data))[0] if not overflow else 'unknown'
            counts['ACK' if state == 'ack' else state] += 1
        print(' '.join(f'{key}={value}' for key, value in counts.items()), file=sys.stderr, flush=True)

    async def status(self, item, state):
        item['state'] = state
        await self.broadcast(self.public(item))

    async def maybe_pair(self):
        if self.ready and self.device_confirm and self.user_confirm and not self.pair_sent:
            self.pair_sent = True
            self.write(0, 'HELLO', 'paired')

    async def frame(self, raw):
        m = HEADER.fullmatch(raw)
        if not m:
            version = re.fullmatch(rb'ROSP/([0-9]+) ([0-9a-f]{16}) (0|[1-9][0-9]{0,9}) ([A-Z_]+)(?: .*|)', raw)
            if version and version[1] != b'1' and version[4] != b'ERROR' and version[2].decode() == self.sid and int(version[3]) <= 0xffffffff:
                self.write(int(version[3]), 'ERROR', 'BAD_VERSION')
            return
        sid, ident, kind, body = m.groups()
        ident = int(ident)
        if ident > 0xffffffff or sid.decode() != self.sid:
            return
        kind = kind.decode()
        try:
            body = (body or b'').decode('utf-8')
        except UnicodeDecodeError:
            if kind != 'ERROR':
                self.write(ident, 'ERROR', 'BAD_FRAME')
            return
        if body and not valid_text(body):
            if kind != 'ERROR':
                self.write(ident, 'ERROR', 'BAD_FRAME')
            return
        if kind == 'ERROR':
            if body not in ERROR_CODES:
                return
            if ident == 0 and body == 'NOT_PAIRED' and self.paired and self.usb == 'pairing':
                self.new_session()
                await self.snapshot_all()
            elif self.active == ident and ident in self.statuses:
                await self.status(self.statuses[ident], 'unknown' if body == 'TIMEOUT' else 'error')
                self.active = None
                self.last_wire = None
            return
        if kind == 'HELLO' and ident == 0:
            if body == 'ready' and not self.paired:
                if not self.ready:
                    self.ready = True
                    await self.snapshot_all()
                    await self.maybe_pair()
            elif body == 'confirm' and not self.paired and self.ready:
                if not self.device_confirm:
                    self.device_confirm = True
                    await self.snapshot_all()
                    await self.maybe_pair()
            elif body == 'paired' and self.usb == 'pairing' and not self.paired and self.pair_sent and time.monotonic() < self.pair_deadline:
                self.paired, self.usb, self.code = True, 'paired', None
                self.pair_sent = False
                await self.snapshot_all()
            elif body == 'resumed' and self.paired and self.usb == 'pairing':
                self.usb = 'paired'
                if self.active is not None and self.last_wire:
                    self.retry_at = time.monotonic()
                await self.snapshot_all()
            elif body in ('mode LOCAL', 'mode AI') and self.usb == 'paired':
                self.mode = body[5:]
                await self.snapshot_all()
            return
        if self.usb != 'paired':
            self.write(ident, 'ERROR', 'NOT_PAIRED')
            return
        if kind == 'AI_REQUEST' and ident and ident % 2:
            if not valid_text(body):
                self.write(ident, 'ERROR', 'BAD_FRAME')
                return
            if ident in self.statuses:
                item = self.statuses[ident]
                if ident != self.last_odd and ident != self.active:
                    self.write(ident, 'ERROR', 'STALE')
                elif item['text'] != body:
                    self.write(ident, 'ERROR', 'ID_CONFLICT')
                elif item['state'] == 'shown':
                    self.write(ident, 'AI_STATUS', 'done S01 OK #' + str(ident))
                elif item['state'] in ('unknown', 'error'):
                    self.write(ident, 'ERROR', 'TIMEOUT')
                else:
                    self.write(ident, 'AI_STATUS', 'done S01 OK #' + str(ident))
                return
            if ident <= self.last_odd:
                self.write(ident, 'ERROR', 'STALE')
                return
            if self.active is not None:
                self.write(ident, 'ERROR', 'BUSY')
                return
            for old in [key for key, value in self.statuses.items() if value['source'] == 'cardkb2' and key != self.last_odd]:
                del self.statuses[old]
            self.last_odd, self.active = ident, ident
            item = dict(v=1, type='ai.status', sid=self.sid, id=ident, source='cardkb2', state='pending', backend='stub', text=body)
            self.statuses[ident] = item
            await self.broadcast(dict(v=1, type='ai.submitted', sid=self.sid, id=ident, source='cardkb2', text=body))
            self.write(ident, 'AI_STATUS', 'accepted')
            await self.status(item, 'accepted')
            self.write(ident, 'AI_STATUS', 'done S01 OK #' + str(ident), retry=True)
            await self.status(item, 'done')
        elif kind == 'AI_STATUS' and body == 'shown' and ident in self.statuses and self.statuses[ident]['state'] == 'shown':
            return
        elif kind == 'AI_STATUS' and ident == self.active and ident in self.statuses:
            item = self.statuses[ident]
            if body == 'accepted' and item['source'] == 'browser' and item['state'] == 'pending':
                await self.status(item, 'accepted')
                self.write(ident, 'AI_STATUS', 'done S01 OK #' + str(ident), retry=True)
                await self.status(item, 'done')
            elif body == 'shown' and item['state'] == 'done':
                await self.status(item, 'shown')
                self.active = None
                self.last_wire = None
        else:
            self.write(ident, 'ERROR', 'BAD_FRAME')

    async def message(self, msg, peer=None):
        if not isinstance(msg, dict) or msg.get('v') != 1:
            return dict(v=1, type='error', code='BAD_FRAME')
        if msg.get('type') == 'cardkb2.probe':
            sid = msg.get('sid')
            if not isinstance(sid, str) or not re.fullmatch(r'[0-9a-f]{16}', sid):
                return dict(v=1, type='error', code='BAD_FRAME')
            result = lambda state: dict(v=1, type='cardkb2.result', sid=sid, state=state)
            if sid != self.sid or not self.paired or self.usb != 'paired' or self.fd is None:
                return result('not_paired')
            now = time.monotonic()
            if self.active is not None or self.ws_probe is not None or now - self.probe_last < PROBE_INTERVAL:
                return result('busy')
            if peer is None:
                return result('unknown')
            self.probe_last = now
            self.ws_probe = dict(peer=peer, sid=sid, deadline=now + PROBE_TIMEOUT,
                                 data=bytearray(), ambiguous=self.parser.buf is not None or self.parser.discarding)
            try:
                if os.write(self.fd, b'\x1e') != 1:
                    raise OSError(errno.EIO, 'short write')
            except OSError:
                self.disconnect()
            return None
        cid = msg.get('client_id')
        try:
            valid_cid = isinstance(cid, str) and str(UUID(cid)) == cid
        except ValueError:
            valid_cid = False
        error = lambda code: dict(v=1, type='error', code=code, **({'client_id': cid} if valid_cid else {}))
        if msg.get('sid') != self.sid or self.usb != 'paired' and msg.get('type') != 'pair.confirm':
            return error('NOT_PAIRED')
        if msg.get('type') == 'pair.confirm':
            if self.usb != 'pairing' or self.paired or time.monotonic() >= self.pair_deadline:
                return error('NOT_PAIRED')
            if not self.user_confirm:
                self.user_confirm = True
                await self.snapshot_all()
                await self.maybe_pair()
            return None
        if msg.get('type') != 'ai.request':
            return error('BAD_FRAME')
        text = msg.get('text')
        try:
            if not valid_cid or not isinstance(text, str) or not valid_text(text):
                return error('BAD_FRAME')
        except (ValueError, UnicodeEncodeError):
            return error('BAD_FRAME')
        if cid in self.clients:
            item = self.statuses[self.clients[cid]]
            return self.public(item) if item['text'] == text else error('ID_CONFLICT')
        if self.active is not None:
            return error('BUSY')
        if len(self.clients) >= 64 or self.next_even > 0xffffffff:
            return error('BUSY')
        ident = self.next_even
        self.next_even += 2
        self.clients[cid] = ident
        self.active = ident
        item = dict(v=1, type='ai.status', sid=self.sid, id=ident, client_id=cid, source='browser', state='pending', backend='stub', text=text)
        self.statuses[ident] = item
        self.write(ident, 'AI_REQUEST', text, retry=True)
        await self.broadcast(self.public(item))
        return None

    async def run(self):
        announced_disconnect = False
        while True:
            if self.fd is None:
                if not announced_disconnect:
                    await self.snapshot_all()
                    announced_disconnect = True
                try:
                    do_probe = self.probe_cardkb2 and not self.probe_attempted and not self.paired
                    self.connect(defer_session=do_probe)
                    if do_probe:
                        self.probe_attempted = True
                        try:
                            await self.probe()
                            self.start_session()
                        except BaseException:
                            self.disconnect()
                            raise
                    self.port_error = None
                    announced_disconnect = False
                    await self.snapshot_all()
                except OSError as exc:
                    code = 'PORT_BUSY' if exc.errno in (errno.EBUSY, errno.EAGAIN) else 'PORT_UNAVAILABLE'
                    if self.port_error != code:
                        self.port_error = code
                        await self.broadcast(dict(v=1, type='error', code=code))
                    await asyncio.sleep(.5)
                    continue
                if self.fd is None:
                    await asyncio.sleep(.01)
                    continue
            try:
                data = os.read(self.fd, 4096)
                if not data:
                    raise OSError(errno.EIO, 'disconnected')
                await self.process_data(data)
            except BlockingIOError:
                pass
            except OSError:
                self.disconnect()
                await self.snapshot_all()
            now = time.monotonic()
            if self.ws_probe is not None and now >= self.ws_probe['deadline']:
                self.finish_ws_probe()
            if self.usb == 'pairing' and now >= self.pair_deadline:
                self.new_session()
                await self.snapshot_all()
            elif self.usb == 'pairing' and now >= self.hello_at:
                if self.paired:
                    self.write(0, 'HELLO', 'resume')
                elif self.pair_sent:
                    self.write(0, 'HELLO', 'paired')
                elif not self.device_confirm:
                    self.write(0, 'HELLO', 'offer ' + self.code)
                self.hello_at = now + 2
            if self.usb == 'paired' and self.active is not None and self.last_wire and now >= self.retry_at:
                if self.retries >= 2:
                    await self.status(self.statuses[self.active], 'unknown')
                    self.active, self.last_wire = None, None
                else:
                    self.write(*self.last_wire)
                    self.retries += 1
                    self.retry_at = now + 2
            await asyncio.sleep(.01)


def create_app(port, probe_cardkb2=False, *, ui_port=8765, ui_root=ROOT, apps=None, install_port=None):
    if install_port is not None and (not install_port or port is not None or apps is None or probe_cardkb2):
        raise ValueError('--install-port requires --apps without --port or --probe-cardkb2')
    bridge = Bridge(port, probe_cardkb2=probe_cardkb2)
    app = FastAPI(docs_url=None, redoc_url=None, openapi_url=None)
    app.state.bridge = bridge
    host = f'127.0.0.1:{ui_port}'
    origin = f'http://{host}'
    ui_root = Path(ui_root).resolve()
    if apps is not None:
        from .apps import attach
        attach(app, host, apps, install_port=install_port)

    @app.on_event('startup')
    async def start():
        if port is not None:
            bridge.task = asyncio.create_task(bridge.run())

    @app.on_event('shutdown')
    async def stop():
        if bridge.task is None:
            return
        bridge.task.cancel()
        try:
            await bridge.task
        except asyncio.CancelledError:
            pass
        bridge.disconnect()

    @app.websocket('/studio/ws')
    async def ws_endpoint(ws: WebSocket):
        if ws.headers.get('origin') != origin or ws.headers.get('host') != host:
            await ws.close(code=1008)
            return
        await ws.accept()
        peer = SocketPeer(ws)
        bridge.sockets.add(peer)
        peer.send(bridge.snapshot())
        if bridge.port_error:
            peer.send(dict(v=1, type='error', code=bridge.port_error))

        async def receive():
            while True:
                try:
                    msg = await ws.receive_json()
                except ValueError:
                    peer.send(dict(v=1, type='error', code='BAD_FRAME'))
                    continue
                result = await bridge.message(msg, peer)
                if result:
                    peer.send(result)

        reader = asyncio.create_task(receive())
        try:
            await asyncio.wait((reader, peer.writer), return_when=asyncio.FIRST_COMPLETED)
        finally:
            bridge.sockets.discard(peer)
            reader.cancel()
            peer.writer.cancel()
            await asyncio.gather(reader, peer.writer, return_exceptions=True)
            try:
                await asyncio.wait_for(ws.close(code=1013), timeout=1)
            except (Exception, asyncio.CancelledError):
                pass

    @app.get('/{path:path}')
    async def static(path: str, request: Request):
        from fastapi import HTTPException
        if request.headers.get('host') != host:
            raise HTTPException(400)
        target = (ui_root / (path or 'index.html')).resolve()
        if not target.is_relative_to(ui_root) or not target.is_file():
            raise HTTPException(404)
        return FileResponse(target)

    return app


def main():
    parser = argparse.ArgumentParser()
    ports = parser.add_mutually_exclusive_group()
    ports.add_argument('--port')
    ports.add_argument('--install-port', metavar='PATH', help='enable explicit S04 RAM installs via PATH')
    parser.add_argument('--apps', choices=['fixture', 'openai', 'compatible'])
    parser.add_argument('--api-url', help='full HTTPS Chat Completions endpoint for --apps compatible')
    parser.add_argument('--max-jobs', type=int)
    parser.add_argument('--max-output-tokens', type=int)
    parser.add_argument('--model')
    parser.add_argument('--probe-cardkb2', action='store_true')
    args = parser.parse_args()
    if args.install_port is not None and (not args.install_port or not args.apps or args.probe_cardkb2):
        parser.error('--install-port requires --apps without --probe-cardkb2 and a nonempty PATH')
    if args.api_url is not None and args.apps != 'compatible':
        parser.error('--api-url is only allowed with --apps compatible')
    if args.apps == 'compatible' and args.api_url is None:
        parser.error('--apps compatible requires --api-url')
    if not args.port and (not args.apps or args.probe_cardkb2):
        parser.error('--port required for device operation')
    apps = None
    if args.apps:
        from .apps import Settings
        root = Path.home() / '.local/state/respectos/studio-apps'
        try:
            if args.apps == 'fixture':
                apps = Settings('fixture', root, 8 if args.max_jobs is None else args.max_jobs)
            else:
                key_name = 'STUDIO_API_KEY' if args.apps == 'compatible' else 'OPENAI_API_KEY'
                apps = Settings(args.apps, root, args.max_jobs or 0, args.model,
                                args.max_output_tokens or 0, os.environ.pop(key_name, ''), args.api_url)
        except ValueError as exc:
            parser.error(str(exc))
    import uvicorn
    uvicorn.run(create_app(args.port, probe_cardkb2=args.probe_cardkb2, apps=apps, install_port=args.install_port),
                host='127.0.0.1', port=8765, access_log=False, workers=1)


if __name__ == '__main__':
    main()
