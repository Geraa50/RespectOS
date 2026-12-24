import hashlib
import json
import os
from pathlib import Path
import shutil
from subprocess import TimeoutExpired
import tempfile
from threading import Lock
from uuid import UUID, uuid4

from fastapi import FastAPI, HTTPException
from fastapi.responses import FileResponse
from pydantic import BaseModel, ConfigDict, Field
from .calculator import MODEL, MODEL_HASH, build, generate
from .snake import build_game


ROOT = Path.home() / '.local/state/respectos'
app = FastAPI(title='RespectOS RAM builds')
lock = Lock()


class Prompt(BaseModel):
    model_config = ConfigDict(extra='forbid')
    prompt: str = Field(min_length=1, max_length=256)


class Operation(Prompt):
    parent: UUID | None = None
    key: str = Field(pattern=r'^[+/*%&^|\-]$')
    a: int = Field(ge=-32768, le=32767)
    b: int = Field(ge=-32768, le=32767)
    expected: int = Field(ge=-2147483647, le=2147483647)


def record(uid):
    path = ROOT / str(uid) / 'record.json'
    if not path.is_file():
        raise HTTPException(404, 'unknown build')
    return json.loads(path.read_text())


def calculate(op):
    parent = record(op.parent) if op.parent else None
    if parent and parent.get('app', 'calc') != 'calc':
        raise HTTPException(422, 'invalid parent')
    version = parent['revision'] + 1 if parent else 0
    if version > 9 or (not parent and op.key != '+'):
        raise HTTPException(422, 'first operation must be +; maximum revision 9')
    operations = parent['operations'] if parent else {}
    samples = parent['samples'] if parent else {}
    expr, usage = generate(op.prompt)
    operations[op.key] = expr
    samples[op.key] = [op.key, op.a, op.b, op.expected]
    text, blob, flags, log = build(operations, f'0.1.{version}', samples.values())
    return text, blob, flags, usage, dict(revision=version, operations=operations, samples=samples, sdk='0.1'), log


def publish(name, op):
    if not lock.acquire(False):
        raise HTTPException(409, 'model busy')
    directory = None
    try:
        if name == 'snake':
            text, blob, flags, x, usage, log = build_game(op.prompt)
            details = dict(revision=0, start_x=x, sdk='0.2')
        else:
            text, blob, flags, usage, details, log = calculate(op)
        uid = str(uuid4())
        ROOT.mkdir(mode=0o700, parents=True, exist_ok=True)
        directory = Path(tempfile.mkdtemp(prefix='.build-', dir=ROOT))
        source = text.encode('utf-8')
        log_bytes = log.encode('utf-8')
        metadata = dict(id=uid, app=name, **details,
                         request=op.model_dump(mode='json'), model=MODEL, model_sha256=MODEL_HASH,
                         usage=usage, compiler=log.splitlines()[0].removeprefix('compiler: '), flags=flags,
                         sha256=hashlib.sha256(blob).hexdigest(), schema=1,
                         source_sha256=hashlib.sha256(source).hexdigest(),
                         log_sha256=hashlib.sha256(log_bytes).hexdigest())
        for filename, data in ((f'{name}.c', source), (f'{name}.hype', blob),
                               ('build.log', log_bytes),
                               ('record.json', json.dumps(metadata, indent=2).encode('utf-8'))):
            fd = os.open(directory / filename, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
            with os.fdopen(fd, 'wb') as output:
                output.write(data)
        os.rename(directory, ROOT / uid)
        directory = None
        return metadata
    except ValueError as exc:
        raise HTTPException(422, 'model or application validation failed') from exc
    except (OSError, RuntimeError, TimeoutExpired) as exc:
        raise HTTPException(503, 'local model or isolated build unavailable') from exc
    finally:
        if directory is not None:
            shutil.rmtree(directory, ignore_errors=True)
        lock.release()


@app.post('/calc')
def create(op: Operation):
    return publish('calc', op)


@app.post('/snake')
def create_game(op: Prompt):
    return publish('snake', op)


@app.get('/{name}/{uid}')
def download(name: str, uid: UUID):
    if name not in ('calc', 'snake') or record(uid).get('app', 'calc') != name:
        raise HTTPException(404, 'unknown build')
    return FileResponse(ROOT / str(uid) / f'{name}.hype', filename=f'{name}.hype')


if __name__ == '__main__':
    import uvicorn
    os.umask(0o077)
    ROOT.mkdir(mode=0o700, parents=True, exist_ok=True)
    uvicorn.run(app, uds=str(ROOT / 'api.sock'), access_log=False)
