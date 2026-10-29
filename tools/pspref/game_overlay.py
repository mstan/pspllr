#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compose a retained native foundation with visible headless utility dialogs."""
import argparse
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


def render(root, base_path, aot_profile=None, compiler_donor=None):
    from xmb_build import git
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
        from xmb_aot import HEADER, render as cpu_render
        from xmb_live_overlay import index_dispatch
        cpu, summary = cpu_render(root, aot_profile, aot_profile, compiler_donor,
            limit=1, scope='whole', module_capture=aot_profile, reached_blocks=True)
        cpu[HEADER], index = index_dispatch(cpu[HEADER])
        summary['dispatch_index'] = index
        for name in (HEADER, 'Core/MIPS/MIPSTables.cpp', 'Core/MIPS/NativeXmbProfile.h'):
            files[name] = cpu[name]
    name = 'Core/Util/PPGeDraw.cpp'
    text = git(root, 'show', 'HEAD:' + name) + '\n'
    files[name] = replace_once(text,
        'const bool skipZIM = System_GetPropertyBool(SYSPROP_IS_HEADLESS);',
        'const bool skipZIM = false; // Game QA observes real utility-dialog text.').encode()
    return files, summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source-root', 'base', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--aot-profile', type=Path)
    parser.add_argument('--compiler-donor', type=Path)
    args = parser.parse_args()
    out = args.output.resolve()
    root = args.source_root.resolve(strict=True)
    if out.exists() or out == root or root in out.parents or out in root.parents:
        raise ValueError('Use a fresh output separate from source')
    files, summary = render(root, args.base, args.aot_profile, args.compiler_donor)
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
