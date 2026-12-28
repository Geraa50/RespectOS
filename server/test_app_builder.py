import json
import os
from pathlib import Path
from subprocess import CompletedProcess
import unittest
from unittest.mock import patch

import httpx
import wasmtime

from server import app_builder as builder
from tools.hype import unpack


SOURCE = '#include "respect.h"\nint32_t app_start(void){return 0;}\nint32_t app_event(uint32_t t,int32_t v){(void)t;(void)v;return 0;}\nvoid app_stop(void){}\n'
API_URL = 'https://provider.invalid/custom/chat/completions'
SDK_HEADER = '/* developer-2 SDK header fixture */\n'
MANIFEST = (b'{"id":"hello","name":"hello","version":"0.1.0","sdk_version":"0.3",'
            b'"runtime":"wasm32","entry":"app_start","permissions":[],"background":false,'
            b'"commands":[],"assets":[],"memory_limit_kib":64}')
WASM = wasmtime.wat2wasm('''(module (memory (export "memory") 1 1)
  (func (export "app_start") (result i32) i32.const 0)
  (func (export "app_event") (param i32 i32) (result i32) i32.const 0)
  (func (export "app_stop")))''')
DISPLAY_WASM = bytes(wasmtime.wat2wasm('''(module
  (import "respect" "os_clear" (func $clear (param i32) (result i32)))
  (import "respect" "os_present" (func $present (result i32)))
  (memory (export "memory") 1 1)
  (func (export "app_start") (result i32)
    (drop (call $clear (i32.const 0))) (call $present))
  (func (export "app_event") (param i32 i32) (result i32) i32.const 0)
  (func (export "app_stop")))'''))


class ProviderTests(unittest.TestCase):
    def request(self, payload, status=200, *, compatible=False, error=None):
        seen = []

        def handler(request):
            seen.append(request)
            headers = {'Location': 'https://redirect.invalid/'} if status == 302 else {}
            if isinstance(payload, bytes):
                return httpx.Response(status, content=payload, headers=headers)
            return httpx.Response(status, json=payload, headers=headers)

        client = httpx.Client

        def factory(**kwargs):
            self.assertFalse(kwargs['trust_env'])
            self.assertFalse(kwargs['follow_redirects'])
            self.assertNotIn('proxy', kwargs)
            return client(transport=httpx.MockTransport(handler), **kwargs)

        options = dict(api_key='test-secret', model='test-model', max_output_tokens=42)
        generate = builder.generate
        if compatible:
            generate = builder.generate_compatible
            options['api_url'] = API_URL
        result = None
        with patch.object(builder.httpx, 'Client', factory), patch.object(builder, '_header', return_value=SDK_HEADER):
            if error is None:
                result = generate('make app', **options)
            else:
                with self.assertRaisesRegex(builder.BuilderError, '^' + error + '$'):
                    generate('make app', **options)
        self.assertEqual(len(seen), 1)
        self.assertEqual(seen[0].method, 'POST')
        self.assertEqual(seen[0].headers['Authorization'], 'Bearer test-secret')
        self.assertEqual(str(seen[0].url), API_URL if compatible else builder.URL)
        instructions = builder.INSTRUCTIONS + SDK_HEADER
        expected = (dict(model='test-model', max_tokens=42, stream=False, messages=[
            dict(role='system', content=instructions), dict(role='user', content='make app')]) if compatible
            else dict(model='test-model', max_output_tokens=42, store=False, instructions=instructions,
                      input='make app'))
        self.assertEqual(json.loads(seen[0].content), expected)
        return result

    def test_success(self):
        self.assertEqual(self.request({'status': 'completed', 'output': [
            {'type': 'message', 'role': 'assistant', 'status': 'completed',
             'content': [{'type': 'output_text', 'text': SOURCE}]}]}), SOURCE.strip())

    def test_failures(self):
        for payload, status, code in [
            ({'status': 'incomplete'}, 200, 'PROVIDER_INCOMPLETE'),
            ({'status': 'completed', 'output': [{'type': 'message', 'role': 'assistant',
              'status': 'completed', 'content': [{'type': 'refusal', 'refusal': 'secret'}]}]}, 200, 'PROVIDER_REFUSAL'),
            ({'status': 'completed', 'output': []}, 200, 'PROVIDER_RESPONSE'),
            ({}, 302, 'PROVIDER_HTTP'),
        ]:
            with self.subTest(code=code):
                self.request(payload, status, error=code)

    @staticmethod
    def chat(finish='stop', **message):
        return {'choices': [{'finish_reason': finish, 'message': {'role': 'assistant', **message}}]}

    def test_chat_success(self):
        self.assertEqual(self.request(self.chat(content=SOURCE), compatible=True), SOURCE.strip())

    def test_chat_failures_do_not_retry_or_fallback(self):
        for payload, status, code in [
            (self.chat('length', content=SOURCE), 200, 'PROVIDER_INCOMPLETE'),
            (self.chat('content_filter'), 200, 'PROVIDER_REFUSAL'),
            (self.chat(refusal='secret', content=None), 200, 'PROVIDER_REFUSAL'),
            (self.chat('tool_calls', tool_calls=[{}]), 200, 'PROVIDER_RESPONSE'),
            (self.chat(content='```c\n' + SOURCE), 200, 'PROVIDER_RESPONSE'),
            (self.chat(content='x' * (builder.MAX_SOURCE + 1)), 200, 'PROVIDER_RESPONSE'),
            (b'x' * (builder.MAX_RESPONSE + 1), 200, 'PROVIDER_RESPONSE'),
            (b'not JSON', 200, 'PROVIDER_RESPONSE'),
            ({'status': 'completed', 'output': []}, 200, 'PROVIDER_RESPONSE'),
            ({}, 302, 'PROVIDER_HTTP'),
            ({'error': 'secret'}, 429, 'PROVIDER_HTTP'),
        ]:
            with self.subTest(code=code, status=status):
                self.request(payload, status, compatible=True, error=code)

    def test_invalid_urls_rejected_before_io(self):
        for url in (None, '', '/v1/chat/completions', 'https://provider.invalid',
                    'http://provider.invalid/chat', 'https://provider.invalid:99999/chat',
                    'https://user:pass@provider.invalid/chat', 'https://@provider.invalid/chat',
                    API_URL + '?token=secret', API_URL + '?', API_URL + '#x', API_URL + '\n',
                    'https://provider.invalid\\@another.invalid/chat'):
            with self.subTest(url=url), patch.object(builder.httpx, 'Client') as client:
                with self.assertRaisesRegex(builder.BuilderError, '^INVALID_INPUT$'):
                    builder.generate_compatible('make app', api_key='test-secret', model='test-model',
                                                max_output_tokens=42, api_url=url)
                client.assert_not_called()


class BuildTests(unittest.TestCase):
    def test_build(self):
        stages = []
        with patch.object(builder, '_compile', return_value=DISPLAY_WASM):
            wasm, hype = builder.build(SOURCE, 'hello', stages.append)
        self.assertEqual(stages, ['compiling', 'validating', 'packaging'])
        self.assertEqual(unpack(hype), (json.loads(MANIFEST), DISPLAY_WASM))
        self.assertEqual(hype[52:52 + len(MANIFEST)], MANIFEST)

    def test_compiler_passes_sdk_header_in_isolated_container(self):
        with patch.object(builder, '_header', return_value=SDK_HEADER), patch.object(
                builder.subprocess, 'run', return_value=CompletedProcess([], 0, stdout=bytes(WASM))) as run:
            self.assertEqual(builder._compile(SOURCE), WASM)
        command = run.call_args.args[0]
        self.assertIn('SDK_HEADER=' + SDK_HEADER, command)
        self.assertIn('--network=none', command)
        self.assertIn('--pull=never', command)
        self.assertIn('> /tmp/respect.h', command[-1])
        self.assertEqual(run.call_args.kwargs['input'], SOURCE.encode())

    def test_bad_ids(self):
        for app_id in ['calc', 'snake', 'probe', 'A', 'a-b', 'a' * 49, 'a\n']:
            with self.subTest(app_id=app_id), self.assertRaises(builder.BuilderError) as error:
                builder.build(SOURCE, app_id, lambda _: None)
            self.assertEqual(error.exception.code, 'INVALID_INPUT')

    def test_validation_failure_stops(self):
        stages = []
        with patch.object(builder, '_compile', return_value=bytes(WASM)):
            with self.assertRaises(builder.BuilderError) as error:
                builder.build(SOURCE, 'hello', stages.append)
        self.assertEqual(stages, ['compiling', 'validating'])
        self.assertEqual(str(error.exception), 'VALIDATION_FAILED')

    def test_package_limit_includes_header_and_manifest(self):
        # Fill the remaining package space with a Wasm custom section named x.
        size = 4096 - 52 - len(MANIFEST) - len(DISPLAY_WASM) - 3
        wasm = DISPLAY_WASM + bytes((0, (size & 127) | 128, size >> 7, 1, ord('x'))) + bytes(size - 2)
        with patch.object(builder, '_compile', return_value=wasm):
            self.assertEqual(len(builder.build(SOURCE, 'hello', lambda _: None)[1]), 4096)
            with self.assertRaisesRegex(builder.BuilderError, '^PACKAGE_TOO_LARGE$'):
                builder.build(SOURCE, 'a' * 48, lambda _: None)

    @unittest.skipUnless(os.environ.get('RESPECT_TEST_DOCKER') == '1', 'opt-in local Docker test')
    def test_real_docker(self):
        stages = []
        source = (Path(__file__).resolve().parents[1] / 'sdk/examples/counter.c').read_text()
        wasm, hype = builder.build(source, 'hello', stages.append)
        self.assertEqual(unpack(hype), (json.loads(MANIFEST), wasm))
        self.assertEqual(hype[52:52 + len(MANIFEST)], MANIFEST)
        self.assertEqual(stages, ['compiling', 'validating', 'packaging'])


if __name__ == '__main__':
    unittest.main()
