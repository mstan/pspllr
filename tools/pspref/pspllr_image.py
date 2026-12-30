# SPDX-License-Identifier: MIT
"""The plain ISO is the only disc image a PSPLLR title works on.

A compressed file (CSO, ZSO, CHD, or a ZIP with one disc image) is uncompressed once, into a folder of
the caller's. The original is only read. The copy gets its name after its size and SHA-256 match the
title, so a folder never holds a partial or a wrong image. A CHD is read by the small program pspllr-chd
(chd/pspllr_chd.c): every build makes it, packages carry it beside this file.

Developers: python pspllr_image.py SOURCE FOLDER --descriptor <game.toml or title.json>
"""
import argparse
from contextlib import contextmanager
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import zipfile
import zlib

EXTENSIONS = ('.iso', '.cso', '.zso', '.chd', '.zip')
CHUNK = 1024 * 1024
DISC_ID = 0x8373  # application field of the ISO 9660 volume descriptor: "ULJS-00266|..."
CONTAINERS = ((b'CISO', 'cso'), (b'ZISO', 'zso'), (b'MComprHD', 'chd'), (b'PK\3\4', 'zip'))
OTHERS = ((b'7z\xbc\xaf\x27\x1c', '7z archive'), (b'Rar!', 'RAR archive'), (b'DAX\0', 'DAX image'),
          (b'JISO', 'JSO image'), (b'\0PBP', 'PBP file'), (b'\x1f\x8b', 'GZ archive'))


class Refused(ValueError):
    """A reason written for the player."""


class Cancelled(Refused):
    pass


def kind(path):
    """'iso', 'cso', 'zso', 'chd' or 'zip', from the first bytes."""
    with open(path, 'rb') as stream:
        start = stream.read(16)
        for magic, name in CONTAINERS:
            if start.startswith(magic): return name
        for magic, name in OTHERS:
            if start.startswith(magic):
                raise Refused(f'This is a {name}, which is not supported. Extract it and choose the ISO that was inside.')
        stream.seek(0x8001)
        if stream.read(5) != b'CD001': raise Refused('This file is not a PSP disc image.')
    return 'iso'


def _member(archive):
    found = [entry for entry in archive.infolist() if not entry.is_dir() and Path(entry.filename).suffix.lower() in EXTENSIONS[:-1]]
    if not found: raise Refused('There is no disc image (ISO, CSO, ZSO or CHD) in this ZIP.')
    if len(found) > 1: raise Refused(f'This ZIP holds {len(found)} disc images. Extract it and choose the right one.')
    if found[0].flag_bits & 1: raise Refused('This ZIP needs a password. Extract it and choose the ISO that was inside.')
    return found[0]


@contextmanager
def _damaged(what):
    """One sentence for every way a file can be broken."""
    try: yield
    except Refused: raise
    except (zipfile.BadZipFile, NotImplementedError, EOFError, RuntimeError, ValueError, zlib.error) as error:
        raise Refused(f'This {what} file is damaged or of an unknown kind ({error}).') from error


def chd_reader():
    program = Path(os.environ.get('PSPLLR_CHD_READER') or Path(__file__).resolve().parent / ('pspllr-chd' + ('.exe' if os.name == 'nt' else '')))
    if not program.is_file(): raise Refused(f'The program that reads CHD images is missing: {program}')
    return program


@contextmanager
def _chd(path):
    with open(path, 'rb') as stream, tempfile.TemporaryFile() as errors:
        reader = subprocess.Popen([str(chd_reader())], stdin=stream, stdout=subprocess.PIPE, stderr=errors,
                                  creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
        def failed():
            errors.seek(0)
            return ValueError(errors.read(200).decode('utf-8', 'replace').strip() or f'the reader ended with {reader.returncode}')
        def chunks():
            while chunk := reader.stdout.read(CHUNK): yield chunk
            if reader.wait(): raise failed()
        try:
            size = reader.stdout.readline(32).strip()
            if not size.isdigit():
                reader.wait()
                raise failed()
            yield int(size), chunks()
        finally:
            reader.stdout.close(); reader.kill(); reader.wait()


@contextmanager
def _logical(path, name, scratch=None):
    """(size, chunks) of the disc image inside a container. Only a compressed image within a ZIP needs a scratch file."""
    if name == 'chd':
        with _damaged('CHD'), _chd(path) as image: yield image
        return
    if name != 'zip':
        from image_source import open_image
        with _damaged(name.upper()), open_image(path) as image: yield image.size, image.chunks()
        return
    with _damaged('ZIP'), zipfile.ZipFile(path) as archive:
        entry = _member(archive)
        with archive.open(entry) as stream:
            if Path(entry.filename).suffix.lower() == '.iso':
                yield entry.file_size, iter(lambda: stream.read(CHUNK), b'')
                return
            if scratch is None:
                yield None, iter(())
                return
            with tempfile.TemporaryDirectory(prefix='.unpacking-', dir=scratch) as folder:
                inner = Path(folder) / 'image'
                with inner.open('wb') as output: shutil.copyfileobj(stream, output, CHUNK)
                with _logical(inner, kind(inner)) as image: yield image


def number(value): return f'{value:,}'


def _expected(descriptor):
    return f"{descriptor['disc_id']} {descriptor['disc_version']}"


def _wrong(descriptor, what):
    return Refused(f'This is another release or a bad dump. Needed: {_expected(descriptor)}, {what}. Nothing was kept.')


def inspect(path, descriptor):
    """Quick look at a chosen file: its kind, or Refused. Reads the size and the disc's own id, not the whole image."""
    path = Path(path)
    name = kind(path)
    with _logical(path, name) as (size, chunks):
        if size is None: return name
        if size != descriptor['input']['byte_size']:
            raise _wrong(descriptor, f"{number(descriptor['input']['byte_size'])} bytes; this image has {number(size)}")
        start = b''
        for chunk in chunks:
            start += chunk
            if len(start) >= DISC_ID + 16: break
    if start[0x8001:0x8006] != b'CD001': raise Refused('This file is not a PSP disc image.')
    own = start[DISC_ID:DISC_ID + 16].split(b'|')[0].replace(b'-', b'').decode('ascii', 'replace').strip(' \0')
    if own and own != descriptor['disc_id']: raise _wrong(descriptor, f'this is {own[:15]}')
    return name


def copy_path(folder, descriptor): return Path(folder) / (descriptor['disc_id'] + '.iso')


def digest(path):
    with open(path, 'rb') as stream: return hashlib.file_digest(stream, 'sha256').hexdigest()


def matches(path, descriptor):
    path, expected = Path(path), descriptor['input']
    return path.is_file() and path.stat().st_size == expected['byte_size'] and digest(path) == expected['sha256']


def make_plain(source, folder, descriptor, report=lambda done, total: True):
    """The plain ISO of a compressed file, as FOLDER/<disc id>.iso. report returns false to cancel."""
    source, folder, expected = Path(source), Path(folder), descriptor['input']
    name, target, size = inspect(source, descriptor), copy_path(folder, descriptor), expected['byte_size']
    if name == 'iso': raise ValueError('The image is plain already')
    folder.mkdir(parents=True, exist_ok=True)
    if matches(target, descriptor): return target
    for left in (*folder.glob('.*.part'), *folder.glob('.unpacking-*')):  # from a run that was killed or lost its power
        if time.time() - left.stat().st_mtime > 3600: shutil.rmtree(left, ignore_errors=True) if left.is_dir() else left.unlink(missing_ok=True)
    needed, free = size + 16 * CHUNK, shutil.disk_usage(folder).free
    if free < needed:
        raise Refused(f'Not enough space for the uncompressed disc: {needed / 1e9:.1f} GB needed, {free / 1e9:.1f} GB free in {folder}')
    handle, temporary = tempfile.mkstemp(prefix='.' + target.name + '-', suffix='.part', dir=folder)
    try:
        state, done = hashlib.sha256(), 0
        with os.fdopen(handle, 'wb') as output, _logical(source, name, folder) as (total, chunks):
            if total not in (None, size): raise _wrong(descriptor, f'{number(size)} bytes; this image has {number(total)}')
            for chunk in chunks:
                done += len(chunk)
                if done > size: raise _wrong(descriptor, f'{number(size)} bytes; this image has more')
                if not report(done, size): raise Cancelled('Cancelled. Nothing was kept.')
                state.update(chunk); output.write(chunk)
            output.flush(); os.fsync(output.fileno())
        if done != size: raise _wrong(descriptor, f'{number(size)} bytes; this image ends after {number(done)}')
        if state.hexdigest() != expected['sha256']:
            raise _wrong(descriptor, f"SHA-256 {expected['sha256'][:16]}...; this image has {state.hexdigest()[:16]}...")
        os.replace(temporary, target)
    except OSError as error:
        raise Refused(f'Could not uncompress the disc: {error.strerror or error} ({folder})') from error
    finally:
        Path(temporary).unlink(missing_ok=True)
    return target


def plain_image(source, folder, descriptor, report=lambda done, total: True):
    """What a build or a session works on: the given file if it is plain, else its uncompressed copy."""
    if descriptor['input']['format'] != 'iso' or kind(source) == 'iso': return Path(source)
    return make_plain(source, folder, descriptor, report)


def main():
    from pspllr_title import load
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('source', type=Path); parser.add_argument('folder', type=Path)
    parser.add_argument('--descriptor', type=Path, required=True)
    args = parser.parse_args()
    try: print(plain_image(args.source, args.folder, load(args.descriptor)))
    except Refused as error: raise SystemExit(str(error))


if __name__ == '__main__': main()
