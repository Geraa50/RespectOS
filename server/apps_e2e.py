"""Isolated fixture server and Chromium smoke test. Never opens a device."""
import asyncio
import os
from pathlib import Path
import socket
import subprocess
import tempfile

import httpx
import uvicorn

from .apps import Settings
from .studio import create_app
from tools.hype import unpack

HOST, PORT = '127.0.0.1', 18766


async def require_fixture_contract():
    async with httpx.AsyncClient(trust_env=False, timeout=5) as client:
        response = await client.get(f'http://{HOST}:{PORT}/studio/apps/config',
                                    headers={'X-RespectOS-Studio': '1'})
        response.raise_for_status()
        config = response.json()
    if (not isinstance(config, dict) or config.get('backend') != 'fixture' or config.get('sdk') != '0.3'
            or 'provider_url' not in config or config['provider_url'] is not None
            or 'model' not in config or config['model'] is not None
            or type(config.get('max_output_tokens')) is not int or config['max_output_tokens'] < 0
            or config.get('max_jobs') != 1 or config.get('remaining') != 1):
        raise SystemExit('S03 fixture e2e blocked: /studio/apps/config does not serve the SDK 0.3 fixture contract.')


async def main():
    root = Path(__file__).resolve().parents[1]
    studio = root / 'studio'
    fixture_source = root / 'sdk/examples/counter.c'
    with tempfile.TemporaryDirectory() as temp, socket.socket() as sock:
        sock.bind((HOST, PORT))
        dist = Path(temp) / 'dist'
        archive = Path(temp) / 'archive'
        app = create_app(None, ui_port=PORT, ui_root=dist, apps=Settings('fixture', archive, 1))
        server = uvicorn.Server(uvicorn.Config(app, access_log=False, log_level='warning'))
        task = asyncio.create_task(server.serve(sockets=[sock]))
        try:
            async with asyncio.timeout(10):
                while not server.started:
                    if task.done():
                        await task
                        raise RuntimeError('fixture server not started')
                    await asyncio.sleep(.02)
            await require_fixture_contract()
            if not fixture_source.is_file():
                raise SystemExit('S03 fixture e2e blocked: missing sdk/examples/counter.c.')
            env = {**os.environ, 'OPENAI_API_KEY': '', 'STUDIO_API_KEY': '', 'STUDIO_TEST_DIST': str(dist)}
            for args in (
                ['node_modules/typescript/bin/tsc', '--noEmit'],
                ['node_modules/vite/bin/vite.js', 'build', '--outDir', str(dist)],
                ['node_modules/@playwright/test/cli.js', 'test', 'apps.spec.mjs', 'apps-mock.spec.mjs',
                 '--output', str(Path(temp) / 'playwright')],
            ):
                await asyncio.to_thread(subprocess.run, ['node', *args], cwd=studio, check=True,
                                        env=env, timeout=120)
            package, = archive.glob('*/app.hype')
            blob = package.read_bytes()
            meta, wasm = unpack(blob)
            if (meta['sdk_version'] != '0.3' or not meta['id'].startswith('studio_e2e_')
                    or wasm != package.with_suffix('.wasm').read_bytes()
                    or fixture_source.read_bytes() != package.with_suffix('.c').read_bytes()):
                raise RuntimeError('SDK version or fixture archive mismatch')
            print(f'Validated SDK {meta["sdk_version"]}: {len(wasm)} bytes WASM, {len(blob)} bytes HYPE')
        finally:
            server.should_exit = True
            await task


if __name__ == '__main__':
    asyncio.run(main())
