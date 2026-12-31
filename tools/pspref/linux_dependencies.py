# SPDX-License-Identifier: MIT
"""Build the libraries a Linux player ships, from pinned official sources.

A distribution's SDL names every window and audio library as a hard dependency,
so a package made with it carries half a desktop and still fails beside another
system's graphics driver. SDL's own default loads them from the player's system
at run time; build() makes that one and proves it.
"""
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import urllib.request

SDL = 'https://github.com/libsdl-org/'
SOURCES = (
    dict(name='SDL2', version='2.32.10', url=SDL + 'SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz',
         sha256='5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165',
         options=('-DSDL_SHARED=ON', '-DSDL_STATIC=OFF', '-DSDL_TEST=OFF'), library='libSDL2-2.0.so.0',
         drivers=('SDL_VIDEO_DRIVER_X11', 'SDL_VIDEO_DRIVER_WAYLAND', 'SDL_AUDIO_DRIVER_PULSEAUDIO', 'SDL_AUDIO_DRIVER_ALSA')),
    dict(name='SDL3', version='3.4.22', url=SDL + 'SDL/releases/download/release-3.4.22/SDL3-3.4.22.tar.gz',
         sha256='60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427',
         options=('-DSDL_SHARED=ON', '-DSDL_STATIC=OFF', '-DSDL_TESTS=OFF', '-DSDL_EXAMPLES=OFF', '-DSDL_INSTALL_DOCS=OFF'),
         library='libSDL3.so.0',
         drivers=('SDL_VIDEO_DRIVER_X11', 'SDL_VIDEO_DRIVER_WAYLAND', 'SDL_AUDIO_DRIVER_PULSEAUDIO', 'SDL_AUDIO_DRIVER_ALSA')),
    dict(name='SDL3_ttf', version='3.2.2', url=SDL + 'SDL_ttf/releases/download/release-3.2.2/SDL3_ttf-3.2.2.tar.gz',
         sha256='63547d58d0185c833213885b635a2c0548201cc8f301e6587c0be1a67e1e045d',
         options=('-DBUILD_SHARED_LIBS=ON', '-DSDLTTF_VENDORED=OFF', '-DSDLTTF_SAMPLES=OFF', '-DSDLTTF_PLUTOSVG=OFF',
                  '-DSDLTTF_HARFBUZZ=ON'), library='libSDL3_ttf.so.0', drivers=()),
)
NOTICES = 'share/pspllr-notices'
# What a library of ours may name; anything else must be loaded on request.
C_LIBRARY = re.compile(r'(?:ld-linux.*|lib(?:c|m|pthread|dl|rt))\.so\..*')
TTF_LIBRARIES = re.compile(r'lib(?:SDL3|freetype|harfbuzz)\.so\..*')


def fetch(folder, url, digest, name=None):
    """One pinned download, kept by content."""
    path = Path(folder) / digest[:16] / (name or url.rsplit('/', 1)[1])
    if not path.is_file():
        path.parent.mkdir(parents=True, exist_ok=True)
        partial = path.with_name(path.name + '.part')
        urllib.request.urlretrieve(url, partial)
        partial.replace(path)
    actual = hashlib.sha256(path.read_bytes()).hexdigest()
    if actual != digest:
        path.unlink()
        raise ValueError(f'Pinned download differs: {url} is {actual}')
    return path


def needed(binary):
    """The libraries one ELF file names (DT_NEEDED)."""
    report = subprocess.check_output(['readelf', '-d', str(binary)], text=True, env=dict(os.environ, LC_ALL='C'))
    return re.findall(r'\(NEEDED\)\s+Shared library: \[([^\]]+)\]', report)


def check(source, build, library):
    """The wanted drivers are in, and none of their libraries is a hard dependency."""
    headers = '\n'.join(path.read_text(encoding='utf-8') for path in sorted(Path(build).rglob('SDL_config.h'))
                        + sorted(Path(build).rglob('SDL_build_config.h')))
    missing = [name for name in source['drivers'] if not re.search(r'^#define ' + name + r' 1$', headers, re.M)]
    if missing:
        raise ValueError(f"{source['name']} was configured without {', '.join(missing)}: install the development "
                         'packages of X11, Wayland, xkbcommon, PulseAudio and ALSA')
    hard = [name for name in needed(library) if not C_LIBRARY.fullmatch(name)
            and not (source['name'] == 'SDL3_ttf' and TTF_LIBRARIES.fullmatch(name))]
    if hard:
        raise ValueError(f"{source['name']} needs {', '.join(hard)} to start")


def build(shared, toolchain, jobs, profile='release'):
    """The install prefix with every library of SOURCES; built once per pin and compiler."""
    from native_build import profile_settings, run, tool
    shared, toolchain = Path(shared), Path(toolchain)
    compiler = subprocess.check_output([tool('gcc', toolchain), '-dumpfullversion', '-dumpmachine'], text=True)
    identity = hashlib.sha256((compiler + profile).encode() + Path(__file__).read_bytes()).hexdigest()[:16]
    prefix = shared / 'dependencies' / ('linux-' + identity)
    stamp = prefix / 'pspllr-linux-dependencies.txt'
    if stamp.is_file():
        return prefix
    shutil.rmtree(prefix, ignore_errors=True)
    work = shared / 'dependencies' / ('linux-build-' + identity)
    configuration, flags = profile_settings(profile)
    flags += f' -ffile-prefix-map={work.as_posix()}=/pspllr-dependencies'
    for source in SOURCES:
        archive = fetch(shared / 'downloads', source['url'], source['sha256'])
        top = f"{source['name']}-{source['version']}"
        shutil.rmtree(work / top, ignore_errors=True)
        work.mkdir(parents=True, exist_ok=True)
        with tarfile.open(archive) as stream:
            stream.extractall(work, filter='data')
        tree = work / (top + '-build')
        shutil.rmtree(tree, ignore_errors=True)
        run([tool('cmake', toolchain), '-S', work / top, '-B', tree, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=' + configuration,
             f'-DCMAKE_C_FLAGS_{configuration.upper()}={flags}', f'-DCMAKE_CXX_FLAGS_{configuration.upper()}={flags}',
             '-DCMAKE_C_COMPILER=' + str(tool('gcc', toolchain)), '-DCMAKE_CXX_COMPILER=' + str(tool('g++', toolchain)),
             '-DCMAKE_INSTALL_PREFIX=' + str(prefix), '-DCMAKE_INSTALL_LIBDIR=lib', '-DCMAKE_PREFIX_PATH=' + str(prefix),
             '-DCMAKE_INSTALL_RPATH=$ORIGIN', *source['options']])
        run([tool('cmake', toolchain), '--build', tree, '-j', jobs])
        run([tool('cmake', toolchain), '--install', tree])
        check(source, tree, prefix / 'lib' / source['library'])
        notice = prefix / NOTICES / source['name'] / 'LICENSE.txt'
        notice.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(work / top / 'LICENSE.txt', notice)
    shutil.rmtree(work, ignore_errors=True)
    stamp.write_text(''.join(f"{source['name']} {source['version']} {source['sha256']}\n" for source in SOURCES), encoding='utf-8')
    return prefix


def notice(prefix, library):
    """The licence text of one library of the prefix."""
    for source in SOURCES:
        if source['library'] == Path(library).name:
            return Path(prefix) / NOTICES / source['name'] / 'LICENSE.txt'
    raise ValueError('No redistribution notice for ' + str(library))
