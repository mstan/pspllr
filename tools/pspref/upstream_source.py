# SPDX-License-Identifier: MIT
"""Materialize pinned upstream source without modifying its working tree."""
from pathlib import Path
import subprocess

RUNTIME_URL = 'https://github.com/hrydgard/ppsspp.git'
RUNTIME_REVISION = '31e94fcf68e55d4794e436236dfcde10c817c0fb'

# Some of the donor's names are too long for Windows below an ordinary user folder. Git can write them
# when told to, and hands the setting on to submodules; nothing else opens the checkout's files.
GIT = ('git', '-c', 'core.longpaths=true')


def checkout(root, url=RUNTIME_URL, revision=RUNTIME_REVISION, *, recursive=True, marker='CMakeLists.txt', sparse=()):
    from native_build import run
    root = Path(root)
    if not (root / '.git').exists():
        root.parent.mkdir(parents=True, exist_ok=True)
        run([*GIT, 'clone', '--filter=blob:none', '--depth=1', '--no-tags',
             '--no-checkout', url, root])
    current = subprocess.run([*GIT, '-C', str(root), 'rev-parse', 'HEAD'],
                             capture_output=True, text=True).stdout.strip()
    if current != revision or not (root / marker).exists():
        run([*GIT, '-C', root, 'fetch', '--depth=1', 'origin', revision])
        if sparse:
            run([*GIT, '-C', root, 'sparse-checkout', 'set', '--no-cone', *sparse])
        run([*GIT, '-C', root, 'checkout', '--detach', revision])
    if recursive:
        run([*GIT, '-C', root, '-c', 'url.https://github.com/.insteadOf=git@github.com:',
             '-c', 'url.https://github.com/.insteadOf=git://github.com/',
             'submodule', 'update', '--init', '--recursive', '--depth=1'])
    if subprocess.check_output([*GIT, '-C', str(root), 'status', '--porcelain'], text=True):
        raise ValueError('Pinned upstream source must stay clean')
    return root
