#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare or launch a persistent, windowed native game preview with normal audio."""
from __future__ import annotations

import argparse
import ctypes
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
import uuid

from game_input import identity
from game_route import retained_build
from xmb_foundation import checked, cpu_times


def write(path, value):
    path.write_text(json.dumps(value, indent=2) + '\n', encoding='utf-8')


def prepare(args):
    from xmb_build import validate_build
    build = validate_build(args.build, 'desktop')
    overlay = json.loads(checked(Path(build['overlay']['path']), build['overlay']['sha256']).read_bytes())
    if build['kind'] != 'game-native' or not overlay.get('aot_profile') or not overlay['summary']['compiled_instructions']:
        raise ValueError('Require an actual static-native game build')
    source = json.loads(args.input.read_bytes())
    if source.get('schema') != 'psprecomp.game-input.v1' or source.get('status') != 'inspected':
        raise ValueError('Require inspected owned ISO')
    checked(Path(source['image']['path']), source['image']['sha256'])
    out = args.profile.resolve()
    if out.exists() or out == Path(build['installation']).resolve() or out in Path(source['image']['path']).parents:
        raise ValueError('Use a fresh private owner profile')
    out.mkdir(parents=True)
    (out / 'game.ini').write_text('''[General]
FirstRun=False
CheckForNewVersion=False
EnableLogging=False
DiscordPresence=False
WindowWidth=960
WindowHeight=544
WindowSizeState=0
ShowMenuBar=False
PauseMenuExitsEmulator=True
[CPU]
FunctionReplacements=False
[Graphics]
GraphicsBackend=2
SoftwareRenderer=False
VertexDecJit=False
InternalResolution=1
FullScreen=False
FrameSkip=0
AutoFrameSkip=False
VerticalSync=True
[Sound]
Enable=True
GameVolume=100
[SystemParam]
PSPModel=0
PSPFirmwareVersion=661
''', encoding='utf-8')
    if args.controls:
        shutil.copyfile(args.controls, out / 'controls.ini')
    (out / 'tools').mkdir()
    names = ['game_desktop.py', 'game_route.py', 'game_input.py', 'xmb_build.py',
             'xmb_foundation.py', 'xmb_leaf_observe.py', 'xmb_route_profile.py']
    for name in names:
        shutil.copyfile(Path(__file__).with_name(name), out / 'tools' / name)
    shutil.copyfile(Path(build['source_root']) / 'LICENSE.TXT', out / 'LICENSE-FOUNDATION.txt')
    shutil.copyfile(Path(overlay['compiler_donor']) / 'LICENSE', out / 'LICENSE-GPL-3.0.txt')
    (out / 'THIRD-PARTY-NOTICES.md').write_text('''# Native preview provenance

The maintained foundation is derived from hrydgard/ppsspp, revision
31e94fcf68e55d4794e436236dfcde10c817c0fb (GPL-2.0-or-later; component terms apply).
The static Allegrex decoder/emitter is adapted from DrummingBird1/gow-psp-recomp,
revision ef886b037bf936921835f563e03008dea87dfa3e (GPL-3.0).
The combined experiment uses GPL-3.0-only terms. Original notices remain in
the frozen source/build artifacts. This private preview is not a completed
public source-distribution package; release licensing/source materials remain
tracked separately. Owned disc content is an external local input, not included.
''', encoding='utf-8')
    prepared = dict(schema='psprecomp.game-owner-preview.v1', profile=str(out),
                    build=identity(args.build), input=identity(args.input), image=source['image'],
                    title=source['metadata']['TITLE'], cpu='static_native_with_interpreted_residual',
                    graphics='d3d11', final_lle_comparison='deferred',
                    windowed=True, muted=False, tools=[identity(out / 'tools' / name) for name in names],
                    owner_observations='unverified', application_launched=False)
    write(out / 'prepared.json', prepared)
    (out / 'OWNER-CHECKS.md').write_text('''# Maverick Hunter X preview observations

All checks start Unverified; record Pass, Fail or Deferred and notes here.

| Check | Result | Notes |
|---|---|---|
| Boot, startup notices and real title | Unverified | |
| New Game and opening-stage entry | Unverified | |
| Movement, jump, firing/charge and enemy interaction | Unverified | |
| Pause/return and death/retry | Unverified | |
| Native save and fresh-process reload where reached | Unverified | |
| Responsiveness, graphics, sound and A/V | Unverified | |

Keyboard: arrows move, Z is Cross/jump, X is Circle, A is Square/fire,
S is Triangle, Space is Start; Q/W are shoulders. Gamepads use the copied
default mappings. Close the normal window to exit.

First boot uses a fresh private Memory Stick. Circle (keyboard X) dismisses
the autosave notice. Confirm Yes with Cross (Z), confirm the save with Cross,
then Circle returns from Save completed. Preserve these saves between launches.
Final LLE comparison, measured gameplay native coverage and performance remain
open; the prepared build is an early preview, not final product qualification.
''', encoding='utf-8')
    return dict(status='prepared', profile=str(out), application_launched=False)


def launch(args):
    out = args.profile.resolve(strict=True)
    prepared = json.loads((out / 'prepared.json').read_bytes())
    if prepared.get('schema') != 'psprecomp.game-owner-preview.v1' or Path(prepared['profile']).resolve() != out:
        raise ValueError('Invalid native game profile')
    build_path = checked(Path(prepared['build']['path']), prepared['build']['sha256'])
    build = retained_build(build_path, 'desktop')
    checked(Path(prepared['input']['path']), prepared['input']['sha256'])
    image = checked(Path(prepared['image']['path']), prepared['image']['sha256'])
    for row in prepared['tools']:
        checked(Path(row['path']), row['sha256'])
    if args.action == 'check':
        return dict(status='ready', application_launched=False, windowed=True, muted=False)
    session = out / 'runs' / (datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%SZ') + '-' + uuid.uuid4().hex[:8])
    session.mkdir(parents=True)
    env = os.environ.copy()
    for key in list(env):
        if key.startswith(('RT_', 'PSPRECOMP_', 'PSPWEB_')) or key in ('SDL_AUDIODRIVER', 'SDL_AUDIO_DRIVER'):
            env.pop(key)
    for key, name in [('TEMP', 'tmp'), ('TMP', 'tmp'), ('APPDATA', 'appdata'), ('LOCALAPPDATA', 'localappdata')]:
        (out / name).mkdir(exist_ok=True)
        env[key] = str(out / name)
    exe = Path(build['executable']['path'])
    command = [str(exe), str(image), '--windowed', '--pause-menu-exit', '--cpu=interpreter',
               '--config=' + str(out / 'game.ini'), '--controlconfig=' + str(out / 'controls.ini'),
               '--memstick=' + str(out / 'memstick'), '--nand=' + str(out / 'nand')]
    record = dict(schema='psprecomp.game-owner-launch.v1', command=command,
                  prepared=identity(out / 'prepared.json'), windowed=True, muted=False,
                  status='launched', gameplay_or_performance_qualified=False)
    started = time.monotonic()
    with (session / 'stdout').open('wb') as stdout, (session / 'stderr').open('wb') as stderr:
        with subprocess.Popen(command, cwd=exe.parent, env=env, stdout=stdout, stderr=stderr) as child:
            record['pid'] = child.pid
            write(session / 'launch.json', record)
            affinity = ctypes.windll.kernel32.SetProcessAffinityMask
            affinity.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
            if not affinity(int(child._handle), 15):
                child.terminate(); child.wait(timeout=10)
                raise ctypes.WinError()
            record.update(exit_code=child.wait(), wall_seconds=time.monotonic() - started,
                          process_cpu=cpu_times(child))
    record['status'] = 'closed' if record['exit_code'] == 0 else 'failed'
    write(session / 'receipt.json', record)
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=['prepare', 'check', 'launch'])
    parser.add_argument('--profile', type=Path, required=True)
    for name in ('build', 'input', 'controls'):
        parser.add_argument('--' + name, type=Path)
    args = parser.parse_args()
    if args.action == 'prepare' and not (args.build and args.input):
        parser.error('Preparation requires --build and --input')
    result = prepare(args) if args.action == 'prepare' else launch(args)
    print(json.dumps(result))


if __name__ == '__main__':
    main()
