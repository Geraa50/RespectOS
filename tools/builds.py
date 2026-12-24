"""Inspect and export local RespectOS builds without running them."""

import argparse
from contextlib import contextmanager, suppress
from hashlib import sha256
import json
import os
from pathlib import Path
import stat
import sys
from uuid import UUID


ROOT = Path.home() / '.local/state/respectos'
DIR = os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW
SDKS = {'calc': '0.1', 'snake': '0.2'}
RECORD, LOG, SUMS = 'record.json', 'build.log', 'SHA256SUMS'
HYPE_LIMIT, FILE_LIMIT = 4096, 1024 * 1024


class Invalid(ValueError):
    pass


@contextmanager
def directory(path):
    # Pin each directory and reject symlinks in every path component.
    fd = os.open(path.anchor or '.', DIR)
    try:
        for part in path.parts[bool(path.anchor):]:
            child = os.open(part, DIR, dir_fd=fd)
            os.close(fd)
            fd = child
        yield fd
    finally:
        os.close(fd)


def read(fd, name):
    limit = HYPE_LIMIT if name.endswith('.hype') else FILE_LIMIT
    flags = os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK
    with os.fdopen(os.open(name, flags, dir_fd=fd), 'rb') as stream:
        info = os.fstat(stream.fileno())
        if not stat.S_ISREG(info.st_mode):
            raise Invalid('expected a regular file')
        if info.st_size > limit:
            raise Invalid(f'{name} exceeds {limit} bytes')
        data = stream.read(limit + 1)
        if len(data) > limit:
            raise Invalid(f'{name} exceeds {limit} bytes')
        return data


def digest(data):
    return sha256(data).hexdigest()


def checksums(files):
    return ''.join(f'{digest(data)}  {name}\n' for name, data in sorted(files.items())).encode('ascii')


def snapshot(fd, uid=None, exported=False):
    from . import hype

    files = {RECORD: read(fd, RECORD)}
    try:
        meta = json.loads(files[RECORD].decode('utf-8'), object_pairs_hook=hype.unique)
        build_id = meta['id']
        app, revision, sdk = (meta[key] for key in ('app', 'revision', 'sdk'))
        if (build_id != str(UUID(build_id)) or (uid is not None and build_id != uid)
                or app not in SDKS or sdk != SDKS[app]
                or type(revision) is not int or not 0 <= revision <= (9 if app == 'calc' else 0)):
            raise ValueError
    except (ValueError, TypeError, KeyError, AttributeError, RecursionError):
        raise Invalid('invalid build record') from None

    legacy = 'schema' not in meta
    if legacy and meta.keys() & {'source_sha256', 'log_sha256'}:
        raise Invalid('missing schema for source/log checksums')
    if not legacy and (type(meta['schema']) is not int or meta['schema'] != 1):
        raise Invalid('unsupported record schema')

    source, package = f'{app}.c', f'{app}.hype'
    files[package] = read(fd, package)
    files[source] = read(fd, source)
    try:
        files[LOG] = read(fd, LOG)
    except FileNotFoundError:
        if not legacy:
            raise Invalid('missing build log') from None

    if exported:
        if set(os.listdir(fd)) != files.keys() | {SUMS}:
            raise Invalid('unexpected export contents')
        if sorted(read(fd, SUMS).splitlines()) != sorted(checksums(files).splitlines()):
            raise Invalid('SHA256SUMS mismatch')

    package_hash = digest(files[package])
    if meta.get('sha256') != package_hash:
        raise Invalid('HYPE checksum mismatch')
    if not legacy:
        for key, name in [('source_sha256', source), ('log_sha256', LOG)]:
            if meta.get(key) != digest(files[name]):
                raise Invalid(f'{key} mismatch')
    try:
        manifest, _ = hype.unpack(files[package])
    except (ValueError, TypeError, RecursionError, hype.w.WasmtimeError):
        raise Invalid('invalid HYPE package') from None
    if (manifest['id'], manifest['version'], manifest['sdk_version']) != (app, f'0.1.{revision}', sdk):
        raise Invalid('HYPE does not match build record')
    status = 'legacy (no source/log guarantees)' if legacy else 'schema=1'
    return files, f'{build_id} {app} revision={revision} sdk={sdk} {status} sha256={package_hash}'


def export(dest, files):
    entries = dict(files, SHA256SUMS=checksums(files))
    with directory(dest.parent) as parent:
        os.mkdir(dest.name, 0o700, dir_fd=parent)
        try:
            fd = os.open(dest.name, DIR, dir_fd=parent)
            created = []
            try:
                for name, data in entries.items():
                    flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW
                    output = os.open(name, flags, 0o600, dir_fd=fd)
                    created.append(name)
                    with os.fdopen(output, 'wb') as stream:
                        stream.write(data)
            except OSError:
                for name in created:
                    with suppress(OSError):
                        os.unlink(name, dir_fd=fd)
                raise
            finally:
                os.close(fd)
        except OSError:
            with suppress(OSError):
                os.rmdir(dest.name, dir_fd=parent)
            raise


def canonical(text):
    try:
        return str(UUID(text))
    except ValueError:
        raise Invalid('invalid build UUID') from None


def local_snapshot(root, uid):
    fd = os.open(uid, DIR, dir_fd=root)
    try:
        return snapshot(fd, uid)
    finally:
        os.close(fd)


def list_builds(root):
    failed = False
    for name in sorted(os.listdir(root)):
        try:
            uid = canonical(name)
        except Invalid:
            continue
        if name != uid:
            continue
        try:
            _, summary = local_snapshot(root, uid)
        except (Invalid, OSError) as exc:
            reason = str(exc) if isinstance(exc, Invalid) else 'cannot safely access build files'
            print(f'builds: {uid}: {reason}', file=sys.stderr)
            failed = True
        else:
            print(summary)
    return int(failed)


class Parser(argparse.ArgumentParser):
    def error(self, message):
        self.exit(2, 'builds: invalid arguments; use --help\n')


def main(argv=None):
    parser = Parser(prog='python -m tools.builds', description=__doc__)
    parser.add_argument('--root', type=Path, default=ROOT, help='local build store (default: ~/.local/state/respectos)')
    commands = parser.add_subparsers(dest='command', required=True)
    commands.add_parser('list', help='list and verify local builds')
    commands.add_parser('verify', help='verify one local build').add_argument('uuid')
    output = commands.add_parser('export', help='copy a verified build to a new private directory')
    output.add_argument('uuid')
    output.add_argument('dest', type=Path)
    commands.add_parser('check', help='verify an exported build and its SHA256SUMS').add_argument('dest', type=Path)
    args = parser.parse_args(argv)
    try:
        if args.command == 'check':
            with directory(args.dest) as fd:
                _, summary = snapshot(fd, exported=True)
        elif args.command == 'list':
            with directory(args.root) as root:
                return list_builds(root)
        else:
            uid = canonical(args.uuid)
            with directory(args.root) as root:
                files, summary = local_snapshot(root, uid)
            if args.command == 'export':
                export(args.dest, files)
        print(summary)
        return 0
    except Invalid as exc:
        message = str(exc)
    except ImportError:
        message = 'HYPE validation requires wasmtime'
    except FileExistsError:
        message = 'destination already exists'
    except FileNotFoundError:
        message = 'required directory or file not found'
    except (OSError, ValueError):
        message = 'cannot safely access build files'
    print(f'builds: {message}', file=sys.stderr)
    return 1


if __name__ == '__main__':
    sys.exit(main())
