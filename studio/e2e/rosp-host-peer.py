"""Connect Terra's CLI to the C host over a PTY; drive its separate CardKB2 FD."""

import base64
import json
import os
import pty
import selectors
import socket
import subprocess
import sys
import tty
from contextlib import ExitStack
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


def emit(channel, data):
    print(json.dumps({"channel": channel, "data": data}), flush=True)


def stop(child):
    if child.poll() is None:
        child.terminate()
        try:
            child.wait(timeout=3)
        except subprocess.TimeoutExpired:
            child.kill()
            child.wait()
    for stream in (child.stdout, child.stderr):
        if stream is not None:
            stream.close()


def main():
    host = Path(os.environ.get("STUDIO_ROSP_HOST") or ROOT / "build/rosp-host").resolve()
    if not host.is_file() or not os.access(host, os.X_OK):
        raise RuntimeError(f"not executable: {host}; run make rosp-host")
    with socket.socket() as check:
        check.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        check.bind(("127.0.0.1", 8765))

    with ExitStack() as stack:
        master, slave = pty.openpty()
        for fd in (master, slave):
            stack.callback(os.close, fd)
        tty.setraw(slave)
        card_in, card_out = os.pipe()
        stack.callback(os.close, card_out)
        try:
            device = subprocess.Popen([str(host), "--card-fd", str(card_in)],
                                      stdin=master, stdout=subprocess.PIPE,
                                      stderr=subprocess.PIPE, pass_fds=(card_in,))
            stack.callback(stop, device)
        finally:
            os.close(card_in)
        bridge = subprocess.Popen([sys.executable, "-B", "-m", "server.studio", "--port", os.ttyname(slave)],
                                  cwd=ROOT, stdin=subprocess.DEVNULL, stdout=sys.stderr)
        stack.callback(stop, bridge)
        selector = stack.enter_context(selectors.DefaultSelector())
        selector.register(sys.stdin.fileno(), selectors.EVENT_READ, "card")
        selector.register(device.stdout, selectors.EVENT_READ, "usb")
        selector.register(device.stderr, selectors.EVENT_READ, "lcd")
        for_process = {"bridge": bridge, "rosp-host": device}
        pending = bytearray()
        while True:
            for name, child in for_process.items():
                if child.poll() is not None:
                    raise RuntimeError(f"{name} exited with code {child.returncode}")
            for key, _ in selector.select(timeout=.1):
                data = os.read(key.fd, 1024)
                if not data:
                    if key.data == "card":
                        return
                    raise RuntimeError(f"rosp-host closed {key.data}")
                if key.data == "card":
                    pending.extend(data)
                    while b"\n" in pending:
                        line, _, rest = pending.partition(b"\n")
                        pending = bytearray(rest)
                        keys = json.loads(line).encode("ascii")
                        if not keys or len(keys) > 127:
                            raise ValueError("expected 1–127 keyboard bytes")
                        os.write(card_out, keys)
                else:
                    if key.data == "usb":
                        view = memoryview(data)
                        while view:
                            view = view[os.write(master, view):]
                    emit(key.data, base64.b64encode(data).decode("ascii"))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, RuntimeError) as exc:
        emit("error", str(exc))
        raise SystemExit(1)
