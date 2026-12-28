import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
from threading import Event, Thread
import time
import unittest
from unittest.mock import Mock, patch
from uuid import uuid4

import httpx
from fastapi.testclient import TestClient

from server import app_builder, device, studio
from server.apps import Settings, _publish
from server.test_app_validation import module
from tools.hype import pack, studio_manifest, unpack


BASE = '/studio/apps'
ORIGIN = 'http://127.0.0.1:8765'
HEADERS = {'Origin': ORIGIN, 'X-RespectOS-Studio': '1'}
API_URL = 'https://provider.invalid/custom/chat/completions'
SOURCE = '#include "respect.h"\n/* fixture */\n'
SWITCH_SOURCE = '''#include "respect.h"

static uint32_t enabled;

static int32_t draw(void)
{
    os_clear(enabled ? 0x07e0 : 0x0000);
    os_text(0, "Lamp switch", 11);
    if (enabled) os_text(1, "ON", 2);
    else os_text(1, "OFF", 3);
    return os_present();
}

int32_t app_start(void)
{
    enabled = 0;
    return draw();
}

int32_t app_event(uint32_t type, int32_t key)
{
    if (type != 1) return 0;
    if (key == '+') enabled ^= 1;
    else if (key == '-' || key == 'r') enabled = 0;
    else return 0;
    return draw();
}

void app_stop(void)
{
    enabled = 0;
}'''


class AppsTests(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.archive = self.root / 'archive'
        self.payload = dict(app_id='hello', client_id=str(uuid4()), prompt='Make a counter')
        self.job_path = BASE + '/' + self.payload['client_id']

    def client(self, settings, *, install_port=None):
        return TestClient(studio.create_app(None, apps=settings, ui_root=self.root, install_port=install_port),
                          base_url=ORIGIN, headers=HEADERS)

    def archived(self, cid=None, *, wasm=None, **changes):
        cid = cid or self.payload['client_id']
        wasm = module() if wasm is None else wasm
        blob = pack(studio_manifest('hello'), wasm)
        info = dict(client_id=cid, app_id='hello', bytes=len(blob), sha256=hashlib.sha256(blob).hexdigest())
        _publish(self.archive, {**info, 'sdk': '0.3', 'backend': 'fixture', **changes}, SOURCE, wasm, blob)
        return info, blob

    def test_device_disabled_and_listing_after_restart(self):
        settings = Settings('fixture', self.archive, 1)
        expected = []
        with patch.object(device, 'install') as install, self.client(settings, install_port='/mock') as first:
            self.assertEqual(first.get(BASE + '/device').json(), dict(enabled=True, packages=[]))
            for index in range(22):
                info, _ = self.archived(str(uuid4()))
                os.utime(self.archive / info['client_id'] / 'record.json', (index, index))
                expected.append(info)
            self.archived(str(uuid4()), stage='failed')
        with self.client(settings, install_port='/mock') as restarted:
            listing = restarted.get(BASE + '/device')
            self.assertEqual(listing.json(), dict(enabled=True, packages=expected[::-1][:20]))
            self.assertEqual(listing.headers['Cache-Control'], 'no-store')
            self.assertEqual(restarted.get(BASE + '/device', headers={'X-RespectOS-Studio': '0'}).json(),
                             {'detail': 'BAD_CLIENT'})
        with self.client(settings) as disabled:
            self.assertEqual(disabled.get(BASE + '/device').json(), dict(enabled=False, packages=[]))
            response = disabled.post(self.job_path + '/install', json=dict(sha256='0' * 64, run=True))
            self.assertEqual((response.status_code, response.json()), (503, {'detail': 'INSTALL_DISABLED'}))
        install.assert_not_called()

    def test_install_explicit_guarded_without_provider(self):
        info, blob = self.archived()
        settings = Settings('compatible', self.archive, 1, 'publisher/model', 42, 'dummy-key', API_URL)
        payload = dict(sha256=info['sha256'], run=True)
        path = self.job_path + '/install'
        with self.client(settings, install_port='/mock') as client, patch.object(device, 'install') as install, \
                patch.object(app_builder, 'generate_compatible') as provider:
            self.assertEqual(client.get(BASE + '/device').json()['packages'], [info])
            for headers, code in (({}, 'BAD_ORIGIN'), ({'Host': 'other.invalid', **HEADERS}, 'BAD_ORIGIN'),
                                  ({'Origin': ORIGIN}, 'BAD_CLIENT')):
                response = TestClient(client.app, base_url=ORIGIN).post(path, headers=headers, json=payload)
                self.assertEqual((response.status_code, response.json()), (403, {'detail': code}))
            for invalid in (dict(payload, run=False), dict(payload, run=1), dict(payload, sha256='F' * 64),
                            dict(payload, extra=True)):
                self.assertEqual(client.post(path, json=invalid).json(), {'detail': 'INVALID_REQUEST'})
            self.assertEqual(client.post(path, content=b'{}').status_code, 415)
            self.assertEqual(client.post(path, content=json.dumps(payload)[:-1] + ', "run": false}',
                                         headers={'Content-Type': 'application/json'}).json(),
                             {'detail': 'INVALID_REQUEST'})
            self.assertEqual(client.post(path, content=b'x' * 32769,
                                         headers={'Content-Type': 'application/json'}).status_code, 413)
            self.assertEqual(client.post(BASE + '/' + str(uuid4()) + '/install', json=payload).status_code, 404)
            response = client.post(path, json=dict(payload, sha256='f' * 64))
            self.assertEqual((response.status_code, response.json()), (409, {'detail': 'DIGEST_MISMATCH'}))
            install.assert_not_called()
            response = client.post(path, json=payload)
            self.assertEqual((response.status_code, response.json()),
                             (200, dict(stage='running', app_id='hello', sha256=info['sha256'])))
            install.assert_called_once_with('/mock', blob)
            provider.assert_not_called()

    def test_install_rechecks_archive_and_wasmtime(self):
        import serial

        info, blob = self.archived()
        folder = self.archive / info['client_id']
        path = self.job_path + '/install'
        payload = dict(sha256=info['sha256'], run=True)
        settings = Settings('fixture', self.archive, 1)
        with self.client(settings, install_port='/mock') as client, patch.object(serial, 'Serial') as opened:
            self.assertEqual(client.get(BASE + '/device').json()['packages'], [info])
            (folder / 'app.hype').write_bytes(blob[:-1] + bytes((blob[-1] ^ 1,)))
            self.assertEqual(client.post(path, json=payload).json(), {'detail': 'DIGEST_MISMATCH'})
            (folder / 'app.hype').write_bytes(blob)
            record_path = folder / 'record.json'
            record = json.loads(record_path.read_text())
            for changes in (dict(app_id='another'), dict(sdk='0.1'), dict(client_id=str(uuid4()))):
                record_path.write_text(json.dumps({**record, **changes}))
                self.assertEqual(client.post(path, json=payload).json(), {'detail': 'PACKAGE_INVALID'})
            bad_cid = str(uuid4())
            bad, _ = self.archived(bad_cid, wasm=module(start=''))
            response = client.post(BASE + '/' + bad_cid + '/install', json=dict(payload, sha256=bad['sha256']))
            self.assertEqual((response.status_code, response.json()), (422, {'detail': 'VALIDATION_FAILED'}))
            opened.assert_not_called()

    def test_concurrent_install_fails_without_queue_or_retry(self):
        info, _ = self.archived()
        payload = dict(sha256=info['sha256'], run=True)
        path = self.job_path + '/install'
        entered, release = Event(), Event()
        replies = []

        def blocked(*args):
            entered.set()
            if not release.wait(5):
                raise AssertionError('test did not release install')
            raise device.DeviceError('VERIFY_FAILED')

        with self.client(Settings('fixture', self.archive, 1), install_port='/mock') as client, \
                patch.object(device, 'install', side_effect=blocked) as install:
            thread = Thread(target=lambda: replies.append(client.post(path, json=payload)), daemon=True)
            thread.start()
            try:
                self.assertTrue(entered.wait(5))
                response = client.post(path, json=payload)
                self.assertEqual((response.status_code, response.json()), (409, {'detail': 'DEVICE_BUSY'}))
            finally:
                release.set()
                thread.join(5)
            self.assertFalse(thread.is_alive())
            self.assertEqual((replies[0].status_code, replies[0].json()), (502, {'detail': 'VERIFY_FAILED'}))
            install.assert_called_once()

    def test_cli_install_port_requires_apps_without_bridge(self):
        for args in (['--install-port', '/mock'], ['--apps', 'fixture', '--install-port', '/mock', '--port', '/other'],
                     ['--apps', 'fixture', '--install-port', '/mock', '--probe-cardkb2']):
            with patch('sys.argv', ['server.studio', *args]), patch('sys.stderr', new_callable=io.StringIO), \
                    patch('uvicorn.run') as run, self.assertRaises(SystemExit) as exc:
                studio.main()
            self.assertEqual(exc.exception.code, 2)
            run.assert_not_called()
        with patch('sys.argv', ['server.studio', '--apps', 'fixture', '--install-port', '/mock']), \
                patch('uvicorn.run') as run, patch.object(studio, 'create_app') as create:
            studio.main()
            run.assert_called_once()
            self.assertEqual(create.call_args.args, (None,))
            self.assertEqual(create.call_args.kwargs['install_port'], '/mock')

    def terminal(self, client, *, timeout=4):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            response = client.get(self.job_path)
            self.assertEqual(response.status_code, 200)
            job = response.json()
            if job['stage'] in ('ready', 'failed'):
                return job
            time.sleep(.01)
        self.fail('job did not finish')

    def test_fixture_lifecycle_and_downloads(self):
        sdk = self.root / 'sdk'
        (sdk / 'examples').mkdir(parents=True)
        (sdk / 'examples/counter.c').write_text(SOURCE, encoding='utf-8')

        def build(source, app_id, advance):
            self.assertEqual((source, app_id), (SOURCE, 'hello'))
            for stage in ('compiling', 'validating', 'packaging'):
                advance(stage)
            return b'wasm', b'hype'

        with patch.object(app_builder, 'SDK', sdk), patch.object(app_builder, 'build', side_effect=build) as mock_build, \
                patch.object(app_builder.httpx, 'Client') as external, \
                self.client(Settings('fixture', self.archive, 1)) as client:
            config = client.get(BASE + '/config')
            self.assertEqual(config.json(), dict(backend='fixture', model=None, provider_url=None, sdk='0.3',
                                                 max_output_tokens=0, max_jobs=1, remaining=1))
            self.assertEqual(config.headers['Cache-Control'], 'no-store')
            self.assertEqual(client.get(self.job_path + '/package').status_code, 404)
            submitted = client.post(BASE, json=self.payload)
            self.assertEqual(submitted.status_code, 202)
            self.assertEqual(submitted.json()['stage'], 'queued')
            job = self.terminal(client)
            self.assertEqual(job['stages'], ['queued', 'generating', 'compiling', 'validating', 'packaging', 'ready'])
            self.assertEqual(job['sha256'], hashlib.sha256(b'hype').hexdigest())
            self.assertEqual(client.get(self.job_path + '/source').text, SOURCE)
            package = client.get(self.job_path + '/package')
            self.assertEqual(package.content, b'hype')
            self.assertIn('hello.hype', package.headers['Content-Disposition'])
            self.assertEqual(client.get(BASE + '/config').json()['remaining'], 0)
            self.assertEqual(client.post(BASE, json=self.payload).json(), job)
            self.assertEqual(client.post(BASE, json=dict(self.payload, prompt='different')).status_code, 409)
            self.assertEqual(client.post(BASE, json=dict(self.payload, client_id=str(uuid4()))).status_code, 429)
        mock_build.assert_called_once()
        external.assert_not_called()
        folder = self.archive / self.payload['client_id']
        self.assertEqual(folder.stat().st_mode & 0o777, 0o700)
        self.assertEqual({p.name for p in folder.iterdir()}, {'app.c', 'app.wasm', 'app.hype', 'record.json'})
        for path in folder.iterdir():
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)
        self.assertEqual(json.loads((folder / 'record.json').read_text())['sdk'], '0.3')

    def test_rejects_bad_requests_without_reserving_jobs(self):
        with self.client(Settings('fixture', self.archive, 1)) as client:
            for headers in ({'Host': 'other.invalid'}, {'Origin': 'http://other.invalid'}, {'X-RespectOS-Studio': '0'}):
                self.assertEqual(client.post(BASE, headers=headers, json=self.payload).status_code, 403)
            self.assertEqual(client.post(BASE, content=b'{}').status_code, 415)
            self.assertEqual(client.post(BASE, content=b'x' * 32769,
                                         headers={'Content-Type': 'application/json'}).status_code, 413)
            for bad in (dict(app_id='probe'), dict(client_id='invalid'), dict(prompt=' '),
                        dict(prompt='a' * 2001), dict(extra=True)):
                self.assertEqual(client.post(BASE, json=dict(self.payload, **bad)).status_code, 422)
            self.assertEqual(client.get(BASE + '/config').json()['remaining'], 1)
        self.assertFalse(self.archive.exists())

    def test_external_confirmation_and_failure_do_not_publish(self):
        options = dict(model='example-model', max_output_tokens=42, api_key='dummy-key')
        for backend, endpoint, method in (('openai', app_builder.URL, 'generate'),
                                          ('compatible', API_URL, 'generate_compatible')):
            settings = Settings(backend, self.archive, 1, **options,
                                provider_url=API_URL if backend == 'compatible' else None)
            with self.subTest(backend=backend), self.client(settings) as client, \
                    patch.object(app_builder, method, side_effect=app_builder.BuilderError('PROVIDER_REFUSAL')) as gen, \
                    patch.object(app_builder, 'build') as build:
                cfg = client.get(BASE + '/config')
                self.assertEqual(cfg.json(), dict(backend=backend, model='example-model', provider_url=endpoint,
                                                  sdk='0.3', max_output_tokens=42, max_jobs=1, remaining=1))
                response = client.post(BASE, json=self.payload)
                self.assertEqual((response.status_code, response.json()['detail']),
                                 (409, 'MODEL_CONFIRMATION_REQUIRED'))
                headers = {'X-RespectOS-Model': 'example-model'}
                for extra in ({}, {'X-RespectOS-Provider': 'https://other.invalid/chat'}):
                    response = client.post(BASE, headers={**headers, **extra}, json=self.payload)
                    self.assertEqual((response.status_code, response.json()['detail']),
                                     (409, 'PROVIDER_CONFIRMATION_REQUIRED'))
                gen.assert_not_called()
                headers['X-RespectOS-Provider'] = endpoint
                self.assertEqual(client.post(BASE, headers=headers, json=self.payload).status_code, 202)
                job = self.terminal(client)
                self.assertEqual(job['stages'], ['queued', 'generating', 'failed'])
                self.assertEqual(job['error'], 'PROVIDER_REFUSAL')
                self.assertEqual(client.get(self.job_path + '/source').status_code, 404)
                self.assertEqual(client.get(self.job_path + '/package').status_code, 404)
                self.assertNotIn('dummy-key', cfg.text + json.dumps(job))
                self.assertFalse(self.archive.exists())
                expected = dict(options, api_url=endpoint) if backend == 'compatible' else options
                gen.assert_called_once_with(self.payload['prompt'], **expected)
                build.assert_not_called()

    def test_external_build_failure_does_not_publish_generated_source(self):
        settings = Settings('compatible', self.archive, 1, 'publisher/model', 42, 'dummy-key', API_URL)

        def reject(source, app_id, advance):
            self.assertEqual(source, SOURCE)
            advance('compiling')
            advance('validating')
            raise app_builder.BuilderError('VALIDATION_FAILED')

        with self.client(settings) as client, patch.object(app_builder, 'generate_compatible', return_value=SOURCE), \
                patch.object(app_builder, 'build', side_effect=reject):
            headers = {'X-RespectOS-Model': settings.model, 'X-RespectOS-Provider': API_URL}
            self.assertEqual(client.post(BASE, headers=headers, json=self.payload).status_code, 202)
            job = self.terminal(client)
            self.assertEqual(job['stages'], ['queued', 'generating', 'compiling', 'validating', 'failed'])
            self.assertEqual(job['error'], 'VALIDATION_FAILED')
            self.assertEqual(client.get(self.job_path + '/source').status_code, 404)
        self.assertFalse(self.archive.exists())

    @unittest.skipUnless(os.environ.get('RESPECT_TEST_WASM3') == '1', 'opt-in Docker/Wasm3 integration test')
    def test_compatible_package_runs_in_wasm3(self):
        checker = Path(__file__).resolve().parents[1] / 'build/test-s02'
        self.assertTrue(os.access(checker, os.X_OK), 'run make test-studio-wasm3 to build the Wasm3 checker')
        settings = Settings('compatible', self.archive, 1, 'publisher/model', 1024, 'dummy-key', API_URL)
        payload = dict(self.payload, app_id='lamp_switch',
                       prompt='Build a lamp switch: + toggles, - turns off, r resets.')
        seen = []

        def complete(request):
            seen.append(request)
            return httpx.Response(200, json={'choices': [{'finish_reason': 'stop', 'message': {
                'role': 'assistant', 'content': SWITCH_SOURCE}}]})

        http_client = httpx.Client

        def mock_provider(**kwargs):
            return http_client(transport=httpx.MockTransport(complete), **kwargs)

        with patch.object(app_builder.httpx, 'Client', mock_provider), self.client(settings) as client:
            response = client.post(BASE, json=payload, headers={
                'X-RespectOS-Model': settings.model, 'X-RespectOS-Provider': settings.provider_url})
            self.assertEqual(response.status_code, 202, response.text)
            job = self.terminal(client, timeout=60)
            self.assertEqual(job['stage'], 'ready', job)
            self.assertEqual(job['stages'], ['queued', 'generating', 'compiling', 'validating', 'packaging', 'ready'])
            source = client.get(self.job_path + '/source')
            package = client.get(self.job_path + '/package')
            self.assertEqual(source.status_code, 200)
            self.assertEqual(package.status_code, 200)

        self.assertEqual(len(seen), 1)
        request = seen[0]
        self.assertEqual((request.method, str(request.url)), ('POST', API_URL))
        completion = json.loads(request.content)
        self.assertEqual(completion['model'], settings.model)
        self.assertEqual(completion['max_tokens'], settings.max_output_tokens)
        self.assertEqual(completion['messages'][-1], dict(role='user', content=payload['prompt']))
        self.assertEqual(source.content, SWITCH_SOURCE.encode())
        self.assertEqual(len(package.content), job['bytes'])
        self.assertEqual(hashlib.sha256(package.content).hexdigest(), job['sha256'])
        meta, wasm = unpack(package.content)
        self.assertEqual((meta['sdk_version'], meta['id']), ('0.3', payload['app_id']))
        self.assertEqual(wasm, (self.archive / payload['client_id'] / 'app.wasm').read_bytes())

        downloaded = self.root / 'file.hype'
        downloaded.write_bytes(package.content)
        check = subprocess.run([checker, 'check', downloaded], capture_output=True, text=True, timeout=10)
        self.assertEqual(check.returncode, 0, check.stdout + check.stderr)
        self.assertEqual(check.stdout.strip(), f"OK SDK 0.3: {payload['app_id']} ({len(wasm)} Wasm bytes)")
        print(f"\n{check.stdout.strip()}; C: {len(source.content)} bytes; HYPE: {len(package.content)} bytes", flush=True)


class CliTests(unittest.TestCase):
    def test_explicit_compatible_settings_and_key(self):
        flags = ['--apps', 'compatible', '--api-url', API_URL, '--model', 'provider/model:tag',
                 '--max-jobs', '1', '--max-output-tokens', '42']
        uvicorn = Mock()
        with patch.dict('sys.modules', uvicorn=uvicorn), patch('sys.argv', ['studio', *flags]), \
                patch.dict(os.environ, {'STUDIO_API_KEY': 'studio-key', 'OPENAI_API_KEY': 'other-key'}, clear=True), \
                patch.object(studio, 'create_app') as create:
            studio.main()
            self.assertNotIn('STUDIO_API_KEY', os.environ)
            self.assertEqual(os.environ['OPENAI_API_KEY'], 'other-key')
        settings = create.call_args.kwargs['apps']
        self.assertIsNone(create.call_args.args[0])
        self.assertEqual((settings.backend, settings.provider_url, settings.model, settings.api_key,
                          settings.max_jobs, settings.max_output_tokens),
                         ('compatible', API_URL, 'provider/model:tag', 'studio-key', 1, 42))
        self.assertNotIn('studio-key', repr(settings))
        uvicorn.run.assert_called_once()

    def test_invalid_cli_never_runs_server_or_uses_other_key(self):
        base = ['--apps', 'compatible', '--api-url', API_URL, '--model', 'model',
                '--max-jobs', '1', '--max-output-tokens', '42']
        cases = [(base, {}), (base[:2] + base[4:], {'STUDIO_API_KEY': 'dummy'})]
        for flag in ('--model', '--max-jobs', '--max-output-tokens'):
            idx = base.index(flag)
            cases.append((base[:idx] + base[idx + 2:], {'STUDIO_API_KEY': 'dummy'}))
        cases.append((['--apps', 'fixture', '--api-url', API_URL], {}))
        for flags, env in cases:
            with self.subTest(flags=flags), patch('sys.argv', ['studio', *flags]), \
                    patch.dict(os.environ, {'OPENAI_API_KEY': 'dummy', **env}, clear=True), \
                    patch('sys.stderr', new_callable=io.StringIO), self.assertRaises(SystemExit) as error:
                studio.main()
            self.assertEqual(error.exception.code, 2)
