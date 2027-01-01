# SPDX-License-Identifier: MIT
"""Write one staged Linux player as an AppImage: one file, no installation, no unpacking.

An AppImage is a small loader followed by a squashfs image that the loader
mounts read-only. Saves, settings and logs are in the player's data folder
(standalone_bootstrap.h), so nothing has to be written beside the program.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from xml.sax.saxutils import quoteattr

from linux_dependencies import needed
from linux_package import HOST_LIBRARIES

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / 'external/recomp-platform-core/linux'))
from appimage import fetch

# A numbered release, never "continuous", which is rebuilt in place. It becomes
# part of every package: change it together with appimage/RUNTIME-NOTICES.txt.
RUNTIME = ('https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64',
           '2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d')
APP_RUN = '''#!/bin/sh
# The package is mounted read-only and only while this process lives, so the menu's
# host stays until the game has ended (PSPLLR_STAY). LD_LIBRARY_PATH is not touched:
# the programs name their own library folder, and the system's file dialog must not see it.
here=$(readlink -f -- "$0") || exit 1
export PSPLLR_STAY=1
exec "${here%/*}/app/@EXECUTABLE@" "$@"
'''


def is_elf(path):
    with Path(path).open('rb') as stream:
        return stream.read(4) == b'\x7fELF'


def contents(root):
    """{relative name: path} of a folder that holds plain files only."""
    result = {}
    for path in sorted(Path(root).rglob('*')):
        if path.is_symlink():
            raise ValueError('An AppImage stage holds no links: ' + str(path))
        if path.is_file():
            result[path.relative_to(root).as_posix()] = path
    return result


def check_libraries(files):
    """Every library that a packaged program names is packaged, or is one that every desktop has."""
    packaged = {Path(name).name for name in files if name.startswith('lib/')}
    missing = {f'{name} needs {library}' for name, path in files.items() if is_elf(path)
               for library in needed(path) if library not in packaged and not HOST_LIBRARIES.fullmatch(library)}
    extra = {library for library in packaged if HOST_LIBRARIES.fullmatch(library)}
    if missing or extra:
        raise ValueError('The Linux package would not run on another system: ' + '; '.join(
            sorted(missing) + ['packages the system library ' + name for name in sorted(extra)]))


def icon_png(icon):
    """The largest PNG picture inside a Windows icon, or None."""
    if icon[:4] != b'\0\0\1\0':
        return None
    best = None
    for index in range(struct.unpack_from('<H', icon, 4)[0]):
        width, size, offset = struct.unpack_from('<B7xII', icon, 6 + 16 * index)
        picture = icon[offset:offset + size]
        if picture[:8] == b'\x89PNG\r\n\x1a\n' and (best is None or (width or 256) > best[0]):
            best = (width or 256, picture)
    return best and best[1]


def cover_svg(cover):
    """The title's own cover, cropped to a square; the menu already shows the same picture."""
    import base64
    return ('<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="256" height="256" '
            'viewBox="0 0 256 256"><image width="256" height="256" preserveAspectRatio="xMidYMid slice" xlink:href='
            + quoteattr('data:image/jpeg;base64,' + base64.b64encode(cover).decode()) + '/></svg>\n').encode()


PLAIN_SVG = (b'<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 256 256">'
             b'<rect width="256" height="256" rx="48" fill="#1b2430"/>'
             b'<path d="M96 72l96 56-96 56z" fill="#e8edf2"/></svg>\n')


def picture(output, icon=None):
    """(suffix, bytes) of the program's picture: the title's icon, its cover, or a plain one."""
    png = icon_png(icon) if icon else None
    if png:
        return '.png', png
    cover = Path(output) / 'assets/img/boxart.jpg'
    return '.svg', cover_svg(cover.read_bytes()) if cover.is_file() else PLAIN_SVG


def desktop_entry(name, executable):
    if not name or any(ord(character) < 32 for character in name):
        raise ValueError('Invalid program name for a desktop entry')
    escaped = name.replace('\\', '\\\\')
    return ('[Desktop Entry]\nType=Application\n' f'Name={escaped}\nExec={executable}\nIcon={executable}\n'
            'Categories=Game;\nTerminal=false\n')


def lay_out(root, output, files, executable, name, icon=None):
    """The mounted tree: AppRun, the desktop entry and picture, and the player folder as app/."""
    if output / executable not in files or not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]{0,79}', executable):
        raise ValueError('Invalid or missing Linux package launcher: ' + executable)
    root = Path(root)
    for source in files:
        target = root / 'app' / source.relative_to(output)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
        target.chmod(0o755 if source.stat().st_mode & 0o111 and (is_elf(source) or source.read_bytes()[:2] == b'#!') else 0o644)
    notices = root / 'app/licenses/appimage/RUNTIME-NOTICES.txt'
    notices.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(HERE / 'appimage/RUNTIME-NOTICES.txt', notices)
    suffix, image = picture(output, icon)
    texts = {'AppRun': APP_RUN.replace('@EXECUTABLE@', executable).encode(),
             executable + '.desktop': desktop_entry(name, executable).encode(),
             executable + suffix: image, '.DirIcon': image}
    for entry, data in texts.items():
        (root / entry).write_bytes(data)
        (root / entry).chmod(0o755 if entry == 'AppRun' else 0o644)
    return root


def verify(archive, root, scratch):
    """Read the finished file back through its own loader: same names, bytes and programs."""
    subprocess.run([str(archive), '--appimage-extract'], cwd=scratch, check=True, stdout=subprocess.DEVNULL)
    expected, packed = contents(root), contents(Path(scratch) / 'squashfs-root')
    for name in sorted(expected.keys() | packed.keys()):
        if name not in expected or name not in packed:
            raise ValueError('The AppImage has another file list: ' + name)
        if (expected[name].read_bytes() != packed[name].read_bytes()
                or os.access(expected[name], os.X_OK) != os.access(packed[name], os.X_OK)):
            raise ValueError('The AppImage holds another file: ' + name)


def write(archive, output, files, executable, downloads, icon=None):
    """One checked player folder as an AppImage; returns its SHA-256."""
    archive, output, files = Path(archive).resolve(), Path(output), list(files)
    if archive.exists():
        raise ValueError('Refusing to overwrite an existing package: ' + str(archive))
    packer = shutil.which('mksquashfs')
    if not packer:
        raise ValueError('Install mksquashfs (squashfs-tools) to write an AppImage')
    named = {path.relative_to(output).as_posix(): path for path in files}
    check_libraries(named)
    descriptor = json.loads((output / 'title.json').read_text(encoding='utf-8'))
    url, digest = RUNTIME
    loader = fetch(Path(downloads) / digest[:16], (url.rsplit('/', 1)[1], url, digest))
    partial = archive.with_name(archive.name + '.part')
    archive.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='pspllr-appimage-') as scratch:
        root = lay_out(Path(scratch) / 'AppDir', output, files, executable, descriptor['title'], icon)
        image = Path(scratch) / 'image.squashfs'
        # Fixed owner and times: the same stage gives the same file.
        subprocess.run([packer, str(root), str(image), '-root-owned', '-noappend', '-no-progress', '-quiet', '-no-xattrs',
                        '-comp', 'zstd', '-Xcompression-level', '19', '-b', '256K', '-mkfs-time', '0', '-all-time', '0',
                        '-processors', str(min(4, os.cpu_count() or 1))], check=True,
                       env={key: value for key, value in os.environ.items() if key != 'SOURCE_DATE_EPOCH'})
        with partial.open('wb') as stream:
            for part in (loader, image):
                with part.open('rb') as source:
                    shutil.copyfileobj(source, stream, 1 << 20)
        partial.chmod(0o755)
        (Path(scratch) / 'read-back').mkdir()
        verify(partial, root, Path(scratch) / 'read-back')
    partial.replace(archive)
    with archive.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()
