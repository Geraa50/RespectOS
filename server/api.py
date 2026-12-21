import hashlib
import json
import os
from pathlib import Path
from subprocess import TimeoutExpired
from threading import Lock
from uuid import UUID, uuid4

from fastapi import FastAPI, HTTPException
from fastapi.responses import FileResponse
from pydantic import BaseModel, ConfigDict, Field
from .calculator import MODEL, MODEL_HASH, build, generate


ROOT = Path.home() / '.local/state/respectos'
app = FastAPI(title='RespectOS RAM builds')
lock = Lock()


class Operation(BaseModel):
    model_config = ConfigDict(extra='forbid')
    parent: UUID | None = None
    key: str = Field(pattern=r'^[+/*%&^|\-]$')
    prompt: str = Field(min_length=1, max_length=256)
    a: int = Field(ge=-32768, le=32767)
    b: int = Field(ge=-32768, le=32767)
    expected: int = Field(ge=-2147483647, le=2147483647)


def record(uid):
    path = ROOT / str(uid) / 'record.json'
    if not path.is_file():
        raise HTTPException(404, 'unknown build')
    return json.loads(path.read_text())


@app.post('/calc')
def create(op: Operation):
    parent = record(op.parent) if op.parent else None
    version = parent['revision'] + 1 if parent else 0
    if version > 9 or (not parent and op.key != '+'):
        raise HTTPException(422, 'first operation must be +; maximum revision 9')
    if not lock.acquire(False):
        raise HTTPException(409, 'model busy')
    try:
        operations = parent['operations'] if parent else {}
        samples = parent['samples'] if parent else {}
        expr, usage = generate(op.prompt)
        operations[op.key] = expr
        samples[op.key] = [op.key, op.a, op.b, op.expected]
        text, blob, flags = build(operations, f'0.1.{version}', samples.values())
        uid = str(uuid4())
        directory = ROOT / uid
        directory.mkdir(mode=0o700, parents=True)
        (directory / 'calc.c').write_text(text)
        (directory / 'calc.hype').write_bytes(blob)
        metadata = dict(id=uid, revision=version, operations=operations, samples=samples,
                        request=op.model_dump(mode='json'), model=MODEL, model_sha256=MODEL_HASH,
                        usage=usage, sdk='0.1', compiler='zig 0.13.0', flags=flags,
                        sha256=hashlib.sha256(blob).hexdigest())
        (directory / 'record.json').write_text(json.dumps(metadata, indent=2))
        return metadata
    except ValueError as exc:
        raise HTTPException(422, 'model or application validation failed') from exc
    except (OSError, RuntimeError, TimeoutExpired) as exc:
        raise HTTPException(503, 'local model or isolated build unavailable') from exc
    finally:
        lock.release()


@app.get('/calc/{uid}')
def download(uid: UUID):
    record(uid)
    return FileResponse(ROOT / str(uid) / 'calc.hype', filename='calc.hype')


if __name__ == '__main__':
    import uvicorn
    os.umask(0o077)
    ROOT.mkdir(mode=0o700, parents=True, exist_ok=True)
    uvicorn.run(app, uds=str(ROOT / 'api.sock'), access_log=False)
