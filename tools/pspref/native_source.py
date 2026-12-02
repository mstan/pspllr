# SPDX-License-Identifier: GPL-3.0-only
"""Apply committed runtime patches to a canonical export, never the checkout."""
from pathlib import Path
import hashlib
import json
import shutil
import subprocess
import tarfile
import os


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


def materialize(engine, upstream, cache, work, *, game=False):
    from native_build import run
    from upstream_source import RUNTIME_REVISION
    pristine = export(upstream, cache, RUNTIME_REVISION)
    runtime = work / 'Source/runtime'
    marker = work / 'host-source.json'
    base_marker=work/'base-export-revision.txt'
    patches = engine / 'tools/pspref/runtime/patches'
    names = ('0001-owned-host.patch', '0002-game-services.patch', '0003-shader-translation-lifetime.patch', '0004-runtime-mod-plans.patch')
    identity = hashlib.sha256((RUNTIME_REVISION+str(game)).encode())
    if os.name!='nt':identity.update(b'lf-export-v1')
    for name in names: identity.update((patches / name).read_bytes())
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
            if os.name!='nt' and destination.is_file():
                data=destination.read_bytes()
                normalized=data.replace(b'\r\n',b'\n')
                if data!=normalized:destination.write_bytes(normalized)
        selected = (names[0],) + ((names[1],) if game else ()) + names[2:]
        for name in selected:
            patch=patches/name
            if os.name!='nt':
                # Git's Windows export follows CRLF attributes. Linux exports
                # LF, so normalize the patch transport rather than weaken its
                # context matching or change the upstream checkout.
                normalized=work/'patches-lf'/name
                normalized.parent.mkdir(parents=True,exist_ok=True)
                normalized.write_bytes(patch.read_bytes().replace(b'\r\n',b'\n'))
                patch=normalized
            run(['git', 'apply', '--whitespace=nowarn', *(['--unidiff-zero'] if name=='0004-runtime-mod-plans.patch' else []), patch], cwd=runtime)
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
    copy_changed(engine/'runtime/src/runtime/path_report.h',runtime/'Core/PspllrPathReport.h')
    return runtime


def install_owned_sources(engine, runtime, *, game):
    """One authoritative movie source set for native and legacy build paths."""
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
