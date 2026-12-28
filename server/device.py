"""Explicit S04 RAM installation over an idle RespectOS serial shell."""
import re
from threading import Lock
from time import monotonic

from wasmtime import WasmtimeError

from tools import hype

from . import app_validation


MAX_PACKAGE = 4096
_TIMEOUT = 3.0
_LOCK = Lock()
_PROBE = b'\x1d'
_BANNER = b'S04 RAM 0.3\r\n'
_ACK = b'OK\r\n> '
_RUNNING = b'App: ASCII keys, q exit\r\n'
_ROW = re.compile(rb'([a-z][a-z0-9_]{0,47}) ([1-9][0-9]{0,3}) ([a-f0-9]{64})\r\n')


class DeviceError(RuntimeError):
    def __init__(self, code: str):
        super().__init__(code)
        self.code = code


class _Reply:
    def __init__(self, link, code):
        self.link = link
        self.code = code
        self.deadline = monotonic() + _TIMEOUT

    def byte(self):
        while monotonic() < self.deadline:
            data = self.link.read(1)
            if data:
                return data
        raise DeviceError(self.code)

    def expect(self, data):
        for value in data:
            if self.byte() != bytes((value,)):
                raise DeviceError(self.code)

    def end(self):
        if self.link.in_waiting:
            raise DeviceError(self.code)


def _write(link, data):
    if link.write(data) != len(data):
        raise DeviceError('SERIAL_ERROR')


def _inventory(link, code):
    _write(link, _PROBE)
    reply = _Reply(link, code)
    reply.expect(_BANNER)
    slots = {}
    while True:
        first = reply.byte()
        if first == b'>':
            reply.expect(b' ')
            reply.end()
            return slots
        if len(slots) == 2:
            raise DeviceError(code)
        line = bytearray(first)
        while line[-1] != 10 and len(line) < 120:
            line.extend(reply.byte())
        match = _ROW.fullmatch(line)
        if match is None:
            raise DeviceError(code)
        app_id, size, digest = match.groups()
        if app_id in slots or int(size) > MAX_PACKAGE or any(digest == d for _, d in slots.values()):
            raise DeviceError(code)
        slots[app_id] = int(size), digest


def _command(link, command, code='TRANSFER_REJECTED'):
    _write(link, command + b'\r')
    reply = _Reply(link, code)
    reply.expect(_ACK)
    reply.end()


def _transfer(link, blob, app_id, expected):
    slots = _inventory(link, 'DEVICE_NOT_S04')
    if app_id in slots:
        if slots[app_id] != expected:
            raise DeviceError('DEVICE_CONFLICT')
    else:
        if any(digest == expected[1] for _, digest in slots.values()):
            raise DeviceError('DEVICE_CONFLICT')
        if len(slots) == 2:
            raise DeviceError('DEVICE_FULL')
        _command(link, b'/begin')
        for start in range(0, len(blob), 56):
            _command(link, b'/chunk ' + blob[start:start + 56].hex().encode('ascii'))
        _command(link, b'/install ' + app_id, 'INSTALL_REJECTED')
        after = _inventory(link, 'VERIFY_FAILED')
        if after != {**slots, app_id: expected}:
            raise DeviceError('VERIFY_FAILED')
    _write(link, b'/run ' + app_id + b'\r')
    _Reply(link, 'RUN_REJECTED').expect(_RUNNING)


def install(port: str, blob: bytes) -> None:
    """Validate and run one SDK 0.3 HYPE package; raise DeviceError on failure."""
    if not _LOCK.acquire(blocking=False):
        raise DeviceError('DEVICE_BUSY')
    try:
        try:
            if not isinstance(blob, bytes) or not 52 < len(blob) <= MAX_PACKAGE:
                raise ValueError
            meta, wasm = hype.unpack(blob)
            if meta['sdk_version'] != '0.3':
                raise ValueError
        except (ValueError, RecursionError, WasmtimeError):
            raise DeviceError('PACKAGE_INVALID') from None
        try:
            app_validation.validate(wasm)
        except ValueError:
            raise DeviceError('VALIDATION_FAILED') from None

        try:
            import serial
        except ImportError:
            raise DeviceError('SERIAL_UNAVAILABLE') from None
        try:
            with serial.Serial(port, 115200, timeout=0.05, write_timeout=_TIMEOUT, exclusive=True) as link:
                _transfer(link, blob, meta['id'].encode('ascii'), (len(wasm), blob[20:52].hex().encode('ascii')))
        except (OSError, ValueError):
            raise DeviceError('SERIAL_ERROR') from None
    finally:
        _LOCK.release()
