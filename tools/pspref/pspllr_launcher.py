# SPDX-License-Identifier: MIT
"""Pinned shared recomp-ui PSP profile and thin private session handoff."""
import argparse
import copy
import hashlib
import io
import json
import os
from pathlib import Path, PurePosixPath
import queue
import shutil
import stat
import subprocess
import sys
import tempfile
import threading
import time
import zipfile

REVISION = 'a1129a3a34ec6e3de0e25950c1d850ed1037e06c'
HERE = Path(__file__).resolve().parent
# The packaged interpreter runs in isolated mode. Only this shipped bridge
# directory is an import root; the working directory and PYTHONPATH stay out.
sys.path.insert(0, str(HERE))
REPO = HERE.parents[1]
ADAPTER = HERE / 'psp_launcher'
HASH_ROOT = REPO / 'external/recomp-mod-core'
HASH_REVISION = '7bf874d692243bba04edba9c277bb6b28153a5d8'
HASH_FILES = ('LICENSE', 'cmake/RecompModHash.cmake',
              'include/recomp_mod/sha256.h', 'src/rmod_sha256.c')
# pspllr_image.py uncompresses with the MIT Python reader of the image core.
IMAGE_ROOT = REPO / 'external/recomp-image-core'
IMAGE_REVISION = '3990cc4e4025e9341b56c41787d45e918596992f'
IMAGE_FILES = ('LICENSE-SCOPE.md', 'LICENSES/MATTHEW-STANLEY-MIT.txt',
               'python/recomp_image/__init__.py', 'python/recomp_image/compressed_iso.py')
from pspllr_title import load as load_title, validate as validate_title, admit_image
SOURCES = ('auto', 'keyboard', 'gamepad', 'none', 'sdl')
HOST_INPUTS = ('pspllr_launcher.py','pspllr_title.py','image_source.py','pspllr_image.py','pspllr_saves.py','pspllr_inputs.py','pspllr_mods.py','pspllr_plans.py','pspllr_archive.py','source_build.py','source_package/Build.cmd','mods/catalog.json','mods/PspllrMods.h',
               *('psp_launcher/'+name for name in ('CMakeLists.txt','launcher.cpp','host.h',
                  'sha256_stream.h','standalone_bootstrap.h','standalone_bootstrap_test.cpp','title_fixture.py','NOTICE.md','README.md','test_launcher.py')))



def digest(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def hash_provider_identity(git='git'):
    if subprocess.check_output([git, '-C', str(HASH_ROOT), 'rev-parse', 'HEAD'], text=True).strip() != HASH_REVISION:
        raise ValueError('Unreviewed portable hash provider revision')
    subprocess.run([git, '-C', str(HASH_ROOT), 'diff', '--quiet', 'HEAD', '--', *HASH_FILES], check=True)
    return dict(revision=HASH_REVISION, files={name: digest(HASH_ROOT/name) for name in HASH_FILES})


def image_provider_identity(git='git'):
    if subprocess.check_output([git, '-C', str(IMAGE_ROOT), 'rev-parse', 'HEAD'], text=True).strip() != IMAGE_REVISION:
        raise ValueError('Unreviewed image core revision')
    subprocess.run([git, '-C', str(IMAGE_ROOT), 'diff', '--quiet', 'HEAD', '--', *IMAGE_FILES], check=True)
    return dict(revision=IMAGE_REVISION, files={name: digest(IMAGE_ROOT/name) for name in IMAGE_FILES})


def prepare(source, output, git='git', cover_asset=None, descriptor=None):
    source, output = Path(source).resolve(), Path(output).resolve()
    if output.exists() or output.is_relative_to(source) or source.is_relative_to(output) or output.is_relative_to(REPO):
        raise ValueError('Use a fresh private dependency folder outside both repositories')
    hash_provider = hash_provider_identity(git)
    image_provider = image_provider_identity(git)
    if subprocess.check_output([git,'-C',str(source),'rev-parse','HEAD'],text=True).strip() != REVISION:
        raise ValueError('Unreviewed shared recomp-ui revision')
    subprocess.run([git,'-C',str(source),'diff','--quiet','HEAD','--'],check=True)
    archive = subprocess.check_output([git,'-c','core.autocrlf=false','-C',str(source),'archive','--format=zip',REVISION])
    with zipfile.ZipFile(io.BytesIO(archive)) as z:
        files = {}
        for item in z.infolist():
            name = PurePosixPath(item.filename)
            if name.is_absolute() or '..' in name.parts or stat.S_IFMT(item.external_attr>>16)==stat.S_IFLNK:
                raise ValueError('Unsafe shared source archive entry')
            # Unrelated upstream sample ROMs are not application dependencies.
            # Keep all supported build tools/tests; pin the exported subset.
            if name.parts and name.parts[0]=='test_data': continue
            if not item.is_dir(): files[item.filename] = z.read(item)
    if cover_asset is not None:
        cover=Path(cover_asset)
        for part in (cover,*cover.parents):
            if part.is_symlink() or getattr(part.lstat(),'st_file_attributes',0)&0x400:
                raise ValueError('Linked cover input')
        notice=cover.with_name('README.md')
        if cover.suffix.lower() not in ('.jpg','.jpeg') or not cover.is_file() or cover.stat().st_size>4*1024*1024:
            raise ValueError('Use a bounded target-owned JPEG cover')
        art=cover.read_bytes()
        if not art.startswith(b'\xff\xd8') or not art.endswith(b'\xff\xd9'):
            raise ValueError('Invalid target JPEG cover')
        if not notice.is_file() or notice.is_symlink() or getattr(notice.lstat(),'st_file_attributes',0)&0x400 or notice.stat().st_size>65536:
            raise ValueError('Target cover requires adjacent README.md provenance')
        if descriptor is not None:
            descriptor=validate_title(descriptor);identity=descriptor['cover']
            if not identity or hashlib.sha256(art).hexdigest()!=identity['sha256'] or digest(notice)!=identity['notice_sha256']:
                raise ValueError('Cover differs from game-owned provenance')
        files['assets/consoles/psp/img/boxart.jpg']=art
        files['assets/consoles/psp/img/BOXART-NOTICE.md']=notice.read_bytes()
    output.mkdir(parents=True)
    for name, data in files.items():
        target = output/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data)
    result = dict(schema='pspllr.shared-ui.v1',revision=REVISION,adapter='pspllr-psp-v1',
                  source_archive_sha256=hashlib.sha256(archive).hexdigest(),
                  host_files={name:digest(HERE/name) for name in HOST_INPUTS},
                  hash_provider=hash_provider, image_provider=image_provider,
                  files={n:hashlib.sha256(b).hexdigest() for n,b in sorted(files.items())})
    (output/'pspllr-ui.json').write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
    return result


def verify(output):
    output = Path(output).resolve();result = read_json(output/'pspllr-ui.json', 1024*1024)
    if result['schema']!='pspllr.shared-ui.v1' or result['revision']!=REVISION or result['adapter']!='pspllr-psp-v1':
        raise ValueError('Unreviewed prepared PSP UI')
    provider = result.get('hash_provider', {})
    if provider.get('revision') != HASH_REVISION or set(provider.get('files', {})) != set(HASH_FILES):
        raise ValueError('Incomplete portable hash source identity')
    for name, sha in provider['files'].items():
        if digest(HASH_ROOT/name) != sha:
            raise ValueError('Changed portable hash source: ' + name)
    provider = result.get('image_provider', {})
    if provider.get('revision') != IMAGE_REVISION or set(provider.get('files', {})) != set(IMAGE_FILES):
        raise ValueError('Incomplete image core source identity')
    for name, sha in provider['files'].items():
        if digest(IMAGE_ROOT/name) != sha:
            raise ValueError('Changed image core source: ' + name)
    for name, sha in result['files'].items():
        path=output/name
        if not path.resolve().is_relative_to(output) or path.is_symlink() or digest(path)!=sha:
            raise ValueError('Changed prepared UI file: '+name)
    if 'host_files' in result:
        if set(result['host_files'])!=set(HOST_INPUTS):raise ValueError('Incomplete prepared host source closure')
        for name,sha in result['host_files'].items():
            if digest(HERE/name)!=sha:raise ValueError('Changed prepared host source: '+name)
    return result


def stage(build, prepared_source, package, target, descriptor=None):
    """Add UI/runtime/source to an existing fresh native stage; never archive."""
    from source_build import emit_build_script
    descriptor=load_title(target=target) if descriptor is None else validate_title(descriptor)
    if descriptor['target']!=target:raise ValueError('Stage descriptor target mismatch')
    build,prepared_source=Path(build).resolve(strict=True),Path(prepared_source).resolve(strict=True)
    package=private_path(package).resolve(strict=True)
    identity_path=private_path(package/'Source/build-identity.json')
    if not (package/'PSPLLR.exe').is_file() or not identity_path.is_file() or (package/'UserData').exists():
        raise ValueError('Use a fresh native package stage with Source/build-identity.json and no UserData')
    identity=read_json(identity_path,1024*1024)
    if 'launcher' in identity:raise ValueError('Native stage already has a launcher supplement')
    manifest=verify(prepared_source)
    if set(manifest.get('host_files',{}))!=set(HOST_INPUTS):raise ValueError('Fresh prepared UI host identity is required')
    if any(PurePosixPath(name).parts[0]=='test_data' for name in manifest['files']):
        raise ValueError('Prepared source includes unrelated test_data; prepare a fresh clean export')
    if (build/'third_party/recomp-ui/pspllr-ui.json').read_bytes()!=(prepared_source/'pspllr-ui.json').read_bytes():
        raise ValueError('Built UI and prepared source manifest differ')
    roots=tuple(private_path(p) for p in (package/'Launcher',package/'Source/launcher',package/'Source/recomp-ui'))
    if any(p.exists() for p in roots):raise ValueError('Launcher supplement destinations must be new')
    for source in (build,prepared_source):
        if package.is_relative_to(source) or source.is_relative_to(package):raise ValueError('Source/build overlaps package stage')
    files={}
    script = emit_build_script(package/'Source/Build.cmd')
    files['Source/Build.cmd'] = digest(script)
    def copy(source,dest):
        source,dest=Path(source),Path(dest)
        for p in (source,*source.parents):
            st=p.lstat()
            if p.is_symlink() or getattr(st,'st_file_attributes',0)&getattr(stat,'FILE_ATTRIBUTE_REPARSE_POINT',0):raise ValueError('Linked launcher source path')
        if not source.is_file() or source.suffix.lower() in ('.iso','.cso','.rom','.pbp','.prx','.ppst'):
            raise ValueError('Unexpected launcher runtime/source input: '+str(source))
        dest.parent.mkdir(parents=True,exist_ok=True)
        with source.open('rb') as incoming,dest.open('xb') as output:shutil.copyfileobj(incoming,output)
        files[dest.relative_to(package).as_posix()]=digest(dest)
    def tree(source,dest):
        for directory,folders,names in os.walk(source,followlinks=False):
            for name in folders:
                child=Path(directory)/name;st=child.lstat()
                if child.is_symlink() or getattr(st,'st_file_attributes',0)&getattr(stat,'FILE_ATTRIBUTE_REPARSE_POINT',0):raise ValueError('Linked launcher directory')
            for name in names:
                child=Path(directory)/name;copy(child,dest/child.relative_to(source))
    runtime,host,shared=roots
    for name in ('libwinpthread/COPYING','winpthreads/COPYING','gcc-libs/COPYING.RUNTIME',
                 'gcc-libs/COPYING3','gcc-libs/COPYING.LIB','gcc-libs/README'):
        if not (build/'third_party/mingw'/name).is_file():raise ValueError('Missing built MinGW notice: '+name)
    for name in ('pspllr_launcher.exe','SDL2.dll','libwinpthread-1.dll','SDL2-LICENSE.txt','PSPLLR-LAUNCHER-NOTICE.md'):
        copy(build/name,runtime/name)
    for name in ('assets','third_party'):
        if not (build/name).is_dir():raise ValueError('Missing built UI runtime closure: '+name)
        tree(build/name,runtime/name)
    for name,sha in manifest['files'].items():
        if digest(prepared_source/name)!=sha:raise ValueError('Prepared UI changed during staging')
        copy(prepared_source/name,shared/name)
        if digest(shared/name)!=sha:raise ValueError('Copied UI source identity mismatch')
    copy(prepared_source/'pspllr-ui.json',shared/'pspllr-ui.json')
    for name,sha in manifest['host_files'].items():
        if digest(HERE/name)!=sha:raise ValueError('Prepared host changed during staging')
        copy(HERE/name,host/'tools/pspref'/name)
        if digest(host/'tools/pspref'/name)!=sha:raise ValueError('Copied host source identity mismatch')
    for name, sha in manifest['hash_provider']['files'].items():
        if digest(HASH_ROOT/name) != sha:
            raise ValueError('Portable hash source changed during staging')
        copy(HASH_ROOT/name, host/'external/recomp-mod-core'/name)
        if digest(host/'external/recomp-mod-core'/name) != sha:
            raise ValueError('Copied portable hash source identity mismatch')
    for name, sha in manifest['image_provider']['files'].items():
        if digest(IMAGE_ROOT/name) != sha:
            raise ValueError('Image core source changed during staging')
        copy(IMAGE_ROOT/name, host/'external/recomp-image-core'/name)
        if digest(host/'external/recomp-image-core'/name) != sha:
            raise ValueError('Copied image core source identity mismatch')
    if verify(prepared_source)!=manifest:raise ValueError('Prepared source identity changed during staging')
    verify(shared)  # Uses this exact original host; relocated verify uses its copy.
    descriptor_file=host/'title.json'
    descriptor_file.write_text(json.dumps(descriptor,indent=2)+'\n',encoding='utf-8')
    files[descriptor_file.relative_to(package).as_posix()]=digest(descriptor_file)
    bridge='Source/launcher/tools/pspref/pspllr_launcher.py'
    command=f'python {bridge} run --launcher Launcher/pspllr_launcher.exe --runtime PSPLLR.exe --target {target} --descriptor Source/launcher/title.json --profile UserData'
    command+=' --nand "<admitted-NAND-source>"' if target=='xmb' else ' --image "<owned-game.iso>"'
    note=('Shared PSP launcher supplement\n\nFrom the extracted package root:\n'+command+'\n\n'
          'Python3 is a documented runtime prerequisite; no interpreter is bundled. '
          'The bridge resides below Source/launcher, so UserData is outside its protected source root. '
          'Existing Play.cmd is not replaced by this staging-only supplement.\n\n'
          'Rebuild the UI with the included Source/launcher/tools/pspref/psp_launcher CMake project, '
          'PSPLLR_UI_SOURCE=<absolute Source/recomp-ui>, and the matching SDL2 CMake SDK. '
          'Use the documented MinGW compiler/SDL2 ABI and preserve runtime DLLs and all third_party notices. '
          'The existing Source/Build.cmd rebuilds the native consumer separately.\n\n'
          'External SDK source pins remain MISSING: SDL2 and winpthreads corresponding source/build recipes '
          'are not supplied or qualified by this supplement. Binary/notice hashes do not prove source closure. '
          'No final release or source-rebuild acceptance is claimed.\n')
    readme=host/'README.txt';readme.write_text(note,encoding='utf-8');files[readme.relative_to(package).as_posix()]=digest(readme)
    identity['launcher']=dict(schema='pspllr.launcher-supplement.v1',target=target,title_descriptor_sha256=digest(descriptor_file),shared_revision=REVISION,
                              prepared_manifest_sha256=digest(prepared_source/'pspllr-ui.json'),files=files,
                              external_sdk_source_status='MISSING_CORRESPONDING_SOURCE_PINS',
                              missing_source_pins=['SDL2 source and matching build recipe','winpthreads source and matching build recipe'])
    identity_path.write_text(json.dumps(identity,indent=2)+'\n',encoding='utf-8')
    return dict(status='staged-sdk-source-pins-missing',path=str(package),file_count=len(files),command=command)


def read_json(path, limit=65536):
    path=Path(path)
    if path.stat().st_size>limit: raise ValueError('Oversized JSON input')
    return json.loads(path.read_bytes())


def hx(value):
    if not isinstance(value,str) or '\0' in value or len(value.encode('utf-8'))>4095: raise ValueError('Invalid launcher text')
    return value.encode('utf-8').hex() or '-'


def unhex(value):
    if value=='-': return ''
    if len(value)>8192: raise ValueError('Oversized result field')
    result=bytes.fromhex(value).decode('utf-8')
    if '\0' in result: raise ValueError('NUL in launcher result')
    return result


# What a runtime can draw with, as --describe names it and as the player reads it. The Settings page offers those of the
# runtime it starts, in the runtime's order; the first one is its default.
RENDERERS={'d3d11':'Direct3D 11','vulkan':'Vulkan','opengl':'OpenGL'}


def catalog_text(target, state, cover='', descriptor=None, extra_features=()):
    from pspllr_mods import catalog, resolve_selection, migrate_selection
    descriptor=load_title(target=target) if descriptor is None else validate_title(descriptor)
    if cover and (not descriptor['cover'] or cover!='assets/img/boxart.jpg'):
        raise ValueError('Cover belongs to the admitted title asset')
    state=dict(state,mods=migrate_selection(state.get('mods',{})))
    resolve_selection(target,state.get('mods',{}),input=state.get('input'),descriptor=descriptor,extra_features=extra_features)
    rows=['pspllr-launcher 2','target '+hx(target)+' '+hx(descriptor['title']),
          'image '+hx(state['image'])+' '+descriptor['input']['sha256'],
          'admission '+str(descriptor['input']['byte_size'])+' '+hx(descriptor['disc_id'])+' '+hx(descriptor['region'])+' '+hx(descriptor['boot_target']),
          'paths '+hx(state['memstick'])+' '+hx(state['nand_source'])+' '+str(int(state.get('nand_locked',False))),
          'audio '+str(int(state['audio_enabled']))+' '+str(state['volume']),
          'input '+str(SOURCES.index(state['input']['source']))+' '+str(state['input']['gamepad_index']),
          'controller '+' '.join(hx(state['input'].get(k,'')) for k in ('controller_guid','controller_path','controller_name')),
          'cover '+hx(cover)]
    rows+=['renderer '+hx(x)+' '+hx(RENDERERS[x])+' '+str(int(x==state['renderer'])) for x in state.get('renderers',())]
    conflict_rows=[]
    for feature in catalog(target,descriptor,extra_features)['features']:
        saved=state.get('mods',{}).get(feature['id'],{})
        rows.append('feature '+' '.join([hx(feature['id']),hx(feature['title']),hx(feature['description']),str(int(saved.get('enabled',feature['enabled_by_default'])))]))
        if '_status' in feature:
            rows.append('status '+' '.join((hx(feature['id']),hx(feature['_status']),str(int(feature.get('_notice',False))))))
        for other in feature.get('_conflicts',[]):
            if feature['id']<other:conflict_rows.append('conflict '+hx(feature['id'])+' '+hx(other))
        for option in feature['options']:
            value=saved.get('options',{}).get(option['id'],option['default'])
            rows.append('option '+' '.join(hx(str(x)) for x in [feature['id'],option['id'],option.get('label',option['id'].title()),value,option['default']]))
            for choice in option['choices']:
                rows.append('choice '+' '.join(hx(str(x)) for x in [feature['id'],option['id'],choice['value'],choice['label']]))
    return '\n'.join(rows+conflict_rows+['end',''])


def read_result(path,target,descriptor=None,extra_features=()):
    descriptor=load_title(target=target) if descriptor is None else validate_title(descriptor)
    from pspllr_mods import catalog, resolve_selection
    path=Path(path)
    if path.stat().st_size>262144: raise ValueError('Oversized launcher result')
    lines=path.read_text(encoding='utf-8').splitlines()
    if lines[:1]!=['pspllr-launcher-result 1'] or lines[-1:]!=['end']: raise ValueError('Invalid launcher result schema')
    features={x['id']:x for x in catalog(target,descriptor,extra_features)['features']};state={'mods':{}};seen=set();controller={}
    for line in lines[1:-1]:
        fields=line.split();kind=fields[0]
        if kind=='feature' and len(fields)==3:
            identity=unhex(fields[1])
            if identity not in features or identity in state['mods'] or fields[2] not in ('0','1'): raise ValueError('Invalid returned feature')
            state['mods'][identity]={'enabled':fields[2]=='1','options':{}}
        elif kind=='option' and len(fields)==4:
            identity,name,value=map(unhex,fields[1:]);definitions={o['id']:o for o in features.get(identity,{}).get('options',[])}
            if identity not in state['mods'] or name not in definitions or name in state['mods'][identity]['options']: raise ValueError('Invalid returned option')
            state['mods'][identity]['options'][name]=int(value) if definitions[name]['type']=='integer' else value
        elif kind not in seen:
            seen.add(kind)
            if kind=='action' and len(fields)==2 and fields[1] in ('0','1','2','3'): state['action']=int(fields[1])
            elif kind=='image' and len(fields)==2: state['image']=unhex(fields[1])
            elif kind=='paths' and len(fields)==3: state.update(memstick=unhex(fields[1]),nand_source=unhex(fields[2]))
            elif kind=='audio' and len(fields)==3 and fields[1] in ('0','1') and fields[2].isdecimal() and 0<=int(fields[2])<=100: state.update(audio_enabled=fields[1]=='1',volume=int(fields[2]))
            elif kind=='input' and len(fields)==3 and fields[1] in ('0','1','2','3','4') and fields[2] in ('0','1','2','3'): state['input']={'source':SOURCES[int(fields[1])],'gamepad_index':int(fields[2])}
            elif kind=='renderer' and len(fields)==2: state['renderer']=unhex(fields[1])
            elif kind=='controller' and len(fields)==4: controller=dict(zip(('controller_guid','controller_path','controller_name'),map(unhex,fields[1:])))
            else: raise ValueError('Invalid result field')
        else: raise ValueError('Duplicate result field')
    if seen-{'controller','renderer'}!={'action','image','paths','audio','input'} or set(state['mods'])!=set(features): raise ValueError('Incomplete launcher result')
    if any(controller.values()):state['input'].update(controller)
    for identity,feature in features.items():
        if set(state['mods'][identity]['options'])!={x['id'] for x in feature['options']}: raise ValueError('Incomplete launcher options')
    resolve_selection(target,state['mods'],input=state['input'],descriptor=descriptor,extra_features=extra_features)
    return state


def private_path(path):
    path=Path(path).absolute()
    for part in (path,*path.parents):
        if part.exists() and (part.is_symlink() or getattr(part.lstat(),'st_file_attributes',0)&0x400 or part.is_file() and part.stat().st_nlink>1): raise ValueError('Linked private profile path')
    path=path.resolve()
    # Portable Windows releases intentionally keep UserData beside the menu.
    # A source checkout still must keep player data outside its Git boundary.
    if (REPO/'.git').exists() and path.is_relative_to(REPO): raise ValueError('Keep player profiles outside Git')
    return path


def ini_value(text,section,key,value):
    import re
    lines=text.splitlines(keepends=True);start=next((i for i,x in enumerate(lines) if x.strip().lower()=='['+section.lower()+']'),None)
    if start is None: return text+('' if not text or text.endswith('\n') else '\n')+'['+section+']\n'+key+'='+value+'\n'
    end=next((i for i in range(start+1,len(lines)) if lines[i].lstrip().startswith('[')),len(lines))
    for i in range(start+1,end):
        if re.match(r'\s*'+re.escape(key)+r'\s*=',lines[i],re.I): lines[i]=key+'='+value+'\n';return ''.join(lines)
    lines.insert(end,key+'='+value+'\n');return ''.join(lines)


def system_defaults(text,system):
    """Apply a title's declared console settings to a newly created profile."""
    from pspllr_title import SYSTEM
    for key,name in (('language','GameLanguage'),('confirm_button','ButtonPreference')):
        if key in system:text=ini_value(text,'SystemParam',name,str(SYSTEM[key][system[key]]))
    return text


def preserve_audio_defaults(state, settings):
    """Import supported existing ordinary audio choices once, before UI edits."""
    if not settings.exists(): return
    import configparser
    ini=configparser.ConfigParser(interpolation=None,strict=False)
    ini.read_string(settings.read_text(encoding='utf-8-sig'))
    if ini.has_option('Sound','Enable'): state['audio_enabled']=ini.getboolean('Sound','Enable')
    if ini.has_option('Sound','GameVolume'): state['volume']=ini.getint('Sound','GameVolume')


def outside_source_nand(profile, target, state):
    """A private destination must never be a descendant of its copied input. Only the system menu copies one."""
    if target!='xmb' or not state['image'] or not Path(state['image']).is_absolute(): return
    image=Path(state['image']).resolve()
    if len(image.parents)<4: return  # File selection/admission will reject it.
    source=image.parents[3]
    if profile==source or profile.is_relative_to(source):
        raise ValueError('Keep the launcher profile outside the source NAND folder')


class MenuGone(Exception):
    pass


def run_menu(command, cwd, env, answer):
    """The menu program, with this process answering what it asks about disc images and saves.

    The menu writes `pspllr-ask <question> <hex path>` and, to stop, `pspllr-cancel`. It reads any number of
    `progress <per mille> <hex text>` lines, then `ready <hex text> <kind>` or `refused <hex text>`."""
    menu=subprocess.Popen(command,cwd=cwd,env=env,stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True,encoding='utf-8',errors='replace')
    lines=queue.SimpleQueue()
    def read():
        with menu.stdout:
            for line in menu.stdout:lines.put(line.rstrip('\r\n'))
        lines.put(None)
    threading.Thread(target=read,daemon=True).start()
    def say(*fields):
        try:menu.stdin.write(' '.join(fields)+'\n');menu.stdin.flush()
        except OSError as error:raise MenuGone from error
    def other(line):
        if line and sys.stdout:print(line)
    def progress(done,total,text,last=[-1]):
        while not lines.empty():
            line=lines.get()
            if line is None:raise MenuGone
            if line=='pspllr-cancel':return False
            other(line)
        now=done*1000//max(1,total)
        if now!=last[0]:last[0]=now;say('progress',str(now),hx(text))
        return True
    try:
        while (line:=lines.get()) is not None:
            fields=line.split()
            if len(fields)!=3 or fields[0]!='pspllr-ask':
                if line!='pspllr-cancel':other(line)  # a cancel that came too late is over
                continue
            try:path,kind=answer(fields[1],unhex(fields[2]),progress)
            except (OSError,ValueError) as error:say('refused',hx(str(error)[:240]))
            else:say('ready',hx(str(path)),kind)
    except MenuGone:pass
    try:menu.stdin.close()
    except OSError:pass  # the menu is gone and did not read the last line
    menu.wait()
    return menu


def menu_answers(descriptor, profile, said=''):
    """(answer, admitted): what the menu asks about discs and saves, and the admission of a plain image."""
    from pspllr_image import inspect, make_plain
    from pspllr_inputs import remember_image, unchanged_image
    from pspllr_saves import Saves
    saves=Saves(profile/'memstick',[descriptor.get('disc_id','')])
    def admitted(path):
        if unchanged_image(path,descriptor):return Path(path).resolve(strict=True)
        image=admit_image(path,descriptor);remember_image(image,descriptor)
        return image
    def answer(question, image, progress):
        if question=='saves':return saves.shown()+'\n'+said,'-'
        if question=='import-save':return saves.take(image),'-'
        if question=='clear-saves':return saves.clear(),'-'
        if question not in ('check','prepare') or not image:raise ValueError('Choose a disc image.')
        kind=inspect(image,descriptor)
        if kind=='iso':return admitted(image),kind
        if question=='check':return image,kind
        plain=make_plain(image,private_path(profile/'Image'),descriptor,
            lambda done,total:progress(done,total,'Uncompressing the disc. This happens once.'))
        remember_image(plain,descriptor)
        return plain,'iso'
    return answer,admitted


def adopt_saves(before, memstick, descriptor):
    """Copy the title's saves out of a Memory Stick folder that an older menu was set to. What it says goes on the Save row."""
    from pspllr_saves import Saves
    old=Path(before or memstick)
    if not old.is_absolute() or old.resolve()==memstick.resolve():return ''
    source,saves=Saves(old,[descriptor['disc_id']]),Saves(memstick,[descriptor['disc_id']])
    if not {folder.name for folder in source.own()}-{folder.name for folder in saves.own()}:return ''
    try:return saves.take(source.root,only_new=True)+f' Copied from {old}, which stays as it is.'
    except (OSError,ValueError) as error:return f'The saves in {old} could not be copied: {error}'


def describe(runtime):
    """What this runtime build is, in its own words."""
    return json.loads(subprocess.check_output([str(Path(runtime).resolve()),'--describe'],text=True,
        creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0))


def renderer_started(process,marker):
    """Wait until the chosen renderer has shown a picture (runtime/headless/PspllrRenderers.h). False when the run
    ended before, by an error or a crash of the driver."""
    while True:
        code=process.poll()
        try:state=marker.read_text(encoding='utf-8')
        except OSError:state=''
        if state=='ready':return True
        # Without the file the run was refused before any renderer was touched.
        if code is not None:return code==0 or state!='starting'
        time.sleep(.05)


def tell(text,title,unattended):
    print(text,file=sys.stderr,flush=True)
    if os.name=='nt' and not unattended:
        import ctypes
        ctypes.windll.user32.MessageBoxW(None,text,title,0x10040)  # Information, in front


def host_library_path():
    """A Linux package's libraries are for its Python only. The menu, the game and the system's own file dialog
    get the player's library path back; the first two name the packaged folder themselves."""
    recorded=os.environ.get('RECOMP_HOST_LD_LIBRARY_PATH')
    if recorded is None:return
    if recorded:os.environ['LD_LIBRARY_PATH']=recorded
    else:os.environ.pop('LD_LIBRARY_PATH',None)


def stay(process):
    """Wait for the game, and end it when this process is told to end. An AppImage is unmounted as soon as its
    first process ends, and that is this one: the game would lose its own program and data."""
    import signal
    for name in ('SIGTERM','SIGINT','SIGHUP'):
        if hasattr(signal,name):signal.signal(getattr(signal,name),lambda *_:process.terminate())
    return process.wait()


def run(args):
    from pspllr_mods import catalog, resolve_selection, migrate_selection, recording_left_on, stick_camera
    from pspllr_inputs import recalled_image, unchanged_image
    host_library_path()
    stays=os.environ.get('PSPLLR_STAY')=='1'
    descriptor=load_title(getattr(args,'descriptor',None),args.target)
    if args.nand and args.target!='xmb':raise ValueError('A game needs only its disc image; --nand belongs to the system menu')
    unattended=getattr(args,'unattended',False)
    if unattended:
        # The standalone QA entry still opens the real menu and requires Play.
        # These expose its existing loopback/input interface, never a launch
        # shortcut or a player execution-backend setting.
        args.review_port=getattr(args,'review_port',0) or int(os.environ.get('PSPLLR_REVIEW_PORT','0'))
        args.press=getattr(args,'press',None) or os.environ.get('PSPLLR_REVIEW_PRESS')
        if not 0<=args.review_port<=65535:raise ValueError('Invalid review debugger port')
    profile=private_path(args.profile)
    description=describe(args.runtime)
    renderers=[x for x in description.get('renderers',()) if x in RENDERERS] or ['d3d11' if sys.platform=='win32' else 'opengl']
    from pspllr_plans import discover,selected
    package_root=Path(args.descriptor).absolute().parent if getattr(args,'descriptor',None) else Path(args.launcher).absolute().parent
    packages=discover(package_root,profile,descriptor,every=os.environ.get('PSPLLR_ALL_PLANS')=='1')
    plan_features=packages.features()
    state_path=private_path(profile/'launcher-state.json');recording_marker=private_path(profile/'recording-default-off.txt')
    state=dict(image='',nand_source=str(profile/'nand'),memstick=str(profile/'memstick'),audio_enabled=True,volume=100,input={'source':'keyboard','gamepad_index':0},mods={})
    if state_path.exists():
        saved=read_json(state_path);chosen=saved.pop('renderer',None)
        if saved.pop('schema',None)!='pspllr.launcher-state.v1' or saved.pop('target',None)!=args.target or set(saved)!=set(state): raise ValueError('Invalid persisted launcher state')
        state.update(saved)
        if chosen in renderers:state['renderer']=chosen
    else: preserve_audio_defaults(state,private_path(profile/'settings.ini'))
    if args.local_inputs:
        local=read_json(args.local_inputs)
        if set(local)-{'image','nand'}: raise ValueError('Unknown local input prefill')
        if not state_path.exists():state.update(image=local.get('image',''),nand_source=local.get('nand',state['nand_source']))
    said=''
    if args.target!='xmb':
        # A game takes no firmware, and its saves are in one place. Older menus let the player set both folders:
        # the two fields stay in the file for them, and saves from another folder are copied over.
        state['nand_source']=str(profile/'nand')
        said=adopt_saves(state['memstick'],profile/'memstick',descriptor);state['memstick']=str(profile/'memstick')
    if args.nand: state['nand_source']=str(Path(args.nand).resolve())
    if args.image: state['image']=str(Path(args.image).resolve())
    if args.target!='xmb' and not (state['image'] and Path(state['image']).is_file()):
        from pspllr_image import copy_path
        own=copy_path(profile/'Image',descriptor)  # a UserData folder that was moved brings its uncompressed disc along
        state['image']=str(own) if own.is_file() else recalled_image(descriptor)
    if args.target=='xmb' and not state['image']: state['image']=str(Path(state['nand_source'])/'flash0/vsh/module/vshmain.prx')
    state['mods']=migrate_selection(state['mods'])
    reset=recording_left_on(state['mods'],recording_marker) if descriptor['diagnostic_recording'] else ''
    said=' '.join(x for x in (said,packages.left_out(state['mods']),reset) if x)
    available={f['id'] for f in catalog(args.target,descriptor,plan_features)['features']}
    notices={f['id'] for f in plan_features if f.get('_notice')}
    state['mods']={k:v for k,v in state['mods'].items() if k in available and k not in notices}
    packages.forget_missing_choices(state['mods'])
    outside_source_nand(profile,args.target,state)
    if type(state['audio_enabled']) is not bool or type(state['volume']) is not int or not 0<=state['volume']<=100: raise ValueError('Invalid persisted audio')
    # The input can change in the picker. Keep this transient exchange outside
    # the profile until the returned NAND source/destination has been checked.
    with tempfile.TemporaryDirectory(prefix='pspllr-launcher-') as folder:
        folder=Path(folder);catalog_file=folder/'catalog.txt';result_file=folder/'result.txt'
        cover='assets/img/boxart.jpg' if descriptor['cover'] and (Path(args.launcher).resolve().parent/'assets/img/boxart.jpg').is_file() else ''
        catalog_file.write_text(catalog_text(args.target,dict(state,nand_locked=(profile/'nand').exists(),renderer=state.get('renderer',renderers[0]),
            renderers=renderers if len(renderers)>1 else ()),cover,descriptor,plan_features),encoding='utf-8')
        env={k:v for k,v in os.environ.items() if not k.startswith(('PSPLLR_','PSPRECOMP_','RT_','PSPWEB_'))}
        if getattr(args,'review_port',0):env['PSPLLR_REVIEW_PAUSED']='1'
        for name in ('SDL_AUDIODRIVER','SDL_AUDIO_DRIVER','SDL_VIDEODRIVER'):env.pop(name,None)
        if not unattended:
            for name in ('LNG_SCRIPT','LNG_TEST_HIDDEN','LNG_SMOKE_FRAMES',
                         'LNG_FORCE_USABLE_BOUNDS','LNG_FORCE_SCALE','LNG_NAV_ALWAYS'):env.pop(name,None)
        if unattended:
            if not env.get('LNG_SCRIPT'):raise ValueError('Unattended UI requires an existing shared UI script')
            env.update(LNG_TEST_HIDDEN='1',PSPLLR_UNATTENDED='1',SDL_AUDIODRIVER='dummy')
        answer,admitted=menu_answers(descriptor,profile,said)
        completed=run_menu([str(Path(args.launcher).resolve()),str(catalog_file),str(result_file),str(Path(args.launcher).resolve().parent/'assets')],cwd=folder,env=env,answer=answer)
        if completed.returncode: raise ValueError('Shared PSP launcher failed; native consumer was not started')
        state=read_result(result_file,args.target,descriptor,plan_features)
    action=state.pop('action');graphics=state.pop('renderer',renderers[0])
    if graphics not in renderers:raise ValueError('Invalid returned renderer')
    # Only a choice is stored, so a profile without one is what it was before there was any.
    if graphics!=renderers[0]:state['renderer']=graphics
    state['mods']={k:v for k,v in state['mods'].items() if k not in notices}
    if args.target!='xmb':state.update(memstick=str(profile/'memstick'),nand_source=str(profile/'nand'))
    outside_source_nand(profile,args.target,state)
    profile.mkdir(parents=True,exist_ok=True)
    def save_state():
        with tempfile.NamedTemporaryFile(mode='w',encoding='utf-8',dir=profile,prefix='launcher-state-',suffix='.tmp',delete=False) as stream:
            stream.write(json.dumps(dict(schema='pspllr.launcher-state.v1',target=args.target,**state),indent=2)+'\n');atomic=Path(stream.name)
        os.replace(atomic,state_path)
    save_state()
    # From here on the profile holds what the player chose. A file of its own, as older versions refuse a state with more keys.
    if descriptor['diagnostic_recording'] and not recording_marker.exists():
        recording_marker.write_text('Diagnostic recording in this profile is the player\'s own choice.\n',encoding='utf-8')
    if action!=0:return dict(status='settings-saved',launched=False)
    image=admitted(state['image']);expected=descriptor['input']['sha256']
    memstick=private_path(state['memstick']);memstick.mkdir(parents=True,exist_ok=True)
    # The runtime needs a folder to mount as the console's flash memory. A game's is empty and stays so; what an older
    # menu copied into UserData/nand is left alone and no longer read.
    nand=private_path(profile/('nand' if args.target=='xmb' else 'flash'))
    if args.target!='xmb':nand.mkdir(exist_ok=True)
    elif not nand.exists():
        source=image.parents[3].resolve()
        if profile==source or profile.is_relative_to(source):raise ValueError('Keep the launcher profile outside the source NAND folder')
        for item in ('flash0','flash1'):
            if not (source/item).is_dir():raise ValueError('Selected VSH has no complete NAND input')
        nand.mkdir()
        for item in ('flash0','flash1'):shutil.copytree(source/item,nand/item)
    if args.target=='xmb':
        image=nand/'flash0/vsh/module/vshmain.prx'
        if not image.is_file() or digest(image)!=expected or not all((nand/n).is_file() for n in ('flash1/registry/system.ireg','flash1/registry/system.dreg')):raise ValueError('Private NAND profile is incomplete; preserve it and choose a fresh profile')
    resolved=resolve_selection(args.target,state['mods'],input=state['input'],descriptor=descriptor,extra_features=plan_features);config=private_path(profile/'mod-selection.json');config.write_text(json.dumps(resolved,indent=2)+'\n',encoding='utf-8')
    settings=private_path(profile/'settings.ini');text=settings.read_text(encoding='utf-8') if settings.exists() else system_defaults('[CPU]\nFunctionReplacements=False\n[Graphics]\nInternalResolution=1\nMultiSampleLevel=0\nVertexDecoderJit=False\nFullScreen=False\n[SystemParam]\nPSPModel=0\n',descriptor['system'])
    text=ini_value(text,'Sound','Enable','True' if state['audio_enabled'] else 'False');text=ini_value(text,'Sound','GameVolume',str(0 if unattended else state['volume']));settings.write_text(text,encoding='utf-8')
    launches=private_path(profile/'Launches');launches.mkdir(exist_ok=True);launch=Path(tempfile.mkdtemp(prefix='play-',dir=launches))
    # The executable owns the build selection. Player settings cannot enable
    # stop-on-miss or switch the linked execution implementation.
    policy=description.get('cpuPolicy')
    if policy not in ('aot-with-residual','aot-only','reference'):
        raise ValueError('Unsupported runtime build selection')
    session=dict(schema='pspllr.session.v1',cpu_policy=policy,services='native-adopted',image=str(image),config=str(settings),memstick=str(memstick),nand=str(nand),mod_config=str(config.resolve()),cpu_report=str(launch/'cpu-terminal.json'),entry_report=str(launch/'entry-report.json'),graphics=graphics,debugger_port=getattr(args,'review_port',0),wall_seconds=0,guest_seconds=0,boot_target=descriptor['boot_target'])
    record=unchanged_image(image,descriptor) if args.target!='xmb' else None
    if record:session['image_record']=dict(size=str(record['size']),mtime_ns=str(record['mtime_ns']))
    plan_file=selected(packages,state['mods'],descriptor,launch/'mod-plan.json')
    if plan_file:session['mod_plan']=str(plan_file.resolve())
    camera=stick_camera(args.target,state['mods'],descriptor=descriptor,extra_features=plan_features)
    if camera:session['stick_camera']=camera
    if descriptor['diagnostic_recording']:
        # AppImages are read-only. Keep recordings with writable player data,
        # including on Windows, instead of beside the installed executable.
        session['diagnostic_record']=str(private_path(profile/'diagnostics'))
    if getattr(args,'press',None):
        if not unattended and not getattr(args,'review_port',0):
            raise ValueError('Scripted input requires an explicit unattended or review launch')
        session['press']=args.press
    def start():
        (launch/'session.json').write_text(json.dumps(session,indent=2)+'\n',encoding='utf-8')
        with (launch/'native.log').open('ab') as log:
            return subprocess.Popen([str(Path(args.runtime).resolve()),'--session',str(launch/'session.json')],
                cwd=Path(args.runtime).resolve().parent,env=env,stdout=log,stderr=subprocess.STDOUT,
                creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0)
    process=start()
    if graphics!=renderers[0] and not renderer_started(process,Path(session['entry_report']+'.renderer')):
        # Never a dead launch: the default takes over, and stays chosen so that this is said once.
        default=RENDERERS[renderers[0]]
        tell(f"{RENDERERS[graphics]} could not start on this PC. The game starts with {default} instead, and the Renderer setting is back to {default}.",descriptor['title'],unattended)
        del state['renderer'];save_state()
        session['graphics']=renderers[0];process=start()
    if stays:
        print(json.dumps(dict(status='started',pid=process.pid,session=str(launch/'session.json'))),flush=True)
        return dict(status='ended',launched=True,exit_code=stay(process),session=str(launch/'session.json'))
    return dict(status='started',launched=True,pid=process.pid,session=str(launch/'session.json'))


def main():
    parser=argparse.ArgumentParser(description=__doc__);commands=parser.add_subparsers(dest='command',required=True)
    p=commands.add_parser('prepare');p.add_argument('--source',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--git',default='git');p.add_argument('--cover-asset',type=Path);p.add_argument('--descriptor',type=Path)
    p=commands.add_parser('verify');p.add_argument('--output',type=Path,required=True)
    p=commands.add_parser('stage')
    for name in ('build','prepared-source','package'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--target',required=True);p.add_argument('--descriptor',type=Path)
    p=commands.add_parser('run')
    for name in ('launcher','runtime','profile'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--target',required=True);p.add_argument('--descriptor',type=Path);p.add_argument('--image',type=Path);p.add_argument('--nand',type=Path);p.add_argument('--local-inputs',type=Path)
    p.add_argument('--unattended',action='store_true',help='requires existing LNG_SCRIPT; shared hidden UI and muted native output')
    p.add_argument('--review-port',type=int,default=0,help='loopback debugger port for the native scenario selector')
    p.add_argument('--press',help='existing runtime button timeline, for an explicit unattended/review launch')
    args=parser.parse_args()
    result=prepare(args.source,args.output,args.git,args.cover_asset,load_title(args.descriptor) if args.descriptor else None) if args.command=='prepare' else verify(args.output) if args.command=='verify' else stage(args.build,args.prepared_source,args.package,args.target,load_title(args.descriptor,args.target)) if args.command=='stage' else run(args)
    print(json.dumps({k:v for k,v in result.items() if k!='files'}))


if __name__=='__main__':main()
