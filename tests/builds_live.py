"""Opt-in PC smoke test: python -B -m tests.builds_live."""

from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


REPO = Path(__file__).resolve().parents[1]
ADD = 'Return the C expression a + b to add a and b.'
MULTIPLY = 'Return the C expression a * b to multiply a and b.'
SNAKE = 'Set the initial snake head X coordinate to 12.'
PROMPTS = tuple(text.encode() for text in (ADD, MULTIPLY, SNAKE))


class CheckFailed(Exception):
    pass


class StageFailed(Exception):
    pass


def require(condition, reason):
    if not condition:
        raise CheckFailed(reason)


@contextmanager
def quiet():
    # Native model code can write directly to stderr.
    with open(os.devnull, 'wb') as sink:
        for stream in (sys.stdout, sys.stderr):
            stream.flush()
        stdout, stderr = os.dup(1), os.dup(2)
        try:
            os.dup2(sink.fileno(), 1)
            os.dup2(sink.fileno(), 2)
            yield
        finally:
            for stream in (sys.stdout, sys.stderr):
                stream.flush()
            os.dup2(stdout, 1)
            os.dup2(stderr, 2)
            os.close(stdout)
            os.close(stderr)


@contextmanager
def stage(label):
    try:
        with quiet():
            yield
    except Exception as exc:
        status = getattr(exc, 'status_code', None)
        reason = (str(exc) if isinstance(exc, CheckFailed) else
                  f'API {status}' if isinstance(status, int) else type(exc).__name__)
        print(f'{label}: FAIL ({reason})', flush=True)
        raise StageFailed from None
    print(f'{label}: OK', flush=True)


def run_cli(root, *args):
    command = [sys.executable, '-B', '-m', 'tools.builds', '--root', str(root)]
    result = subprocess.run(command + list(map(str, args)), cwd=REPO,
                            capture_output=True, timeout=30)
    require(not any(prompt in result.stdout + result.stderr for prompt in PROMPTS),
            f'{args[0]} printed a request')
    require(result.returncode == 0, f'{args[0]} exited {result.returncode}')


def digest(data):
    return hashlib.sha256(data).hexdigest()


def verify_export(root, dest, meta, name, revision, request, model_hash, image):
    uid = meta['id']
    directory = root / uid
    source_name, package_name = f'{name}.c', f'{name}.hype'
    files = {key: (directory / key).read_bytes()
             for key in ('record.json', source_name, package_name, 'build.log')}
    record = json.loads(files['record.json'])
    require(record == meta, 'saved record differs from API response')
    require((record['schema'], record['app'], record['revision']) == (1, name, revision),
            'wrong schema, application or revision')
    require(record['request'] == request, 'saved request differs from API input')
    require(record['model_sha256'] == model_hash, 'wrong model digest')
    for key, filename in (('source_sha256', source_name), ('sha256', package_name),
                          ('log_sha256', 'build.log')):
        require(record[key] == digest(files[filename]), f'{filename} digest mismatch')
    require(b'app_start' in files[source_name], 'saved C source is incomplete')
    log = files['build.log']
    validation = ('calc package and examples passed' if name == 'calc'
                  else 'snake package and frames passed')
    require(record['compiler'] == 'zig 0.13.0' and log.decode().splitlines() == [
        'compiler: zig 0.13.0', f'flags: {record["flags"]}', f'image: {image}',
        'exit code: 0', f'validation: {validation}',
    ], 'incomplete compiler or validation log')
    require(not any(prompt in log for prompt in PROMPTS), 'build log contains a request')

    run_cli(root, 'verify', uid)
    run_cli(root, 'export', uid, dest)
    require({path.name for path in dest.iterdir()} == set(files) | {'SHA256SUMS'},
            'unexpected export contents')
    for filename, data in files.items():
        require((dest / filename).read_bytes() == data, f'{filename} export differs')
    sums = (dest / 'SHA256SUMS').read_text(encoding='ascii').splitlines()
    require(sorted(sums) == sorted(f'{digest(data)}  {key}' for key, data in files.items()),
            'SHA256SUMS mismatch')
    run_cli(root / 'unused', 'check', dest)
    return files[source_name]


def exercise(api, calculator, temp):
    root = temp / 'archive'
    original_root = api.ROOT
    api.ROOT = root
    try:
        with stage('calc +: API, verify/export/check'):
            addition = api.Operation(prompt=ADD, key='+', a=6, b=7, expected=13)
            first = api.create(addition)
            source = verify_export(root, temp / 'add', first, 'calc', 0,
                                   addition.model_dump(mode='json'), calculator.MODEL_HASH,
                                   calculator.IMAGE)
            require(b"case '+':" in source and b"case '*':" not in source,
                    'base source has wrong operations')

        with stage('calc * with parent: API, verify/export/check'):
            multiplication = api.Operation(prompt=MULTIPLY, parent=first['id'], key='*',
                                           a=8, b=9, expected=72)
            second = api.create(multiplication)
            updated = verify_export(root, temp / 'multiply', second, 'calc', 1,
                                    multiplication.model_dump(mode='json'), calculator.MODEL_HASH,
                                    calculator.IMAGE)
            require(second['operations'].get('+') == first['operations']['+'] and
                    second['samples'].get('+') == first['samples']['+'] and
                    b"case '+':" in updated and b"case '*':" in updated,
                    'child did not keep addition and add multiplication')

        with stage('snake: API, verify/export/check'):
            snake = api.Prompt(prompt=SNAKE)
            game = api.create_game(snake)
            game_source = verify_export(root, temp / 'snake', game, 'snake', 0,
                                        snake.model_dump(mode='json'), calculator.MODEL_HASH,
                                        calculator.IMAGE)
            require(game['start_x'] == 12 and game_source.startswith(b'#define START_X 12\n'),
                    'snake start coordinate does not match the request')
            require((root / first['id'] / 'calc.c').read_bytes() == source and
                    (root / second['id'] / 'calc.c').read_bytes() == updated,
                    'an earlier calculator source changed')
    finally:
        api.ROOT = original_root


def main():
    try:
        with stage('local dependencies and Docker image'):
            from server import api, calculator

            image = subprocess.run(['docker', 'image', 'inspect', calculator.IMAGE],
                                   capture_output=True, timeout=15)
            require(image.returncode == 0, 'Docker unavailable or pinned image absent locally')
        with stage('local model and checksum'):
            calculator.load_model()
        with stage('temporary archive outside repository'):
            base = Path('/tmp').resolve()
            require(not base.is_relative_to(REPO), 'temporary parent is inside checkout')
            temp = TemporaryDirectory(prefix='respect-builds-live-', dir=base)
        with temp as path:
            exercise(api, calculator, Path(path))
    except StageFailed:
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
