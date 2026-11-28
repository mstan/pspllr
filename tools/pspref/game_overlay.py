#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compose a retained native foundation with visible headless utility dialogs."""
import argparse
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess

from xmb_foundation import checked, pin, write
from xmb_native_leaf import replace_once


def tracked_changes(root, files):
    from xmb_build import GIT
    tracked = subprocess.check_output([str(GIT), '-C', str(root), 'ls-files', '--', *files], text=True).splitlines()
    return [name for name in tracked if subprocess.check_output(
        [str(GIT), '-C', str(root), 'show', 'HEAD:' + name]).replace(b'\r\n', b'\n') !=
        files[name].replace(b'\r\n', b'\n')]


def runtime_helpers(runtime):
    names = ['game_native_cpu.py', 'game_runtime_policy.py']
    if runtime.get('static_syscalls'):
        names.append('game_native_syscall.py')
    if runtime.get('data_guard_observations'):
        names.append('game_native_observe.py')
    if runtime.get('owned_entry'):
        names.extend(('pspllr_entry.py', 'pspllr_shared_services.py'))
    if runtime.get('mod_selection'):
        names.extend(('pspllr_mods.py', 'pspllr_title.py'))
    if runtime.get('owned_window'):
        names.append('pspllr_window.py')
    if 'atrac_streaming_backend' in runtime:
        names.append('pspllr_services.py')
    if 'movie_backend' in runtime:
        names.append('pspllr_movie.py')
    if 'audiocodec_state' in runtime:
        names.append('pspllr_audiocodec_state.py')
    if 'scalar_jobs' in runtime:
        names.extend(('pspllr_scalar_jobs.py', 'xmb_aot.py'))
    if 'playtest_diagnostics' in runtime:
        names.append('pspllr_playtest.py')
    if 'reference_inventory' in runtime:
        names.append('pspllr_references.py')
    if 'production_diagnostics' in runtime:
        names.append('pspllr_diagnostics.py')
    if 'transfer_uploads' in runtime:
        names.append('pspllr_transfers.py')
    if 'ram_code_guard' in runtime:
        names.append('pspllr_memory.py')
    return names


def title_module(path):
    """Load the explicit thin consumer producer, never discover title code."""
    path = Path(path).resolve(strict=True)
    spec = importlib.util.spec_from_file_location('pspllr_consumer_mods', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    if (not isinstance(module.TARGET, str) or not module.TARGET or
            not isinstance(module.HEADERS, dict) or not module.HEADERS or
            any(Path(name).name != name for name in module.HEADERS.values())):
        raise ValueError('Invalid title mod producer/assets')
    return module


def render(root, base_path, aot_profile=None, compiler_donor=None, runtime=None,
           title_mod_producer=None):
    from xmb_build import git
    if runtime is not None and not isinstance(runtime, dict):
        raise ValueError('Require explicit PSPLLR runtime selection')
    base = json.loads(base_path.read_bytes())
    if base.get('schema') == 'psprecomp.xmb-source-build.v1':
        from game_route import retained_build
        base = retained_build(base_path)
        files = {row['relative']: checked(Path(row['file']['path']), row['file']['sha256']).read_bytes()
                 for row in base['frozen_sources']}
    elif base.get('schema') == 'psprecomp.xmb-live-overlay.v1':
        from xmb_build import overlay_material
        _, files, _ = overlay_material(root, base_path)
    else:
        raise ValueError('Require retained foundation build or native live overlay')
    summary = None
    if aot_profile is not None:
        if compiler_donor is None:
            raise ValueError('Game AOT requires its pinned compiler donor')
        import xmb_aot
        from xmb_aot import HEADER, render as cpu_render
        from xmb_live_overlay import index_dispatch
        scalar = xmb_aot.extended_expression
        try:
            if runtime:
                from game_native_cpu import expression
                if runtime.get('static_syscalls'):
                    from game_native_syscall import expression as syscall_expression
                xmb_aot.extended_expression = lambda i, e: (syscall_expression(i)
                    if runtime.get('static_syscalls') and i.op == 'syscall' else expression(i, e, scalar))
            cpu, summary = cpu_render(root, aot_profile, aot_profile, compiler_donor,
                limit=1, scope='whole', module_capture=aot_profile, reached_blocks=True,
                **({'scalar_jobs': True} if runtime and 'scalar_jobs' in runtime else {}))
        finally:
            xmb_aot.extended_expression = scalar
        cpu[HEADER], index = index_dispatch(cpu[HEADER])
        if runtime and runtime.get('static_syscalls'):
            from game_native_syscall import HEADER_INCLUDES
            cpu[HEADER] = HEADER_INCLUDES.encode() + cpu[HEADER]
        summary['dispatch_index'] = index
        for name in (HEADER, 'Core/MIPS/MIPSTables.cpp', 'Core/MIPS/NativeXmbProfile.h'):
            files[name] = cpu[name]
    if runtime is not None:
        from game_runtime_policy import POLICIES, apply_cpu_policy, apply_presentation, apply_headless_report
        expected = dict(schema='pspllr.runtime-selection.v1',
                owner='PSPLLR', cpu_policy=runtime.get('cpu_policy'), static_vfpu=True,
                presentation='PSPLLR', native_hle='inherited-donor-fixed',
                hle_opt_out_available=False, lle_floor='bounded-fixtures-only')
        if 'static_syscalls' in runtime:
            expected['static_syscalls'] = True
        if 'data_guard_observations' in runtime:
            expected['data_guard_observations'] = runtime.get('cpu_policy') == 'capture'
        if 'owned_entry' in runtime:
            expected['owned_entry'] = 'pspllr-session-v1'
        if 'mod_selection' in runtime:
            if (not runtime.get('owned_entry') or
                    runtime['mod_selection'] != 'pspllr.mod-selection.v1'):
                raise ValueError('Native mod selection requires the owned entry')
            expected['mod_selection'] = runtime['mod_selection']
        if 'title_mods' in runtime:
            if (not title_mod_producer or not runtime.get('mod_selection') or
                    not runtime.get('owned_window') or
                    runtime['title_mods'] != title_module(title_mod_producer).TARGET):
                raise ValueError('Title mods require their matching owned-window producer')
            expected['title_mods'] = runtime['title_mods']
        elif title_mod_producer:
            raise ValueError('Unselected title mod producer')
        if 'title_loading_backend' in runtime:
            if not title_mod_producer or runtime['title_loading_backend'] not in ('native', 'reference'):
                raise ValueError('Loading counterpart requires an explicit title producer')
            expected['title_loading_backend'] = runtime['title_loading_backend']
        if 'owned_window' in runtime:
            expected['owned_window'] = 'pspllr-win32-session-v1'
        if 'atrac_streaming_backend' in runtime:
            from pspllr_services import BACKENDS
            if not runtime.get('owned_entry') or runtime['atrac_streaming_backend'] not in BACKENDS:
                raise ValueError('ATRAC selection requires an owned entry and supported counterpart')
            expected['atrac_streaming_backend'] = runtime['atrac_streaming_backend']
        if 'movie_backend' in runtime:
            from pspllr_movie import BACKENDS
            if ('atrac_streaming_backend' not in runtime or
                    runtime['movie_backend'] not in BACKENDS):
                raise ValueError('Movie selection requires the owned selected-service entry')
            expected['movie_backend'] = runtime['movie_backend']
        if 'audiocodec_state' in runtime:
            from pspllr_audiocodec_state import POLICY
            if (not runtime.get('owned_entry') or 'movie_backend' not in runtime or
                    runtime['audiocodec_state'] != POLICY):
                raise ValueError('Audio state requires the owned selected-service entry')
            expected['audiocodec_state'] = POLICY
        if 'scalar_jobs' in runtime:
            from pspllr_scalar_jobs import POLICY
            if not runtime.get('owned_entry') or runtime['scalar_jobs'] != POLICY:
                raise ValueError('Scalar jobs require the owned native entry')
            expected['scalar_jobs'] = POLICY
        if 'playtest_diagnostics' in runtime:
            from pspllr_playtest import POLICY
            if (runtime.get('owned_window') != 'pspllr-win32-session-v1' or
                    runtime['cpu_policy'] != 'aot-with-residual' or
                    runtime.get('movie_backend') != 'native' or
                    runtime.get('atrac_streaming_backend') != 'native' or
                    runtime['playtest_diagnostics'] != POLICY):
                raise ValueError('Playtest diagnostics require the qualified native window selection')
            expected['playtest_diagnostics'] = POLICY
        if 'reference_inventory' in runtime:
            from pspllr_references import selection
            if (not runtime.get('owned_entry') or 'atrac_streaming_backend' not in runtime or
                    runtime['reference_inventory'] != selection(runtime['atrac_streaming_backend'], runtime.get('movie_backend'))):
                raise ValueError('Reference inventory requires the owned selected-service entry')
            expected['reference_inventory'] = runtime['reference_inventory']
        if 'production_diagnostics' in runtime:
            from pspllr_diagnostics import POLICY
            if not runtime.get('owned_entry') or runtime['production_diagnostics'] != POLICY:
                raise ValueError('Production diagnostics require the owned product entry')
            expected['production_diagnostics'] = POLICY
        if 'transfer_uploads' in runtime:
            from pspllr_transfers import POLICY
            if not runtime.get('owned_entry') or runtime['transfer_uploads'] != POLICY:
                raise ValueError('Transfer uploads require the owned product entry')
            expected['transfer_uploads'] = POLICY
        if 'ram_code_guard' in runtime:
            from pspllr_memory import POLICY
            if not runtime.get('owned_entry') or runtime['ram_code_guard'] != POLICY:
                raise ValueError('RAM code guard requires the owned product entry')
            expected['ram_code_guard'] = POLICY
        if 'instruction_diagnostics' in runtime:
            from pspllr_diagnostics import INSTRUCTION_POLICY, POLICY
            if (not runtime.get('owned_entry') or runtime.get('production_diagnostics') != POLICY or
                    runtime['instruction_diagnostics'] != INSTRUCTION_POLICY):
                raise ValueError('Instruction diagnostics require the owned production diagnostics entry')
            expected['instruction_diagnostics'] = INSTRUCTION_POLICY
        if (not aot_profile or runtime != expected or
                runtime['cpu_policy'] not in POLICIES):
            raise ValueError('Unsupported PSPLLR runtime selection')
        files = apply_headless_report(apply_presentation(apply_cpu_policy(files, runtime['cpu_policy'])))
        if runtime.get('data_guard_observations'):
            from game_native_observe import apply
            files = apply(files)
        if runtime.get('owned_entry'):
            if runtime['cpu_policy'] not in ('aot-with-residual', 'aot-only'):
                raise ValueError('PSPLLR session entry requires an explicit product CPU policy')
            from pspllr_entry import apply
            if runtime.get('mod_selection'):
                from pspllr_mods import apply as apply_mods
                files = apply_mods(files, root, runtime.get('title_mods', 'psp-game'),
                                   supersampling_supported=bool(runtime.get('owned_window')),
                                   widescreen_supported=bool(runtime.get('title_mods')))
            files = apply(files)
        if runtime.get('owned_window'):
            if not runtime.get('owned_entry'):
                raise ValueError('PSPLLR window host requires owned session entry')
            from pspllr_window import apply
            files = apply(files, root)
            if runtime.get('mod_selection'):
                from pspllr_mods import apply_window_control
                files = apply_window_control(files, root)
        if 'atrac_streaming_backend' in runtime:
            from pspllr_services import apply
            files = apply(files, root, runtime['atrac_streaming_backend'], bool(runtime.get('owned_window')))
        if 'reference_inventory' in runtime:
            from pspllr_references import apply
            files = apply(files, runtime['atrac_streaming_backend'], runtime.get('movie_backend'))
        if 'production_diagnostics' in runtime:
            from pspllr_diagnostics import apply
            files = apply(files)
        if 'transfer_uploads' in runtime:
            from pspllr_transfers import apply
            files = apply(files, root)
        if 'ram_code_guard' in runtime:
            from pspllr_memory import apply
            files = apply(files, root)
        if 'instruction_diagnostics' in runtime:
            from pspllr_diagnostics import apply_instruction_calls
            files = apply_instruction_calls(files, summary['compiled_instructions'])
        if 'movie_backend' in runtime:
            from pspllr_movie import apply
            files = apply(files, root, runtime['movie_backend'], runtime['atrac_streaming_backend'])
        if 'audiocodec_state' in runtime:
            from pspllr_audiocodec_state import apply
            files = apply(files, root)
        if 'scalar_jobs' in runtime:
            from pspllr_scalar_jobs import apply
            files = apply(files)
    name = 'Core/Util/PPGeDraw.cpp'
    text = git(root, 'show', 'HEAD:' + name) + '\n'
    files[name] = replace_once(text,
        'const bool skipZIM = System_GetPropertyBool(SYSPROP_IS_HEADLESS);',
        'const bool skipZIM = false; // Game QA observes real utility-dialog text.').encode()
    if runtime and 'playtest_diagnostics' in runtime:
        import pspllr_playtest as diagnostics
        if runtime.get('title_mods') and getattr(diagnostics, 'SOURCE_IDENTITY_SEED', False):
            # Title edits compose last. Bind their exact retained source closure
            # into the existing runtime fingerprint before that final pass.
            producer = Path(title_mod_producer).resolve(strict=True)
            module = title_module(producer)
            identity = {'title/tools/' + producer.name: producer.read_bytes()}
            if 'title_loading_backend' in runtime:
                identity['title/loading-backend'] = runtime['title_loading_backend'].encode('ascii')
            for name in module.HEADERS.values():
                identity['title/src/mods/' + name] = (producer.parents[1]/'src/mods'/name).read_bytes()
            files = diagnostics.apply(files, root, source_identity=identity)
        else:
            # Retained helpers predate title seeding; reproduce their bytes.
            files = diagnostics.apply(files, root)
    if runtime and 'title_mods' in runtime:
        module = title_module(title_mod_producer)
        files = (module.apply(files, root, loading_backend=runtime['title_loading_backend'])
                 if 'title_loading_backend' in runtime else module.apply(files, root))
    if runtime and runtime.get('owned_entry') and runtime.get('owned_window'):
        from pspllr_shared_services import apply
        files = apply(files, root)
    return files, summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source-root', 'base', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--aot-profile', type=Path)
    parser.add_argument('--compiler-donor', type=Path)
    parser.add_argument('--title-mod-producer', type=Path,
                        help='Explicit title-owned producer and adjacent src/mods headers; frozen with the overlay')
    parser.add_argument('--title-loading-backend', choices=('native', 'reference'),
                        help='Build-select the title loading implementation or its original instruction counterpart')
    parser.add_argument('--owned-entry', action='store_true', help='Emit the PSPLLR native headless session entry')
    parser.add_argument('--owned-window', action='store_true', help='Build the PSPLLR Windows session host; never launches it')
    parser.add_argument('--scalar-jobs', action='store_true',
                        help='Build-select experimental pure scalar jobs; unqualified consumers retain the original path')
    parser.add_argument('--playtest-diagnostics', action='store_true',
                        help='Build the native MMX playtest recorder and isolated replay support')
    from pspllr_services import BACKENDS
    parser.add_argument('--atrac-backend', choices=BACKENDS,
                        help='Fixed ATRAC frontend for an owned entry; native is the default')
    from pspllr_movie import BACKENDS as MOVIE_BACKENDS
    parser.add_argument('--movie-backend', choices=MOVIE_BACKENDS,
                        help='Fixed MPEG/PSMF frontend; native is the normal owned-entry selection')
    from game_runtime_policy import POLICIES
    parser.add_argument('--cpu-policy', choices=POLICIES, default='aot-with-residual',
                        help='Explicit measured residual policy; aot-only rejects every fallback; capture/reference are development modes')
    args = parser.parse_args()
    if args.owned_window:
        args.owned_entry = True
    out = args.output.resolve()
    root = args.source_root.resolve(strict=True)
    if args.owned_entry and not args.aot_profile:
        raise ValueError('PSPLLR session entry requires a static AOT profile')
    if args.atrac_backend and not args.owned_entry:
        raise ValueError('ATRAC selection requires the PSPLLR owned entry')
    if args.movie_backend and not args.owned_entry:
        raise ValueError('Movie selection requires the PSPLLR owned entry')
    if args.scalar_jobs and not args.owned_entry:
        raise ValueError('Scalar jobs require the PSPLLR owned entry')
    if args.playtest_diagnostics and not args.owned_window:
        raise ValueError('Playtest diagnostics require the owned window host')
    if args.title_mod_producer and not args.owned_window:
        raise ValueError('Title mods require the owned window host')
    if args.title_loading_backend and not args.title_mod_producer:
        raise ValueError('Loading counterpart requires an explicit title producer')
    if out.exists() or out == root or root in out.parents or out in root.parents:
        raise ValueError('Use a fresh output separate from source')
    runtime = dict(schema='pspllr.runtime-selection.v1', owner='PSPLLR',
                   cpu_policy=args.cpu_policy, static_vfpu=True, presentation='PSPLLR',
                   native_hle='inherited-donor-fixed', hle_opt_out_available=False,
                   lle_floor='bounded-fixtures-only', static_syscalls=True,
                   data_guard_observations=args.cpu_policy == 'capture') if args.aot_profile else None
    if args.owned_entry:
        from pspllr_references import selection
        from pspllr_diagnostics import POLICY
        runtime['owned_entry'] = 'pspllr-session-v1'
        runtime['mod_selection'] = 'pspllr.mod-selection.v1'
        runtime['atrac_streaming_backend'] = args.atrac_backend or 'native'
        runtime['movie_backend'] = args.movie_backend or 'native'
        from pspllr_audiocodec_state import POLICY as AUDIO_STATE_POLICY
        runtime['audiocodec_state'] = AUDIO_STATE_POLICY
        runtime['reference_inventory'] = selection(runtime['atrac_streaming_backend'], runtime['movie_backend'])
        runtime['production_diagnostics'] = POLICY
        from pspllr_transfers import POLICY as TRANSFER_POLICY
        runtime['transfer_uploads'] = TRANSFER_POLICY
        from pspllr_memory import POLICY as MEMORY_POLICY
        runtime['ram_code_guard'] = MEMORY_POLICY
        from pspllr_diagnostics import INSTRUCTION_POLICY
        runtime['instruction_diagnostics'] = INSTRUCTION_POLICY
    if args.owned_window:
        runtime['owned_window'] = 'pspllr-win32-session-v1'
    if args.scalar_jobs:
        from pspllr_scalar_jobs import POLICY
        runtime['scalar_jobs'] = POLICY
    if args.playtest_diagnostics:
        from pspllr_playtest import POLICY
        runtime['playtest_diagnostics'] = POLICY
    if args.title_mod_producer:
        runtime['title_mods'] = title_module(args.title_mod_producer).TARGET
    if args.title_loading_backend:
        runtime['title_loading_backend'] = args.title_loading_backend
    render_args = (root, args.base, args.aot_profile, args.compiler_donor, runtime)
    files, summary = (render(*render_args, title_mod_producer=args.title_mod_producer)
                      if args.title_mod_producer else render(*render_args))
    out.mkdir(parents=True)
    shutil.copyfile(__file__, out / 'generator.py')
    for name, data in files.items():
        dest = out / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
        target = root / name
        if not target.exists() or target.read_bytes() != data:
            target.write_bytes(data)
    receipt = dict(schema='psprecomp.game-overlay.v1',
        base=pin(args.base), generator=pin(out / 'generator.py'),
        injected_wrong_return=False, injected_wrong_store=False,
        headless_utility_atlas=True, files=[pin(out / name) for name in files])
    if args.title_mod_producer:
        producer = args.title_mod_producer.resolve(strict=True)
        module = title_module(producer)
        destination = out/'title/tools'/producer.name
        destination.parent.mkdir(parents=True)
        shutil.copyfile(producer, destination)
        title = dict(generator=pin(destination), headers=[])
        for name in module.HEADERS.values():
            source = producer.parents[1]/'src/mods'/name
            dest = out/'title/src/mods'/name
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, dest)
            title['headers'].append(pin(dest))
        receipt['title_mods'] = title
    if runtime is not None:
        receipt['runtime'] = runtime
        receipt['runtime_generators'] = []
        for name in runtime_helpers(runtime):
            shutil.copyfile(Path(__file__).with_name(name), out / name)
            receipt['runtime_generators'].append(pin(out / name))
        if runtime.get('mod_selection'):
            (out/'mods').mkdir()
            receipt['mod_templates'] = []
            for name in ('PspllrMods.h', 'catalog.json'):
                dest = out/'mods'/name
                shutil.copyfile(Path(__file__).parent/'mods'/name, dest)
                receipt['mod_templates'].append(pin(dest))
        if 'playtest_diagnostics' in runtime:
            from pspllr_playtest import TEMPLATES
            (out / 'playtest').mkdir()
            receipt['playtest_templates'] = []
            for name in TEMPLATES:
                if Path(name).name != name:
                    raise ValueError('Playtest template must be one local filename')
                dest = out / 'playtest' / name
                shutil.copyfile(Path(__file__).parent / 'playtest' / name, dest)
                receipt['playtest_templates'].append(pin(dest))
    if args.aot_profile:
        from xmb_aot import donor
        receipt.update(aot_profile=pin(args.aot_profile), compiler_donor=str(args.compiler_donor.resolve()),
                       compiler_sources=donor(args.compiler_donor)[2], summary=summary)
    write(out / 'receipt.json', receipt)
    print(json.dumps(dict(files=len(files), headless_utility_atlas=True,
        aot={key: summary[key] for key in ('functions', 'compiled_instructions')} if summary else None,
        unsupported=len(summary['unsupported']) if summary else 0)))


if __name__ == '__main__':
    main()
