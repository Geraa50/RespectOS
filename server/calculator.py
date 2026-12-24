from functools import lru_cache
import hashlib
import os
from pathlib import Path
import re
import subprocess

import ziglang
import wasmtime as w
from tools.hype import pack


MODEL = 'qwen2.5-coder-0.5b-instruct-q4_k_m.gguf'
REV = 'ebb2015119c907b064c512bf053e945850b5875f'
MODEL_HASH = '1d9614638d18024d0fbb36575a15f1302a3adf044df10345688ec4f6e1c4ff32'
IMAGE = 'busybox@sha256:5b0da975d434fb4475a57a353c505122dffbe8b066b7414a3a4391e20bc41028'
MANIFEST = Path(__file__).resolve().parents[1] / 'sdk/examples/calc.json'


@lru_cache(maxsize=1)
def load_model():
    from llama_cpp import Llama
    path = Path(os.getenv('RESPECT_MODEL', Path.home() / '.cache/huggingface/hub' /
                'models--Qwen--Qwen2.5-Coder-0.5B-Instruct-GGUF/snapshots' / REV / MODEL))
    with path.open('rb') as f:
        if hashlib.file_digest(f, 'sha256').hexdigest() != MODEL_HASH:
            raise ValueError('model checksum')
    return Llama(model_path=str(path), n_ctx=1024, n_threads=4, verbose=False)


def generate(prompt):
    from llama_cpp import LlamaGrammar
    grammar = LlamaGrammar.from_string('''root ::= operand " " op " " operand
operand ::= "a" | "b"
op ::= "+" | "-" | "*" | "/" | "%" | "^" | "&" | "|"''', verbose=False)
    reply = load_model().create_chat_completion(messages=[
        {'role': 'system', 'content': 'Write only the requested C expression using int a and int b.'},
        {'role': 'user', 'content': prompt}], grammar=grammar, max_tokens=16, temperature=0)
    expr = reply['choices'][0]['message']['content']
    if not re.fullmatch(r'[ab] [+/*%&^|\-] [ab]', expr):
        raise ValueError('invalid model response')
    return expr, reply.get('usage')


def source(operations):
    cases = []
    for key, expr in operations.items():
        if not re.fullmatch(r'[+/*%&^|\-]', key) or not re.fullmatch(r'[ab] [+/*%&^|\-] [ab]', expr):
            raise ValueError('invalid expression')
        guard = f'if (!{expr[-1]}) return error; ' if expr[2] in '/%' else ''
        cases.append(f"    case '{key}': {guard}return {expr};")
    return '''int app_start(void) { return 0; }
void app_stop(void) {}
int app_event(unsigned type, int value) {
    const int error = -2147483647 - 1;
    int a = value >> 16, b = (short)value;
    switch (type) {
''' + '\n'.join(cases) + '''
    default: return error;
    }
}
'''


def compile_c(text):
    flags = ('-target wasm32-freestanding -Oz -nostdlib -Wall -Werror '
             '-Wl,--no-entry,--export=app_start,--export=app_event,--export=app_stop,'
             '--max-memory=0x10000,-z,stack-size=8192')
    command = ['docker', 'run', '--rm', '-i', '--pull=never', '--network=none', '--read-only',
               '--cap-drop=ALL', '--security-opt=no-new-privileges', '--user=65534:65534',
               '--memory=512m', '--cpus=2', '--pids-limit=64', '--ulimit', 'cpu=20:25',
               '--tmpfs', '/tmp:rw,noexec,nosuid,size=128m,mode=1777', '-w', '/tmp',
               '-e', 'HOME=/tmp', '-v', ziglang.__path__[0] + ':/zig:ro', IMAGE,
               'sh', '-ec', f'printf "RESPECTOS_ZIG_VERSION=%s\\n" "$(/zig/zig version)" >&2; '
               f'cat > app.c; /zig/zig cc {flags} app.c -o app.wasm; cat app.wasm']
    run = subprocess.run(command, input=text.encode(), capture_output=True, timeout=40)
    if run.returncode:
        raise RuntimeError('isolated compiler failed: ' + run.stderr[:512].decode(errors='replace'))
    marker = b'RESPECTOS_ZIG_VERSION='
    versions = [line[len(marker):] for line in run.stderr.splitlines() if line.startswith(marker)]
    if len(versions) != 1 or not re.fullmatch(rb'[0-9]+\.[0-9]+\.[0-9]+', versions[0]):
        raise RuntimeError('invalid compiler version')
    version = versions[0].decode('ascii')
    log = f'compiler: zig {version}\nflags: {flags}\nimage: {IMAGE}\nexit code: {run.returncode}\n'
    return run.stdout, flags, log


def build(operations, version, examples):
    text = source(operations)
    code, flags, log = compile_c(text)
    raw = MANIFEST.read_bytes().replace(b'0.1.0', version.encode())
    blob = pack(raw, code)
    if len(blob) > 4096:
        raise ValueError('package too large')
    store = w.Store()
    exports = w.Instance(store, w.Module(store.engine, code), []).exports(store)
    if exports['app_start'](store):
        raise ValueError('start failed')
    for op, a, b, answer in [('+', 6, 7, 13), *examples]:
        if exports['app_event'](store, ord(op), (a << 16) | (b & 65535)) != answer:
            raise ValueError('generated expression failed example')
    exports['app_stop'](store)
    return text, blob, flags, log + 'validation: calc package and examples passed\n'
