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


# Donor folders that no PSPLLR build reads: the shader translator's test corpora, whose names are the
# donor's longest (167 characters), and the iOS front end. Without them the longest is LONGEST_NAME.
# And the font atlases, which 0023-owned-system-dialogs.patch leaves without a reader: they must not
# reach a package or its source archive.
ATLASES = ('assets/font_atlas.', 'assets/asciifont_atlas.', 'assets/ppge_atlas.')
UNUSED = ('ext/SPIRV-Cross/reference/', 'ext/SPIRV-Cross/shaders', 'ios/', *ATLASES)
LONGEST_NAME = 120


def unused(name):
    """Whether a donor path belongs to UNUSED; a folder's own path ends with a slash."""
    return name.startswith(UNUSED)


def copy_donor(pristine, runtime, copy=copy_changed):
    """The donor export without UNUSED, which exports made before that rule still hold."""
    def skipped(folder, names):
        relative = Path(folder).relative_to(pristine)
        return {name for name in names if unused((relative / name).as_posix() + '/')}
    shutil.copytree(pristine, runtime, dirs_exist_ok=True, copy_function=copy, ignore=skipped)


def drop_atlases(runtime):
    """Remove atlases that a build before that rule left in its source folder, which copy_donor fills only once."""
    for path in (Path(runtime) / 'assets').glob('*_atlas.*'):
        if ('assets/' + path.name).startswith(ATLASES): path.unlink()


def export(upstream, cache, revision):
    output = cache / 'upstream-exports' / revision
    marker = output / 'pspllr-export.json'
    if marker.is_file(): return output
    output.mkdir(parents=True, exist_ok=True)
    from upstream_source import AS_COMMITTED, GIT
    modules = subprocess.check_output([*GIT, '-C', str(upstream), 'submodule', 'status', '--recursive'], text=True)
    repositories = [(upstream, output, '')]
    for line in modules.splitlines():
        fields = line.strip().split()
        if len(fields) >= 2:
            repositories.append((upstream / fields[1], output / fields[1], fields[1] + '/'))
    for repository, destination, prefix in repositories:
        destination.mkdir(parents=True, exist_ok=True)
        print('Exporting pinned source:',repository,flush=True)
        error_log=cache/'logs/upstream-export.log'
        error_log.parent.mkdir(parents=True,exist_ok=True)
        errors=error_log.open('ab')
        errors.write(('\nExport: '+str(repository)+'\n').encode());errors.flush()
        process = subprocess.Popen([*GIT, *AS_COMMITTED, '-C', str(repository), 'archive', '--format=tar', 'HEAD'], stdout=subprocess.PIPE,stderr=errors)
        links=[]
        try:
            with tarfile.open(fileobj=process.stdout, mode='r|') as archive:
                for member in archive:
                    if unused(prefix+member.name.rstrip('/')+('/' if member.isdir() else '')):continue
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
# pspllr_shared_cores).
SHARED_CORE_FILES = {
    'recomp-input-core': ('LICENSE', 'PROVENANCE.json', 'include/recomp_input.h', 'src/recomp_input.c'),
    'recomp-audio-core': ('LICENSE', 'PROVENANCE.json', 'include/recomp_audio.h', 'include/recomp_audio_drc.h',
        'src/recomp_audio.c'),
    'recomp-presentation-core': ('LICENSE', 'PROVENANCE.json', 'include/retro_presentation/frame_motion.h',
        'include/retro_presentation/layout.hpp', 'include/retro_presentation/png.h'),
}


# Optional Visual Remix adapter (docs/VISUAL_REMIX.md). Exported only for a
# build that asks for it; MIT API sources, unchanged, from the pinned submodule.
REMIX_API_FILES = ('CMakeLists.txt', 'LICENSE', 'include/recomp_remix_api.h', 'src/recomp_remix_stub.c',
    'samples/sample_core/recomp_remix_sample_core.c')
REMIX_OWNED_FILES = ('Core/PspllrRemix.h', 'Core/PspllrRemix.cpp', 'Core/PspllrRemixHost.h', 'Core/PspllrRemixHost.cpp')


def visual_remix_files(engine):
    """The adapter and its API by runtime path, for a build that asks for them."""
    engine = Path(engine)
    api = engine / 'external/recomp-remix-api'
    if not (api / 'CMakeLists.txt').is_file():
        raise ValueError('Visual Remix needs its API submodule: run '
                         '`git submodule update --init external/recomp-remix-api` in the engine checkout')
    return {**{name: engine / 'tools/pspref/runtime' / name for name in REMIX_OWNED_FILES},
            **{'ext/recomp-remix-api/' + name: api / name for name in REMIX_API_FILES}}


PATCHES = ('0001-owned-host.patch', '0002-game-services.patch', '0003-shader-translation-lifetime.patch',
    '0004-runtime-mod-plans.patch', '0005-debugger-log-broadcast.patch', '0006-frame-wait-accounting.patch',
    '0007-vsgn-swizzle-lanes.patch', '0008-silent-debugger-server.patch', '0009-owned-osk.patch',
    '0010-owned-save-dialog.patch', '0012-review-listener.patch',
    '0013-closed-font-library-state.patch', '0014-sprite-edges.patch', '0015-wide-scene.patch', '0016-frame-motion.patch',
    '0017-audio-level-record.patch', '0018-synthesizer-in-guest-time.patch',
    '0019-nan-results.patch', '0020-second-stick.patch', '0021-plain-image.patch',
    '0022-renderer-choice.patch', '0023-owned-system-dialogs.patch', '0024-date-order.patch',
    '0025-visual-remix.patch')
GAME_ONLY = '0002-game-services.patch'


def selected_patches(*, game):
    """Application order. The menu skips the game services, so no later patch may need their lines as context."""
    return tuple(name for name in PATCHES if game or name != GAME_ONLY)


def prepared_patches(folder, *, game):
    """Every patch with LF endings; the shared mod patch gets the menu's own context there."""
    prepared = {name: (Path(folder) / name).read_bytes().replace(b'\r\n', b'\n') for name in PATCHES}
    if not game:
        prepared['0004-runtime-mod-plans.patch'] = menu_mod_patch(prepared['0004-runtime-mod-plans.patch'])
    return prepared


def patch_files(data):
    return {line[6:] for line in data.decode('utf-8').splitlines() if line.startswith(('--- a/', '+++ b/'))}


def check_patch_order(source, patches, scratch):
    """Apply (name, bytes) patches in order to LF copies of the files they name; the first failure raises.
    Returns the content of every named file afterwards, None for one that is gone.

    Git skips every hunk without an error when it takes the folder for part of
    an outer repository, so each patch must also change its files."""
    scratch = Path(scratch)
    tree = scratch / 'tree'
    shutil.rmtree(scratch, ignore_errors=True)
    tree.mkdir(parents=True)
    for relative in set().union(*(patch_files(data) for _, data in patches)):
        if (Path(source) / relative).is_file():
            (tree / relative).parent.mkdir(parents=True, exist_ok=True)
            (tree / relative).write_bytes((Path(source) / relative).read_bytes().replace(b'\r\n', b'\n'))
    def state(data):
        return {relative: (tree / relative).read_bytes() if (tree / relative).is_file() else None
                for relative in patch_files(data)}
    for name, data in patches:
        (scratch / name).write_bytes(data)
        before = state(data)
        done = subprocess.run(['git', 'apply', '--whitespace=nowarn', str((scratch / name).resolve())],
                              cwd=tree, capture_output=True, text=True)
        if done.returncode: raise ValueError(f'{name} does not apply:\n{done.stderr.strip()}')
        if state(data) == before: raise ValueError(f'{name} changed nothing')
    result = {}
    for _, data in patches: result.update(state(data))
    shutil.rmtree(scratch, ignore_errors=True)
    return result


def check_patch_orders(source, folder, scratch):
    """Every patch must apply for games and for the menu, whichever of the two is being built.
    Returns both results of check_patch_order, by order name."""
    results = {}
    for game, order in ((True, 'game'), (False, 'menu')):
        prepared = prepared_patches(folder, game=game)
        try:
            results[order] = check_patch_order(source, [(name, prepared[name]) for name in selected_patches(game=game)], Path(scratch) / order)
        except ValueError as error:
            raise ValueError(f'Runtime patches in {order} order: {error}') from error
    return results


def patched_files(pristine, patches, work, *, game):
    """The donor files the patch set changes, by name; None for a removed one.

    The patches run in a scratch folder, never in the build's source tree, and
    only when they, the donor revision or the kind of build changed."""
    from upstream_source import RUNTIME_REVISION
    identity = hashlib.sha256((RUNTIME_REVISION + str(game) + 'patched-files-v1').encode())
    for order in (True, False):
        for name, data in prepared_patches(patches, game=order).items():
            identity.update(name.encode()); identity.update(data)
    folder, index = work / 'patched', work / 'patched.json'
    if index.is_file():
        known = json.loads(index.read_text())
        if known['key'] == identity.hexdigest():
            files = {name: (folder / name).read_bytes() if digest else None for name, digest in known['files'].items()}
            if all(data is None or hashlib.sha256(data).hexdigest() == known['files'][name] for name, data in files.items()):
                return files
    files = check_patch_orders(pristine, patches, work / 'patch-orders')['game' if game else 'menu']
    index.unlink(missing_ok=True)
    shutil.rmtree(folder, ignore_errors=True)
    for name, data in files.items():
        if data is None: continue
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(data)
    index.write_text(json.dumps(dict(key=identity.hexdigest(), files={name: data and hashlib.sha256(data).hexdigest()
        for name, data in sorted(files.items())}), indent=2) + '\n')
    return files


def owned_files(engine, cache, *, visual_remix=False):
    """Engine-owned and shared-core sources by runtime path."""
    owned = engine / 'tools/pspref/runtime'
    sources = {relative: owned / relative for relative in (
        'Core/PspllrTitleHooks.h', 'Core/MIPS/NativeXmbProfile.h', 'Core/MIPS/PspllrFloat.h', 'Core/PspllrModPlan.h', 'Core/PspllrModPlan.cpp', 'Core/PspllrArchive.h',
        'GPU/Common/PspllrSpriteEdges.h', 'GPU/Common/PspllrSpriteTexels.h',
        'GPU/Common/PspllrFrameMotionRules.h', 'GPU/Common/PspllrFrameMotion.h', 'GPU/Common/PspllrFrameMotion.cpp', 'GPU/Common/PspllrFrameReplay.h', 'GPU/Common/PspllrFrameReplay.cpp', 'GPU/Common/PspllrSlides.h',
        'GPU/Common/PspllrFrameReplayHW.inl', 'Core/PspllrWideScene.h', 'Core/PspllrWideRules.h', 'Core/PspllrStickCamera.h', 'Core/PspllrImage.h',
        *(path.relative_to(owned).as_posix() for folder in ('Core/Dialog', 'assets', 'headless') for path in sorted((owned / folder).rglob('*')) if path.is_file()))}
    import osk_assets
    for name, path in osk_assets.prepare(cache).items(): sources['assets/osk/' + name] = path
    from pspllr_shared_services import CORE_FILES
    from pspllr_shared_diagnostics import FILES, REVIEW_FILES
    mod_files = ('CMakeLists.txt', 'LICENSE', 'LICENSE-SCOPE.md', 'PROVENANCE.json', 'LICENSES/vbrecomp-MIT.txt',
        'cmake/RecompModHash.cmake', 'include/recomp_mod.h', 'include/recomp_mod/archive.hpp', 'include/recomp_mod/sha256.h',
        'src/runtime.cpp', 'src/legacy_runtime.h', 'src/mod_identity.inc', 'src/rmod_crc32.c', 'src/rmod_crc32.h', 'src/rmod_sha256.c', 'src/rmod_sha256.h')
    # Host image/input/audio/presentation services: only MIT sources, exported unchanged.
    for core, files in (('recomp-persistence-core', CORE_FILES), ('recomp-diagnostics-core', FILES + REVIEW_FILES),
                        ('recomp-mod-core', mod_files), *SHARED_CORE_FILES.items()):
        for name in files: sources['ext/' + core + '/' + name] = engine / 'external' / core / name
    sources['Core/PspllrPathReport.h'] = engine / 'runtime/src/runtime/path_report.h'
    if visual_remix: sources.update(visual_remix_files(engine))
    return {name: Path(path).read_bytes() for name, path in sources.items()}


def host_files(engine, pristine, cache, work, *, game, headers=None, visual_remix=False):
    """Final content of every file that differs from the donor export, None for a removed one."""
    files = patched_files(pristine, engine / 'tools/pspref/runtime/patches', work, game=game)
    files.update(owned_files(engine, cache, visual_remix=visual_remix))
    def edit(name, change):
        text = files[name] if name in files else (pristine / name).read_bytes()
        files[name] = change(text.decode('utf-8').replace('\r\n', '\n')).encode('utf-8')
    if game:
        from pspllr_movie import FILES, audio_selection_source
        files.update({name: (engine / 'tools/pspref/movie' / name).read_bytes() for name in FILES})
        edit('Core/HLE/scePsmf.cpp', audio_selection_source)
    if os.name != 'nt':
        import pspllr_linux
        template = 'Core/PspllrMods.h'  # CMake configures this one from the engine's copy
        files = pspllr_linux.apply({**files, template: (engine / 'tools/pspref/mods/PspllrMods.h').read_bytes()}, pristine)
        del files[template]
    from game_runtime_policy import with_cpu_shares
    edit('headless/Headless.cpp', with_cpu_shares)
    files.update(headers or {})
    return files


def install_files(pristine, runtime, files, previous):
    """Bring the source tree to the donor export plus files.

    Only a file whose final content changes is written, so everything else keeps
    its time and its object. Files of the last build that are no longer in the
    set go back to the donor's, or away. Returns the names it wrote or removed."""
    known = previous.get('files', previous.get('patched'))
    if previous and known is None:
        # The oldest marker does not say what was patched: compare every file.
        changed = lambda source, target: str(target) if Path(source).relative_to(pristine).as_posix() in files else copy_changed(source, target)
        copy_donor(pristine, runtime, changed)
    written, root = [], runtime.resolve()
    for relative in sorted(set(known or ()) | set(files)):
        target, original = runtime / relative, pristine / relative
        if Path(relative).is_absolute() or not target.resolve().is_relative_to(root):
            raise ValueError('Unsafe host source path: ' + relative)
        data = files[relative] if relative in files else original.read_bytes() if original.is_file() else None
        current = target.read_bytes() if target.is_file() else None
        if data == current: continue
        written.append(relative)
        if data is None: target.unlink(); continue
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    return written


def is_notice(name):
    return name.upper().startswith(('LICENSE', 'COPYING', 'NOTICE')) or name == 'copyright'


def materialize(engine, pristine, cache, work, *, game=False, headers=None, visual_remix=False):
    """The donor export with this engine's patches, owned sources and title headers."""
    from upstream_source import RUNTIME_REVISION
    runtime = work / 'Source/runtime'
    marker = work / 'host-source.json'
    base_marker=work/'base-export-revision.txt'
    if not base_marker.is_file() or base_marker.read_text().strip()!=RUNTIME_REVISION:
        copy_donor(pristine, runtime)
        base_marker.write_text(RUNTIME_REVISION+'\n')
    drop_atlases(runtime)
    previous = json.loads(marker.read_text()) if marker.is_file() else {}
    files = host_files(engine, pristine, cache, work, game=game, headers=headers, visual_remix=visual_remix)
    # Name old and new files before the first write: an interrupted build is still undone.
    names = set(previous.get('files', previous.get('patched', ()))) | set(files)
    if not previous or 'files' in previous or 'patched' in previous:
        marker.write_text(json.dumps(dict(upstream_revision=RUNTIME_REVISION, files=sorted(names)), indent=2)+'\n')
    written = install_files(pristine, runtime, files, previous)
    marker.write_text(json.dumps(dict(upstream_revision=RUNTIME_REVISION, files=sorted(files)), indent=2)+'\n')
    notices = work / 'notices.json'
    if previous.get('files') != sorted(files) or not notices.is_file():
        # Packaging needs these on every build; walk the donor tree only when it can have changed.
        found = sorted(path.relative_to(runtime).as_posix() for path in runtime.rglob('*') if is_notice(path.name) and path.is_file())
        notices.write_text(json.dumps(found, indent=1) + '\n')
    print(f'Host source: {len(files)} owned or patched files, {len(written)} changed', flush=True)
    return runtime
