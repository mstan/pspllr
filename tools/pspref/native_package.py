# SPDX-License-Identifier: MIT
"""Package the shared PSP launcher around a freshly built native runtime."""
from pathlib import Path
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'external/recomp-platform-core'))
from recomp_archive import stage_payload, write_entries
from recomp_build import build_command, configure_command, job_count
from recomp_toolchain import cmake_compiler_args, extract_pinned, fetch_pinned
from recomp_windows import stage_sdk_imports

PYTHON_VERSION='3.12.5'
PYTHON_SHA256='54d4a758fbc87bd425a32b2f390077e6e8c2c0155d9907739240322ee84e44ab'

def copy_file(source,target):
    source,target=Path(source),Path(target)
    target.parent.mkdir(parents=True,exist_ok=True)
    if not target.is_file() or source.read_bytes()!=target.read_bytes():shutil.copy2(source,target)
    return str(target)


def stage_imports(binaries,toolchain):
    """Strip private debug metadata, then stage Windows imports if applicable."""
    from native_build import run,tool
    if os.name!='nt':
        for binary in binaries:run([tool('strip',Path(toolchain)),'--strip-debug',binary])
        return
    toolchain=Path(toolchain);objdump=tool('objdump',toolchain)
    pending=list(map(Path,binaries))
    # Prebuilt MinGW CRT objects carry their own DWARF source paths even with
    # -g0 on our sources. Remove debug metadata from the built player EXEs.
    # Keep the cache's symbols and third-party redistributables unchanged.
    for binary in pending:
        if binary.suffix.lower()=='.exe':
            run([tool('strip',toolchain),'--strip-debug',binary],env=dict(os.environ,SOURCE_DATE_EPOCH='0'))
            # MinGW's precompiled CRT also uses __FILE__ in tls_atexit.c's
            # assertions. Prefix maps cannot change an already compiled CRT.
            # Normalize only this diagnostic literal, keeping its length and
            # suffix offsets intact; never change instructions or PE addresses.
            data=binary.read_bytes()
            suffix=b'mingw-w64-crt/crt/tls_atexit.c'
            pattern=rb'[A-Za-z]:[/\\][^\x00\r\n"<>|]*?/mingw-w64-crt/crt/tls_atexit\.c\x00'
            normalized=re.sub(pattern,lambda m:suffix.rjust(len(m[0])-1,b' ')+b'\0',data)
            if normalized!=data:binary.write_bytes(normalized)
    roots={binary.parent for binary in pending}
    stage_sdk_imports(pending, toolchain/'bin', objdump=objdump, copy_file=copy_file)
    for root in roots:
        for name in ('gcc-libs','winpthreads','libwinpthread'):
            source=toolchain/'share/licenses'/name
            if source.is_dir():shutil.copytree(source,root/'third_party/mingw'/name,dirs_exist_ok=True,copy_function=copy_file)


def build_chd_reader(engine, cache, toolchain, profile, libchdr, *, jobs=None):
    """pspllr-chd, which reads a CHD for pspllr_image.py: at a build's start and beside the packaged menu."""
    from native_build import run,tool,profile_settings,compiler_cache,compiler_args
    from native_source import copy_changed
    # CMake ties a build folder to its source path: a copy here keeps that path when another clone uses this cache.
    source=cache/'chd/source';build=cache/'chd'/('build-'+profile)
    for name in ('CMakeLists.txt','pspllr_chd.c'):copy_changed(engine/'tools/pspref/chd'/name,source/name)
    suffix='.exe' if os.name=='nt' else ''
    configuration,optimization=profile_settings(profile)
    flags=optimization+' -ffile-prefix-map='+Path(libchdr).as_posix()+'=/pspllr-source/ext/libchdr -ffile-prefix-map='+source.as_posix()+'=/pspllr-chd'
    env=dict(os.environ,PATH=str(toolchain/'bin')+os.pathsep+os.environ['PATH'],**compiler_cache(cache/'chd'))
    cmake=tool('cmake',toolchain)
    run(configure_command(cmake,source,build,['-DPSPLLR_LIBCHDR='+Path(libchdr).as_posix(),'-DCMAKE_BUILD_TYPE='+configuration,
         *compiler_args(toolchain,build),
         '-DCMAKE_C_COMPILER_LAUNCHER='+str(tool('ccache',toolchain)),'-DCMAKE_C_FLAGS_'+configuration.upper()+'='+flags,
         '-DCMAKE_EXE_LINKER_FLAGS='+('-Wl,--no-insert-timestamp' if os.name=='nt' else '-Wl,--disable-new-dtags'),
         # It is packaged as tools/pspref/pspllr-chd and finds the packaged libraries from there.
         *([] if os.name=='nt' else ['-DCMAKE_BUILD_WITH_INSTALL_RPATH=ON','-DCMAKE_INSTALL_RPATH=$ORIGIN/../../lib']),'-DBUILD_TESTING=OFF'],env=env),env=env)
    run(build_command(cmake,build,'pspllr-chd',jobs=job_count(jobs,default=2)),env=env)
    return build/('pspllr-chd'+suffix)


def build_launcher(engine, cache, toolchain, profile='quick', *, icon_rc='', libraries=None,jobs=None):
    from native_build import run,tool,profile_settings,compiler_cache,compiler_args
    from upstream_source import AS_COMMITTED
    import pspllr_launcher as bridge
    engine,cache,toolchain=map(Path,(engine,cache,toolchain))
    git=shutil.which('git')
    if not git:raise ValueError('Git is a declared build dependency')
    ui_root=cache/'ui';ui_source=ui_root/'source'
    if not (ui_source/'.git').exists():
        run([git,'clone',*AS_COMMITTED,'--filter=blob:none','--no-checkout',
             'https://github.com/RetroPortingToolKit/recomp-ui.git',ui_source])
    current=subprocess.run([git,'-C',ui_source,'rev-parse','HEAD'],capture_output=True,text=True)
    if current.stdout.strip()!=bridge.REVISION or not (ui_source/'recomp_ui.cmake').is_file():
        run([git,'-C',ui_source,'fetch','origin',bridge.REVISION])
        run([git,'-C',ui_source,'checkout','--detach',bridge.REVISION])
    identity=hashlib.sha256(bridge.REVISION.encode())
    identity.update(profile.encode())
    for name in bridge.HOST_INPUTS:identity.update((engine/'tools/pspref'/name).read_bytes())
    identity.update(Path(__file__).read_bytes())
    identity.update(json.dumps(bridge.hash_provider_identity(git),sort_keys=True).encode())
    identity.update(json.dumps(bridge.image_provider_identity(git),sort_keys=True).encode())
    compiler=tool('g++',toolchain)
    identity.update((str(compiler.resolve())+str(compiler.stat().st_mtime_ns)).encode())
    # CMake binds a build tree to its source directory. Keep the small owned
    # provider export stable when another recursive clone reuses this cache.
    host=ui_root/'host'
    for name in (engine/'tools/pspref/psp_launcher').iterdir():
        if name.is_file():copy_file(name,host/name.name)
    build=ui_root/('build-host' if profile=='quick' else 'build-host-'+profile);stamp=build/'pspllr-build-input.txt'
    # The UI source export stays shared across titles. Only the link input varies.
    launcher_identity=identity.copy()
    if icon_rc:launcher_identity.update(Path(icon_rc).name.encode())
    if libraries:launcher_identity.update(Path(libraries).name.encode())
    key=launcher_identity.hexdigest()
    suffix='.exe' if os.name=='nt' else ''
    if (build/('pspllr_launcher'+suffix)).is_file() and stamp.is_file() and stamp.read_text().strip()==key:
        print('Reusing the shared PSP launcher build',flush=True)
        return build
    exported=ui_root/'exports'/identity.hexdigest()[:20]
    if not exported.exists():bridge.prepare(ui_source,exported,git)
    # Keep source paths and unchanged file mtimes stable when only the Python
    # host changes. A new host receipt does not require recompiling shared UI.
    selected=ui_root/'prepared-source.txt';name=bridge.REVISION
    if selected.is_file():
        candidate=selected.read_text().strip()
        if re.fullmatch(r'[0-9a-f]{20,40}',candidate):
            receipt=ui_root/'prepared'/candidate/'pspllr-ui.json'
            if receipt.is_file() and json.loads(receipt.read_text())['revision']==bridge.REVISION:name=candidate
    prepared=ui_root/'prepared'/name
    shutil.copytree(exported,prepared,dirs_exist_ok=True,copy_function=copy_file)
    selected.write_text(name+'\n')
    cmake=tool('cmake',toolchain)
    configuration,optimization=profile_settings(profile)
    # ccache names sources relative to the build folder, so map that spelling too.
    flags=optimization+' -ffile-prefix-map='+cache.as_posix()+'=/pspllr-cache -ffile-prefix-map=../=pspllr-cache/ui/'
    flags+=' -ffile-prefix-map='+engine.as_posix()+'=/pspllr-engine'
    flags+=' -ffile-prefix-map='+toolchain.as_posix()+'=/mingw'
    env=dict(os.environ,PATH=str(toolchain/'bin')+os.pathsep+os.environ['PATH'],**compiler_cache(ui_root))
    run(configure_command(cmake,host,build,[
         '-DPSPLLR_ICON_RC:FILEPATH='+icon_rc,
         '-DPSPLLR_ENGINE_ROOT='+str(engine),
         '-DPSPLLR_UI_SOURCE='+str(prepared),'-DCMAKE_BUILD_TYPE='+configuration,
         '-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=OFF',
         *compiler_args(toolchain,build), *cmake_compiler_args(launcher=tool('ccache',toolchain)),
         '-DCMAKE_C_FLAGS_'+configuration.upper()+'='+flags,'-DCMAKE_CXX_FLAGS_'+configuration.upper()+'='+flags,
         '-DCMAKE_EXE_LINKER_FLAGS='+('-Wl,--no-insert-timestamp' if os.name=='nt' else '-Wl,--disable-new-dtags'),
         *([] if os.name=='nt' else ['-DCMAKE_BUILD_WITH_INSTALL_RPATH=ON','-DCMAKE_INSTALL_RPATH=$ORIGIN/lib;$ORIGIN/../lib']),
         '-DCMAKE_PREFIX_PATH='+';'.join(map(str,filter(None,(libraries,toolchain)))),'-DBUILD_TESTING=OFF'],env=env),env=env)
    run(build_command(cmake,build,'pspllr_launcher',jobs=job_count(jobs,default=2)),env=env)
    copy_file(prepared/'pspllr-ui.json',build/'third_party/recomp-ui/pspllr-ui.json')
    stamp.write_text(key+'\n')
    return build


ATLASES='*_atlas.*'


def copy_assets(source, target):
    """The runtime's assets without the donor's font atlases: nothing uses those, and a build folder or
    a package from before may still hold them."""
    shutil.copytree(source,target,dirs_exist_ok=True,copy_function=copy_file,ignore=shutil.ignore_patterns(ATLASES))
    for stale in Path(target).glob(ATLASES):stale.unlink()


def stage_python(cache, destination):
    archive = cache / f'python-{PYTHON_VERSION}-embed-amd64.zip'
    fetch_pinned(f'https://www.python.org/ftp/python/{PYTHON_VERSION}/{archive.name}',
                 PYTHON_SHA256, archive)
    # An incremental stage may have a launcher but an incomplete runtime.
    with tempfile.TemporaryDirectory(dir=cache) as folder:
        runtime = extract_pinned(archive, PYTHON_SHA256, Path(folder) / 'python',
                                 required=('pythonw.exe', 'LICENSE.txt'))
        shutil.copytree(runtime, destination, dirs_exist_ok=True, copy_function=copy_file)


def stage(engine, runtime_build, output, cache, toolchain, descriptor, title=None, executable='PSPMenu', *, runtime_source,plan_directory=None,language_directory=None,profile='quick',icon_rc='',chd_reader=None,libraries=None,jobs=None):
    import pspllr_launcher as bridge
    engine,output,cache,toolchain=map(Path,(engine,output,cache,toolchain))
    build=build_launcher(engine,cache,toolchain,profile,icon_rc=icon_rc,libraries=libraries,jobs=jobs)
    output.mkdir(parents=True,exist_ok=True)
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_. -]{0,79}',executable):
        raise ValueError('Invalid declared executable name')
    suffix='.exe' if os.name=='nt' else ''
    launcher_name=executable+suffix
    copy_file(build/('pspllr_launcher'+suffix),output/launcher_name)
    native=output/'native';native.mkdir(exist_ok=True)
    copy_file(Path(runtime_build)/('PSPLLR'+suffix),native/('PSPLLR'+suffix))
    copy_assets(Path(runtime_build)/'assets',native/'assets')
    for directory in ('assets','third_party'):
        if (build/directory).is_dir():shutil.copytree(build/directory,output/directory,dirs_exist_ok=True,copy_function=copy_file)
    notices=output/'notices';notices.mkdir(exist_ok=True)
    for name in json.loads((Path(runtime_source).parents[1]/'notices.json').read_text()):
        copy_file(Path(runtime_source)/name,notices/'runtime'/name)
    copy_file(engine/'tools/pspref/runtime/README.md',notices/'PSPLLR-SOURCE-PROVENANCE.md')
    copy_file(engine/'tools/pspref/third_party/allegrex-compiler/LICENSE',notices/'allegrex-compiler/LICENSE')
    for core in ('recomp-persistence-core','recomp-diagnostics-core','recomp-mod-core','recomp-input-core',
                 'recomp-audio-core','recomp-presentation-core'):
        copy_file(engine/'external'/core/'LICENSE',output/'third_party'/core/'LICENSE')
    # Only the image core's separately MIT-licensed Python ISO/CSO reader is used.
    for name in ('LICENSES/MATTHEW-STANLEY-MIT.txt','LICENSE-SCOPE.md'):
        copy_file(engine/'external/recomp-image-core'/name,output/'third_party/recomp-image-core'/Path(name).name)
    for name in ('SDL2.dll','libwinpthread-1.dll','SDL2-LICENSE.txt','PSPLLR-LAUNCHER-NOTICE.md'):
        if (build/name).is_file():copy_file(build/name,output/name)
    if (build/'SDL2.dll').is_file():copy_file(build/'SDL2.dll',native/'SDL2.dll')
    stage_imports([output/launcher_name,native/('PSPLLR'+suffix)],toolchain)
    host=output/'tools/pspref'
    for relative in ('pspllr_launcher.py','pspllr_title.py','image_source.py','pspllr_image.py','pspllr_saves.py','pspllr_mods.py','pspllr_plans.py','pspllr_archive.py','pspllr_inputs.py','mods/catalog.json'):
        copy_file(engine/'tools/pspref'/relative,host/relative)
    # pspllr_image.py uncompresses a CSO or ZSO with the shared image core's Python reader.
    from image_source import FILES as IMAGE_READER
    for relative in IMAGE_READER:
        copy_file(engine/'external/recomp-image-core/python'/relative,host/relative)
    if chd_reader:copy_file(chd_reader,host/Path(chd_reader).name)
    if plan_directory:shutil.copytree(plan_directory,output/'mods/plans',dirs_exist_ok=True,copy_function=copy_file)
    shutil.rmtree(output/'mods/localization',ignore_errors=True) # a language that was taken out must not stay
    if language_directory:
        shutil.copytree(language_directory,output/'mods/localization',ignore=shutil.ignore_patterns('notices'),copy_function=copy_file)
        if (Path(language_directory)/'notices').is_dir():shutil.copytree(Path(language_directory)/'notices',notices/'localization',dirs_exist_ok=True,copy_function=copy_file)
    if title and descriptor.get('cover'):
        copy_file(Path(title).parent/descriptor['cover']['path'],output/'assets/img/boxart.jpg')
        copy_file(Path(title).parent/descriptor['cover']['notice_path'],output/'assets/img/BOXART-NOTICE.md')
    if title:player_readme(title,output)
    (output/'title.json').write_text(json.dumps(descriptor,indent=2)+'\n',encoding='utf-8')
    (output/'launcher-target.txt').write_text(descriptor['target']+'\n',encoding='utf-8')
    if os.name=='nt':
        from native_build import shared_root
        stage_python(shared_root() / 'dependencies', output / 'python')
    else:
        from linux_package import stage as stage_linux
        from native_build import tool
        stage_linux(output,[output/launcher_name,native/('PSPLLR'+suffix),*([host/Path(chd_reader).name] if chd_reader else [])],tool('strip',toolchain),libraries)
    licenses=output/'licenses';licenses.mkdir(exist_ok=True)
    for name in ('notices','third_party'):
        if (output/name).is_dir():shutil.copytree(output/name,licenses/name,dirs_exist_ok=True,copy_function=copy_file)
    if (output/'python/LICENSE.txt').is_file():copy_file(output/'python/LICENSE.txt',licenses/'python/LICENSE.txt')
    return output/launcher_name


def player_readme(title,output):
    """What a title tells its players, beside the executable: [release] player_readme in game.toml."""
    import tomllib
    title=Path(title);name=tomllib.loads(title.read_text(encoding='utf-8')).get('release',{}).get('player_readme')
    if name is None:return None
    source=(title.parent/name).resolve() if type(name) is str else None
    if not source or not source.is_relative_to(title.parent.resolve()) or source.suffix!='.txt' or not source.is_file():
        raise ValueError('A player readme is a text file inside the title')
    return copy_file(source,Path(output)/'README.txt')


def _default_commit(repository):
    """Require fetched default-branch history and a pristine source checkout."""
    repository=Path(repository)
    def git(*arguments):
        return subprocess.check_output(['git','-C',str(repository),*arguments],text=True).strip()
    if git('status','--porcelain','--untracked-files=all'):
        raise ValueError('Release sources must be clean: '+str(repository))
    head=git('rev-parse','HEAD')
    default=git('symbolic-ref','refs/remotes/origin/HEAD')
    branch=default.removeprefix('refs/remotes/origin/')
    subprocess.run(['git','-C',str(repository),'fetch','origin',branch],check=True)
    result=subprocess.run(['git','-C',str(repository),'merge-base','--is-ancestor',head,default])
    if result.returncode:
        raise ValueError('Release source is outside the fetched default branch: '+str(repository))
    return head


def verify_release_sources(engine,title,cache,*,verify_ui=False):
    """No release may depend on a dirty tree, side branch or mismatched pin."""
    import tomllib
    engine=Path(engine)
    commit=_default_commit(engine)
    identities={'engine_commit':commit,'title_commit':None}
    if title:
        title=Path(title);root=title.parent
        identities['title_commit']=_default_commit(root)
        manifest=tomllib.loads(title.read_text(encoding='utf-8'))
        pins=re.findall(r'(?m)^\s*sha\s*=\s*"?([0-9a-f]{40})"?\s*$',
            (root/manifest['engine']['pin_file']).read_text(encoding='utf-8'))
        if len(pins)!=1:raise ValueError('Release title needs one declared engine SHA')
        pin=pins[0]
        link=subprocess.check_output(['git','-C',str(root),'rev-parse','HEAD:'+manifest['engine']['submodule']],text=True).strip()
        if pin!=commit or link!=commit:
            raise ValueError('Release engine checkout, gitlink and manifest pin must agree')
    modules=subprocess.check_output(['git','-C',str(engine),'submodule','status','--recursive'],text=True)
    if any(line and line[0]!=' ' for line in modules.splitlines()):
        raise ValueError('Release submodules must be initialized at their tracked pins')
    for line in modules.splitlines():
        fields=line.split()
        if len(fields)>1:_default_commit(engine/fields[1])
    ui=Path(cache)/'ui/source'
    if verify_ui:
        if not ui.is_dir():raise ValueError('The pinned shared UI has not been built')
        import pspllr_launcher as bridge
        revision=subprocess.check_output(['git','-C',str(ui),'rev-parse','HEAD'],text=True).strip()
        if revision!=bridge.REVISION:raise ValueError('Release UI cache differs from the tracked engine pin')
        _default_commit(ui)
        identities['ui_commit']=revision
    return identities


def package_format(archive):
    """The kind of package a file name asks for; known before anything is compiled."""
    kinds={'.zip':'zip'} if os.name=='nt' else {'.appimage':'AppImage','.run':'run'}
    suffix=Path(archive).suffix
    if suffix.lower() not in kinds:
        raise ValueError(('Windows packages use .zip' if os.name=='nt' else 'Linux packages use .AppImage or .run')+', not '+repr(suffix))
    return kinds[suffix.lower()]


def package(archive,output,runtime_build,engine,title,cache):
    """Archive a staged optimized player; a quick CMake tree is never accepted."""
    archive,output=Path(archive),Path(output)
    kind=package_format(archive)
    record=json.loads((output/'build.json').read_text(encoding='utf-8'))
    if record.get('profile')!='release' or record.get('preset')!='native':
        raise ValueError('Refusing to package a quick or QA build')
    if (record.get('purpose')!='player' or
            not re.search(r'^PSPLLR_REVIEW:BOOL=OFF$',(Path(runtime_build)/'CMakeCache.txt').read_text(encoding='utf-8'),re.M)):
        raise ValueError('Refusing to package a developer build: it contains the debug server')
    trees=[Path(runtime_build),Path(cache)/'ui/build-host-release']
    for tree in trees:
        contents=(tree/'CMakeCache.txt').read_text(encoding='utf-8')
        if not re.search(r'^CMAKE_BUILD_TYPE:STRING=Release$',contents,re.M):
            raise ValueError('Refusing to package a non-Release CMake tree: '+str(tree))
        for language in ('C','CXX'):
            match=re.search(r'^CMAKE_'+language+r'_FLAGS_RELEASE:STRING=(.*)$',contents,re.M)
            if not match or '-O2' not in match[1] or '-Og' in match[1] or '-O0' in match[1]:
                raise ValueError('Release compiler flags do not match the optimized engine profile')
    identities=verify_release_sources(engine,title,cache,verify_ui=True)
    if any(record.get(name)!=commit for name,commit in identities.items()):
        raise ValueError('Staged release identities differ from their source checkouts')
    if archive.exists():raise ValueError('Refusing to overwrite an existing package: '+str(archive))
    files=sorted(name for name in output.rglob('*') if name.is_file())
    for name in files:
        relative=name.relative_to(output)
        if name.is_symlink() or set(relative.parts)&{'.git','UserData','Launches','__pycache__'} or name.suffix.lower() in ('.iso','.chd','.cso','.pbp','.prx','.elf','.inl'):
            raise ValueError('Private input, generated source or user data in player staging: '+str(relative))
    archive.parent.mkdir(parents=True,exist_ok=True)
    provenance = dict(sources=identities, notices=('notices/PSPLLR-SOURCE-PROVENANCE.md',
                                                   'notices/allegrex-compiler/LICENSE'))
    if os.name=='nt':
        data = stage_payload(output, files=(name.relative_to(output) for name in files), **provenance)
        write_entries(archive, data, prefix=output.name, level=6)
    else:
        import tomllib
        declared=tomllib.loads(Path(title).read_text(encoding='utf-8'))['build'] if title else {'executable':'PSPMenu'}
        executable=declared['executable']
        if kind=='AppImage':
            from linux_appimage import write
            from native_build import shared_root
            from pspllr_title import source_file
            icon=source_file(Path(title).parent,declared['windows_icon'],4*1024*1024) if 'windows_icon' in declared else None
            write(archive,output,files,executable,shared_root()/'downloads',icon)
        else:
            from linux_run_package import write
            write(archive,output,files,executable,**provenance)


def corresponding_source(output, runtime, engine, title, record, *, compiler_source):
    """Release output only: prepared runtime and its committed build recipe.

    The private input-generation cache (ELFs, relocated images and NAND data)
    is deliberately outside this archive. Players supply the original inputs.
    """
    import aot_units
    output=Path(output).resolve();output.parent.mkdir(parents=True,exist_ok=True)

    def sources():
        for name in sorted(Path(runtime).rglob('*')):
            relative=name.relative_to(runtime).as_posix()
            if name.is_file() and not aot_units.generated(relative):
                yield 'Source/runtime/'+relative, name
        for repository,prefix in ((engine,'Source/engine'),*(([(Path(title).parent,'Source/title')] if title else []))):
            paths=subprocess.check_output(['git','-C',str(repository),'ls-files','-z'],text=True).split('\0')
            for relative in paths:
                name=repository/relative
                if relative and name.is_file() and name.name!='.git':
                    yield prefix+'/'+relative, name
        for relative in ('recomp/allegrex.py','recomp/emitc.py','LICENSE'):
            yield 'Source/compiler/'+relative, Path(compiler_source)/relative
        yield 'build.json', (json.dumps(record,indent=2)+'\n').encode()

    write_entries(output, sources(), level=1, exclusive=False)
