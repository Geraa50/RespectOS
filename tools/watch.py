"""Linux process-group watchdog for local OpenCode jobs."""
import ctypes
import json
import os
import selectors
import signal
import subprocess
from time import monotonic, sleep


def stop(proc):
    def send(sig):
        try:
            os.killpg(proc.pid, sig)
            return True
        except ProcessLookupError:
            return False

    send(signal.SIGTERM)
    until = monotonic() + .3
    while monotonic() < until and send(0):
        proc.poll()
        sleep(.01)
    send(signal.SIGKILL)
    proc.wait()
    try:
        while True:
            os.waitpid(-proc.pid, 0)
    except ChildProcessError:
        pass


def watch(cmd, env=None, limits=(30, 90, 180), usage=None):
    if ctypes.CDLL(None).prctl(36, 1, 0, 0, 0):  # PR_SET_CHILD_SUBREAPER
        raise OSError('subreaper unavailable')
    first, idle, hard = limits
    start = monotonic()
    last = None
    buf = b''
    seen = set()
    counted = set()
    text = done = False
    with selectors.DefaultSelector() as sel, subprocess.Popen(
            cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            start_new_session=True) as proc:
        print('pid', proc.pid, flush=True)
        try:
            sel.register(proc.stdout, selectors.EVENT_READ)
            while True:
                deadline, reason = (start+first, 'first') if last is None else (last+idle, 'idle')
                if hard is not None:
                    deadline, reason = min((start+hard, 'hard'), (deadline, reason))
                remaining = deadline - monotonic()
                if remaining <= 0:
                    return reason
                if not sel.select(min(.1, remaining)):
                    if not sel.get_map() and proc.poll() is not None:
                        return 'ok' if not proc.returncode and text and done else 'failed'
                    continue
                chunk = os.read(proc.stdout.fileno(), 65536)
                if not chunk:
                    sel.unregister(proc.stdout)
                    continue
                *lines, buf = (buf+chunk).split(b'\n')
                if len(buf) > 8 << 20:
                    return 'oversize'
                for line in lines:
                    try:
                        event = json.loads(line)
                    except (ValueError, UnicodeError):
                        continue
                    kind = event.get('type')
                    part = event.get('part', {})
                    if kind == 'error':
                        return 'error'
                    if kind == 'step_finish':
                        done = part.get('reason', 'stop') == 'stop'
                        step = part.get('id') or line
                        if usage is not None and step not in counted:
                            counted.add(step)
                            for name in ('input','output','reasoning'):
                                n = (part.get('tokens') or {}).get(name)
                                if type(n) is int and n >= 0:
                                    usage[name] = usage.get(name, 0) + n
                            print(proc.pid, 'tokens', usage or 'unknown', flush=True)
                        continue
                    if kind == 'text' and part.get('text','').strip():
                        token = ('text', part['text'])
                        text = True
                    elif kind == 'tool_use' and part.get('tool') and part.get('state',{}).get('status') == 'completed':
                        token = ('tool', part.get('callID') or line)
                    else:
                        continue
                    if token not in seen:
                        last = monotonic()
                        done = False
                        seen.add(token)
                        print(proc.pid, kind, round(last-start, 2), flush=True)
        finally:
            stop(proc)
