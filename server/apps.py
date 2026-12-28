"""Local, single-worker Studio application builds and opt-in RAM installation."""
import asyncio
from dataclasses import dataclass, field
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import tempfile
from threading import Lock
from uuid import UUID

from fastapi import HTTPException, Request
from fastapi.responses import FileResponse, JSONResponse

from tools.hype import HEADER, studio_manifest, unique

from . import app_builder, device


@dataclass(frozen=True)
class Settings:
    backend: str
    root: Path
    max_jobs: int
    model: str | None = None
    max_output_tokens: int = 0
    api_key: str = field(default='', repr=False)
    provider_url: str | None = None

    def __post_init__(self):
        if (self.backend not in ('fixture', 'openai', 'compatible')
                or type(self.max_jobs) is not int or not 1 <= self.max_jobs <= 32):
            raise ValueError('invalid backend or job limit')
        if self.backend != 'fixture' and (
            not isinstance(self.api_key, str) or not re.fullmatch(r'[!-~]+', self.api_key)
            or not isinstance(self.model, str) or not re.fullmatch(
                r'[A-Za-z0-9._:/-]{1,128}' if self.backend == 'compatible' else r'[A-Za-z0-9._-]{1,128}',
                self.model)
            or type(self.max_output_tokens) is not int or not 16 <= self.max_output_tokens <= 16384
        ):
            raise ValueError('explicit model, API key and output token limit required')
        if self.backend == 'compatible':
            if not app_builder.valid_api_url(self.provider_url):
                raise ValueError('compatible requires a full HTTPS --api-url without credentials, query or fragment')
        else:
            if self.provider_url is not None:
                raise ValueError('--api-url is only allowed with --apps compatible')
            if self.backend == 'openai':
                object.__setattr__(self, 'provider_url', app_builder.URL)


def _publish(root, info, source, wasm, package):
    root.mkdir(mode=0o700, parents=True, exist_ok=True)
    temp = Path(tempfile.mkdtemp(prefix='.job-', dir=root))
    try:
        for name, data in [('app.c', source.encode()), ('app.wasm', wasm), ('app.hype', package),
                           ('record.json', json.dumps(info, indent=2).encode())]:
            with (temp / name).open('xb') as f:
                os.fchmod(f.fileno(), 0o600)
                f.write(data)
        temp.rename(root / info['client_id'])
    except BaseException:
        shutil.rmtree(temp, ignore_errors=True)
        raise


def _build(settings, job, prompt, stage):
    if settings.backend == 'fixture':
        try:
            source = (app_builder.SDK / 'examples/counter.c').read_bytes().decode('utf-8')
        except (OSError, UnicodeError):
            raise app_builder.BuilderError('SDK_UNAVAILABLE') from None
    else:
        options = dict(api_key=settings.api_key, model=settings.model,
                       max_output_tokens=settings.max_output_tokens)
        if settings.backend == 'openai':
            source = app_builder.generate(prompt, **options)
        else:
            source = app_builder.generate_compatible(prompt, api_url=settings.provider_url, **options)
    wasm, package = app_builder.build(source, job['app_id'], stage)
    result = dict(bytes=len(package), sha256=hashlib.sha256(package).hexdigest())
    info = {**job, **result, 'model': settings.model, 'provider_url': settings.provider_url,
            'sdk': app_builder.SDK_VERSION, 'max_output_tokens': settings.max_output_tokens,
            'source_sha256': hashlib.sha256(source.encode()).hexdigest()}
    _publish(settings.root, info, source, wasm, package)
    return result


def _guard(request, host, *, download=False):
    headers = request.headers
    if headers.get('host') != host or headers.get('origin', 'http://' + host) != 'http://' + host:
        raise HTTPException(403, 'BAD_ORIGIN')
    if request.method == 'POST' and 'origin' not in headers:
        raise HTTPException(403, 'BAD_ORIGIN')
    if not download and headers.get('x-respectos-studio') != '1':
        raise HTTPException(403, 'BAD_CLIENT')


async def _json(request):
    if request.headers.get('content-type', '').split(';')[0].strip() != 'application/json':
        raise HTTPException(415, 'JSON_REQUIRED')
    raw = bytearray()
    async for chunk in request.stream():
        if len(raw) + len(chunk) > 32768:
            raise HTTPException(413, 'REQUEST_TOO_LARGE')
        raw.extend(chunk)
    try:
        return json.loads(raw.decode('utf-8'), object_pairs_hook=unique)
    except (ValueError, RecursionError):
        raise HTTPException(422, 'INVALID_REQUEST') from None


async def _payload(request):
    data = await _json(request)
    try:
        if (not isinstance(data, dict) or data.keys() != {'app_id', 'client_id', 'prompt'}
                or not all(isinstance(s, str) for s in data.values())):
            raise ValueError
        cid, name, prompt = data['client_id'], data['app_id'], data['prompt']
        if (str(UUID(cid, version=4)) != cid or not re.fullmatch('[a-z][a-z0-9_]{0,47}', name)
                or name in ('calc', 'snake', 'probe') or not prompt.strip() or len(prompt) > 2000
                or '\x00' in prompt):
            raise ValueError
        return cid, name, prompt, hashlib.sha256(prompt.encode()).digest()
    except (ValueError, RecursionError):
        raise HTTPException(422, 'INVALID_REQUEST') from None


def _client_id(cid):
    try:
        return str(UUID(cid, version=4)) == cid
    except ValueError:
        return False


def _sha256(value):
    return isinstance(value, str) and re.fullmatch('[a-f0-9]{64}', value) is not None


def _read_archive_file(path, limit):
    if path.is_symlink() or not path.is_file():
        raise FileNotFoundError
    with path.open('rb') as f:
        return f.read(limit + 1)


def _archived(folder, requested=None):
    if folder.is_symlink():
        raise HTTPException(404, 'UNKNOWN_PACKAGE')
    try:
        raw = _read_archive_file(folder / 'record.json', 8192)
        record = json.loads(raw.decode('utf-8'), object_pairs_hook=unique) if len(raw) <= 8192 else None
        if (not isinstance(record, dict) or record.get('client_id') != folder.name
                or record.get('backend') not in ('fixture', 'openai', 'compatible')
                or record.get('stage', 'ready') != 'ready' or record.get('error') is not None
                or record.get('sdk') != '0.3' or not _sha256(record.get('sha256'))
                or type(record.get('bytes')) is not int or not 52 < record['bytes'] <= device.MAX_PACKAGE):
            raise ValueError
        manifest = studio_manifest(record.get('app_id'))
        blob = _read_archive_file(folder / 'app.hype', device.MAX_PACKAGE)
    except FileNotFoundError:
        raise HTTPException(404, 'UNKNOWN_PACKAGE') from None
    except (OSError, ValueError, RecursionError):
        raise HTTPException(422, 'PACKAGE_INVALID') from None
    digest = record['sha256']
    if (len(blob) != record['bytes'] or hashlib.sha256(blob).hexdigest() != digest
            or (requested is not None and requested != digest)):
        raise HTTPException(409, 'DIGEST_MISMATCH')
    magic, major, minor, flags, m, p, a = HEADER.unpack_from(blob)
    if ((magic, major, minor, flags, a) != (b'HYPE', 1, 0, 0, 0)
            or p < 8 or len(blob) != 52 + m + p or blob[52:52 + m] != manifest
            or hashlib.sha256(blob[:20] + blob[52:]).digest() != blob[20:52]):
        raise HTTPException(422, 'PACKAGE_INVALID')
    return {key: record[key] for key in ('client_id', 'app_id', 'sha256', 'bytes')}, blob


def _recent_packages(root):
    entries = []
    try:
        for folder in root.iterdir():
            if not _client_id(folder.name) or folder.is_symlink():
                continue
            try:
                entries.append(((folder / 'record.json').stat().st_mtime_ns, folder))
            except OSError:
                continue
    except FileNotFoundError:
        return []
    except OSError:
        raise HTTPException(500, 'ARCHIVE_UNAVAILABLE') from None
    packages = []
    for _, folder in sorted(entries, reverse=True):
        try:
            package, _ = _archived(folder)
        except HTTPException:
            continue
        packages.append(package)
        if len(packages) == 20:
            break
    return packages


_DEVICE_STATUS = dict(PACKAGE_INVALID=422, VALIDATION_FAILED=422, DEVICE_BUSY=409,
                      DEVICE_CONFLICT=409, DEVICE_FULL=409, SERIAL_UNAVAILABLE=503,
                      SERIAL_ERROR=503)


def attach(app, host: str, settings: Settings, *, install_port: str | None = None):
    jobs = {}
    pending = set()
    lock = asyncio.Lock()
    install_lock = Lock()
    base = '/studio/apps'
    headers = {'Cache-Control': 'no-store', 'X-Content-Type-Options': 'nosniff'}

    async def execute(job, prompt):
        def advance(stage):
            job['stage'] = stage
            job['stages'].append(stage)

        async with lock:
            loop = asyncio.get_running_loop()
            advance('generating')
            identity = {key: job[key] for key in ('client_id', 'app_id', 'backend')}
            try:
                result = await asyncio.to_thread(_build, settings, identity, prompt,
                                                 lambda stage: loop.call_soon_threadsafe(advance, stage))
            except app_builder.BuilderError as exc:
                job['error'] = exc.code
            except Exception:
                job['error'] = 'BUILD_FAILED'
            else:
                job.update(result)
            advance('failed' if job['error'] else 'ready')

    @app.on_event('shutdown')
    async def drain():
        if pending:
            await asyncio.gather(*pending)

    @app.get(base + '/config')
    async def config(request: Request):
        _guard(request, host)
        return JSONResponse(dict(backend=settings.backend, model=settings.model,
                                 provider_url=settings.provider_url, sdk=app_builder.SDK_VERSION,
                                 max_output_tokens=settings.max_output_tokens,
                                 max_jobs=settings.max_jobs, remaining=settings.max_jobs - len(jobs)),
                            headers=headers)

    @app.post(base)
    async def submit(request: Request):
        _guard(request, host)
        if settings.backend != 'fixture':
            if request.headers.getlist('x-respectos-model') != [settings.model]:
                raise HTTPException(409, 'MODEL_CONFIRMATION_REQUIRED')
            if request.headers.getlist('x-respectos-provider') != [settings.provider_url]:
                raise HTTPException(409, 'PROVIDER_CONFIRMATION_REQUIRED')
        cid, name, prompt, fingerprint = await _payload(request)
        # No await between reservation and task creation: one worker owns the queue.
        if cid in jobs:
            job, previous = jobs[cid]
            if previous != fingerprint or name != job['app_id']:
                raise HTTPException(409, 'ID_CONFLICT')
            return JSONResponse(job, headers=headers)
        if (settings.root / cid).exists():
            raise HTTPException(409, 'ARCHIVED_ID')
        if len(jobs) >= settings.max_jobs:
            raise HTTPException(429, 'JOB_LIMIT')
        job = dict(client_id=cid, app_id=name, backend=settings.backend, stage='queued',
                   stages=['queued'], error=None, bytes=None, sha256=None)
        jobs[cid] = job, fingerprint
        task = asyncio.create_task(execute(job, prompt))
        pending.add(task)
        task.add_done_callback(pending.discard)
        return JSONResponse(job, status_code=202, headers=headers)

    @app.get(base + '/device')
    async def device_status(request: Request):
        _guard(request, host)
        enabled = install_port is not None
        packages = await asyncio.to_thread(_recent_packages, settings.root) if enabled else []
        return JSONResponse(dict(enabled=enabled, packages=packages), headers=headers)

    def install_archived(cid, digest):
        if not install_lock.acquire(blocking=False):
            raise HTTPException(409, 'DEVICE_BUSY')
        try:
            package, blob = _archived(settings.root / cid, digest)
            try:
                device.install(install_port, blob)
            except device.DeviceError as exc:
                raise HTTPException(_DEVICE_STATUS.get(exc.code, 502), exc.code) from None
            return dict(stage='running', app_id=package['app_id'], sha256=package['sha256'])
        finally:
            install_lock.release()

    @app.post(base + '/{client_id}/install')
    async def install(client_id: str, request: Request):
        _guard(request, host)
        if install_port is None:
            raise HTTPException(503, 'INSTALL_DISABLED')
        data = await _json(request)
        if (not _client_id(client_id) or not isinstance(data, dict) or data.keys() != {'sha256', 'run'}
                or data['run'] is not True or not _sha256(data['sha256'])):
            raise HTTPException(422, 'INVALID_REQUEST')
        result = await asyncio.to_thread(install_archived, client_id, data['sha256'])
        return JSONResponse(result, headers=headers)

    @app.get(base + '/{cid}')
    async def status(cid: str, request: Request):
        _guard(request, host)
        if cid not in jobs:
            raise HTTPException(404, 'UNKNOWN_JOB')
        return JSONResponse(jobs[cid][0], headers=headers)

    @app.get(base + '/{cid}/{artifact}')
    async def download(cid: str, artifact: str, request: Request):
        _guard(request, host, download=True)
        ext = {'source': 'c', 'package': 'hype'}.get(artifact)
        if not ext or cid not in jobs or jobs[cid][0]['stage'] != 'ready':
            raise HTTPException(404, 'NOT_READY')
        name = jobs[cid][0]['app_id']
        return FileResponse(settings.root / cid / ('app.' + ext), headers=headers,
                            media_type='application/octet-stream', filename=name + '.' + ext)
