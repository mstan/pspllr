#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the frozen Windows foundation, without launching firmware.

Requires an exact Git checkout and the selected pinned dependencies documented
in XMB_FOUNDATION_RESULTS.md. Build products stay in that private checkout;
the executable and assets are retained in a fresh output directory.
"""
from __future__ import annotations

import argparse
import ctypes
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time

from xmb_foundation import REVISION, SOURCE_PINS, checked, pin, write

GIT = Path('C:/Program Files/Git/mingw64/bin/git.exe') if os.name == 'nt' else Path(shutil.which('git') or 'git')
MSBUILD = Path('C:/Program Files/Microsoft Visual Studio/2022/Community/MSBuild/Current/Bin/MSBuild.exe')
SUBMODULES = {
    'ext/OpenXR-SDK': 'be392bf6949adeeabad5082aa79d12aacbda781f',
    'ext/SPIRV-Cross': 'f11ba9f0b21ba8fc15153d50a2a1ae31ab1cf8f7',
    'ext/aemu_postoffice': 'ef5ad120f8f2692b6151ede4de2d5263ebbc27d6',
    'ext/armips': '62adab4ef30da765f5cf22a451eb08a59c54dc8b',
    'ext/cpu_features': 'fd4ffc1632db7b4e763bd28ffa6fc9d761cf3587',
    'ext/freetype': '063ed27f481f0bcd3962fd468e1546739d7d285a',
    'ext/glslang': '50e0708ec3a5c16020c4f845c654b80b8edb80bd',
    'ext/libchdr': '8bba7745d758627258b315997a860039244cedaf',
    'ext/lua': '7648485f14e8e5ee45e8e39b1eb4d3206dbd405a',
    'ext/miniupnp': '27d13ca9beeb5541f5fbf11959dced03dac39972',
    'ext/nanosvg': '478dbb8f7ed11c3d9b20b3986a8ee2283f483ef7',
    'ext/rapidjson': '73063f5002612c6bf64fe24f851cd5cc0d83eef9',
    'ext/rcheevos': '1433173220a7eaede6a9ed7a18e94117be1821e0',
    'ext/zstd': 'f8745da6ff1ad1e7bab384bd1f9d742439278e99',
    'ffmpeg': 'b87f7c6d522d1edba77cfc4fac96ce48a236f806',
    'ext/armips/ext/filesystem': '3f1c185ab414e764c694b8171d1c4d8c5c437517',
}


def git(root: Path, *args: str) -> str:
    return subprocess.check_output([str(GIT), '-C', str(root), *args],
                                   encoding='utf-8', stderr=subprocess.PIPE,
                                   creationflags=subprocess.CREATE_NO_WINDOW if os.name=='nt' else 0).strip()


def executable_name(frontend, overlay):
    if overlay and overlay.get('runtime', {}).get('owned_window'):
        if frontend != 'windowed':
            raise ValueError('PSPLLR window host requires explicit windowed frontend')
        return 'PSPLLR.exe'
    if frontend == 'windowed':
        raise ValueError('Windowed frontend requires the owned PSPLLR adapter')
    if overlay and overlay.get('runtime', {}).get('owned_entry'):
        if frontend != 'headless':
            raise ValueError('PSPLLR session entry currently supports the headless host only')
        return 'PSPLLR.exe'
    return 'PPSSPPHeadless.exe' if frontend == 'headless' else 'PPSSPPWindows64.exe'


def overlay_material(root: Path, path: Path) -> tuple[dict,dict,list]:
    schema=json.loads(path.read_bytes()).get('schema')
    if schema=='pspllr.xmb-owned-overlay.v1':
        overlay=json.loads(path.read_bytes())
        producer=checked(Path(overlay['generator']['path']),overlay['generator']['sha256'])
        spec=importlib.util.spec_from_file_location('frozen_pspllr_xmb',producer)
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        files,FILES=module.render(root,overlay)
    elif schema=='psprecomp.game-overlay.v1':
        from game_overlay import render,tracked_changes,runtime_helpers,title_module
        overlay=json.loads(path.read_bytes())
        checked(Path(overlay['generator']['path']),overlay['generator']['sha256'])
        if (overlay.get('injected_wrong_return') is not False or
                overlay.get('injected_wrong_store') is not False or
                overlay.get('headless_utility_atlas') is not True):
            raise ValueError('Unexpected game overlay selection')
        profile=checked(Path(overlay['aot_profile']['path']),overlay['aot_profile']['sha256']) if overlay.get('aot_profile') else None
        compiler=Path(overlay['compiler_donor']) if profile else None
        title_producer = None
        if overlay.get('runtime', {}).get('title_mods'):
            title = overlay.get('title_mods', {})
            producer_row = title.get('generator', {})
            title_producer = checked(Path(producer_row['path']), producer_row['sha256'])
            if title_producer.resolve() != (path.parent/'title/tools'/title_producer.name).resolve():
                raise ValueError('Title mod producer outside retained overlay')
            module = title_module(title_producer)
            headers = title.get('headers', [])
            if len(headers) != len(module.HEADERS) or {Path(r['path']).name for r in headers} != set(module.HEADERS.values()):
                raise ValueError('Missing title mod header closure')
            for row in headers:
                source = checked(Path(row['path']), row['sha256'])
                if source.resolve() != (path.parent/'title/src/mods'/source.name).resolve():
                    raise ValueError('Title mod header outside retained overlay')
        elif overlay.get('title_mods'):
            raise ValueError('Unselected retained title producer')
        if overlay.get('runtime') is not None:
            helpers=overlay.get('runtime_generators',[])
            required=runtime_helpers(overlay['runtime'])
            if {Path(row['path']).name for row in helpers}!=set(required) or len(helpers)!=len(required):
                raise ValueError('Missing PSPLLR policy/compiler provenance')
            saved_helpers={name:sys.modules.get(Path(name).stem) for name in required}
            for row in helpers:
                if Path(row['path']).resolve()!=(path.parent/Path(row['path']).name).resolve():
                    raise ValueError('PSPLLR helper is outside its retained overlay')
                checked(Path(row['path']),row['sha256'])
            try:
                # Regenerate with the actual retained helper versions rather
                # than requiring mutable worktree generators to stay frozen.
                for row in helpers:
                    name=Path(row['path']).stem
                    spec=importlib.util.spec_from_file_location(name,row['path'])
                    module=importlib.util.module_from_spec(spec)
                    sys.modules[name]=module;spec.loader.exec_module(module)
                if overlay['runtime'].get('mod_selection'):
                    templates = overlay.get('mod_templates', [])
                    if len(templates) != 2 or {Path(r['path']).name for r in templates} != {'PspllrMods.h', 'catalog.json'}:
                        raise ValueError('Missing native mod template closure')
                    for row in templates:
                        if Path(row['path']).resolve() != (path.parent/'mods'/Path(row['path']).name).resolve():
                            raise ValueError('Native mod template outside retained generator')
                        checked(Path(row['path']), row['sha256'])
                if 'playtest_diagnostics' in overlay['runtime']:
                    native = sys.modules['pspllr_playtest']
                    templates = overlay.get('playtest_templates', [])
                    if (len(templates) != len(native.TEMPLATES) or
                            {Path(row['path']).name for row in templates} != set(native.TEMPLATES)):
                        raise ValueError('Missing playtest implementation template closure')
                    for row in templates:
                        if Path(row['path']).resolve() != (path.parent/'playtest'/Path(row['path']).name).resolve():
                            raise ValueError('Playtest template is outside its retained overlay')
                        checked(Path(row['path']), row['sha256'])
                render_args=(root,checked(Path(overlay['base']['path']),overlay['base']['sha256']),profile,compiler,overlay['runtime'])
                files,summary=(render(*render_args,title_mod_producer=title_producer)
                               if title_producer else render(*render_args))
            finally:
                for name,module in saved_helpers.items():
                    stem=Path(name).stem
                    if module is None:sys.modules.pop(stem,None)
                    else:sys.modules[stem]=module
        else:
            files,summary=render(root,checked(Path(overlay['base']['path']),overlay['base']['sha256']),profile,compiler)
        if profile:
            from xmb_aot import donor
            if summary!=overlay['summary'] or donor(compiler)[2]!=overlay['compiler_sources']:
                raise ValueError('Game native CPU selection/provenance differs')
        FILES=tracked_changes(root,files)
    elif schema=='psprecomp.xmb-live-overlay.v1':
        from xmb_live_overlay import FILES,render
        overlay=json.loads(path.read_bytes())
        checked(Path(overlay['generator']['path']),overlay['generator']['sha256'])
        if 'dispatch_index' in overlay and not isinstance(overlay['dispatch_index'],dict):
            raise ValueError('Invalid compiled entry dispatch identity')
        if type(overlay.get('service_history',False)) is not bool:
            raise ValueError('Invalid service history build identity')
        if overlay.get('service_history') and (overlay.get('service_ring_capacity')!=4096 or
                                               overlay.get('service_recording_default') is not False or
                                               overlay.get('service_history_format')!=2 or
                                               overlay.get('service_filter_capacity')!=32):
            raise ValueError('Service history bounds/default differ')
        base,files=render(root,checked(Path(overlay['base_overlay']['path']),overlay['base_overlay']['sha256']),
                          'dispatch_index' in overlay,overlay.get('service_history',False),overlay.get('registry_store',False),overlay.get('model_identity',False),overlay.get('memory_edges',False),overlay.get('content_metrics',False),overlay.get('frame_service'))
        if overlay.get('headless_content_observations'):
            if (not isinstance(overlay.get('content_metrics'),dict) or
                overlay.get('content_observation_capacity')!=4096 or overlay.get('content_observation_default') is not False):
                raise ValueError('Content observation bounds/default differ')
        if overlay.get('registry_integer_store'):
            if not overlay.get('registry_store'):raise ValueError('Missing Registry source identity')
            FILES=FILES+['Core/HLE/sceReg.cpp']
        if overlay.get('configured_model_identity'):
            if not isinstance(overlay.get('model_identity'),dict):raise ValueError('Missing kernel model source identity')
            FILES=FILES+['Core/HLE/sceKernelHeap.cpp']
        if overlay.get('partition2_memory_suffix'):
            if not isinstance(overlay.get('memory_edges'),dict):raise ValueError('Missing memory suffix source identity')
            FILES=FILES+['Core/HLE/sceKernelMemory.cpp']
        for key,value in base.items():
            if key not in ('schema','generator','files') and overlay.get(key)!=value:
                raise ValueError('Live overlay differs from frozen CPU selection: '+key)
    elif schema=='psprecomp.xmb-aot-overlay.v1':
        from xmb_aot import FILES,donor,render
        overlay=json.loads(path.read_bytes())
        for key in ['profile','discovery','generator']+(['module_capture'] if overlay.get('module_capture') else []):checked(Path(overlay[key]['path']),overlay[key]['sha256'])
        files,summary=render(root,Path(overlay['profile']['path']),Path(overlay['discovery']['path']),
            Path(overlay['compiler_donor']),overlay['function_limit'],overlay['fault_pc'],overlay['fault_kind'],overlay['reference'],overlay['excluded'],overlay.get('control_witness',False),overlay.get('predecode',False),overlay.get('word_stores',False),overlay.get('scope','navigation'),Path(overlay['module_capture']['path']) if overlay.get('module_capture') else None,overlay.get('reached_blocks',False))
        if summary!=overlay['summary']:raise ValueError('AOT coverage metadata differs')
        if donor(Path(overlay['compiler_donor']))[2]!=overlay['compiler_sources']:
            raise ValueError('AOT compiler provenance differs')
        if (overlay['injected_wrong_return']!=(overlay['fault_pc'] is not None and overlay['fault_kind']=='register') or
                overlay['injected_wrong_store']!=(overlay['fault_pc'] is not None and overlay['fault_kind']=='store')):
            raise ValueError('AOT fault selection differs')
    elif schema=='psprecomp.xmb-ge-overlay.v1':
        from xmb_ge_overlay import FILES,render
        overlay=json.loads(path.read_bytes())
        if overlay.get('injected_wrong_return') is not False or overlay.get('injected_wrong_store') is not False:
            raise ValueError('Unexpected GE injection')
        checked(Path(overlay['generator']['path']),overlay['generator']['sha256'])
        files=render(root)
    elif schema=='psprecomp.xmb-delivery-overlay.v1':
        from xmb_delivery_overlay import FILES,render
        overlay=json.loads(path.read_bytes())
        if overlay.get('injected_wrong_return') is not False or overlay.get('injected_wrong_store') is not False:
            raise ValueError('Unexpected delivery injection')
        checked(Path(overlay['generator']['path']),overlay['generator']['sha256'])
        files=render(root)
    elif schema=='psprecomp.xmb-native-batch-overlay.v1':
        from xmb_batch import FILES,render,selected
        overlay=json.loads(path.read_bytes())
        checked(Path(overlay['observation']['path']),overlay['observation']['sha256'])
        checked(Path(overlay['generator']['path']),overlay['generator']['sha256'])
        kind=overlay.get('fault_kind','return');injected=overlay['fault_index'] is not None
        if (overlay['injected_wrong_return']!=(injected and kind=='return') or
                overlay['injected_wrong_store']!=(injected and kind=='store')):
            raise ValueError('Batch injection metadata differs')
        targets=selected(json.loads(Path(overlay['observation']['path']).read_bytes()))
        if overlay['function_count']!=len(targets) or overlay['instruction_count']!=sum(len(t['words']) for t in targets):
            raise ValueError('Batch coverage metadata differs')
        files=render(root,Path(overlay['observation']['path']),overlay['fault_index'],kind)
    else:
        from xmb_native_leaf import FILES,render
        if schema!='psprecomp.xmb-native-leaf-overlay.v1':raise ValueError('Unexpected overlay schema')
        overlay=json.loads(path.read_bytes())
        checked(Path(overlay['discovery']['path']),overlay['discovery']['sha256'])
        checked(Path(overlay['generator']['path']),overlay['generator']['sha256'])
        files=render(root,Path(overlay['discovery']['path']),overlay['injected_wrong_return'],overlay['injected_wrong_store'])
    return overlay,files,FILES


def validate_source(root: Path, overlay_path: Path | None = None, frontend: str = 'headless') -> dict:
    if git(root, 'rev-parse', 'HEAD') != REVISION:
        raise ValueError('Unexpected foundation revision')
    changed = {}
    overlay = None
    if overlay_path is not None:
        overlay,files,FILES=overlay_material(root,overlay_path)
        executable_name(frontend, overlay)
        for name,data in files.items():checked(root/name,hashlib.sha256(data).hexdigest())
        changed = {n: hashlib.sha256(data).hexdigest() for n,data in files.items()}
        names = set(git(root, 'diff', '--no-ext-diff', '--name-only', 'HEAD').splitlines())
        if names != set(FILES):
            raise ValueError('Unexpected source changes outside the native leaf overlay')
    for relative, expected in SOURCE_PINS.items():
        expected = changed.get(relative, expected)
        checked(root / relative, expected)
    # Compare contents, including the index and gitlinks. On Windows a clean
    # LF rematerialization can leave status' stat cache reporting a modification.
    if overlay is None:
        git(root, 'diff', '--no-ext-diff', '--exit-code', 'HEAD')
    dependencies = []
    dependencies_needed = dict(SUBMODULES)
    if frontend == 'desktop':
        dependencies_needed['ext/discord-rpc'] = '963aa9f3e5ce81a4682c6ca3d136cddda614db33'
    for relative, expected in dependencies_needed.items():
        dep = root / relative
        if git(dep, 'rev-parse', 'HEAD') != expected:
            raise ValueError('Unexpected dependency: ' + relative)
        git(dep, 'diff', '--no-ext-diff', '--exit-code', 'HEAD')
        dependencies.append({'path': relative, 'revision': expected})
    kind = {'pspllr.xmb-owned-overlay.v1':'xmb-live','psprecomp.game-overlay.v1':'game-native','psprecomp.xmb-live-overlay.v1':'xmb-live','psprecomp.xmb-aot-overlay.v1':'xmb-aot','psprecomp.xmb-ge-overlay.v1':'xmb-ge','psprecomp.xmb-delivery-overlay.v1':'xmb-delivery','psprecomp.xmb-native-batch-overlay.v1':'native-batch',
            'psprecomp.xmb-native-leaf-overlay.v1':'native-leaf'}[overlay['schema']] if overlay else 'pristine-interpreter'
    return {'revision': REVISION, 'dependencies': dependencies,
            'kind': kind,
            'overlay': pin(overlay_path) if overlay else None,
            'injected_wrong_return': overlay['injected_wrong_return'] if overlay else False,
            'injected_wrong_store': overlay['injected_wrong_store'] if overlay else False,
            'extra_sources': [pin(root / n) for n in changed],
            'selected_source_pins': [pin(root / n) for n in SOURCE_PINS],
            'tracked_sources_clean': overlay is None}


def validate_build(path: Path, frontend: str = 'headless') -> dict:
    """Validate a retained executable/sources without reapplying its live overlay."""
    path=path.resolve(strict=True);build=json.loads(path.read_bytes())
    if (build.get('schema')!='psprecomp.xmb-source-build.v1' or build.get('exit_code')!=0 or
            build.get('revision')!=REVISION or build.get('frontend','headless')!=frontend):
        raise ValueError('Expected a successful pinned '+frontend+' build')
    root=Path(build['source_root']).resolve(strict=True)
    overlay_path=checked(Path(build['overlay']['path']),build['overlay']['sha256']) if build.get('overlay') else None
    if not build.get('frozen_sources'):
        actual=validate_source(root,overlay_path,frontend)
        if any(actual[k]!=build.get(k,False) for k in ['kind','injected_wrong_return','injected_wrong_store']):
            raise ValueError('Retained build selection differs from validated live sources')
        checked(Path(build['executable']['path']),build['executable']['sha256']);return build
    if git(root,'rev-parse','HEAD')!=REVISION:raise ValueError('Pinned source history changed')
    expected=dict(SOURCE_PINS);kind='pristine-interpreter';wrong_return=wrong_store=False
    if overlay_path:
        overlay,files,_=overlay_material(root,overlay_path)
        expected.update({n:hashlib.sha256(data).hexdigest() for n,data in files.items()})
        kind={'pspllr.xmb-owned-overlay.v1':'xmb-live','psprecomp.game-overlay.v1':'game-native','psprecomp.xmb-live-overlay.v1':'xmb-live','psprecomp.xmb-aot-overlay.v1':'xmb-aot','psprecomp.xmb-ge-overlay.v1':'xmb-ge','psprecomp.xmb-delivery-overlay.v1':'xmb-delivery','psprecomp.xmb-native-batch-overlay.v1':'native-batch',
              'psprecomp.xmb-native-leaf-overlay.v1':'native-leaf'}[overlay['schema']]
        wrong_return=overlay['injected_wrong_return'];wrong_store=overlay['injected_wrong_store']
    if (build['kind'],build['injected_wrong_return'],build.get('injected_wrong_store',False))!=(kind,wrong_return,wrong_store):
        raise ValueError('Frozen build mode or fault selection differs')
    needed=dict(SUBMODULES)
    if frontend=='desktop':needed['ext/discord-rpc']='963aa9f3e5ce81a4682c6ca3d136cddda614db33'
    if {d['path']:d['revision'] for d in build['dependencies']}!=needed:
        raise ValueError('Frozen dependency identities differ')
    rows=build['frozen_sources']
    if len(rows)!=len(expected) or {r['relative'] for r in rows}!=set(expected):
        raise ValueError('Frozen source closure differs')
    for row in rows:
        source=path.parent/'sources'/row['relative']
        if source.resolve()!=Path(row['file']['path']).resolve():raise ValueError('Frozen source path differs')
        if row['file']['sha256']!=expected[row['relative']]:raise ValueError('Frozen source hash metadata differs')
        checked(source,expected[row['relative']])
    name=executable_name(frontend, overlay if overlay_path else None)
    exe=path.parent/'installation'/name
    if exe.resolve()!=Path(build['executable']['path']).resolve():raise ValueError('Frozen executable path differs')
    checked(exe,build['executable']['sha256'])
    checked(Path(build['builder']['path']),build['builder']['sha256'])
    return build


def run(args) -> dict:
    if os.name != 'nt':
        raise ValueError('This build recipe requires Windows/MSVC')
    root = args.source_root.resolve(strict=True)
    provenance = validate_source(root, args.overlay, getattr(args, 'frontend', 'headless'))
    out = args.output.resolve()
    if out.exists() or root == out or root in out.parents or out in root.parents:
        raise ValueError('Use a fresh output separate from the source checkout')
    out.mkdir(parents=True)
    shutil.copyfile(Path(__file__), out / 'builder.py')
    env = os.environ.copy()
    (out / 'tmp').mkdir()
    env.update(TEMP=str(out / 'tmp'), TMP=str(out / 'tmp'), _CL_='/MP2',
               GIT='"' + str(GIT) + '"',
               VCPKG_ROOT='C:/Program Files/Microsoft Visual Studio/2022/Community/VC/vcpkg')
    frontend = getattr(args, 'frontend', 'headless')
    target = 'PPSSPPWindows' if frontend == 'desktop' else 'PPSSPPHeadless'
    command = [str(args.msbuild.resolve(strict=True)), str(root / 'Windows/PPSSPP.sln'),
               '/t:' + target, '/m:1', '/p:Configuration=Release', '/p:Platform=x64',
               '/p:PlatformToolset=v143', '/p:VCToolsVersion=14.41.34120', '/nologo',
               '/v:minimal', '/flp:logfile=' + str(out / 'build.log') + ';verbosity=normal']
    compiler_host=getattr(args,'compiler_host','x64')
    if compiler_host=='x64':command.append('/p:PreferredToolArchitecture=x64')
    receipt = {'schema': 'psprecomp.xmb-source-build.v1',
               'source_root': str(root), **provenance, 'frontend': frontend, 'command': command,
               'builder': pin(out / 'builder.py'), 'msbuild': pin(args.msbuild),
               'host_affinity': hex(args.affinity_mask), 'compiler_workers': 2, 'msbuild_workers': 1,
               'compiler_host':compiler_host,
               'audio_or_firmware_launched': False}
    write(out / 'launch.json', receipt)
    affinity = ctypes.windll.kernel32.SetProcessAffinityMask
    affinity.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    started = time.monotonic()
    with (out / 'console').open('wb') as stream:
        with subprocess.Popen(command, cwd=root, env=env, stdout=stream, stderr=stream,
                              creationflags=subprocess.CREATE_NO_WINDOW |
                              subprocess.BELOW_NORMAL_PRIORITY_CLASS) as child:
            if not affinity(int(child._handle), args.affinity_mask):
                child.kill(); child.wait(); raise ctypes.WinError()
            code = child.wait()
    receipt.update(exit_code=code, wall_seconds=time.monotonic() - started,
                   console=pin(out / 'console'), build_log=pin(out / 'build.log'))
    if code == 0:
        validate_source(root, args.overlay, frontend)
        install = out / 'installation'
        install.mkdir()
        overlay = json.loads(args.overlay.read_bytes()) if args.overlay else None
        exe = install / executable_name(frontend, overlay)
        built = root / exe.name if frontend == 'desktop' else root / 'Windows/x64/Release/PPSSPPHeadless.exe'
        shutil.copyfile(built, exe)
        shutil.copytree(root / 'assets', install / 'assets')
        selected={str(Path(r['path']).relative_to(root)).replace('\\','/'):r['sha256']
                  for r in provenance['selected_source_pins']+provenance['extra_sources']}
        frozen=[]
        for name,sha in selected.items():
            dest=out/'sources'/name;dest.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(checked(root/name,sha),dest)
            frozen.append({'relative':name,'file':pin(dest)})
        receipt['frozen_sources']=frozen
        receipt.update(executable=pin(exe), installation=str(install))
    write(out / 'receipt.json', receipt)
    return receipt


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source-root', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--msbuild', type=Path, default=MSBUILD)
    parser.add_argument('--overlay', type=Path, help='Exact emitted native-leaf overlay receipt')
    parser.add_argument('--frontend', choices=['headless', 'desktop', 'windowed'], default='headless')
    parser.add_argument('--compiler-host',choices=['x64','default'],default='x64',help='Use the 64-bit MSVC host for large static firmware batches')
    parser.add_argument('--affinity-mask',type=lambda value:int(value,0),choices=(3,15),default=15,
                        help='Bound the build process tree to two or four local logical CPUs')
    args = parser.parse_args()
    try:
        receipt = run(args)
        print(json.dumps({k: receipt[k] for k in ['exit_code', 'wall_seconds']}))
        return receipt['exit_code']
    except Exception as exc:
        print(type(exc).__name__ + ': ' + str(exc))
        return 2


if __name__ == '__main__':
    raise SystemExit(main())
