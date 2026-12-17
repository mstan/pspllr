# SPDX-License-Identifier: MIT
"""UMD container reads through the shared recomp-image-core Python reader.

Plain ISO, CISO v1/v2 and ZISO images are opened by content. Identity is the
logical ISO: a compressed image and its plain ISO are the same admitted disc.
The engine checkout reads the pinned submodule; packages carry the same
reader beside this file under ``recomp_image/``.
"""
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
FILES = ('recomp_image/__init__.py', 'recomp_image/compressed_iso.py')


def core_root():
    for root in (HERE, HERE.parents[1] / 'external/recomp-image-core/python'):
        if all((root / name).is_file() for name in FILES):
            return root
    raise FileNotFoundError('recomp-image-core Python reader is missing; '
                            'run git submodule update --init external/recomp-image-core')


def open_image(path):
    root = str(core_root())
    if root not in sys.path:
        sys.path.insert(0, root)
    from recomp_image.compressed_iso import IsoImage
    return IsoImage(path)
