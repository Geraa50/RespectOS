"""S03 provider and isolated compiler adapters."""
import json
import re
import secrets
import subprocess
from pathlib import Path
from typing import Callable
from urllib.parse import urlsplit

import httpx
import ziglang
from tools.hype import pack, studio_manifest, unpack


class BuilderError(Exception):
    def __init__(self, code: str):
        self.code = code
        super().__init__(code)


URL = 'https://api.openai.com/v1/responses'
SDK_VERSION = '0.3'
SDK = Path(__file__).resolve().parents[1] / 'sdk'
IMAGE = 'busybox@sha256:5b0da975d434fb4475a57a353c505122dffbe8b066b7414a3a4391e20bc41028'
MAX_SOURCE = 128 * 1024
MAX_RESPONSE = 512 * 1024
MAX_PACKAGE = 4096
HYPE_PREFIX_SIZE = 52  # HYPE 1.0 header and checksum
INSTRUCTIONS = (
    'Return only the complete C source code, not a template, JSON or markdown. '
    'Include "respect.h" (Studio SDK 0.3) and implement app_start, app_event and app_stop. '
    'In app_start draw with os_clear(rgb565), optionally os_text and os_number, then call os_present. '
    'Rows are 0..7. os_text takes 1..24 bytes of printable ASCII (32..126) from linear memory '
    '(length excludes the terminator); os_number takes a signed int32_t. Display calls return 0 '
    'on success and trap on invalid arguments. app_start and app_event return 0. '
    'Event type 1 carries an ASCII key (e.g. +, -, r). Ignore unsupported keys; q exits in the '
    'shell and is not delivered to the app. No main, libc, WASI, files, network, assembly or '
    'other imports. Memory 64 KiB, stack 8192 bytes, small binary (< 3700 bytes). SDK header:\n'
)


def _header() -> str:
    try:
        return (SDK / 'studio.h').read_bytes().decode('utf-8')
    except (OSError, UnicodeError):
        raise BuilderError('SDK_UNAVAILABLE') from None


def valid_api_url(url: str | None) -> bool:
    if (not isinstance(url, str) or not re.fullmatch(r'[!-~]+', url)
            or any(c in url for c in '?#\\')):
        return False
    try:
        parts = urlsplit(url)
        return bool(parts.scheme == 'https' and parts.hostname and '@' not in parts.netloc
                    and parts.path not in ('', '/') and not parts.netloc.endswith(':')
                    and (parts.port is None or parts.port > 0) and httpx.URL(url).host)
    except (ValueError, httpx.InvalidURL):
        return False


def generate(prompt: str, *, api_key: str, model: str, max_output_tokens: int) -> str:
    return _generate(prompt, api_key, model, max_output_tokens, URL, compatible=False)


def generate_compatible(prompt: str, *, api_key: str, model: str, max_output_tokens: int,
                        api_url: str) -> str:
    if not valid_api_url(api_url):
        raise BuilderError('INVALID_INPUT')
    return _generate(prompt, api_key, model, max_output_tokens, api_url, compatible=True)


def _generate(prompt, api_key, model, max_output_tokens, url, *, compatible):
    if (not isinstance(prompt, str) or not prompt or len(prompt.encode('utf-8', 'replace')) > MAX_SOURCE
            or not isinstance(api_key, str) or not api_key or not isinstance(model, str) or not model
            or type(max_output_tokens) is not int or not 1 <= max_output_tokens <= 65536):
        raise BuilderError('INVALID_INPUT')
    instructions = INSTRUCTIONS + _header()
    if compatible:
        payload = dict(model=model, max_tokens=max_output_tokens, stream=False, messages=[
            dict(role='system', content=instructions), dict(role='user', content=prompt)])
    else:
        payload = dict(model=model, store=False, max_output_tokens=max_output_tokens,
                       instructions=instructions, input=prompt)
    try:
        with httpx.Client(trust_env=False, follow_redirects=False,
                          timeout=httpx.Timeout(60.0, connect=10.0)) as client:
            with client.stream('POST', url, headers={'Authorization': 'Bearer ' + api_key},
                               json=payload) as response:
                if response.status_code != 200:
                    raise BuilderError('PROVIDER_HTTP')
                data = bytearray()
                for chunk in response.iter_bytes():
                    data.extend(chunk)
                    if len(data) > MAX_RESPONSE:
                        raise BuilderError('PROVIDER_RESPONSE')
        try:
            obj = json.loads(data)
        except (ValueError, RecursionError):
            raise BuilderError('PROVIDER_RESPONSE') from None
        if not isinstance(obj, dict):
            raise BuilderError('PROVIDER_RESPONSE')
        source = (_chat_source(obj) if compatible else _responses_source(obj)).strip()
        try:
            source_size = len(source.encode('utf-8'))
        except UnicodeError:
            raise BuilderError('PROVIDER_RESPONSE') from None
        if not source or source.startswith('```') or '\x00' in source or source_size > MAX_SOURCE:
            raise BuilderError('PROVIDER_RESPONSE')
        return source
    except BuilderError:
        raise
    except Exception:
        raise BuilderError('PROVIDER_ERROR') from None


def _responses_source(obj):
    if obj.get('status') == 'incomplete':
        raise BuilderError('PROVIDER_INCOMPLETE')
    if obj.get('status') != 'completed' or not isinstance(obj.get('output'), list):
        raise BuilderError('PROVIDER_RESPONSE')
    parts = []
    for item in obj['output']:
        if not isinstance(item, dict):
            raise BuilderError('PROVIDER_RESPONSE')
        if item.get('type') != 'message':
            continue
        if (item.get('role') != 'assistant' or item.get('status') != 'completed'
                or not isinstance(item.get('content'), list)):
            raise BuilderError('PROVIDER_RESPONSE')
        for content in item['content']:
            if not isinstance(content, dict):
                raise BuilderError('PROVIDER_RESPONSE')
            if content.get('type') == 'refusal':
                raise BuilderError('PROVIDER_REFUSAL')
            if content.get('type') != 'output_text' or not isinstance(content.get('text'), str):
                raise BuilderError('PROVIDER_RESPONSE')
            parts.append(content['text'])
    return ''.join(parts)


def _chat_source(obj):
    choices = obj.get('choices')
    if not isinstance(choices, list) or len(choices) != 1 or not isinstance(choices[0], dict):
        raise BuilderError('PROVIDER_RESPONSE')
    choice = choices[0]
    finish = choice.get('finish_reason')
    if finish == 'length':
        raise BuilderError('PROVIDER_INCOMPLETE')
    message = choice.get('message')
    if finish == 'content_filter' or (isinstance(message, dict) and message.get('refusal')):
        raise BuilderError('PROVIDER_REFUSAL')
    if (finish != 'stop' or not isinstance(message, dict) or message.get('role') != 'assistant'
            or message.get('tool_calls') or message.get('function_call')
            or not isinstance(message.get('content'), str)):
        raise BuilderError('PROVIDER_RESPONSE')
    return message['content']


def _compile(source: str) -> bytes:
    name = 'respect-s03-' + secrets.token_hex(16)
    flags = ('-target wasm32-freestanding -Oz -nostdlib -Wall -Werror -I/tmp '
             '-Wl,--no-entry,--export=app_start,--export=app_event,--export=app_stop,'
             '--max-memory=0x10000,-z,stack-size=8192')
    script = ("cat > /tmp/app.c; "
              "printf '%s' \"$SDK_HEADER\" > /tmp/respect.h; "
              f'/zig/zig cc {flags} /tmp/app.c -o /tmp/app.wasm; '
              '[ "$(wc -c < /tmp/app.wasm)" -le 262144 ]; cat /tmp/app.wasm')
    command = ['docker', 'run', '--name', name, '--rm', '-i', '--pull=never',
               '--network=none', '--read-only', '--cap-drop=ALL',
               '--security-opt=no-new-privileges', '--user=65534:65534',
               '--memory=512m', '--cpus=2', '--pids-limit=64', '--ulimit', 'cpu=20:25',
               '--tmpfs', '/tmp:rw,noexec,nosuid,nodev,size=128m,mode=1777',
               '-w', '/tmp', '-e', 'HOME=/tmp', '-e', 'SDK_HEADER=' + _header(),
               '-v', ziglang.__path__[0] + ':/zig:ro', IMAGE, 'sh', '-ec', script]
    try:
        run = subprocess.run(command, input=source.encode(), stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL, timeout=40, check=False)
        if run.returncode or not 0 < len(run.stdout) <= 262144:
            raise BuilderError('COMPILE_FAILED')
        return run.stdout
    except subprocess.TimeoutExpired:
        try:
            subprocess.run(['docker', 'rm', '-f', name], stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, timeout=10, check=False)
        except Exception:
            pass
        raise BuilderError('COMPILE_TIMEOUT') from None
    except BuilderError:
        raise
    except Exception:
        raise BuilderError('COMPILE_FAILED') from None


def build(source: str, app_id: str, stage: Callable[[str], None]) -> tuple[bytes, bytes]:
    if (not isinstance(source, str) or not source or len(source.encode('utf-8', 'replace')) > MAX_SOURCE
            or not isinstance(app_id, str) or not re.fullmatch(r'[a-z][a-z0-9_]{0,47}', app_id)
            or app_id in {'calc', 'snake', 'probe'} or not callable(stage)):
        raise BuilderError('INVALID_INPUT')
    try:
        stage('compiling')
        wasm = _compile(source)
        stage('validating')
        from .app_validation import validate
        try:
            validate(wasm)
        except ValueError:
            raise BuilderError('VALIDATION_FAILED') from None
        stage('packaging')
        raw = studio_manifest(app_id)
        if HYPE_PREFIX_SIZE + len(raw) + len(wasm) > MAX_PACKAGE:
            raise BuilderError('PACKAGE_TOO_LARGE')
        try:
            blob = pack(raw, wasm)
        except ValueError:
            raise BuilderError('PACKAGE_INVALID') from None
        if len(blob) > MAX_PACKAGE:
            raise BuilderError('PACKAGE_TOO_LARGE')
        try:
            meta, checked = unpack(blob)
        except ValueError:
            raise BuilderError('PACKAGE_INVALID') from None
        if meta != json.loads(raw) or checked != wasm:
            raise BuilderError('PACKAGE_INVALID')
        return wasm, blob
    except BuilderError:
        raise
    except Exception:
        raise BuilderError('BUILD_FAILED') from None
