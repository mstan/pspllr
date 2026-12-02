# SPDX-License-Identifier: MIT
"""Package the shared PSP launcher around a freshly built native runtime."""
from pathlib import Path
import hashlib
import json
import os
import re
import shutil
import subprocess
import urllib.request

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
    pending=list(map(Path,binaries));seen=set()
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
    while pending:
        binary=pending.pop()
        dependencies=subprocess.check_output([str(objdump),'-p',str(binary)],text=True,errors='replace')
        for name in re.findall(r'DLL Name:\s*(\S+)',dependencies):
            key=(str(binary.parent),name.lower())
            if key in seen:continue
            seen.add(key);source=toolchain/'bin'/name
            if source.is_file():
                target=binary.parent/name;copy_file(source,target);pending.append(target)
    for root in roots:
        for name in ('gcc-libs','winpthreads','libwinpthread'):
            source=toolchain/'share/licenses'/name
            if source.is_dir():shutil.copytree(source,root/'third_party/mingw'/name,dirs_exist_ok=True,copy_function=copy_file)


def build_launcher(engine, cache, toolchain):
    from native_build import run,tool
    import pspllr_launcher as bridge
    engine,cache,toolchain=map(Path,(engine,cache,toolchain))
    git=shutil.which('git')
    if not git:raise ValueError('Git is a declared build dependency')
    ui_root=cache/'ui';ui_source=ui_root/'source'
    if not (ui_source/'.git').exists():
        run([git,'clone','--filter=blob:none','--no-checkout',
             'https://github.com/RetroPortingToolKit/recomp-ui.git',ui_source])
    current=subprocess.run([git,'-C',ui_source,'rev-parse','HEAD'],capture_output=True,text=True)
    if current.stdout.strip()!=bridge.REVISION or not (ui_source/'recomp_ui.cmake').is_file():
        run([git,'-C',ui_source,'fetch','origin',bridge.REVISION])
        run([git,'-C',ui_source,'checkout','--detach',bridge.REVISION])
    identity=hashlib.sha256(bridge.REVISION.encode())
    for name in bridge.HOST_INPUTS:identity.update((engine/'tools/pspref'/name).read_bytes())
    identity.update(Path(__file__).read_bytes())
    identity.update(json.dumps(bridge.hash_provider_identity(git),sort_keys=True).encode())
    compiler=tool('g++',toolchain)
    identity.update((str(compiler.resolve())+str(compiler.stat().st_mtime_ns)).encode())
    # CMake binds a build tree to its source directory. Keep the small owned
    # provider export stable when another recursive clone reuses this cache.
    host=ui_root/'host'
    for name in (engine/'tools/pspref/psp_launcher').iterdir():
        if name.is_file():copy_file(name,host/name.name)
    build=ui_root/'build-host';stamp=build/'pspllr-build-input.txt';key=identity.hexdigest()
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
    flags='-Og -g0 -ffile-prefix-map='+cache.as_posix()+'=/pspllr-cache'
    flags+=' -ffile-prefix-map='+engine.as_posix()+'=/pspllr-engine'
    flags+=' -ffile-prefix-map='+toolchain.as_posix()+'=/mingw'
    env=dict(os.environ,PATH=str(toolchain/'bin')+os.pathsep+os.environ['PATH'])
    run([cmake,'-S',host,'-B',build,'-G','Ninja',
         '-DPSPLLR_ENGINE_ROOT='+str(engine),
         '-DPSPLLR_UI_SOURCE='+str(prepared),'-DCMAKE_BUILD_TYPE=Debug',
         '-DCMAKE_C_COMPILER='+str(tool('gcc',toolchain)),
         '-DCMAKE_CXX_COMPILER='+str(tool('g++',toolchain)),
         '-DCMAKE_C_FLAGS_DEBUG='+flags,'-DCMAKE_CXX_FLAGS_DEBUG='+flags,
         '-DCMAKE_EXE_LINKER_FLAGS='+('-Wl,--no-insert-timestamp' if os.name=='nt' else ''),
         '-DCMAKE_PREFIX_PATH='+str(toolchain),'-DBUILD_TESTING=OFF'],env=env)
    run([cmake,'--build',build,'--target','pspllr_launcher','-j','2'],env=env)
    copy_file(prepared/'pspllr-ui.json',build/'third_party/recomp-ui/pspllr-ui.json')
    stamp.write_text(key+'\n')
    return build


def stage(engine, runtime_build, output, cache, toolchain, descriptor, title=None, executable='PSPMenu', *, runtime_source,plan_directory=None):
    from native_build import extract,sha
    import pspllr_launcher as bridge
    engine,output,cache,toolchain=map(Path,(engine,output,cache,toolchain))
    build=build_launcher(engine,cache,toolchain)
    output.mkdir(parents=True,exist_ok=True)
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_. -]{0,79}',executable):
        raise ValueError('Invalid declared executable name')
    suffix='.exe' if os.name=='nt' else ''
    launcher_name=executable+suffix
    copy_file(build/('pspllr_launcher'+suffix),output/launcher_name)
    native=output/'native';native.mkdir(exist_ok=True)
    copy_file(Path(runtime_build)/('PSPLLR'+suffix),native/('PSPLLR'+suffix))
    shutil.copytree(Path(runtime_build)/'assets',native/'assets',dirs_exist_ok=True,copy_function=copy_file)
    for directory in ('assets','third_party'):
        if (build/directory).is_dir():shutil.copytree(build/directory,output/directory,dirs_exist_ok=True,copy_function=copy_file)
    notices=output/'notices';notices.mkdir(exist_ok=True)
    for path in Path(runtime_source).rglob('*'):
        if path.is_file() and (path.name.upper().startswith(('LICENSE','COPYING','NOTICE')) or path.name=='copyright'):
            copy_file(path,notices/'runtime'/path.relative_to(runtime_source))
    copy_file(engine/'tools/pspref/runtime/README.md',notices/'PSPLLR-SOURCE-PROVENANCE.md')
    copy_file(engine/'tools/pspref/third_party/allegrex-compiler/LICENSE',notices/'allegrex-compiler/LICENSE')
    for core in ('recomp-persistence-core','recomp-diagnostics-core','recomp-mod-core'):
        copy_file(engine/'external'/core/'LICENSE',output/'third_party'/core/'LICENSE')
    for name in ('SDL2.dll','libwinpthread-1.dll','SDL2-LICENSE.txt','PSPLLR-LAUNCHER-NOTICE.md'):
        if (build/name).is_file():copy_file(build/name,output/name)
    if (build/'SDL2.dll').is_file():copy_file(build/'SDL2.dll',native/'SDL2.dll')
    stage_imports([output/launcher_name,native/('PSPLLR'+suffix)],toolchain)
    host=output/'tools/pspref'
    for relative in ('pspllr_launcher.py','pspllr_title.py','pspllr_mods.py','pspllr_plans.py','mods/catalog.json'):
        copy_file(engine/'tools/pspref'/relative,host/relative)
    if plan_directory:shutil.copytree(plan_directory,output/'mods/plans',dirs_exist_ok=True,copy_function=copy_file)
    if title and descriptor.get('cover'):
        copy_file(Path(title).parent/descriptor['cover']['path'],output/'assets/img/boxart.jpg')
        copy_file(Path(title).parent/descriptor['cover']['notice_path'],output/'assets/img/BOXART-NOTICE.md')
    (output/'title.json').write_text(json.dumps(descriptor,indent=2)+'\n',encoding='utf-8')
    (output/'launcher-target.txt').write_text(descriptor['target']+'\n',encoding='utf-8')
    if os.name=='nt':
        archive=cache/'dependencies'/f'python-{PYTHON_VERSION}-embed-amd64.zip'
        if not archive.is_file():
            urllib.request.urlretrieve(f'https://www.python.org/ftp/python/{PYTHON_VERSION}/{archive.name}',archive)
        if sha(archive)!=PYTHON_SHA256:raise ValueError('Bundled Python dependency digest mismatch')
        if not (output/'python/pythonw.exe').is_file():extract(archive,output/'python')
    else:
        python=output/'python/bin/python3';python.parent.mkdir(parents=True,exist_ok=True)
        python.write_text('#!/bin/sh\nexec /usr/bin/python3 "$@"\n',encoding='utf-8')
        python.chmod(0o755)
    return output/launcher_name


def corresponding_source(output, runtime, engine, title, record, *, compiler_source):
    """Release output only: prepared runtime and its committed build recipe.

    The private input-generation cache (ELFs, relocated images and NAND data)
    is deliberately outside this archive. Players supply the original inputs.
    """
    import zipfile
    output=Path(output).resolve();output.parent.mkdir(parents=True,exist_ok=True)
    with zipfile.ZipFile(output,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=1) as archive:
        for name in sorted(Path(runtime).rglob('*')):
            if name.is_file():archive.write(name,'Source/runtime/'+name.relative_to(runtime).as_posix())
        for repository,prefix in ((engine,'Source/engine'),*(([(Path(title).parent,'Source/title')] if title else []))):
            paths=subprocess.check_output(['git','-C',str(repository),'ls-files','-z'],text=True).split('\0')
            for relative in paths:
                name=repository/relative
                if relative and name.is_file() and name.name!='.git':archive.write(name,prefix+'/'+relative)
        for relative in ('recomp/allegrex.py','recomp/emitc.py','LICENSE'):
            archive.write(Path(compiler_source)/relative,'Source/compiler/'+relative)
        archive.writestr('build.json',json.dumps(record,indent=2)+'\n')
