# SPDX-License-Identifier: GPL-3.0-only
"""Apply committed runtime patches to a canonical export, never the checkout."""
from pathlib import Path
import hashlib
import json
import shutil
import subprocess
import tarfile
import os
import re


def copy_changed(source, target):
    source, target = Path(source), Path(target)
    if target.is_file() and source.stat().st_size == target.stat().st_size and source.read_bytes() == target.read_bytes():
        return str(target)
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, target)
    return str(target)


def export(upstream, cache, revision):
    output = cache / 'upstream-exports' / revision
    marker = output / 'pspllr-export.json'
    if marker.is_file(): return output
    output.mkdir(parents=True, exist_ok=True)
    modules = subprocess.check_output(['git', '-C', str(upstream), 'submodule', 'status', '--recursive'], text=True)
    repositories = [(upstream, output)]
    for line in modules.splitlines():
        fields = line.strip().split()
        if len(fields) >= 2:
            repositories.append((upstream / fields[1], output / fields[1]))
    for repository, destination in repositories:
        destination.mkdir(parents=True, exist_ok=True)
        print('Exporting pinned source:',repository,flush=True)
        error_log=cache/'logs/upstream-export.log'
        error_log.parent.mkdir(parents=True,exist_ok=True)
        errors=error_log.open('ab')
        errors.write(('\nExport: '+str(repository)+'\n').encode());errors.flush()
        process = subprocess.Popen(['git', '-C', str(repository), 'archive', '--format=tar', 'HEAD'], stdout=subprocess.PIPE,stderr=errors)
        links=[]
        try:
            with tarfile.open(fileobj=process.stdout, mode='r|') as archive:
                for member in archive:
                    member=tarfile.data_filter(member,str(destination))
                    if member.issym() and os.name=='nt':
                        checked=tarfile.data_filter(member,str(destination))
                        links.append(checked)
                    else:
                        target=destination/member.name
                        if member.isfile() and target.is_file():
                            state=target.stat()
                            if state.st_size==member.size and int(state.st_mtime)==member.mtime:continue
                        archive.extract(member,destination,filter='data')
            # Tar iteration stops at its end markers. Drain Git's remaining
            # padding before closing the pipe, so Git cannot see a broken pipe.
            process.stdout.read()
        finally:
            process.stdout.close()
        result=process.wait();errors.close()
        if result:
            raise ValueError('Cannot export pinned upstream source: '+str(repository)+'\n'+error_log.read_text(errors='replace')[-4000:])
        # Git for Windows also materializes symlinks as files when the account
        # has no symlink privilege. Resolve these inside our private export.
        while links:
            pending=[]
            for member in links:
                target=destination/member.name
                original=(target.parent/member.linkname).resolve()
                if not original.is_relative_to(destination.resolve()):raise ValueError('Upstream link leaves its export')
                if original.is_file():copy_changed(original,target)
                else:pending.append(member)
            if len(pending)==len(links):
                # Some Unix-only packaging links point to files intentionally
                # excluded by upstream's export-ignore rules. Match a Windows
                # Git checkout (core.symlinks=false) for those unused links.
                for member in pending:
                    target=destination/member.name
                    target.parent.mkdir(parents=True,exist_ok=True)
                    target.write_text(member.linkname,encoding='utf-8')
                break
            links=pending
    marker.write_text(json.dumps(dict(revision=revision, submodules=modules.splitlines()), indent=2)+'\n')
    return output


def menu_mod_patch(data):
    """0002 adds game-only neighbours; Menu keeps Registry/controller/session data."""
    cpu = 'Core/Debugger/WebSocket/CPUCoreSubscriber.cpp'
    headless = 'headless/Headless.cpp'
    text = data.decode('utf-8')
    initial = (' #include "Core/PspllrPlaytest.h"\n'
               ' #include "Core/PspllrMods.h"\n'
               ' #include "Core/PspllrTitleHooks.h"\n')
    menu_initial = (' #include "Core/HLE/PspllrController.h"\n'
                    ' #include "Core/HLE/PspllrRegistry.h"\n'
                    ' #include "Common/Crypto/sha256.h"\n'
                    ' #include "Core/PspllrMods.h"\n'
                    ' #include "Core/PspllrTitleHooks.h"\n')
    if text.count(initial) != 1:
        raise ValueError('Shared mod patch initial Menu include context changed')
    text = text.replace(initial, menu_initial, 1)
    rules = {
        (cpu, '        j.writeBool("scalarJobsUsed",NativeXmbAot::scalarJobsUsed);'): (1, ()),
        (headless, '#include "Core/PspllrPlaytest.h"'): (1, ()),
        (headless, '\t\tPspllrPlaytest::Start();'): (1, ()),
        (headless, '    std::string diagnosticMode="auto",diagnosticRecord,diagnosticReplay,diagnosticResult;'): (1, ()),
        (headless, '    bool diagnosticCandidate=false;'): (1, ()),
        (headless, '        "memstick", "nand", "cpu_report", "entry_report", "graphics", "debugger_port", "atrac_backend", "movie_backend", "reference_selections", "mod_config",'):
            (1, ('        "memstick", "nand", "cpu_report", "entry_report", "graphics", "debugger_port", "registry_backend", "controller_backend", "mod_config",',)),
        (headless, '        "wall_seconds", "guest_seconds", "press", "screenshots", "dump_audio", "boot_target", "diagnostic_mode", "diagnostic_record", "diagnostic_replay", "diagnostic_result", "diagnostic_candidate"};'):
            (1, ('        "wall_seconds", "guest_seconds", "press", "screenshots", "dump_audio", "boot_target"};',)),
        (headless, '    if(!Text(root,"diagnostic_mode",s.diagnosticMode,false)||!Text(root,"diagnostic_record",s.diagnosticRecord,false)||!Text(root,"diagnostic_replay",s.diagnosticReplay,false)||!Text(root,"diagnostic_result",s.diagnosticResult,false))return false;'): (1, ()),
        (headless, '    for(auto n:root)if(!strcmp(n->key,"diagnostic_candidate")){if(n->value.getTag()!=JSON_TRUE&&n->value.getTag()!=JSON_FALSE)return false;s.diagnosticCandidate=n->value.getTag()==JSON_TRUE;}'): (1, ()),
        (headless, '    if (PspllrServices::original) inputNames.push_back(AtracLibrary(s.nand));'):
            (1, ('    if (PspllrRegistry::original) inputNames.push_back(RegistryLibrary(s));',
                 '    if (PspllrController::original) inputNames.push_back(ControllerLibrary(s));')),
    }
    used = dict.fromkeys(rules, 0)
    changed, path = [], ''
    for line in text.splitlines():
        if line.startswith('--- a/'):
            path = line[6:]
        key = (path, line[1:]) if line.startswith(' ') else None
        if key in rules:
            used[key] += 1
            changed.extend(' ' + replacement for replacement in rules[key][1])
        else:
            changed.append(line)
    if any(used[key] != count for key, (count, _) in rules.items()):
        raise ValueError('Shared mod patch Menu context changed; review exact consumer anchors')
    # Only context changed above. Recount those hunks, retaining all shared
    # additions/removals and normal git-apply context checks on both consumers.
    output, i = [], 0
    while i < len(changed):
        header = re.fullmatch(r'@@ -(\d+)(?:,\d+)? \+(\d+)(?:,\d+)? @@(.*)', changed[i])
        if not header:
            output.append(changed[i]); i += 1; continue
        start = i + 1; i = start
        while i < len(changed) and not changed[i].startswith(('@@ ', '--- a/')):
            i += 1
        body = changed[start:i]
        if sum(line.startswith(' ') for line in body) < 3:
            raise ValueError('Menu mod hook must retain unique normal patch context')
        old = sum(line[:1] in (' ', '-') for line in body)
        new = sum(line[:1] in (' ', '+') for line in body)
        output.append(f'@@ -{header[1]},{old} +{header[2]},{new} @@{header[3]}')
        output.extend(body)
    return ('\n'.join(output) + '\n').encode('utf-8')


# Shared cores compiled into the runtime (patch 0001 CMake target
# pspllr_shared_cores). The image core's PSX reader is not MIT and is never used.
SHARED_CORE_FILES = {
    'recomp-image-core': ('LICENSE-SCOPE.md', 'LICENSES/MATTHEW-STANLEY-MIT.txt', 'PROVENANCE.md',
        'include/recomp_image/byte_source.hpp', 'include/recomp_image/compressed_iso.hpp', 'src/compressed_iso.cpp'),
    'recomp-input-core': ('LICENSE', 'PROVENANCE.json', 'include/recomp_input.h', 'src/recomp_input.c'),
    'recomp-audio-core': ('LICENSE', 'PROVENANCE.json', 'include/recomp_audio.h', 'include/recomp_audio_drc.h',
        'src/recomp_audio.c'),
    'recomp-presentation-core': ('LICENSE', 'PROVENANCE.json', 'include/retro_presentation/layout.hpp',
        'include/retro_presentation/png.h'),
}


# Optional Visual Remix adapter (docs/VISUAL_REMIX.md). Exported only for a
# build that asks for it; MIT API sources, unchanged, from the pinned submodule.
REMIX_API_FILES = ('CMakeLists.txt', 'LICENSE', 'include/recomp_remix_api.h', 'src/recomp_remix_stub.c',
    'samples/sample_core/recomp_remix_sample_core.c')
REMIX_OWNED_FILES = ('Core/PspllrRemix.h', 'Core/PspllrRemix.cpp', 'Core/PspllrRemixHost.h', 'Core/PspllrRemixHost.cpp')


def install_visual_remix(engine, runtime, enabled):
    """Export the adapter and its API, or leave none of either in the tree."""
    api = Path(engine) / 'external/recomp-remix-api'
    if enabled and not (api / 'CMakeLists.txt').is_file():
        raise ValueError('Visual Remix needs its API submodule: run '
                         '`git submodule update --init external/recomp-remix-api` in the engine checkout')
    for name in REMIX_OWNED_FILES:
        if enabled: copy_changed(Path(engine) / 'tools/pspref/runtime' / name, Path(runtime) / name)
        else: (Path(runtime) / name).unlink(missing_ok=True)
    for name in REMIX_API_FILES:
        if enabled: copy_changed(api / name, Path(runtime) / 'ext/recomp-remix-api' / name)
        else: (Path(runtime) / 'ext/recomp-remix-api' / name).unlink(missing_ok=True)


def materialize(engine, upstream, cache, work, *, game=False, visual_remix=False):
    from native_build import run
    from upstream_source import RUNTIME_REVISION
    pristine = export(upstream, cache, RUNTIME_REVISION)
    runtime = work / 'Source/runtime'
    marker = work / 'host-source.json'
    base_marker=work/'base-export-revision.txt'
    patches = engine / 'tools/pspref/runtime/patches'
    names = ('0001-owned-host.patch', '0002-game-services.patch', '0003-shader-translation-lifetime.patch', '0004-runtime-mod-plans.patch',
             '0005-visual-remix.patch')
    identity = hashlib.sha256((RUNTIME_REVISION+str(game)).encode())
    identity.update(b'lf-export-v2')
    prepared={name:(patches/name).read_bytes().replace(b'\r\n',b'\n') for name in names}
    if not game:prepared[names[3]]=menu_mod_patch(prepared[names[3]])
    for name in names:identity.update(prepared[name])
    key = identity.hexdigest()
    if not base_marker.is_file() or base_marker.read_text().strip()!=RUNTIME_REVISION:
        shutil.copytree(pristine, runtime, dirs_exist_ok=True, copy_function=copy_changed)
        base_marker.write_text(RUNTIME_REVISION+'\n')
    previous = json.loads(marker.read_text()) if marker.is_file() else {}
    if previous.get('patch_key') != key:
        paths = set()
        for name in names:
            for line in (patches / name).read_text().splitlines():
                if line.startswith(('--- a/', '+++ b/')): paths.add(line[6:])
        for relative in sorted(paths):
            original, destination = pristine / relative, runtime / relative
            if original.is_file(): copy_changed(original, destination)
            elif destination.is_file(): destination.unlink()
            if destination.is_file():
                data=destination.read_bytes()
                normalized=data.replace(b'\r\n',b'\n')
                if data!=normalized:destination.write_bytes(normalized)
        selected = (names[0],) + ((names[1],) if game else ()) + names[2:]
        for name in selected:
            # Git archive follows platform attributes, while committed patch
            # hunks may retain CRLF. Use LF for both sides on every host so
            # context matches exactly without changing the upstream checkout.
            patch=work/'patches-lf'/name
            patch.parent.mkdir(parents=True,exist_ok=True)
            patch.write_bytes(prepared[name])
            run(['git', 'apply', '--whitespace=nowarn', patch], cwd=runtime)
        marker.write_text(json.dumps(dict(patch_key=key, upstream_revision=RUNTIME_REVISION), indent=2)+'\n')
    owned = engine / 'tools/pspref/runtime'
    for relative in ('Core/PspllrTitleHooks.h', 'Core/MIPS/NativeXmbProfile.h', 'Core/PspllrModPlan.h', 'Core/PspllrModPlan.cpp'):
        copy_changed(owned / relative, runtime / relative)
    from pspllr_shared_services import CORE_FILES
    from pspllr_shared_diagnostics import FILES
    for core, files in (('recomp-persistence-core', CORE_FILES), ('recomp-diagnostics-core', FILES)):
        for name in files: copy_changed(engine / 'external' / core / name, runtime / 'ext' / core / name)
    mod_files=('CMakeLists.txt','LICENSE','LICENSE-SCOPE.md','PROVENANCE.json','LICENSES/vbrecomp-MIT.txt',
        'cmake/RecompModHash.cmake','include/recomp_mod.h','include/recomp_mod/archive.hpp','include/recomp_mod/sha256.h',
        'src/runtime.cpp','src/legacy_runtime.h','src/mod_identity.inc','src/rmod_crc32.c','src/rmod_crc32.h','src/rmod_sha256.c','src/rmod_sha256.h')
    for name in mod_files:copy_changed(engine/'external/recomp-mod-core'/name,runtime/'ext/recomp-mod-core'/name)
    # Host image/input/audio/presentation services: only MIT sources, exported unchanged.
    for core,files in SHARED_CORE_FILES.items():
        for name in files:copy_changed(engine/'external'/core/name,runtime/'ext'/core/name)
    copy_changed(engine/'runtime/src/runtime/path_report.h',runtime/'Core/PspllrPathReport.h')
    install_visual_remix(engine, runtime, visual_remix)
    return runtime


def install_owned_sources(engine, runtime, *, game):
    """Install the shared movie sources and current CPU report."""
    files={}
    if game:
        from pspllr_movie import FILES,audio_selection_source
        files={name:(engine/'tools/pspref/movie'/name).read_bytes() for name in FILES}
        target=runtime/'Core/HLE/scePsmf.cpp'
        text=target.read_text(encoding='utf-8')
        adapted=audio_selection_source(text)
        if text!=adapted:target.write_text(adapted,encoding='utf-8')
    if os.name!='nt':
        import pspllr_linux
        files['Core/PspllrMods.h']=(engine/'tools/pspref/mods/PspllrMods.h').read_bytes()
        files=pspllr_linux.apply(files,runtime)
    for name,data in files.items():
        target=runtime/name
        target.parent.mkdir(parents=True,exist_ok=True)
        if not target.is_file() or target.read_bytes()!=data:target.write_bytes(data)
    # The normal build starts from committed patches, rather than the legacy
    # apply_headless_report exporter. Refresh its report without reapplying
    # unrelated patches or touching the expensive, unchanged AOT source.
    from game_runtime_policy import with_cpu_shares
    target=runtime/'headless/Headless.cpp'
    text=target.read_text(encoding='utf-8')
    updated=with_cpu_shares(text)
    if updated!=text:target.write_text(updated,encoding='utf-8')
