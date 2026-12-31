# SPDX-License-Identifier: MIT
"""Materialize pinned upstream source without modifying its working tree."""
from pathlib import Path
import subprocess

RUNTIME_URL = 'https://github.com/hrydgard/ppsspp.git'
RUNTIME_REVISION = '31e94fcf68e55d4794e436236dfcde10c817c0fb'

# Some of the donor's names are too long for Windows below an ordinary user folder. Git can write them
# when told to, and hands the setting on to submodules; nothing else opens the checkout's files.
GIT = ('git', '-c', 'core.longpaths=true')
# Git for Windows rewrites line endings by default. What the build fetches and unpacks keeps its own.
AS_COMMITTED = ('-c', 'core.autocrlf=false')


def difference(data, expected):
    """What to say about a source that is not what it should be."""
    plain = [value.replace(b'\r\n', b'\n') for value in (data, expected)]
    return 'only its line endings differ (a checkout must keep them: core.autocrlf)' if plain[0] == plain[1] else 'its content differs'


def checkout(root, url=RUNTIME_URL, revision=RUNTIME_REVISION, *, recursive=True, marker='CMakeLists.txt', sparse=()):
    from native_build import run
    root = Path(root)
    if not (root / '.git').exists():
        root.parent.mkdir(parents=True, exist_ok=True)
        run([*GIT, 'clone', *AS_COMMITTED, '--filter=blob:none', '--depth=1', '--no-tags',
             '--no-checkout', url, root])
    current = subprocess.run([*GIT, '-C', str(root), 'rev-parse', 'HEAD'],
                             capture_output=True, text=True).stdout.strip()
    if current != revision or not (root / marker).exists():
        run([*GIT, '-C', root, 'fetch', '--depth=1', 'origin', revision])
        if sparse:
            run([*GIT, '-C', root, 'sparse-checkout', 'set', '--no-cone', *sparse])
        run([*GIT, '-C', root, 'checkout', '--detach', revision])
    if recursive:
        run([*GIT, *AS_COMMITTED, '-C', root, '-c', 'url.https://github.com/.insteadOf=git@github.com:',
             '-c', 'url.https://github.com/.insteadOf=git://github.com/',
             'submodule', 'update', '--init', '--recursive', '--depth=1'])
    if subprocess.check_output([*GIT, '-C', str(root), 'status', '--porcelain'], text=True):
        raise ValueError('Pinned upstream source must stay clean')
    return root
