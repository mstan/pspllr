# SPDX-License-Identifier: MIT
"""Emit the admitted Windows corresponding-source build script."""
import argparse
import hashlib
import os
from pathlib import Path
import stat
import tempfile

TEMPLATE = Path(__file__).with_name('source_package') / 'Build.cmd'
SCRIPT_SHA256 = '9d7881829a75f2c151c9e6812fabd7f3df6302ffec5d6ce36f3a0ac1b0e09bb9'


def emit_build_script(output):
    output = Path(output).absolute()
    payload = TEMPLATE.read_bytes()
    if hashlib.sha256(payload).hexdigest() != SCRIPT_SHA256:
        raise ValueError('Corresponding-source build template differs from its admitted version')
    for path in (output, *output.parents):
        if path.is_symlink() or (path.exists() and getattr(path.lstat(), 'st_file_attributes', 0) & getattr(stat, 'FILE_ATTRIBUTE_REPARSE_POINT', 0x400)):
            raise ValueError('Linked source-build destination')
    if output.exists():
        if output.read_bytes() != payload:
            raise FileExistsError('Existing source-build script differs; preserve that kit')
        return output
    output.parent.mkdir(parents=True, exist_ok=True)
    fd, temporary = tempfile.mkstemp(prefix='.pspllr-build-', dir=output.parent)
    pending = Path(temporary)
    try:
        with os.fdopen(fd, 'wb') as stream:
            stream.write(payload)
        if os.name == 'nt':
            os.rename(pending, output)  # Native Windows rename never replaces.
        else:
            os.link(pending, output)  # Atomic, no replacement on POSIX too.
        return output
    finally:
        if pending.exists():
            pending.unlink()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, required=True)
    emit_build_script(parser.parse_args().output)
