# SPDX-License-Identifier: MIT
"""Remember admitted original images across PSP titles and player profiles."""
import json
import os
from pathlib import Path
import tempfile
import warnings


def library_path():
    override = os.environ.get('PSPLLR_INPUT_LIBRARY')
    if override:
        path = Path(override)
    elif os.name == 'nt':
        path = Path(os.environ['LOCALAPPDATA']) / 'pspllr/library/images.json'
    else:
        base = Path(os.environ.get('XDG_DATA_HOME') or str(Path.home() / '.local/share'))
        if not base.is_absolute():
            raise ValueError('The image library needs an absolute data path')
        # Resolve aliased OS data roots before checking our private namespace.
        path = base.resolve() / 'pspllr/library/images.json'
    if not path.is_absolute():
        raise ValueError('The image library needs an absolute data path')
    for part in (path, *path.parents):
        if part.is_symlink() or (part.exists() and getattr(part.lstat(), 'st_file_attributes', 0) & 0x400):
            raise ValueError('Linked image library path')
    if path.exists() and (not path.is_file() or path.stat().st_nlink != 1):
        raise ValueError('Invalid image library file')
    return path


def read_library(path):
    if not path.exists():
        return {}, {}
    if path.stat().st_size > 1024 * 1024:
        raise ValueError('Oversized image library')
    value = json.loads(path.read_text(encoding='utf-8'))
    if not isinstance(value, dict) or value.get('schema') != 'pspllr.image-library.v1':
        raise ValueError('Unsupported image library')
    images, files = value.get('images'), value.get('files', {})
    if not isinstance(images, dict) or len(images) > 4096 or not isinstance(files, dict):
        raise ValueError('Invalid image library entries')
    return images, files


def _file(path):
    info = os.stat(path)
    return dict(path=str(path), size=info.st_size, mtime_ns=info.st_mtime_ns, id=f'{info.st_dev:x}-{info.st_ino:x}')


def unchanged_image(image, descriptor):
    """The record of an admitted image if it is still the file that was hashed, else None."""
    try:
        record = read_library(library_path())[1].get(descriptor['input']['sha256'])
        if record and record == _file(Path(image).resolve(strict=True)): return record
    except (OSError, ValueError, RuntimeError, KeyError):
        pass
    return None


def recalled_image(descriptor):
    """Return a picker prefill; normal exact image admission still runs on Play."""
    try:
        value = read_library(library_path())[0].get(descriptor['input']['sha256'])
        if isinstance(value, str) and len(value) <= 32768:
            path = Path(value)
            if path.is_absolute() and path.is_file() and path.stat().st_size == descriptor['input']['byte_size']:
                return str(path)
    except (OSError, ValueError, RuntimeError, KeyError) as error:
        warnings.warn('Could not read the saved image library: ' + str(error))
    return ''


def remember_image(image, descriptor):
    """Record only after the launcher's original-image admission succeeds."""
    try:
        path = library_path()
        images, files = read_library(path)
        images[descriptor['input']['sha256']] = str(image)
        # Older builds read only 'images'. 'files' spares the next start a second hash.
        files[descriptor['input']['sha256']] = _file(Path(image).resolve(strict=True))
        if len(images) > 4096:
            raise ValueError('The image library is full')
        path.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(mode='w', encoding='utf-8', dir=path.parent,
                                         prefix='images-', suffix='.tmp', delete=False) as output:
            json.dump(dict(schema='pspllr.image-library.v1', images=images, files=files), output, indent=2)
            output.write('\n')
            atomic = output.name
        os.replace(atomic, path)
    except (OSError, ValueError, RuntimeError, KeyError) as error:
        # A read-only or damaged preference folder must not prevent playing.
        warnings.warn('Could not remember the selected image: ' + str(error))
