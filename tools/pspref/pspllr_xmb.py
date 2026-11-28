#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compose the frozen genuine XMB with PSPLLR's session and CPU policy.

One adopted memory/kernel/scheduler domain remains authoritative. Donor HLE
does not become LLE, and independent full firmware boot is not claimed.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys

from xmb_foundation import checked, pin, write

SCHEMA = 'pspllr.xmb-owned-overlay.v1'
HELPERS = ('game_runtime_policy.py', 'pspllr_entry.py', 'pspllr_registry.py',
           'pspllr_sysevent.py', 'pspllr_registry_io.py', 'pspllr_controller.py',
           'pspllr_transfers.py', 'pspllr_mods.py', 'pspllr_title.py')
RUNTIME = dict(owned_entry='pspllr-session-v1', cpu_policy='aot-with-residual',
               mod_selection='pspllr.mod-selection.v1')
MOD_TEMPLATES = ('PspllrMods.h', 'catalog.json')
WINDOW = 'pspllr-win32-session-v1'


def runtime_helpers(window):
    return HELPERS + (('pspllr_window.py',) if window else ())


def render(root, overlay):
    from xmb_build import git, overlay_material
    runtime = dict(overlay.get('runtime', {}))
    backend = runtime.pop('registry_backend', 'native')
    controller = runtime.pop('controller_backend', 'native')
    window = runtime.pop('owned_window', None)
    if (overlay.get('schema') != SCHEMA or runtime != RUNTIME or
            backend not in ('native', 'original-library') or
            controller not in ('native', 'original-library') or
            window not in (None, WINDOW) or
            overlay.get('injected_wrong_return') is not False or
            overlay.get('injected_wrong_store') is not False):
        raise ValueError('Unsupported owned XMB selection')
    rows = overlay['runtime_generators']
    helpers = runtime_helpers(window)
    if len(rows) != len(helpers) or {Path(r['path']).name for r in rows} != set(helpers):
        raise ValueError('Missing owned XMB generator closure')
    folder = Path(overlay['generator']['path']).resolve().parent
    templates = overlay.get('mod_templates', [])
    if len(templates) != len(MOD_TEMPLATES) or {Path(r['path']).name for r in templates} != set(MOD_TEMPLATES):
        raise ValueError('Missing native mod template closure')
    for row in templates:
        if Path(row['path']).resolve() != (folder/'mods'/Path(row['path']).name).resolve():
            raise ValueError('Native mod template outside retained generator')
        checked(Path(row['path']), row['sha256'])
    saved = {Path(n).stem: sys.modules.get(Path(n).stem) for n in helpers}
    try:
        for row in rows:
            path = checked(Path(row['path']), row['sha256'])
            if path.parent != folder:
                raise ValueError('Owned XMB helper outside retained overlay')
            name = path.stem
            spec = importlib.util.spec_from_file_location(name, path)
            module = importlib.util.module_from_spec(spec)
            sys.modules[name] = module
            spec.loader.exec_module(module)
        base, files, tracked = overlay_material(root,
            checked(Path(overlay['base_overlay']['path']), overlay['base_overlay']['sha256']))
        if (base['schema'] != 'psprecomp.xmb-live-overlay.v1' or base['reference'] or
                base['injected_wrong_return'] or base['injected_wrong_store'] or
                not base.get('dispatch_index') or not base.get('frame_service')):
            raise ValueError('Require indexed native XMB with explicit frame service')
        # Do not trust duplicated selection labels in the outer receipt.
        for key in ('native_frame_backend', 'frame_service', 'service_history',
                    'headless_content_observations', 'reference'):
            if overlay.get(key) != base.get(key):
                raise ValueError('Owned XMB differs from base selection: ' + key)
        files = dict(files)
        name = 'Core/MIPS/MIPS.cpp'
        if name not in files:
            files[name] = (git(root, 'show', 'HEAD:' + name) + '\n').encode()
            tracked = list(tracked) + [name]
        from game_runtime_policy import apply_cpu_policy, apply_headless_report, apply_presentation
        from pspllr_entry import apply
        from pspllr_mods import apply as apply_mods
        files = apply_mods(files, root, 'xmb', supersampling_supported=bool(window))
        files = apply(apply_headless_report(apply_presentation(
            apply_cpu_policy(files, RUNTIME['cpu_policy']))))
        if window:
            # The existing adapter consumes the exact owned entry. Service
            # selections extend that entry only after the window host is applied.
            from pspllr_window import apply as apply_window
            files = apply_window(files, root)
            from pspllr_mods import apply_window_control
            files = apply_window_control(files, root)
        from pspllr_registry import apply as apply_registry
        from pspllr_sysevent import apply as apply_sysevent
        from pspllr_registry_io import apply as apply_registry_io
        from pspllr_controller import apply as apply_controller, TEMPLATES
        from pspllr_transfers import apply_pixel_identity
        from game_overlay import tracked_changes
        files = apply_registry_io(apply_sysevent(apply_registry(files, root, backend), root), root)
        template_rows = overlay.get('controller_templates', [])
        if len(template_rows) != len(TEMPLATES) or {Path(row['path']).name for row in template_rows} != set(TEMPLATES):
            raise ValueError('Missing controller template closure')
        templates = {}
        for row in template_rows:
            path = checked(Path(row['path']), row['sha256'])
            if path.parent != folder / 'controller':
                raise ValueError('Controller template outside frozen overlay')
            templates[path.name] = path.read_bytes()
        files = apply_controller(files, root, controller, templates)
        files = apply_pixel_identity(files, root)
        return files, tracked_changes(root, files)
    finally:
        for name, module in saved.items():
            if module is None:
                sys.modules.pop(name, None)
            else:
                sys.modules[name] = module


def main():
    from xmb_build import git
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source-root', type=Path, required=True)
    parser.add_argument('--base-overlay', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--registry-backend', choices=('native', 'original-library'), default='native')
    parser.add_argument('--controller-backend', choices=('native', 'original-library'), default='native')
    parser.add_argument('--owned-window', action='store_true',
                        help='Build the existing PSPLLR Windows session host; never launches it')
    parser.add_argument('--update-overlay', type=Path,
                        help='Validate an applied owned overlay before an incremental update')
    args = parser.parse_args()
    root = args.source_root.resolve(strict=True)
    # Never reapply over the held shared cache or concurrent source changes.
    if args.update_overlay:
        from xmb_build import validate_source
        previous = json.loads(args.update_overlay.read_bytes())
        if previous.get('schema') != SCHEMA:
            raise ValueError('Only an owned XMB overlay can be updated')
        previous_frontend = 'windowed' if previous.get('runtime', {}).get('owned_window') else 'headless'
        validate_source(root, args.update_overlay, previous_frontend)
    else:
        git(root, 'diff', '--exit-code', 'HEAD')
    out = args.output.resolve()
    if out.exists() or out == root or root in out.parents or out in root.parents:
        raise ValueError('Use fresh overlay output separate from checkout')
    out.mkdir(parents=True)
    here = Path(__file__).resolve().parent
    helpers = runtime_helpers(args.owned_window)
    runtime = dict(RUNTIME, registry_backend=args.registry_backend, controller_backend=args.controller_backend)
    if args.owned_window:
        runtime['owned_window'] = WINDOW
    for name in ('pspllr_xmb.py', *helpers):
        (out / name).write_bytes((here / name).read_bytes())
    (out/'mods').mkdir()
    for name in MOD_TEMPLATES:
        (out/'mods'/name).write_bytes((here/'mods'/name).read_bytes())
    from pspllr_controller import TEMPLATES
    (out / 'controller').mkdir()
    for name in TEMPLATES:
        (out / 'controller' / name).write_bytes((here / 'controller' / name).read_bytes())
    base = json.loads(args.base_overlay.read_bytes())
    overlay = dict(schema=SCHEMA, generator=pin(out / 'pspllr_xmb.py'),
        base_overlay=pin(args.base_overlay), runtime=runtime,
        runtime_generators=[pin(out / n) for n in helpers],
        mod_templates=[pin(out/'mods'/n) for n in MOD_TEMPLATES],
        controller_templates=[pin(out / 'controller' / n) for n in TEMPLATES],
        injected_wrong_return=False, injected_wrong_store=False)
    if args.update_overlay:
        overlay['updated_from'] = pin(args.update_overlay)
    for key in ('reference', 'native_frame_backend', 'frame_service', 'service_history',
                'headless_content_observations'):
        if key in base:
            overlay[key] = base[key]
    files, tracked = render(root, overlay)
    if args.update_overlay:
        # The previous selection was validated before any mutation. Restore
        # tracked donor files owned only by that selection (e.g. window host
        # project changes when selecting headless). Keep the closure check.
        from xmb_build import GIT
        donor_paths = set(git(root, 'ls-files').splitlines())
        for row in previous['files']:
            name = row['relative']
            if name not in files and name in donor_paths:
                (root / name).write_bytes(subprocess.check_output(
                    [str(GIT), '-C', str(root), 'show', 'HEAD:' + name]))
    for name, data in files.items():
        path = root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        if not path.exists() or path.read_bytes() != data:
            path.write_bytes(data)
    actual = set(git(root, 'diff', '--name-only', 'HEAD').splitlines())
    if actual != set(tracked):
        raise ValueError('Owned XMB tracked source closure differs')
    overlay['files'] = [dict(relative=n, sha256=hashlib.sha256(data).hexdigest(), bytes=len(data))
                        for n, data in files.items()]
    write(out / 'receipt.json', overlay)
    print(json.dumps(dict(status='prepared', receipt=str(out / 'receipt.json'))))


if __name__ == '__main__':
    main()
