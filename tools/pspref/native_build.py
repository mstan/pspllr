#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build an owned PSP consumer with the shared toolchain and cache.

Original images stay external and read-only. Guest code is generated from
them in the cache. The host is a pinned pristine upstream plus committed patches;
corresponding-source archives are outputs, never build inputs.
"""
from __future__ import annotations
import argparse
from contextlib import contextmanager
from datetime import datetime, timezone
import hashlib
import inspect
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
if sys.version_info < (3, 11): sys.exit('PSPLLR needs Python 3.11 or newer; ' + sys.executable + ' is ' + sys.version.split()[0])
import tomllib
import time
import zipfile

HERE = Path(__file__).resolve().parent
ENGINE = HERE.parents[1]
PHASE_TIMINGS = []
PROFILES = {'quick': ('Debug', '-Og -g0'), 'release': ('Release', '-O2 -g0 -DNDEBUG')}


def profile_settings(profile):
    """Engine-owned settings, shared by the runtime, launcher and dependencies."""
    configuration,flags=PROFILES[profile]
    return configuration,flags+' -fno-lto -fno-profile-generate -fno-profile-use'


def phase(name, function, *args, **kwargs):
    started=time.perf_counter();success=False
    try:
        result=function(*args, **kwargs);success=True
        return result
    finally:
        seconds=time.perf_counter()-started
        PHASE_TIMINGS.append(dict(phase=name,seconds=seconds,success=success))
        print(f'Build phase {name}: {seconds:.3f}s',flush=True)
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


def shared_root():
    """One folder for all build caches and worktrees of this machine: the pinned
    donor, FFmpeg, other downloads and compiled objects, each stored by content.
    PSPLLR_SHARED_CACHE names it (--shared-cache sets that); otherwise it is in
    the user's own cache directory. No drive is ever guessed."""
    return Path(os.environ.get('PSPLLR_SHARED_CACHE') or Path.home()/'.cache/pspllr').resolve()


WINDOWS_PATH=259    # characters in a whole path, for the compiler and for a Windows without long paths
LONGEST_OUTPUT=119  # below the output folder: a notice of OpenXR-SDK


def too_long(cache,shared,output,preset):
    """What to tell the user when a build folder leaves no room for the names below it, or ''."""
    from native_source import LONGEST_NAME
    from upstream_source import RUNTIME_REVISION
    for option,folder,below in (
            ('-SharedCache (or PSPLLR_SHARED_CACHE)',shared,len('/upstream-exports/'+RUNTIME_REVISION+'/')+LONGEST_NAME),
            ('-Cache (or PSPLLR_BUILD_CACHE)',cache,len('/engine/'+preset+'/Source/runtime/')+LONGEST_NAME),
            ('-Output',output,1+LONGEST_OUTPUT)):
        most=WINDOWS_PATH-below
        if len(str(folder))>most:
            return (f'This folder is too long for Windows: {folder}\n'
                f'It has {len(str(folder))} characters and at most {most} fit: Windows allows {WINDOWS_PATH} for a whole path, '
                f'and the files below it need the rest.\nName a shorter folder with {option}.')
    return ''


def donor_source():
    """The pristine donor export; its checkout is needed only to make it, once per revision."""
    from native_source import export
    from upstream_source import checkout, RUNTIME_REVISION
    shared=shared_root();shared.mkdir(parents=True,exist_ok=True)
    ready=shared/'upstream-exports'/RUNTIME_REVISION
    if (ready/'pspllr-export.json').is_file():return ready
    with cache_lock(shared,'shared.lock'):
        return export(checkout(shared/'upstream/ppsspp'),shared,RUNTIME_REVISION)


def compiler_cache(work):
    """ccache settings with which any build folder reuses the objects of any other.

    Paths below the build's own folder become relative, and the prefix maps stay
    out of the key: they map every machine path to a constant, so they name the
    folder but cannot change the object."""
    return dict(CCACHE_BASEDIR=work.as_posix(),CCACHE_IGNOREOPTIONS='-ffile-prefix-map=*',
        CCACHE_DIR=os.environ.get('CCACHE_DIR',str(shared_root()/'objects')),
        CCACHE_MAXSIZE=os.environ.get('CCACHE_MAXSIZE','20G'))


@contextmanager
def cache_lock(cache,name='build.lock'):
    """Keep consumer source swaps and builds in one shared cache serial."""
    with (cache/name).open('a+b') as stream:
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
    candidate = prefix/'bin'/(name+('.exe' if os.name=='nt' else ''))
    if not candidate.is_file():
        raise ValueError('Install the declared toolchain component: '+str(candidate))
    return candidate

def quick_ffmpeg(source, cache, prefix, jobs, profile='quick'):
    from upstream_source import RUNTIME_REVISION
    compiler_version=subprocess.check_output([tool('gcc',prefix),'-dumpfullversion'],text=True).strip()
    identity=hashlib.sha256((RUNTIME_REVISION+compiler_version+profile).encode())
    identity.update(inspect.getsource(quick_ffmpeg).encode())
    output=cache/'dependencies'/('ffmpeg-mingw-'+profile+'-'+identity.hexdigest()[:16])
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
        '--disable-everything','--optflags='+('-O2' if profile=='release' else '-Og'),
        '--enable-decoder=aac,atrac3,atrac3p,mp3,pcm_s16le,pcm_s8,h264,h263,h263p,mpeg2video',
        '--enable-demuxer=h264,mpegps,mpegvideo,avi,mp3,aac,oma,pcm_s16le,pcm_s8,wav',
        '--enable-parser=h264,aac,mpegaudio,mpegvideo',
        '--extra-cflags='+profile_settings(profile)[1]+' -ffile-prefix-map='+source.resolve().as_posix()+'=/pspllr-source',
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
    stamp.write_text('PSPLLR '+profile+' MinGW, portable embedded configuration v2\n')
    return install

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--title',type=Path,help='Game-owned game.toml; omit for PSP Menu')
    p.add_argument('--image',type=Path,help='Original external ISO, read-only')
    p.add_argument('--nand',type=Path,help='Original player NAND/firmware directory, read-only')
    p.add_argument('--cache',type=Path,help='Folder for this source tree and its build (PSPLLR_BUILD_CACHE; default: the shared cache)')
    p.add_argument('--shared-cache',type=Path,help='Folder for what all builds have in common: donor, FFmpeg, downloads, compiled objects (PSPLLR_SHARED_CACHE; default: ~/.cache/pspllr)')
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--source-archive',type=Path,help='Optional corresponding-source ZIP output')
    p.add_argument('--build',choices=('native','lle','qa-stop-on-miss'),default='native')
    p.add_argument('--profile',choices=tuple(PROFILES),default='quick',help='Shared build quality; releases require release')
    p.add_argument('--package',type=Path,help='Release ZIP (Windows) or executable .run (Linux); refuses a quick build')
    p.add_argument('--toolchain',type=Path,default=Path('C:/msys64/mingw64' if os.name=='nt' else '/usr'))
    p.add_argument('--jobs',type=int,default=2)
    p.add_argument('--visual-remix',action='store_true',help='Build the optional Visual Remix adapter (docs/VISUAL_REMIX.md); links the public stub')
    p.add_argument('--remix-sample-core',action='store_true',help='With --visual-remix: link the public sample core (tests only)')
    p.add_argument('--remix-core-dir',type=Path,help='With --visual-remix: link the separately distributed core at this path')
    args=p.parse_args()
    if args.jobs<1:raise ValueError('jobs must be positive')
    if (args.remix_sample_core or args.remix_core_dir) and not args.visual_remix:
        raise ValueError('Remix core selections require --visual-remix')
    if args.remix_sample_core and args.remix_core_dir:raise ValueError('Choose one remix core')
    if args.visual_remix and args.build=='lle':raise ValueError('Visual Remix belongs to the native player build')
    if args.remix_core_dir:
        args.remix_core_dir=args.remix_core_dir.resolve()
        if not (args.remix_core_dir/'CMakeLists.txt').is_file():
            raise ValueError('--remix-core-dir does not contain CMakeLists.txt: '+str(args.remix_core_dir))
        # The corresponding-source output is the prepared runtime and the engine;
        # a core from elsewhere would be linked in without its source.
        if args.package or args.source_archive:
            raise ValueError('A package or source archive cannot include a remix core from --remix-core-dir')
    if args.package and (args.profile!='release' or args.build!='native'):
        raise ValueError('Player packages require --profile release --build native')
    if args.title:args.title=args.title.resolve()
    if args.image:args.image=args.image.resolve()
    if args.nand:args.nand=args.nand.resolve()
    if args.shared_cache:os.environ['PSPLLR_SHARED_CACHE']=str(args.shared_cache.resolve())
    shared=shared_root()
    print('Shared build cache:',shared,'' if (shared/'upstream-exports').is_dir() else '(new: the first build downloads the sources and compiles everything)',flush=True)
    cache=Path(args.cache or os.environ.get('PSPLLR_BUILD_CACHE') or shared).resolve()
    if os.name=='nt' and args.build!='lle':
        problem=too_long(cache,shared,args.output.resolve(),args.build+('' if args.profile=='quick' else '-'+args.profile))
        if problem:sys.exit(problem)
    cache.mkdir(parents=True,exist_ok=True)
    temporary=cache/'tmp';temporary.mkdir(exist_ok=True)
    os.environ.update(TEMP=str(temporary),TMP=str(temporary))
    (cache/'logs').mkdir(exist_ok=True)
    os.environ['PSPLLR_BUILD_LOG']=str(cache/'logs'/'build.log')
    started=time.perf_counter();started_utc=datetime.now(timezone.utc).isoformat();success=False
    try:
        with cache_lock(cache):build(args,cache)
        success=True
    finally:
        output=args.output.resolve();output.mkdir(parents=True,exist_ok=True)
        receipt=dict(schema='pspllr.build-timings.v1',started_utc=started_utc,
            seconds=time.perf_counter()-started,success=success,phases=PHASE_TIMINGS)
        (output/'build-timings.json').write_text(json.dumps(receipt,indent=2)+'\n',encoding='utf-8')


def title_commit(title):
    """The title's commit; None for the menu or a title repository without commits."""
    if not title:return None
    result=subprocess.run(['git','-C',str(title.parent),'rev-parse','--verify','--quiet','HEAD^{commit}'],
        capture_output=True,text=True)
    if result.returncode not in (0,1):raise ValueError('Cannot read the title repository: '+result.stderr.strip())
    return result.stdout.strip() or None


def windows_icon_resource(cache,icon):
    """Use a distinct resource per icon so incremental links follow title changes."""
    if icon is None:return ''
    folder=cache/'icons'
    folder.mkdir(exist_ok=True)
    image=folder/(hashlib.sha256(icon).hexdigest()+'.ico')
    if not image.is_file() or image.read_bytes()!=icon:image.write_bytes(icon)
    resource=image.with_suffix('.rc')
    text=f'1 ICON "{image.as_posix()}"\n'
    if not resource.is_file() or resource.read_text(encoding='utf-8')!=text:
        resource.write_text(text,encoding='utf-8')
    return resource.as_posix()


def build(args,cache):
    configuration,optimization=profile_settings(args.profile)
    profile_suffix='' if args.profile=='quick' else '-'+args.profile
    if args.package:
        from native_package import verify_release_sources
        verify_release_sources(ENGINE,args.title,cache)
    if args.build=='lle':
        build=cache/('lle'+profile_suffix);cmake=tool('cmake',args.toolchain)
        flags=optimization+' -ffile-prefix-map='+ENGINE.as_posix()+'=/pspllr-engine'
        flags+=' -ffile-prefix-map='+cache.as_posix()+'=/pspllr-cache'
        flags+=' -ffile-prefix-map='+args.toolchain.as_posix()+'=/mingw'
        run([cmake,'-S',ENGINE,'-B',build,'-G','Ninja',
             '-DPSPLLR_BUILD=lle','-DCMAKE_BUILD_TYPE='+configuration,'-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF','-DBUILD_TESTING=OFF',
             '-DCMAKE_C_FLAGS_'+configuration.upper()+'='+flags,'-DCMAKE_CXX_FLAGS_'+configuration.upper()+'='+flags,
             '-DPSPRECOMP_BUILD_RUNTIME=ON','-DCMAKE_C_COMPILER='+str(tool('gcc',args.toolchain)),
             '-DCMAKE_CXX_COMPILER='+str(tool('g++',args.toolchain))])
        run([cmake,'--build',build,'--target','psp-runtime','-j',args.jobs])
        output=args.output.resolve();output.mkdir(parents=True,exist_ok=True)
        suffix='.exe' if os.name=='nt' else ''
        shutil.copy2(build/('runtime/psp-runtime'+suffix),output/('psp-runtime-lle'+suffix))
        from native_package import stage_imports
        stage_imports([output/('psp-runtime-lle'+suffix)],args.toolchain)
        return
    from pspllr_title import load, admit_image, source_file
    from upstream_source import RUNTIME_REVISION
    from native_source import materialize
    from guest_generate import generate
    from pspllr_mods import catalog, title_toggles
    from native_package import build_chd_reader
    chd_reader=None
    descriptor=load(args.title) if args.title else load(target='xmb')
    # IDs are restricted to tokens by pspllr_title. Compile the allowlist and
    # defaults so direct launches and older selections use the same settings.
    toggles=title_toggles(descriptor)
    from pspllr_wide_scene import load as load_wide_scene, rules_header
    scene=load_wide_scene(args.title) if args.title else None
    toggle_entries=','.join('{' + json.dumps(k) + ',' + json.dumps(v) + '}' for k,v in toggles.items())
    supersampling_supported=any(feature['id']=='psp.rendering.supersampling'
        for feature in catalog(descriptor['target'],descriptor)['features'])
    metadata=tomllib.loads(args.title.read_text(encoding='utf-8')) if args.title else {}
    icon=None
    if args.title:
        if os.name=='nt' and 'windows_icon' in metadata['build']:
            icon=source_file(args.title.parent,metadata['build']['windows_icon'],4*1024*1024)
        if args.nand:raise ValueError('A game needs only its disc image; --nand belongs to the system menu')
        if not args.image:raise ValueError('Supply the original ISO with --image (PowerShell: -Image)')
        from pspllr_image import plain_image
        chd_reader=phase('CHD reader',build_chd_reader,ENGINE,cache,args.toolchain,args.profile,phase('donor source',donor_source)/'ext/libchdr')
        os.environ['PSPLLR_CHD_READER']=str(chd_reader)
        args.image=phase('plain disc image',plain_image,args.image,cache/'image',descriptor)
        phase('input admission',admit_image,args.image,descriptor)
        relative=metadata['build']['coverage']
        source_file(args.title.parent,relative,4*1024*1024)
        coverage=args.title.parent/relative
    else:
        if not args.nand:raise ValueError('Supply the player NAND directory with --nand (PowerShell: -Nand)')
        phase('input admission',admit_image,args.nand/'flash0/vsh/module/vshmain.prx',descriptor)
        coverage=HERE/'coverage/psp-menu.json'
    shared=shared_root()
    upstream=phase('donor source',donor_source)
    generated,headers,generation=phase('input extraction and guest generation',generate,ENGINE,upstream,cache,args.toolchain,args.jobs,coverage,
        title=args.title,image=args.image,nand=args.nand)
    from pspllr_plans import emit_recipes
    plan_directory=phase('mod plan generation',emit_recipes,args.title,generation,cache,descriptor)
    from pspllr_localization import emit as emit_languages
    language_directory=phase('language packs',emit_languages,args.title,args.image,cache,descriptor)
    # Identity contains source contents and commits, never build-machine paths.
    # The debug server is compiled into every build except a player package.
    purpose='player' if args.package else 'developer'
    fingerprint=hashlib.sha256((RUNTIME_REVISION+args.build+args.profile+purpose+sha(generated)).encode())
    compiler_identity={}
    for language,name in (('c','gcc'),('cxx','g++')):
        compiler=tool(name,args.toolchain)
        compiler_identity[language]={key:subprocess.check_output([compiler,option],text=True).strip()
            for key,option in (('version','-dumpfullversion'),('target','-dumpmachine'))}
    fingerprint.update(json.dumps(compiler_identity,sort_keys=True).encode())
    fingerprint.update(Path(json.loads(generation.read_text())['input_record']).read_bytes())
    engine_commit=subprocess.check_output(['git','-C',str(ENGINE),'rev-parse','HEAD'],text=True).strip()
    fingerprint.update(engine_commit.encode())
    fingerprint.update(toggle_entries.encode())
    remix='off' if not args.visual_remix else 'core' if args.remix_core_dir else 'sample' if args.remix_sample_core else 'stub'
    if args.visual_remix:
        # Only a build that asks for the adapter reads its submodule.
        from native_source import REMIX_API_FILES
        fingerprint.update(('visual-remix:'+remix).encode())
        for name in REMIX_API_FILES:
            fingerprint.update(name.encode());fingerprint.update((ENGINE/'external/recomp-remix-api'/name).read_bytes())
    if icon is not None:fingerprint.update(icon)
    from native_source import SHARED_CORE_FILES
    for folder in (HERE,ENGINE/'external/recomp-persistence-core',ENGINE/'external/recomp-diagnostics-core',ENGINE/'external/recomp-mod-core',
                   *(ENGINE/'external'/core for core in sorted(SHARED_CORE_FILES))):
        for name in sorted(folder.rglob('*')):
            if name.is_file() and '__pycache__' not in name.parts and name.name!='.git':
                fingerprint.update(name.relative_to(folder).as_posix().encode());fingerprint.update(name.read_bytes())
    fingerprint.update((ENGINE/'runtime/src/runtime/path_report.h').read_bytes())
    if args.title:fingerprint.update(args.title.read_bytes())
    for name,data in sorted(headers.items()):
        fingerprint.update(name.encode());fingerprint.update(data)
    key=fingerprint.hexdigest();work=cache/'engine'/(args.build+profile_suffix)
    runtime=phase('host source',materialize,ENGINE,upstream,shared,work,game=bool(args.title),visual_remix=args.visual_remix,
        headers={**headers,'Core/PspllrWideRules.h':rules_header(scene)} if scene else headers)
    # Bounded translation units: no compiler process holds the whole program.
    import aot_units
    phase('native unit split',aot_units.install_file,generated,runtime,work/'native-units.json')
    def dependencies():
        with cache_lock(shared,'shared.lock'):return quick_ffmpeg(work/'Source',shared,args.toolchain,args.jobs,args.profile)
    ffmpeg=phase('FFmpeg',dependencies) if os.name=='nt' else None
    build=work/'build';cmake=tool('cmake',args.toolchain)
    # ccache names sources relative to the build folder, so map that spelling too. On Windows it
    # writes backslashes; without a leading slash the donor still finds a file's own name in it.
    flags=optimization+' -ffile-prefix-map='+runtime.parent.as_posix()+'=/pspllr-source -ffile-prefix-map=../Source=pspllr-source'
    flags+=' -ffile-prefix-map='+cache.as_posix()+'=/pspllr-cache -ffile-prefix-map='+shared.as_posix()+'=/pspllr-cache'
    flags+=' -ffile-prefix-map='+ENGINE.as_posix()+'=/pspllr-engine'
    flags+=' -ffile-prefix-map='+args.toolchain.as_posix()+'=/mingw'
    env=dict(os.environ,PATH=str(args.toolchain/'bin')+os.pathsep+os.environ['PATH'],**compiler_cache(work))
    icon_rc=windows_icon_resource(cache,icon)
    phase('native configure',run,[cmake,'-S',runtime,'-B',build,'-G','Ninja',
        '-DCMAKE_BUILD_TYPE='+configuration,'-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF',
        '-DCMAKE_C_FLAGS_'+configuration.upper()+'='+flags,'-DCMAKE_CXX_FLAGS_'+configuration.upper()+'='+flags,
        '-DCMAKE_EXE_LINKER_FLAGS='+('-Wl,--no-insert-timestamp' if os.name=='nt' else '-Wl,--disable-new-dtags'),
        *([] if os.name=='nt' else ['-DCMAKE_BUILD_WITH_INSTALL_RPATH=ON','-DCMAKE_INSTALL_RPATH=$ORIGIN/lib;$ORIGIN/../lib']),
        '-DCMAKE_C_COMPILER='+str(tool('gcc',args.toolchain)),
        '-DCMAKE_CXX_COMPILER='+str(tool('g++',args.toolchain)),
        '-DCMAKE_C_COMPILER_LAUNCHER='+str(tool('ccache',args.toolchain)),
        '-DCMAKE_CXX_COMPILER_LAUNCHER='+str(tool('ccache',args.toolchain)),
        # Two donor libraries would put a second ccache in front of this one.
        '-DUSE_CCACHE=OFF','-DCCACHE_FOUND=OFF',
        '-DHEADLESS=ON','-DHEADLESS_CROSS='+('ON' if os.name=='nt' else 'OFF'),'-DUNITTEST=OFF','-DBUILD_TESTING=OFF','-DUSE_DISCORD=OFF','-DUSE_SYSTEM_FFMPEG=ON',
        *(['-DFFMPEG_DIR='+str(ffmpeg)] if ffmpeg else []),'-DCMAKE_PREFIX_PATH='+str(args.toolchain),
        '-DPSPLLR_ICON_RC:FILEPATH='+icon_rc,
        '-DPSPLLR_ENGINE_ROOT='+str(ENGINE),'-DPSPLLR_BUILD_ID='+key,
        '-DPSPLLR_BUILD_PROFILE='+args.profile,'-DPSPLLR_OPTIMIZATION='+('-O2' if args.profile=='release' else '-Og'),
        '-DPSPLLR_UPSTREAM_REVISION='+RUNTIME_REVISION,
        '-DPSPLLR_INPUT_SHA256='+descriptor['input']['sha256'],
        '-DPSPLLR_REVIEW='+('OFF' if purpose=='player' else 'ON'),
        '-DPSPLLR_STOP_ON_MISS='+('1' if args.build=='qa-stop-on-miss' else '0'),
        '-DPSPLLR_HAS_TITLE_HOOKS='+('1' if headers else '0'),
        '-DTARGET='+descriptor['target'],'-DSSAA='+('true' if supersampling_supported else 'false'),
        '-DWIDESCREEN='+('true' if descriptor['widescreen_feature'] else 'false'),
        '-DTITLE_TOGGLES:STRING='+toggle_entries,
        '-DPSPLLR_ENABLE_VISUAL_REMIX='+('ON' if args.visual_remix else 'OFF'),
        '-DPSPLLR_REMIX_USE_SAMPLE_CORE='+('ON' if args.remix_sample_core else 'OFF'),
        '-DRECOMP_REMIX_CORE_DIR:PATH='+(args.remix_core_dir.as_posix() if args.remix_core_dir else ''),
        '-DDIAGNOSTICS='+('true' if descriptor['diagnostic_recording'] else 'false')],env=env)
    phase('native compilation',run,[cmake,'--build',build,'--target','PPSSPPHeadless','-j',args.jobs],env=env)
    output=args.output.resolve();output.mkdir(parents=True,exist_ok=True)
    record=dict(schema='pspllr.native-build.v2',target=descriptor['target'],preset=args.build,
        profile=args.profile,purpose=purpose,configuration=configuration,toolchain='mingw' if os.name=='nt' else 'gcc',compiler_identity=compiler_identity,upstream_revision=RUNTIME_REVISION,engine_commit=engine_commit,
        title_commit=title_commit(args.title),
        guest_source_sha256=sha(generated),cache_key=key,generation={k:v for k,v in json.loads(generation.read_text()).items() if k!='input_record'},
        supersampling_supported=supersampling_supported,visual_remix=remix)
    (output/'build.json').write_text(json.dumps(record,indent=2)+'\n',encoding='utf-8')
    from native_package import stage, corresponding_source
    launcher=phase('launcher and staging',stage,ENGINE,build,output,cache,args.toolchain,descriptor,args.title,
                   metadata.get('build',{}).get('executable','PSPMenu'),runtime_source=runtime,plan_directory=plan_directory,language_directory=language_directory,profile=args.profile,icon_rc=icon_rc,chd_reader=chd_reader)
    import pspllr_launcher as bridge
    record['ui_commit']=bridge.REVISION
    record['configured_profiles']={}
    for component,tree in (('runtime',build),('launcher',cache/'ui'/('build-host'+profile_suffix))):
        match=re.search(r'^CMAKE_BUILD_TYPE:STRING=(.*)$',(tree/'CMakeCache.txt').read_text(encoding='utf-8'),re.M)
        if not match or match[1]!=configuration:raise ValueError('Configured build quality differs from the engine profile: '+component)
        record['configured_profiles'][component]=match[1]
    (output/'build.json').write_text(json.dumps(record,indent=2)+'\n',encoding='utf-8')
    if args.source_archive:
        phase('corresponding source output',corresponding_source,args.source_archive,runtime,ENGINE,args.title,record,
            compiler_source=HERE/'third_party/allegrex-compiler')
    if args.package:
        from native_package import package
        phase('release packaging',package,args.package,output,build,ENGINE,args.title,cache)
    print('Shared launcher built:',launcher,flush=True)

if __name__=='__main__':main()
