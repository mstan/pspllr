"""Switch cross compilation for the normal PSPLLR native title pipeline."""
import hashlib
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess

FFMPEG_OPTIONS = """
--enable-cross-compile --enable-pic --cross-prefix=aarch64-none-elf- --target-os=none --arch=aarch64
--disable-shared --enable-static --disable-programs --disable-doc --disable-debug
--disable-yasm --disable-iconv --disable-bzlib --disable-lzma --disable-dxva2 --disable-d3d11va
--disable-vaapi --disable-vdpau --disable-encoders --disable-muxers --disable-filters
--disable-everything --disable-network --optflags=-O2
--enable-decoder=aac,atrac3,atrac3p,mp3,pcm_s16le,pcm_s8,h264,h263,h263p,mpeg2video
--enable-demuxer=h264,mpegps,mpegvideo,avi,mp3,aac,oma,pcm_s16le,pcm_s8,wav
--enable-parser=h264,aac,mpegaudio,mpegvideo
""".split()


def path(value):
    absolute = Path(value).resolve()
    if os.name == 'nt':
        return '/' + absolute.drive[0].lower() + absolute.as_posix()[2:]
    return absolute.as_posix()


def export_ui(source, work):
    """Read the exact engine pin without changing the shared UI checkout."""
    import zipfile
    from pspllr_launcher import REVISION
    output = work / ('ui-' + REVISION)
    if (output / '.ready').is_file():
        return output
    archive = work / 'ui.zip'
    subprocess.run(['git', '-C', str(source), 'archive', '--format=zip',
                    '--output=' + str(archive.resolve()), REVISION, 'src', 'assets',
                    'cmake', 'recomp_ui.cmake', 'LICENSE'], check=True)
    with zipfile.ZipFile(archive) as files:
        files.extractall(output)
    archive.unlink()
    (output / '.ready').touch()
    return output


def stage_launcher(engine, runtime, descriptor, ui, build, output, title):
    from native_package import copy_assets, copy_file
    from pspllr_launcher import catalog_text
    state = dict(image='', memstick='memstick', nand_source='nand', audio_enabled=True,
                 volume=100, input=dict(source='auto', gamepad_index=0),
                 renderer='opengl', renderers=['opengl'])
    output.mkdir(parents=True, exist_ok=True)
    notices = output / 'notices'
    for name in json.loads((runtime.parents[1] / 'notices.json').read_text()):
        copy_file(runtime / name, notices / 'runtime' / name)
    copy_file(engine / 'LICENSE', notices / 'PSPLLR-LICENSE')
    copy_file(engine / 'tools/pspref/runtime/README.md', notices / 'PSPLLR-SOURCE-PROVENANCE.md')
    copy_file(engine / 'tools/pspref/third_party/allegrex-compiler/LICENSE', notices / 'allegrex-compiler/LICENSE')
    for core in ('persistence', 'diagnostics', 'mod', 'input', 'audio', 'presentation', 'platform'):
        name = 'recomp-' + core + '-core'
        copy_file(engine / 'external' / name / 'LICENSE', notices / name / 'LICENSE')
    if descriptor['cover']:
        for field, dest in [('path', 'boxart.jpg'), ('notice_path', 'BOXART-NOTICE.md')]:
            src = title.parent / descriptor['cover'][field]
            field_hash = 'sha256' if field == 'path' else 'notice_sha256'
            if hashlib.sha256(src.read_bytes()).hexdigest() != descriptor['cover'][field_hash]:
                raise ValueError('Cover provenance differs from the title descriptor')
            copy_file(src, output / 'launcher-assets/img' / dest)
    text = catalog_text(descriptor['target'], state, descriptor=descriptor)
    (output / 'launcher.catalog').write_text(text, encoding='utf-8', newline='\n')
    copy_assets(build / 'assets', output / 'assets')
    shutil.copytree(build / 'lib/assets', output / 'launcher-assets', dirs_exist_ok=True)
    shutil.copy2(ui / 'LICENSE', output / 'recomp-ui-LICENSE')


def build_switch(engine, runtime, upstream, work, args, metadata, descriptor, key,
                 revision, hooks, supersampling, toggles):
    sdk = args.switch_devkitpro
    root = path(sdk)
    shell = sdk / 'msys2/usr/bin/bash.exe' if os.name == 'nt' else '/bin/bash'
    env = dict(os.environ, MSYSTEM='MSYS')
    prefix = ('export DEVKITPRO=' + shlex.quote(root) +
              ' DEVKITA64=' + shlex.quote(root + '/devkitA64') + '; '
              'export PATH="$DEVKITA64/bin:$DEVKITPRO/tools/bin:/usr/bin:$PATH"; ')

    def run(*cmd, cwd=work):
        subprocess.run([shell, '--noprofile', '--norc', '-c', prefix + shlex.join(cmd)],
                       cwd=cwd, env=env, check=True)

    jobs = str(args.jobs)
    ff = path(work / 'ff')
    ffbuild = work / 'ffbuild-pic'
    ffbuild.mkdir(exist_ok=True)
    options = [*FFMPEG_OPTIONS, '--prefix=' + ff,
               '--extra-cflags=-O2 -DNDEBUG -march=armv8-a+crc+crypto -mtune=cortex-a57 '
               '-mtp=soft -ftls-model=local-exec -ffunction-sections -fdata-sections '
               f'-D__SWITCH__ -I{root}/libnx/include -I{root}/portlibs/switch/include',
               f'--extra-ldflags=-L{root}/libnx/lib -L{root}/portlibs/switch/lib '
               f'-fPIE -specs={root}/libnx/switch.specs', '--extra-libs=-lnx']
    stamp = ffbuild / 'pspllr.config'
    identity = revision + shlex.join(options)
    if not stamp.exists() or stamp.read_text() != identity:
        run('bash', path(upstream / 'ffmpeg/configure'), *options, cwd=ffbuild)
        stamp.write_text(identity)
    run('make', '-j' + jobs, cwd=ffbuild)
    run('make', 'install', cwd=ffbuild)

    from native_build import shared_root
    ui = export_ui(shared_root() / 'ui/source', work)
    settings = {
        'PSPLLR_UI_SOURCE': path(ui),
        'CMAKE_TOOLCHAIN_FILE': root + '/cmake/Switch.cmake',
        'CMAKE_PROJECT_PPSSPP_INCLUDE': path(engine / 'tools/pspref/switch/host.cmake'),
        'PSPLLR_PLATFORM_ROOT': path(engine / 'external/recomp-platform-core'),
        'PSPLLR_SWITCH_TITLE': metadata['game']['title'],
        'PSPLLR_SWITCH_VERSION': metadata['release']['version'],
        'CMAKE_BUILD_TYPE': 'Release', 'CMAKE_POLICY_VERSION_MINIMUM': '3.5',
        'CMAKE_C_FLAGS_RELEASE': '-O2 -DNDEBUG', 'CMAKE_CXX_FLAGS_RELEASE': '-O2 -DNDEBUG',
        'CMAKE_INTERPROCEDURAL_OPTIMIZATION': 'OFF', 'CMAKE_DISABLE_PRECOMPILE_HEADERS': 'ON',
        'USE_CCACHE': 'OFF', 'CCACHE_FOUND': 'OFF', 'HEADLESS': 'ON', 'HEADLESS_CROSS': 'ON',
        'UNITTEST': 'OFF', 'BUILD_TESTING': 'OFF', 'USE_DISCORD': 'OFF', 'USE_MINIUPNPC': 'OFF',
        'ARMIPS_USE_STD_FILESYSTEM': 'ON', 'USE_SYSTEM_FFMPEG': 'ON', 'FFMPEG_DIR': ff,
        'OPENGL_LIBRARIES': 'glad;EGL;glapi;drm_nouveau;nx', 'USING_EGL': 'ON',
        'USE_NO_MMAP': 'ON', 'ARM_NO_VULKAN': 'ON', 'USING_X11_VULKAN': 'OFF',
        'PSPLLR_ENGINE_ROOT': path(engine),
        'PSPLLR_BUILD_ID': hashlib.sha256((key + '/switch').encode()).hexdigest(),
        'PSPLLR_BUILD_PROFILE': 'release', 'PSPLLR_OPTIMIZATION': '-O2',
        'PSPLLR_UPSTREAM_REVISION': revision, 'PSPLLR_INPUT_SHA256': descriptor['input']['sha256'],
        'PSPLLR_REVIEW': 'OFF', 'PSPLLR_STOP_ON_MISS': '0', 'PSPLLR_HAS_TITLE_HOOKS': int(hooks),
        'TARGET': descriptor['target'], 'TITLE_TOGGLES:STRING': toggles,
        'SSAA': str(supersampling).lower(), 'WIDESCREEN': str(bool(descriptor['widescreen_feature'])).lower(),
        'DIAGNOSTICS': str(bool(descriptor['diagnostic_recording'])).lower(),
    }
    for lib in ('avcodec', 'avformat', 'avutil', 'swresample', 'swscale'):
        settings['FFmpeg_INCLUDE_' + lib] = ff + '/include'
        settings['FFmpeg_LIBRARY_' + lib] = f'{ff}/lib/lib{lib}.a'
    run('cmake', '-S', path(runtime), '-B', 'build', '-G', 'Ninja',
        *(f'-D{k}={v}' for k, v in settings.items()))
    run('cmake', '--build', 'build', '--target', 'PPSSPPHeadless_nro', '--parallel', jobs)
    args.output.mkdir(parents=True, exist_ok=True)
    stage_launcher(engine, runtime, descriptor, ui, work / 'build', args.output, args.title)
    shutil.copy2(work / 'build/PPSSPPHeadless.nro', args.output / (descriptor['target'] + '.nro'))
