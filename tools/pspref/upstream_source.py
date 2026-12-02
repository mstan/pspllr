# SPDX-License-Identifier: MIT
"""Materialize pinned upstream source without modifying its working tree."""
from pathlib import Path
import subprocess

RUNTIME_URL = 'https://github.com/hrydgard/ppsspp.git'
RUNTIME_REVISION = '31e94fcf68e55d4794e436236dfcde10c817c0fb'


def checkout(root, url=RUNTIME_URL, revision=RUNTIME_REVISION, *, recursive=True, marker='CMakeLists.txt', sparse=()):
    from native_build import run
    root = Path(root)
    if not (root / '.git').exists():
        root.parent.mkdir(parents=True, exist_ok=True)
        run(['git', 'clone', '--filter=blob:none', '--depth=1', '--no-tags',
             '--no-checkout', url, root])
    current = subprocess.run(['git', '-C', str(root), 'rev-parse', 'HEAD'],
                             capture_output=True, text=True).stdout.strip()
    if current != revision or not (root / marker).exists():
        run(['git', '-C', root, 'fetch', '--depth=1', 'origin', revision])
        if sparse:
            run(['git', '-C', root, 'sparse-checkout', 'set', '--no-cone', *sparse])
        run(['git', '-C', root, 'checkout', '--detach', revision])
    if recursive:
        run(['git', '-C', root, '-c', 'url.https://github.com/.insteadOf=git@github.com:',
             '-c', 'url.https://github.com/.insteadOf=git://github.com/',
             'submodule', 'update', '--init', '--recursive', '--depth=1'])
    if subprocess.check_output(['git', '-C', str(root), 'status', '--porcelain'], text=True):
        raise ValueError('Pinned upstream source must stay clean')
    return root
