#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build an owned PSP consumer with the shared quick toolchain and cache.

The matching complete corresponding-source distribution is an explicit pinned
source dependency. Original images stay external and read-only. Source and
guest-generated code are materialized only in the build cache, never in Git.
"""
from __future__ import annotations
import argparse
from contextlib import contextmanager
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tomllib
import time
import zipfile

HERE = Path(__file__).resolve().parent
ENGINE = HERE.parents[1]
XMB_SOURCE = dict(repository='mstan/pspllr', tag='v0.2.0',
    asset='PSPMenu-windows-source-0.2.0.zip',
    sha256='13f7d3069cd747abf832e9e596f1c6f7c5fac0efcb9cce10e19dc3f546d51e11')

def run(argv, *, cwd=None, env=None):
    print('+', ' '.join(map(str, argv)), flush=True)
    log=os.environ.get('PSPLLR_BUILD_LOG')
    if not log:
        subprocess.run(list(map(str, argv)),cwd=cwd,env=env,check=True)
        return
    with open(log,'a',encoding='utf-8') as stream:
        stream.write('\n+ '+' '.join(map(str,argv))+'\n');stream.flush()
        result=subprocess.run(list(map(str,argv)),cwd=cwd,env=env,stdout=stream,stderr=subprocess.STDOUT)
    if result.returncode:
        print('\n'.join(Path(log).read_text(encoding='utf-8',errors='replace').splitlines()[-45:]),file=sys.stderr)
        raise subprocess.CalledProcessError(result.returncode,argv)

def sha(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


@contextmanager
def cache_lock(cache):
    """Keep consumer source swaps and builds in one shared cache serial."""
    with (cache/'build.lock').open('a+b') as stream:
        if os.name=='nt':
            import msvcrt
            stream.seek(0,2)
            if not stream.tell():stream.write(b'\0');stream.flush()
            waiting=False
            while True:
                stream.seek(0)
                try:msvcrt.locking(stream.fileno(),msvcrt.LK_NBLCK,1);break
                except OSError as error:
                    if error.errno not in (13,36):raise
                    if not waiting:print('Waiting for the shared PSP build cache',flush=True);waiting=True
                    time.sleep(1)
        else:
            import fcntl
            fcntl.flock(stream,fcntl.LOCK_EX)
        try:yield
        finally:
            if os.name=='nt':stream.seek(0);msvcrt.locking(stream.fileno(),msvcrt.LK_UNLCK,1)
            else:fcntl.flock(stream,fcntl.LOCK_UN)

def extract(archive, output):
    with zipfile.ZipFile(archive) as source:
        for member in source.infolist():
            relative = Path(member.filename)
            if relative.is_absolute() or '..' in relative.parts or ':' in member.filename:
                raise ValueError('Unsafe source archive path')
        source.extractall(output)

def tool(name, prefix):
    candidate = prefix/'bin'/(name+'.exe')
    if not candidate.is_file():
        raise ValueError('Install the declared MinGW toolchain component: '+str(candidate))
    return candidate

def acquire(lock, cache):
    folder=cache/'sources'/lock['sha256'];archive=folder/lock['asset']
    folder.mkdir(parents=True,exist_ok=True)
    if not archive.is_file():
        run(['gh','release','download',lock['tag'],'--repo',lock['repository'],
             '--pattern',lock['asset'],'--dir',folder])
    if sha(archive)!=lock['sha256']:
        raise ValueError('Corresponding-source dependency digest mismatch')
    source=folder/'unpacked'/'Source'
    if not source.is_dir():extract(archive,folder/'unpacked')
    return source

def quick_ffmpeg(source, cache, prefix, jobs):
    output=cache/'dependencies'/'ffmpeg-mingw-quick-v1'
    install=output/'install'
    stamp=install/'pspllr-quick-v2.txt'
    if stamp.is_file() and (install/'lib'/'libavcodec.a').is_file():return install
    output.mkdir(parents=True,exist_ok=True)
    # Never mix another installation's MSYS tools with this bash runtime.
    env=dict(os.environ,PATH=os.pathsep.join((str(prefix/'bin'),
        str(prefix.parent/'usr'/'bin'),'C:/Program Files/Git/usr/bin','C:/Windows/System32')))
    for name in ('BASH_ENV','ENV','CONFIG_SITE'):env.pop(name,None)
    # MSYS is used solely for upstream's configure/make build, in a separate
    # cache directory. No source checkout or machine-wide configuration changes.
    shell=prefix.parent/'usr'/'bin'/'bash.exe'
    def msys(path):
        value=Path(path).resolve().as_posix()
        return '/'+value[0].lower()+value[2:] if len(value)>2 and value[1]==':' else value
    env['TMPDIR']=msys(Path(os.environ['TEMP']))
    env['MSYS2_ARG_CONV_EXCL']='-ffile-prefix-map=;-fmacro-prefix-map='
    config=[msys(source/'runtime'/'ffmpeg'/'configure'),
        '--prefix='+msys(install),'--target-os=mingw32','--arch=x86_64',
        '--disable-shared','--enable-static','--disable-programs','--disable-doc',
        '--disable-network','--disable-avdevice','--disable-avfilter','--disable-postproc',
        '--disable-debug','--disable-yasm','--disable-iconv','--disable-bzlib','--disable-lzma',
        '--disable-dxva2','--disable-d3d11va','--disable-vaapi','--disable-vdpau',
        '--disable-encoders','--disable-muxers','--disable-filters',
        '--disable-everything','--optflags=-Og',
        '--enable-decoder=aac,atrac3,atrac3p,mp3,pcm_s16le,pcm_s8,h264,h263,h263p,mpeg2video',
        '--enable-demuxer=h264,mpegps,mpegvideo,avi,mp3,aac,oma,pcm_s16le,pcm_s8,wav',
        '--enable-parser=h264,aac,mpegaudio,mpegvideo',
        '--extra-cflags=-Og -g0 -ffile-prefix-map='+source.resolve().as_posix()+'=/pspllr-source',
        '--extra-ldflags=-static-libgcc']
    run([shell,'--noprofile','--norc',*config],cwd=output,env=env)
    # Upstream embeds its complete configure command and data directory in
    # libraries. Keep private cache/compiler locations out of player binaries.
    header=output/'config.h';text=header.read_text()
    portable_config=' '.join(x for x in config[1:] if not x.startswith(('--prefix=','--extra-cflags=','--extra-ldflags=')))
    for macro,value in (('FFMPEG_CONFIGURATION',portable_config),
                        ('FFMPEG_DATADIR','/pspllr/ffmpeg-data'),('AVCONV_DATADIR','/pspllr/ffmpeg-data')):
        text,count=re.subn(r'^#define '+macro+r' .+$','#define '+macro+' '+json.dumps(value),text,flags=re.M)
        if count!=1:raise ValueError('Unsupported FFmpeg generated configuration: '+macro)
    header.write_text(text)
    make=prefix.parent/'usr'/'bin'/'make.exe'
    run([make,'-j'+str(jobs)],cwd=output,env=env)
    run([make,'install'],cwd=output,env=env)
    stamp.write_text('PSPLLR quick MinGW, portable embedded configuration v2\n')
    return install

def upgrade_source(source, engine, preset, admitted, identity):
    """Compose current engine policy onto the admitted source dependency.

    This is a private build-tree copy. The dependency archive and every Git
    submodule remain byte-for-byte untouched.
    """
    sys.path.insert(0,str(engine/'tools'/'pspref'))
    from game_runtime_policy import PATH_REPORT
    from xmb_native_leaf import replace_once
    runtime=source/'runtime'
    previous={}
    # Refresh only adapter-owned translation units from the immutable source
    # input, then compose this engine's current policy. Keep the build tree and
    # unchanged dependencies intact across incremental builds and consumers.
    for relative in ('Core/MIPS/NativeXmbAot.inl','Core/MIPS/MIPSTables.cpp',
                     'headless/Headless.cpp','Core/PspllrMods.h','Core/PspllrPlaytest.inl','CMakeLists.txt',
                     'Common/Serialize/Serializer.cpp','Core/Debugger/WebSocket/CPUCoreSubscriber.cpp',
                     'Common/Common.vcxproj','Core/Core.vcxproj','Common/CMakeLists.txt','Common/DbgNew.h',
                     'Common/Render/Text/draw_text.cpp','Common/Render/Text/draw_text_uwp.cpp',
                     'Common/Render/Text/draw_text_uwp.h','Windows/GPU/D3D11Context.cpp','Windows/CaptureDevice.h'):
        original=admitted/'runtime'/relative
        target=runtime/relative
        if not original.is_file():
            # A shared tree must not retain a consumer-only adapter (for
            # example MHX replay support when switching to PSP Menu).
            if target.is_file():
                if not target.resolve().is_relative_to(runtime.resolve()):
                    raise ValueError('Adapter path leaves the owned build tree')
                target.unlink()
            continue
        if target.is_file():previous[relative]=(target.read_bytes(),target.stat())
        shutil.copy2(original,runtime/relative)
    name=runtime/'Core/MIPS/NativeXmbAot.inl';text=name.read_text(encoding='utf-8')
    if 'u64 totalNativeInstructions = 0;' not in text:
        text=text.replace('u64 instructions = 0, unsupportedData = 0, codeMisses = 0;',
            'u64 instructions = 0, unsupportedData = 0, codeMisses = 0;\nu64 totalNativeInstructions = 0;')
        text=text.replace('// Charge at each original boundary, just as the existing interpreter does.',
            '++totalNativeInstructions;\n    // Charge at each original boundary, just as the existing interpreter does.')
    name.write_text(text,encoding='utf-8')
    replay=runtime/'Core/PspllrPlaytest.inl'
    if replay.is_file():
        text=replay.read_text(encoding='utf-8')
        text,count=re.subn(r'static const char \*Runtime="[0-9a-f]{64}";',
            'static const char *Runtime="'+identity+'";',text)
        if count!=1:raise ValueError('Unsupported replay build identity boundary')
        replay.write_text(text,encoding='utf-8')
    name=runtime/'headless/Headless.cpp';text=name.read_text(encoding='utf-8')
    begin=text.index('static bool PspllrWriteCpuReport() {')
    end=text.index('\n}',begin)+2
    text=text[:begin]+PATH_REPORT+text[end:]
    text=text.replace('if (!Report(s, "started", 0)) return 2;',
        'if (!PspllrWriteCpuReport("startup") || !Report(s, "started", 0)) return 2;')
    name.write_text(text,encoding='utf-8')
    name=runtime/'Core/PspllrMods.h';text=name.read_text(encoding='utf-8')
    text=text.replace('bool diagnosticRecording = DiagnosticRecordingSupported;',
                      'bool diagnosticRecording = false;')
    name.write_text(text,encoding='utf-8')
    name=runtime/'Common/DbgNew.h';text=name.read_text(encoding='utf-8')
    text=text.replace('#if defined(_DEBUG)','#if defined(_DEBUG) && defined(_MSC_VER)')
    name.write_text(text,encoding='utf-8')
    # Use the existing desktop GDI text fallback when the MinGW SDK lacks
    # modern Direct2D interfaces. MSVC/UWP keep their existing backend.
    name=runtime/'Common/Render/Text/draw_text_uwp.h';text=name.read_text(encoding='utf-8')
    text=text.replace('#if defined(_WIN32) && !defined(__LIBRETRO__)',
                      '#if defined(_WIN32) && !defined(__LIBRETRO__) && !defined(__MINGW32__)')
    name.write_text(text,encoding='utf-8')
    name=runtime/'Common/Render/Text/draw_text_uwp.cpp';text=name.read_text(encoding='utf-8')
    text=text.replace('#if defined(_WIN32)','#if defined(_WIN32) && !defined(__MINGW32__)',1)
    name.write_text(text,encoding='utf-8')
    name=runtime/'Common/Render/Text/draw_text.cpp';text=name.read_text(encoding='utf-8')
    text=text.replace('#elif PPSSPP_PLATFORM(UWP)\n\tdrawer',
        '#elif defined(__MINGW32__)\n\tdrawer = new TextDrawerWin32(draw);\n#elif PPSSPP_PLATFORM(UWP)\n\tdrawer')
    name.write_text(text,encoding='utf-8')
    name=runtime/'Windows/GPU/D3D11Context.cpp';text=name.read_text(encoding='utf-8')
    text=text.replace('ReportLiveDeviceObjects(D3D11_RLDO_SUMMARY | D3D11_RLDO_DETAIL)',
                      'ReportLiveDeviceObjects(static_cast<D3D11_RLDO_FLAGS>(D3D11_RLDO_SUMMARY | D3D11_RLDO_DETAIL))')
    name.write_text(text,encoding='utf-8')
    name=runtime/'Windows/CaptureDevice.h';text=name.read_text(encoding='utf-8')
    if '#include <string>' not in text:text='#include <string>\n'+text
    name.write_text(text,encoding='utf-8')
    # Compile the continuing interpreter floor into every native player. The
    # stricter policy belongs only to the separately named QA build.
    if preset=='qa-stop-on-miss':
        name=runtime/'Core/MIPS/MIPSTables.cpp';text=name.read_text(encoding='utf-8')
        text=replace_once(text,'"aot-with-residual"','"aot-only"')
        text=replace_once(text,'if (true) return true;','if (false) return true;')
        name.write_text(text,encoding='utf-8')
    cmake=runtime/'CMakeLists.txt';text=cmake.read_text(encoding='utf-8')
    # The source distribution contains the WebSocket debugger but omits its
    # optional browser frontend. Do not require an absent, unused web asset.
    if not (runtime/'assets/debugger').exists():
        text=text.replace('\tassets/debugger\n','')
    text+='''\n# PSPLLR owned Windows host; shared quick MinGW build.
if(TARGET xxhash AND CMAKE_C_COMPILER_ID STREQUAL "GNU")
  # xxHash's supported debug option avoids forced SIMD inlining through
  # function pointers, which GCC 15 cannot honor with -Og.
  target_compile_definitions(xxhash PRIVATE XXH_NO_INLINE_HINTS=1)
endif()
if(WIN32 AND TARGET PPSSPPHeadless)
  target_sources(PPSSPPHeadless PRIVATE Windows/WASAPIContext.cpp)
  target_link_libraries(PPSSPPHeadless avrt ole32 uuid mfuuid comctl32 ksguid)
  if(TARGET aemu_postoffice_client)
    target_link_libraries(aemu_postoffice_client PRIVATE winmm)
  endif()
  set_target_properties(PPSSPPHeadless PROPERTIES OUTPUT_NAME PSPLLR)
endif()
'''
    cmake.write_text(text,encoding='utf-8')
    from pspllr_shared_services import apply as shared_services
    for relative,data in shared_services({},runtime).items():
        target=runtime/relative
        target.parent.mkdir(parents=True,exist_ok=True)
        if not target.is_file() or target.read_bytes()!=data:target.write_bytes(data)
    for relative,(old,stat) in previous.items():
        target=runtime/relative
        if target.read_bytes()==old:os.utime(target,ns=(stat.st_atime_ns,stat.st_mtime_ns))

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--title',type=Path,help='Game-owned game.toml; omit for PSP Menu')
    p.add_argument('--image',type=Path,help='Original external image, read-only')
    default_cache='G:/Caches/pspllr' if os.name=='nt' and Path('G:/').is_dir() else Path.home()/'.cache/pspllr'
    p.add_argument('--cache',type=Path,default=Path(os.environ.get('PSPLLR_BUILD_CACHE',default_cache)))
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--build',choices=('native','lle','qa-stop-on-miss'),default='native')
    p.add_argument('--toolchain',type=Path,default=Path('C:/msys64/mingw64'))
    p.add_argument('--jobs',type=int,default=2)
    args=p.parse_args()
    if args.jobs<1:raise ValueError('jobs must be positive')
    cache=args.cache.resolve();cache.mkdir(parents=True,exist_ok=True)
    temporary=cache/'tmp';temporary.mkdir(exist_ok=True)
    os.environ.update(TEMP=str(temporary),TMP=str(temporary),CCACHE_DIR=str(cache/'objects'))
    (cache/'logs').mkdir(exist_ok=True)
    os.environ['PSPLLR_BUILD_LOG']=str(cache/'logs'/'build.log')
    with cache_lock(cache):build(args,cache)


def build(args,cache):
    if args.build=='lle':
        build=cache/'lle';cmake=tool('cmake',args.toolchain)
        flags='-Og -g0 -ffile-prefix-map='+ENGINE.as_posix()+'=/pspllr-engine'
        flags+=' -ffile-prefix-map='+cache.as_posix()+'=/pspllr-cache'
        flags+=' -ffile-prefix-map='+args.toolchain.as_posix()+'=/mingw'
        run([cmake,'-S',ENGINE,'-B',build,'-G','Ninja',
             '-DPSPLLR_BUILD=lle','-DCMAKE_BUILD_TYPE=Debug','-DBUILD_TESTING=OFF',
             '-DCMAKE_C_FLAGS_DEBUG='+flags,'-DCMAKE_CXX_FLAGS_DEBUG='+flags,
             '-DPSPRECOMP_BUILD_RUNTIME=ON','-DCMAKE_C_COMPILER='+str(tool('gcc',args.toolchain)),
             '-DCMAKE_CXX_COMPILER='+str(tool('g++',args.toolchain))])
        run([cmake,'--build',build,'--target','psp-runtime','-j',args.jobs])
        output=args.output.resolve();output.mkdir(parents=True,exist_ok=True)
        shutil.copy2(build/'runtime/psp-runtime.exe',output/'psp-runtime-lle.exe')
        from native_package import stage_imports
        stage_imports([output/'psp-runtime-lle.exe'],args.toolchain)
        return
    sys.path.insert(0,str(HERE))
    from pspllr_title import load, admit_image, source_file
    descriptor=load(args.title) if args.title else load(target='xmb')
    if args.image:admit_image(args.image,descriptor)
    metadata=tomllib.loads(args.title.read_text(encoding='utf-8')) if args.title else {}
    lock=metadata['build']['source'] if args.title else XMB_SOURCE
    admitted=acquire(lock,cache)
    title_headers={}
    if args.title and descriptor['hook_producer']:
        # Instruction hooks are already composed in the pinned source input.
        # Require the matching producer, then compile current title-owned hook
        # bodies instead of silently taking old header bodies from that input.
        identity=json.loads((admitted/'build-identity.json').read_text())
        pins=identity['runtime_build_source_origin']['title_source_pins']
        expected={row['relative']:row['sha256'] for row in pins}
        producer=descriptor['hook_producer']
        if expected.get(producer['path'])!=producer['sha256']:
            raise ValueError('Changed instruction-hook producer requires matching generated source input')
        from game_overlay import title_module
        module=title_module(args.title.parent/producer['path'])
        if module.TARGET!=descriptor['target']:raise ValueError('Title hook target mismatch')
        for destination,name in module.HEADERS.items():
            relative=Path(destination)
            if relative.is_absolute() or '..' in relative.parts or ':' in destination:
                raise ValueError('Unsafe title hook destination')
            title_headers[destination]=source_file(args.title.parent,'src/mods/'+name,16*1024*1024)
    fingerprint=hashlib.sha256((lock['sha256']+args.build).encode())
    for name in ('native_build.py','game_runtime_policy.py','xmb_aot.py','mods/catalog.json',
                 'mods/PspllrMods.h','pspllr_shared_services.py','pspllr_shared_diagnostics.py'):
        fingerprint.update((HERE/name).read_bytes())
    from pspllr_shared_services import CORE_FILES
    from pspllr_shared_diagnostics import FILES as DIAGNOSTIC_FILES
    for core,names in (('recomp-persistence-core',CORE_FILES),('recomp-diagnostics-core',DIAGNOSTIC_FILES)):
        for name in names:fingerprint.update((ENGINE/'external'/core/name).read_bytes())
    if args.title:fingerprint.update(args.title.read_bytes())
    for name,data in sorted(title_headers.items()):
        fingerprint.update(name.encode());fingerprint.update(data)
    key=fingerprint.hexdigest()[:20];work=cache/'engine'/args.build
    source=work/'Source'
    marker=work/'source-input.json'
    previous=json.loads(marker.read_text()) if marker.exists() else {}
    if previous.get('sha256')!=lock['sha256']:
        def copy_changed(incoming,destination):
            destination=Path(destination)
            if destination.is_file() and Path(incoming).stat().st_size==destination.stat().st_size and sha(incoming)==sha(destination):
                return str(destination)
            # A different consumer may have older archive timestamps than the
            # objects in the shared tree. A changed file must be newer than
            # those objects; identical files retain their timestamps/cache hits.
            shutil.copyfile(incoming,destination)
            destination.touch()
            return str(destination)
        shutil.copytree(admitted,source,dirs_exist_ok=True,copy_function=copy_changed)
        marker.write_text(json.dumps(lock)+'\n',encoding='utf-8')
    upgrade_source(source,ENGINE,args.build,admitted,fingerprint.hexdigest())
    for name,data in title_headers.items():
        target=source/'runtime'/name
        if not target.is_file() or target.read_bytes()!=data:
            target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data)
    ffmpeg=quick_ffmpeg(source,cache,args.toolchain,args.jobs)
    build=work/'build';cmake=tool('cmake',args.toolchain)
    flags='-Og -g0 -ffile-prefix-map='+source.as_posix()+'=/pspllr-source'
    flags+=' -ffile-prefix-map='+cache.as_posix()+'=/pspllr-cache'
    flags+=' -ffile-prefix-map='+args.toolchain.as_posix()+'=/mingw'
    env=dict(os.environ,PATH=str(args.toolchain/'bin')+os.pathsep+os.environ['PATH'])
    run([cmake,'-S',source/'runtime','-B',build,'-G','Ninja',
        '-DCMAKE_BUILD_TYPE=Debug','-DCMAKE_C_FLAGS_DEBUG='+flags,'-DCMAKE_CXX_FLAGS_DEBUG='+flags,
        '-DCMAKE_C_COMPILER='+str(tool('gcc',args.toolchain)),
        '-DCMAKE_CXX_COMPILER='+str(tool('g++',args.toolchain)),
        '-DCMAKE_C_COMPILER_LAUNCHER='+str(tool('ccache',args.toolchain)),
        '-DCMAKE_CXX_COMPILER_LAUNCHER='+str(tool('ccache',args.toolchain)),
        '-DHEADLESS=ON','-DHEADLESS_CROSS=ON','-DUNITTEST=OFF','-DUSE_DISCORD=OFF','-DUSE_SYSTEM_FFMPEG=ON',
        '-DFFMPEG_DIR='+str(ffmpeg),'-DCMAKE_PREFIX_PATH='+str(args.toolchain)],env=env)
    run([cmake,'--build',build,'--target','PPSSPPHeadless','-j',args.jobs],env=env)
    output=args.output.resolve();output.mkdir(parents=True,exist_ok=True)
    (output/'build.json').write_text(json.dumps(dict(schema='pspllr.native-build.v1',
        target=descriptor['target'],preset=args.build,profile='quick',toolchain='mingw',
        source_dependency=lock,cache_key=key),indent=2)+'\n',encoding='utf-8')
    print('Native runtime built:',output,flush=True)
    from native_package import stage
    launcher=stage(ENGINE,build,output,cache,args.toolchain,descriptor,args.title,
                   metadata.get('build',{}).get('executable','PSPMenu'),admitted=admitted)
    print('Shared launcher built:',launcher,flush=True)

if __name__=='__main__':main()
