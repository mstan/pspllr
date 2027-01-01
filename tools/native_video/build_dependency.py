#!/usr/bin/env python3
"""Rebuild the pinned LGPL-only codec closure into durable F:/G: storage."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'external/recomp-platform-core'))
from recomp_toolchain import extract_pinned


ARCHIVE_SHA256 = '8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e'
CONFIGURE = ['--disable-programs', '--disable-doc', '--disable-debug', '--disable-autodetect',
             '--disable-everything', '--disable-gpl', '--disable-version3', '--disable-nonfree',
             '--disable-x86asm', '--disable-avdevice', '--disable-avfilter', '--disable-avformat',
             '--disable-swresample', '--disable-swscale', '--enable-static', '--disable-shared',
             '--enable-avcodec', '--enable-avutil', '--enable-decoder=h264', '--enable-parser=h264',
             '--extra-cflags=-O2 -fPIC']


def digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def linux(path: Path) -> str:
    path = path.resolve()
    return '/mnt/' + path.drive[0].lower() + '/' + path.as_posix()[3:]


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--archive', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--jobs', type=int, default=4)
    args = parser.parse_args()
    output = args.output.resolve()
    if output.drive.upper() not in {'F:', 'G:'} or not 1 <= args.jobs <= 8:
        parser.error('Use F:/G: output and 1–8 jobs')
    output.mkdir(parents=True, exist_ok=False)
    extract_pinned(args.archive, ARCHIVE_SHA256, output / 'source',
                   required=('ffmpeg-9.0.2/configure',), allow_links=True)
    for relative in ('build', 'prefix-min', 'tmp', 'home', 'cache'):
        (output / relative).mkdir()
    source = output / 'source/ffmpeg-9.0.2'
    env = os.environ.copy()
    env['TEMP'] = env['TMP'] = str(output / 'tmp')
    overrides = {'TMPDIR': linux(output / 'tmp'), 'HOME': linux(output / 'home'),
                 'XDG_CACHE_HOME': linux(output / 'cache'), 'CCACHE_DISABLE': '1'}
    commands = [[linux(source / 'configure'), '--prefix=' + linux(output / 'prefix-min'), *CONFIGURE],
                ['/usr/bin/make', f'-j{args.jobs}'], ['/usr/bin/make', 'install']]
    for index, command in enumerate(commands):
        print(json.dumps({'phase': index, 'command': command}), flush=True)
        full = [r'C:\Windows\System32\wsl.exe', '--cd', linux(output / 'build'), '--exec',
                '/usr/bin/env', *[f'{key}={value}' for key, value in overrides.items()], *command]
        with (output / f'build-{index}.stdout').open('wb') as stdout, (output / f'build-{index}.stderr').open('wb') as stderr:
            subprocess.run(full, env=env, stdout=stdout, stderr=stderr, check=True)
    receipt = {'schema': 'psprecomp.codec-dependency-build.v1', 'archive_sha256': ARCHIVE_SHA256,
               'commands': commands, 'linux_environment': overrides,
               'configuration_sha256': digest(output / 'build/ffbuild/config.mak'),
               'license_sha256': digest(source / 'COPYING.LGPLv2.1'),
               'libraries': {name: {'path': str(output / 'prefix-min/lib' / name),
                                    'sha256': digest(output / 'prefix-min/lib' / name)}
                             for name in ('libavcodec.a', 'libavutil.a')}}
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8', newline='\n')
    print(json.dumps({'completed': str(output)}))


if __name__ == '__main__':
    main()
