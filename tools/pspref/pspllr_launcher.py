# SPDX-License-Identifier: MIT
"""Pinned shared recomp-ui PSP profile and thin private session handoff."""
import argparse
import copy
import hashlib
import io
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import stat
import subprocess
import sys
import tempfile
import zipfile

REVISION = 'ccc186e097b362555292b157ffd303abcea26fbf'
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
INPUTS = {
    'xmb': ('dd283103f78db14a8bd08c8aa03ecc01807850baed54fb77b3c38ba7ffff712f', 397158, 'PSP XMB'),
    'mhx-ulus10068-v1.01': ('da9d4b1a4af58a8e7b4fab325dcc95c44df7e2124f9b1edbf4284491bc69db27', 470515712, 'Mega Man Maverick Hunter X'),
}
SOURCES = ('auto', 'keyboard', 'gamepad', 'none', 'sdl')
HOST_INPUTS = ('pspllr_launcher.py','pspllr_mods.py','source_build.py','source_package/Build.cmd','mods/catalog.json','mods/PspllrMods.h',
               *('psp_launcher/'+name for name in ('CMakeLists.txt','launcher.cpp','host.h',
                  'psp_profile.h','theme.inc','system_ui.inc','controller_ui.inc','sha256_stream.h','standalone_bootstrap.h','standalone_bootstrap_test.cpp','NOTICE.md','README.md','test_launcher.py')))


def replace(text, old, new):
    if text.count(old) != 1:
        raise ValueError('Pinned shared UI boundary differs: ' + old[:70])
    return text.replace(old, new)


def patch(files):
    """Patch one exported dependency copy; all original console rows stay intact."""
    files = dict(files)
    def edit(name, changes):
        text = files[name].decode('utf-8')
        for old, new in changes:
            text = replace(text, old, new)
        files[name] = text.encode('utf-8')
    profile = 'src/consoles/psp/psp_profile.h'
    files[profile] = (ADAPTER/'psp_profile.h').read_bytes()
    include = '#include "consoles/xbox/xbox_profile.h"'
    edit('src/launcher_system.h', [
        (include, include+'\n#include "consoles/psp/psp_profile.h"'),
        ('    if (launcher_console_is_xbox(name)) return &kSystemProfileXbox;', '    if (launcher_console_is_psp(name)) return &kSystemProfilePsp;\n    if (launcher_console_is_xbox(name)) return &kSystemProfileXbox;'),
        ('        if (lps_streq_ci(gi->platform, "XBOX"))', '        if (lps_streq_ci(gi->platform, "PSP")) return &kSystemProfilePsp;\n        if (lps_streq_ci(gi->platform, "XBOX"))'),
    ])
    edit('src/launcher_profile.h', [
        (include, include+'\n#include "consoles/psp/psp_profile.h"'),
        ('    // --- other systems: identity now, capabilities refined as each is built --', '    if (launcher_console_is_psp(name)) { launcher_profile_apply_psp(gi); return 1; }\n\n    // --- other systems: identity now, capabilities refined as each is built --'),
    ])
    theme = (ADAPTER/'theme.inc').read_text(encoding='utf-8')
    edit('src/common/launcher_theme.h', [
        ('static inline LauncherTheme launcher_theme_by_name(const char* name) {', theme+'\nstatic inline LauncherTheme launcher_theme_by_name(const char* name) {\n    if (name && name[0]==\'p\' && name[1]==\'s\' && name[2]==\'p\' && !name[3]) return launcher_theme_psp();'),
    ])
    edit('cmake/recomp_ui_assets.cmake', [
        ('set(_RUI_CONSOLE_IDS snes psx gba n64 nes genesis gb nds xbox)',
         'set(_RUI_CONSOLE_ASSETS_psp)\nset(_RUI_CONSOLE_OPTIONAL_ASSETS_psp\n'
         '    "${RUI_ASSETS}/consoles/psp/img/boxart.jpg"\n'
         '    "${RUI_ASSETS}/consoles/psp/img/BOXART-NOTICE.md")\n'
         'set(_RUI_CONSOLE_IDS snes psx gba n64 nes genesis gb nds xbox psp)'),
    ])
    files['src/common/pspllr_host.h'] = (ADAPTER/'host.h').read_bytes()
    files['src/common/pspllr_system_ui.inc'] = (ADAPTER/'system_ui.inc').read_bytes()
    files['src/common/pspllr_controller_ui.inc'] = (ADAPTER/'controller_ui.inc').read_bytes()
    # The existing C settings owns this switch and returns it on Play or Quit.
    # Expose it only where this PSP host actually consumes Sound.Enable.
    edit('src/common/launcher_model.h', [
        ('void launcher_model_volume_delta(LauncherModel* m, int delta);',
         'void launcher_model_set_audio_enabled(LauncherModel* m, int enabled);\nvoid launcher_model_volume_delta(LauncherModel* m, int delta);'),
    ])
    edit('src/common/launcher_model.c', [
        ('void launcher_model_volume_delta(LauncherModel* m, int delta) {',
         'void launcher_model_set_audio_enabled(LauncherModel* m, int enabled) {\n    if (m) m->s.enable_audio = enabled ? 1 : 0;\n}\n\nvoid launcher_model_volume_delta(LauncherModel* m, int delta) {'),
    ])
    # Existing scripted key/text events need the same real window identity as
    # mouse events. Both ImGui SDL backends reject an unknown window.
    edit('src/common/launcher_debug.c', [
        ('    e.type = SDL_EVENT_KEY_DOWN;\n#if defined(LNG_SDL3)\n'
         '    /* ImGui\'s SDL3 backend drops key events for no known window. */\n'
         '    e.key.windowID = p && p->window ? SDL_GetWindowID(p->window) : 0;',
         '    e.type = SDL_EVENT_KEY_DOWN;\n'
         '    e.key.windowID = p && p->window ? SDL_GetWindowID(p->window) : 0;\n'
         '#if defined(LNG_SDL3)'),
        ('        e.type = SDL_EVENT_TEXT_INPUT;\n#if defined(LNG_SDL3)\n'
         '        e.text.text = s_text;\n        e.text.windowID = SDL_GetWindowID(p->window);',
         '        e.type = SDL_EVENT_TEXT_INPUT;\n'
         '        e.text.windowID = SDL_GetWindowID(p->window);\n'
         '#if defined(LNG_SDL3)\n        e.text.text = s_text;'),
    ])
    wave = r'''
    if(pspllr_launcher_host){
        const float t=(float)ImGui::GetTime();
        for(int band=0;band<4;++band){
            ImVec2 last(origin.x,origin.y+size.y*.48f);
            for(int i=0;i<=96;++i){float x=(float)i/96;
                ImVec2 next(origin.x+x*size.x,origin.y+size.y*(.48f+.085f*std::sin(x*5.4f+t*.16f+band*.35f)+band*.028f));
                if(i)bg->AddLine(last,next,IM_COL32(155,210,242,48-band*8),14.0f-band*2.0f);last=next;
            }
        }
    }
'''
    edit('src/common/backends/imgui/launcher_imgui.cpp', [
        ('#include "launcher_debug.h"', '#include "launcher_debug.h"\n#include "pspllr_host.h"\n#include <cmath>'),
        ('int avail_system(const LauncherModel* m) { return launcher_model_bios_applies(m); }', 'int avail_system(const LauncherModel* m) { return pspllr_launcher_host || launcher_model_bios_applies(m); }'),
        ('void draw_system_controls(LauncherModel* m, const LauncherTheme& th) {', '#include "pspllr_system_ui.inc"\nvoid draw_system_controls(LauncherModel* m, const LauncherTheme& th) {\n    if(pspllr_launcher_host){draw_pspllr_system(m,th);return;}'),
        ('void draw_source_selectables(LauncherModel* m, int p) {',
         '#include "pspllr_controller_ui.inc"\nvoid draw_source_selectables(LauncherModel* m, int p) {\n    if(pspllr_launcher_host){draw_pspllr_sources(m);return;}'),
        ('void draw_controller_config_view(LauncherModel* m, const LauncherTheme& th) {',
         'void draw_controller_config_view(LauncherModel* m, const LauncherTheme& th) {\n    if(pspllr_launcher_host){draw_pspllr_controller_config(m,th);return;}'),
        ('        const bool on = m->s.player_src[p] != 0;\n        const char* st = ui_text(on ? "connected" : "not assigned");',
         '        const bool on = pspllr_launcher_host ? pspllr_selected_pad_live() : m->s.player_src[p] != 0;\n'
         '        const char* st = pspllr_launcher_host ? (on ? "selected" : "not assigned / disconnected") : ui_text(on ? "connected" : "not assigned");'),
        ('    // scanlines over everything, very subtle', wave+'\n    // scanlines over everything, very subtle'),
        ('        kv_row("ISO header", pending ? dash : (v.iso_ok ? "OK" : "Mismatch"),', '        kv_row(pspllr_launcher_host ? "Input SHA-256" : "ISO header", pending ? dash : (v.iso_ok ? "OK" : "Mismatch"),'),
        ('        const char* sbi_text = v.sbi_status == RECOMP_SBI_OK ? "OK" :',
         '        const SystemProfile* verify_profile = (const SystemProfile*)m->profile;\n'
         '        if (!verify_profile || !verify_profile->id || strcmp(verify_profile->id,"psp")) {\n'
         '        const char* sbi_text = v.sbi_status == RECOMP_SBI_OK ? "OK" :'),
        ('               v.sbi_status == RECOMP_SBI_OK);', '               v.sbi_status == RECOMP_SBI_OK);\n        }'),
        ('    const SystemProfile* audio_prof = (const SystemProfile*)m->profile;',
         '    const SystemProfile* audio_prof = (const SystemProfile*)m->profile;\n'
         '    if (audio_prof && audio_prof->id && !strcmp(audio_prof->id,"psp")) {\n'
         '        row_label_right("Enable sound", th, cb);\n'
         '        bool enabled = m->s.enable_audio != 0;\n'
         '        if (ImGui::Checkbox("##psp_sound_enabled", &enabled)) launcher_model_set_audio_enabled(m, enabled);\n'
         '    }'),
        ('        bool skip = m->s.skip_launcher != 0;', '        if(!pspllr_launcher_host) {\n        bool skip = m->s.skip_launcher != 0;'),
        ('            launcher_model_request_skip_toggle(m);', '            launcher_model_request_skip_toggle(m);\n        }'),
    ])
    backend='src/common/backends/imgui/launcher_imgui.cpp'
    text=files[backend].decode('utf-8')
    source_label='ui_text(launcher_model_player_src_label(m, p))'
    if text.count(source_label)!=2:raise ValueError('Pinned shared controller source labels differ')
    text=text.replace(source_label,'(pspllr_launcher_host ? pspllr_source_label() : '+source_label+')')
    if text.count('    if (ImGui::Button(install_label)) {')!=2:
        raise ValueError('Pinned bundled-only mod toolbar differs')
    files[backend]=text.replace('    if (ImGui::Button(install_label)) {','    if (mods->install_archive && ImGui::Button(install_label)) {').encode('utf-8')
    return files


def digest(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def hash_provider_identity(git='git'):
    if subprocess.check_output([git, '-C', str(HASH_ROOT), 'rev-parse', 'HEAD'], text=True).strip() != HASH_REVISION:
        raise ValueError('Unreviewed portable hash provider revision')
    subprocess.run([git, '-C', str(HASH_ROOT), 'diff', '--quiet', 'HEAD', '--', *HASH_FILES], check=True)
    return dict(revision=HASH_REVISION, files={name: digest(HASH_ROOT/name) for name in HASH_FILES})


def prepare(source, output, git='git', cover_asset=None):
    source, output = Path(source).resolve(), Path(output).resolve()
    if output.exists() or output.is_relative_to(source) or source.is_relative_to(output) or output.is_relative_to(REPO):
        raise ValueError('Use a fresh private dependency folder outside both repositories')
    hash_provider = hash_provider_identity(git)
    if subprocess.check_output([git,'-C',str(source),'rev-parse','HEAD'],text=True).strip() != REVISION:
        raise ValueError('Unreviewed shared recomp-ui revision')
    subprocess.run([git,'-C',str(source),'diff','--quiet','HEAD','--'],check=True)
    archive = subprocess.check_output([git,'-C',str(source),'archive','--format=zip',REVISION])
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
    files = patch(files)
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
        files['assets/consoles/psp/img/boxart.jpg']=art
        files['assets/consoles/psp/img/BOXART-NOTICE.md']=notice.read_bytes()
    output.mkdir(parents=True)
    for name, data in files.items():
        target = output/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data)
    result = dict(schema='pspllr.shared-ui.v1',revision=REVISION,adapter='pspllr-psp-v1',
                  source_archive_sha256=hashlib.sha256(archive).hexdigest(),
                  host_files={name:digest(HERE/name) for name in HOST_INPUTS},
                  hash_provider=hash_provider,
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
    for name, sha in result['files'].items():
        path=output/name
        if not path.resolve().is_relative_to(output) or path.is_symlink() or digest(path)!=sha:
            raise ValueError('Changed prepared UI file: '+name)
    if 'host_files' in result:
        if set(result['host_files'])!=set(HOST_INPUTS):raise ValueError('Incomplete prepared host source closure')
        for name,sha in result['host_files'].items():
            if digest(HERE/name)!=sha:raise ValueError('Changed prepared host source: '+name)
    return result


def stage(build, prepared_source, package, target):
    """Add UI/runtime/source to an existing fresh native stage; never archive."""
    from source_build import emit_build_script
    if target not in INPUTS:raise ValueError('Unsupported launcher package target')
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
    if verify(prepared_source)!=manifest:raise ValueError('Prepared source identity changed during staging')
    verify(shared)  # Uses this exact original host; relocated verify uses its copy.
    bridge='Source/launcher/tools/pspref/pspllr_launcher.py'
    command=f'python {bridge} run --launcher Launcher/pspllr_launcher.exe --runtime PSPLLR.exe --target {target} --profile UserData'
    command+=' --nand "<admitted-NAND-source>"' if target=='xmb' else ' --image "<owned-USA-v1.01.iso>"'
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
    identity['launcher']=dict(schema='pspllr.launcher-supplement.v1',target=target,shared_revision=REVISION,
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


def catalog_text(target, state, cover=''):
    from pspllr_mods import catalog, resolve_selection, migrate_selection
    if cover and (target!='mhx-ulus10068-v1.01' or cover!='assets/img/boxart.jpg'):
        raise ValueError('Cover belongs to the admitted title asset')
    state=dict(state,mods=migrate_selection(state.get('mods',{})))
    resolve_selection(target,state.get('mods',{}),input=state.get('input'))
    rows=['pspllr-launcher 1','target '+hx(target)+' '+hx(INPUTS[target][2]),
          'image '+hx(state['image'])+' '+INPUTS[target][0],
          'paths '+hx(state['memstick'])+' '+hx(state['nand_source'])+' '+str(int(state.get('nand_locked',False))),
          'audio '+str(int(state['audio_enabled']))+' '+str(state['volume']),
          'input '+str(SOURCES.index(state['input']['source']))+' '+str(state['input']['gamepad_index']),
          'controller '+' '.join(hx(state['input'].get(k,'')) for k in ('controller_guid','controller_path','controller_name')),
          'cover '+hx(cover)]
    for feature in catalog(target)['features']:
        saved=state.get('mods',{}).get(feature['id'],{})
        rows.append('feature '+' '.join([hx(feature['id']),hx(feature['title']),hx(feature['description']),str(int(saved.get('enabled',feature['enabled_by_default'])))]))
        for option in feature['options']:
            value=saved.get('options',{}).get(option['id'],option['default'])
            rows.append('option '+' '.join(hx(str(x)) for x in [feature['id'],option['id'],option.get('label',option['id'].title()),value,option['default']]))
            for choice in option['choices']:
                rows.append('choice '+' '.join(hx(str(x)) for x in [feature['id'],option['id'],choice['value'],choice['label']]))
    return '\n'.join(rows+['end',''])


def read_result(path,target):
    from pspllr_mods import catalog, resolve_selection
    path=Path(path)
    if path.stat().st_size>65536: raise ValueError('Oversized launcher result')
    lines=path.read_text(encoding='utf-8').splitlines()
    if lines[:1]!=['pspllr-launcher-result 1'] or lines[-1:]!=['end']: raise ValueError('Invalid launcher result schema')
    features={x['id']:x for x in catalog(target)['features']};state={'mods':{}};seen=set();controller={}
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
            elif kind=='controller' and len(fields)==4: controller=dict(zip(('controller_guid','controller_path','controller_name'),map(unhex,fields[1:])))
            else: raise ValueError('Invalid result field')
        else: raise ValueError('Duplicate result field')
    if seen-{'controller'}!={'action','image','paths','audio','input'} or set(state['mods'])!=set(features): raise ValueError('Incomplete launcher result')
    if any(controller.values()):state['input'].update(controller)
    for identity,feature in features.items():
        if set(state['mods'][identity]['options'])!={x['id'] for x in feature['options']}: raise ValueError('Incomplete launcher options')
    resolve_selection(target,state['mods'],input=state['input'])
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


def preserve_audio_defaults(state, settings):
    """Import supported existing ordinary audio choices once, before UI edits."""
    if not settings.exists(): return
    import configparser
    ini=configparser.ConfigParser(interpolation=None,strict=False)
    ini.read_string(settings.read_text(encoding='utf-8-sig'))
    if ini.has_option('Sound','Enable'): state['audio_enabled']=ini.getboolean('Sound','Enable')
    if ini.has_option('Sound','GameVolume'): state['volume']=ini.getint('Sound','GameVolume')


def outside_source_nand(profile, target, state):
    """A private destination must never be a descendant of its copied input."""
    if target=='xmb':
        if not state['image'] or not Path(state['image']).is_absolute(): return
        image=Path(state['image']).resolve()
        if len(image.parents)<4: return  # File selection/admission will reject it.
        source=image.parents[3]
    else:
        source=Path(state['nand_source']).resolve()
        if not source.exists() or (profile/'nand').exists(): return
    if profile==source or profile.is_relative_to(source):
        raise ValueError('Keep the launcher profile outside the source NAND folder')


def run(args):
    from pspllr_mods import resolve_selection, migrate_selection
    unattended=getattr(args,'unattended',False)
    profile=private_path(args.profile)
    state_path=private_path(profile/'launcher-state.json')
    state=dict(image='',nand_source=str(profile/'nand'),memstick=str(profile/'memstick'),audio_enabled=True,volume=100,input={'source':'auto','gamepad_index':0},mods={})
    if state_path.exists():
        saved=read_json(state_path)
        if saved.pop('schema',None)!='pspllr.launcher-state.v1' or saved.pop('target',None)!=args.target or set(saved)!=set(state): raise ValueError('Invalid persisted launcher state')
        state.update(saved)
    else: preserve_audio_defaults(state,private_path(profile/'settings.ini'))
    if args.local_inputs:
        local=read_json(args.local_inputs)
        if set(local)-{'image','nand'}: raise ValueError('Unknown local input prefill')
        if not state_path.exists():state.update(image=local.get('image',''),nand_source=local.get('nand',state['nand_source']))
    if args.nand: state['nand_source']=str(Path(args.nand).resolve())
    if args.image: state['image']=str(Path(args.image).resolve())
    if args.target=='xmb' and not state['image']: state['image']=str(Path(state['nand_source'])/'flash0/vsh/module/vshmain.prx')
    state['mods']=migrate_selection(state['mods'])
    outside_source_nand(profile,args.target,state)
    if type(state['audio_enabled']) is not bool or type(state['volume']) is not int or not 0<=state['volume']<=100: raise ValueError('Invalid persisted audio')
    # The input can change in the picker. Keep this transient exchange outside
    # the profile until the returned NAND source/destination has been checked.
    with tempfile.TemporaryDirectory(prefix='pspllr-launcher-') as folder:
        folder=Path(folder);catalog_file=folder/'catalog.txt';result_file=folder/'result.txt'
        cover='assets/img/boxart.jpg' if args.target=='mhx-ulus10068-v1.01' and (Path(args.launcher).resolve().parent/'assets/img/boxart.jpg').is_file() else ''
        catalog_file.write_text(catalog_text(args.target,dict(state,nand_locked=(profile/'nand').exists()),cover),encoding='utf-8')
        env={k:v for k,v in os.environ.items() if not k.startswith(('PSPLLR_','PSPRECOMP_','RT_','PSPWEB_'))}
        if getattr(args,'review_port',0):env['PSPLLR_REVIEW_PAUSED']='1'
        for name in ('SDL_AUDIODRIVER','SDL_AUDIO_DRIVER','SDL_VIDEODRIVER'):env.pop(name,None)
        if not unattended:
            for name in ('LNG_SCRIPT','LNG_TEST_HIDDEN','LNG_SMOKE_FRAMES',
                         'LNG_FORCE_USABLE_BOUNDS','LNG_FORCE_SCALE','LNG_NAV_ALWAYS'):env.pop(name,None)
        if unattended:
            if not env.get('LNG_SCRIPT'):raise ValueError('Unattended UI requires an existing shared UI script')
            env.update(LNG_TEST_HIDDEN='1',PSPLLR_UNATTENDED='1',SDL_AUDIODRIVER='dummy')
        completed=subprocess.run([str(Path(args.launcher).resolve()),str(catalog_file),str(result_file),str(Path(args.launcher).resolve().parent/'assets')],cwd=folder,env=env)
        if completed.returncode: raise ValueError('Shared PSP launcher failed; native consumer was not started')
        state=read_result(result_file,args.target)
    action=state.pop('action')
    outside_source_nand(profile,args.target,state)
    profile.mkdir(parents=True,exist_ok=True)
    with tempfile.NamedTemporaryFile(mode='w',encoding='utf-8',dir=profile,prefix='launcher-state-',suffix='.tmp',delete=False) as stream:
        stream.write(json.dumps(dict(schema='pspllr.launcher-state.v1',target=args.target,**state),indent=2)+'\n');atomic=Path(stream.name)
    os.replace(atomic,state_path)
    if action!=0:return dict(status='settings-saved',launched=False)
    image=Path(state['image']).resolve(strict=True);expected,size,_=INPUTS[args.target]
    if image.stat().st_size!=size or digest(image)!=expected: raise ValueError('Selected input does not match the admitted native build')
    memstick=private_path(state['memstick']);memstick.mkdir(parents=True,exist_ok=True)
    nand=private_path(profile/'nand')
    if not nand.exists():
        source=image.parents[3] if args.target=='xmb' else Path(state['nand_source']).resolve()
        if args.target=='xmb' or source.exists():
            source=source.resolve()
            if profile==source or profile.is_relative_to(source):raise ValueError('Keep the launcher profile outside the source NAND folder')
            for item in ('flash0','flash1'):
                if not (source/item).is_dir():raise ValueError('Selected VSH has no complete NAND input')
            nand.mkdir()
            for item in ('flash0','flash1'):shutil.copytree(source/item,nand/item)
        else:nand.mkdir()
    if args.target=='xmb':
        image=nand/'flash0/vsh/module/vshmain.prx'
        if not image.is_file() or digest(image)!=expected or not all((nand/n).is_file() for n in ('flash1/registry/system.ireg','flash1/registry/system.dreg')):raise ValueError('Private NAND profile is incomplete; preserve it and choose a fresh profile')
    resolved=resolve_selection(args.target,state['mods'],input=state['input']);config=private_path(profile/'mod-selection.json');config.write_text(json.dumps(resolved,indent=2)+'\n',encoding='utf-8')
    settings=private_path(profile/'settings.ini');text=settings.read_text(encoding='utf-8') if settings.exists() else '[CPU]\nFunctionReplacements=False\n[Graphics]\nInternalResolution=1\nMultiSampleLevel=0\nVertexDecoderJit=False\nFullScreen=False\n[SystemParam]\nPSPModel=0\n'
    text=ini_value(text,'Sound','Enable','True' if state['audio_enabled'] else 'False');text=ini_value(text,'Sound','GameVolume',str(0 if unattended else state['volume']));settings.write_text(text,encoding='utf-8')
    launches=private_path(profile/'Launches');launches.mkdir(exist_ok=True);launch=Path(tempfile.mkdtemp(prefix='play-',dir=launches))
    session=dict(schema='pspllr.session.v1',cpu_policy='aot-with-residual',services='native-adopted',image=str(image),config=str(settings),memstick=str(memstick),nand=str(nand),mod_config=str(config.resolve()),cpu_report=str(launch/'cpu-terminal.json'),entry_report=str(launch/'entry-report.json'),graphics='d3d11' if sys.platform=='win32' else 'opengl',debugger_port=getattr(args,'review_port',0),wall_seconds=0,guest_seconds=90 if unattended else 0,boot_target='vsh' if args.target=='xmb' else 'image')
    if args.target=='mhx-ulus10068-v1.01':
        # AppImages are read-only. Keep recordings with writable player data,
        # including on Windows, instead of beside the installed executable.
        session['diagnostic_record']=str(private_path(profile/'diagnostics'))
    if unattended:
        # Verify the actual UI-launched consumer through its existing capture
        # field; no debugger or automation output escapes this fresh launch.
        session['screenshots']=','.join(f'{at}:{launch/f"native-{at}.png"}' for at in (68,80))
    (launch/'session.json').write_text(json.dumps(session,indent=2)+'\n',encoding='utf-8')
    process=subprocess.Popen([str(Path(args.runtime).resolve()),'--session',str(launch/'session.json')],cwd=Path(args.runtime).resolve().parent,env=env)
    return dict(status='started',launched=True,pid=process.pid,session=str(launch/'session.json'))


def main():
    parser=argparse.ArgumentParser(description=__doc__);commands=parser.add_subparsers(dest='command',required=True)
    p=commands.add_parser('prepare');p.add_argument('--source',type=Path,required=True);p.add_argument('--output',type=Path,required=True);p.add_argument('--git',default='git');p.add_argument('--cover-asset',type=Path)
    p=commands.add_parser('verify');p.add_argument('--output',type=Path,required=True)
    p=commands.add_parser('stage')
    for name in ('build','prepared-source','package'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--target',choices=tuple(INPUTS),required=True)
    p=commands.add_parser('run')
    for name in ('launcher','runtime','profile'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--target',choices=tuple(INPUTS),required=True);p.add_argument('--image',type=Path);p.add_argument('--nand',type=Path);p.add_argument('--local-inputs',type=Path)
    p.add_argument('--unattended',action='store_true',help='requires existing LNG_SCRIPT; shared hidden UI and muted native output')
    p.add_argument('--review-port',type=int,default=0,help='loopback debugger port for the native scenario selector')
    args=parser.parse_args()
    result=prepare(args.source,args.output,args.git,args.cover_asset) if args.command=='prepare' else verify(args.output) if args.command=='verify' else stage(args.build,args.prepared_source,args.package,args.target) if args.command=='stage' else run(args)
    print(json.dumps({k:v for k,v in result.items() if k!='files'}))


if __name__=='__main__':main()
