#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Bounded, muted game capture using the existing static-native/HLE foundation.

This records observed behavior and code for batch AOT, not LLE qualification.
No desktop UI is opened or manipulated. Each run uses a private save domain.
"""
from __future__ import annotations

import argparse
import base64
import ctypes
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import time

from game_input import identity
from xmb_foundation import REVISION, checked, cpu_times
from xmb_leaf_observe import WHEEL_SHA
from xmb_route_profile import validate_profile


def retained_build(path, frontend='headless'):
    """Rehash the successful build's frozen inputs, without regenerating AOT."""
    build = json.loads(path.read_bytes())
    if (build.get('schema') != 'psprecomp.xmb-source-build.v1' or
            build.get('exit_code') != 0 or build.get('revision') != REVISION or
            build.get('frontend', 'headless') != frontend or
            build.get('injected_wrong_return') or build.get('injected_wrong_store')):
        raise ValueError('Require successful, non-injected retained ' + frontend + ' build')
    rows = build.get('frozen_sources', [])
    expected = {Path(row['path']).relative_to(build['source_root']).as_posix(): row['sha256']
                for row in build['selected_source_pins'] + build['extra_sources']}
    if not rows or len(rows) != len(expected) or {r['relative'] for r in rows} != set(expected):
        raise ValueError('Incomplete frozen build source closure')
    for row in rows:
        if row['file']['sha256'] != expected[row['relative']]:
            raise ValueError('Frozen source metadata differs')
        checked(Path(row['file']['path']), row['file']['sha256'])
    for row in [build['executable'], build['builder'], build['overlay']]:
        checked(Path(row['path']), row['sha256'])
    return build


def run(args):
    build = retained_build(args.build)
    source = json.loads(args.input.read_bytes())
    if source.get('schema') != 'psprecomp.game-input.v1' or source.get('status') != 'inspected':
        raise ValueError('Require inspected game ISO')
    image = checked(Path(source['image']['path']), source['image']['sha256'])
    if source['image']['bytes'] != image.stat().st_size:
        raise ValueError('ISO size changed')
    checkpoints = [float(v) for v in args.checkpoints.split(',')]
    if not checkpoints or checkpoints != sorted(set(checkpoints)) or not 0 < checkpoints[0] <= checkpoints[-1] <= 120:
        raise ValueError('Use increasing checkpoints within 120 guest seconds')
    out = args.output.resolve()
    if out.exists() or out in image.parents:
        raise ValueError('Use a fresh private route directory')
    wheel = checked(args.websocket_wheel, WHEEL_SHA)
    sys.path.insert(0, str(wheel))
    import websocket
    out.mkdir(parents=True)
    env = os.environ.copy()
    for key in list(env):
        if key.startswith(('PSPRECOMP_', 'RT_', 'PSPWEB_')) or key in ('SDL_AUDIODRIVER', 'SDL_AUDIO_DRIVER'):
            env.pop(key)
    for key, name in [('TEMP', 'tmp'), ('TMP', 'tmp'), ('APPDATA', 'appdata'),
                      ('LOCALAPPDATA', 'localappdata'), ('XDG_CACHE_HOME', 'cache')]:
        (out / name).mkdir(exist_ok=True)
        env[key] = str(out / name)
    env['SDL_AUDIODRIVER'] = 'dummy'
    config = out / 'fixture.ini'
    config.write_text('[CPU]\nFunctionReplacements=False\n[Graphics]\nInternalResolution=1\n'
                      'MultiSampleLevel=0\nAnisotropyLevel=0\nVertexDecoderJit=False\n'
                      '[Sound]\nEnable=False\n[SystemParam]\nPSPModel=0\n', encoding='utf-8')
    with socket.socket() as server:
        server.bind(('127.0.0.1', 0))
        port = server.getsockname()[1]
    exe = Path(build['executable']['path'])
    command = [str(exe), str(image), '--cpu=interpreter', '--graphics=d3d11',
               '--appendconfig=' + str(config), '--memstick=' + str(out / 'memstick'),
               '--nand=' + str(out / 'nand'), '--debugger=' + str(port),
               '--timeout-wall=180', '--timeout-emulated=' + str(checkpoints[-1] + 1),
               '--screenshot-at=' + ','.join(str(t) + ':' + str(out / ('screen-' + str(t) + '.png')) for t in checkpoints)]
    if args.press:
        command.append('--press=' + args.press)
    # Freeze the executed harness before later iterations change the worktree.
    # The ISO, generated native code and screenshots remain private artifacts.
    shutil.copyfile(__file__, out / 'runner.py')
    record = dict(schema='psprecomp.game-route.v1', status='running', build=identity(args.build),
                  input=identity(args.input), game=source['metadata'], command=command,
                  audio_output_muted=True, desktop_controlled=False, snapshots=[], profiles=[],
                  module_captures=[], messages=[], final_lle_comparison='deferred',
                  runner=identity(out / 'runner.py'), wall_started=time.time(), profiling=args.profile,
                  product_or_performance_or_lle_qualified=False,
                  input_script=args.press, checkpoint_reporting_tolerance_us=1)

    def save():
        (out / 'receipt.json').write_text(json.dumps(record, indent=2) + '\n', encoding='utf-8')

    save()
    ws = None
    started = time.monotonic()
    with (out / 'console.txt').open('wb') as console:
        # The retained frontend discovers bundled shaders/fonts from its cwd.
        # All writable fixtures/captures above use explicit private paths.
        child = subprocess.Popen(command, cwd=exe.parent, env=env, stdout=console, stderr=console,
                                 creationflags=subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS)
        try:
            affinity = ctypes.windll.kernel32.SetProcessAffinityMask
            affinity.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
            if not affinity(int(child._handle), 15):
                raise ctypes.WinError()
            record['pid'] = child.pid
            save()
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                try:
                    ws = websocket.create_connection('ws://127.0.0.1:' + str(port) + '/debugger',
                        subprotocols=['debugger.ppsspp.org'], timeout=2)
                    break
                except OSError:
                    if child.poll() is not None:
                        raise RuntimeError('Game process exited before debugger connection')
                    time.sleep(.1)
            if ws is None:
                raise TimeoutError('Game debugger connection')
            ticket = 0

            def receive():
                value = json.loads(ws.recv())
                record['messages'].append({k: v for k, v in value.items() if k not in ('base64', 'pcs', 'indirectEdges', 'services')})
                return value

            def request(event, **values):
                nonlocal ticket
                ticket += 1
                ws.send(json.dumps(dict(event=event, ticket=ticket, **values)))
                deadline = time.monotonic() + 20
                while time.monotonic() < deadline:
                    value = receive()
                    if value.get('ticket') == ticket:
                        if value['event'] == 'error':
                            raise RuntimeError(str(value))
                        return value
                raise TimeoutError(event)

            def stopped():
                deadline = time.monotonic() + 70
                while time.monotonic() < deadline:
                    try:
                        value = receive()
                    except websocket.WebSocketTimeoutException:
                        if child.poll() is not None:
                            raise RuntimeError('Game process ended before requested checkpoint')
                        continue
                    if value.get('event') == 'cpu.stepping':
                        status = request('cpu.status')
                        if status['stepping']:
                            return status
                raise TimeoutError('Game checkpoint')

            request('client.config.set', acknowledgeDeferred=True)
            # The server can accept debugger clients before PSP boot finishes.
            # Wait for the real paused entry; do not profile an unstarted CPU.
            ready_deadline = time.monotonic() + 20
            record['boot_readiness_polls'] = 0
            while True:
                initial = request('cpu.status')
                record.setdefault('boot_first_status', initial)
                record['boot_readiness_polls'] += 1
                if initial['stepping'] and initial['clockHz'] > 0 and initial['pc']:
                    record['initial_status'] = initial
                    break
                if child.poll() is not None or time.monotonic() >= ready_deadline:
                    raise RuntimeError('Game did not reach its paused CPU entry')
                time.sleep(.1)
            record['frame_service'] = request('native.xmb.frame.profile')
            if args.profile:
                request('native.xmb.profile.start')
            seen = set()
            for seconds in checkpoints:
                request('cpu.runUntilTime', us=int(seconds * 1000000))
                status = stopped()
                # Deadline ticks and the status API round to microseconds through
                # different conversions. Preserve the observed value; allow one
                # reporting microsecond, not an execution/timing exemption.
                if status['us'] < seconds * 1000000 - 1:
                    raise ValueError('Early guest-time checkpoint')
                modules = request('hle.module.list')
                record['snapshots'].append(dict(status=status, modules=modules,
                    registers=request('cpu.getAllRegs'), threads=request('hle.thread.list')))
                if args.profile:
                    profile = request('native.xmb.profile.read')
                    validate_profile(profile, True)
                    record['profiles'].append(profile)
                    for module in modules['modules']:
                        key = (module['name'], module['address'])
                        if key in seen:
                            continue
                        if not 0 < module['size'] <= 32 * 1024 * 1024:
                            raise ValueError('Module capture exceeds bounded main memory')
                        raw = base64.b64decode(request('memory.read', address=module['address'], size=module['size'])['base64'], validate=True)
                        if len(raw) != module['size']:
                            raise ValueError('Incomplete game module capture')
                        if sum(row['file']['bytes'] for row in record['module_captures']) + len(raw) > 64 * 1024 * 1024:
                            raise ValueError('Game module captures exceed 64 MiB total')
                        path = out / ('module-' + str(len(record['module_captures'])) + '-' + format(module['address'], '08x') + '.bin')
                        path.write_bytes(raw)
                        record['module_captures'].append(dict(module=module, file=identity(path), observation_us=status['us']))
                        seen.add(key)
                save()
            record['functions'] = request('hle.func.list')['functions'] if args.profile else []
            request('cpu.resume')
            child.wait(timeout=40)
            record['status'] = 'captured'
        except Exception as error:
            record['status'] = 'failed'
            record['error'] = type(error).__name__ + ': ' + str(error)
        finally:
            if ws is not None:
                ws.close()
            if child.poll() is None:
                child.terminate()
                child.wait(timeout=10)
                record['owned_child_terminated'] = True
            record['exit_code'] = child.returncode
            record['cpu'] = cpu_times(child)
            record['wall_seconds_including_observer'] = time.monotonic() - started
    record['images'] = [identity(p) for p in sorted(out.glob('screen-*.png'))]
    if record['exit_code'] != 0 and record['status'] == 'captured':
        record['status'] = 'failed'
    if record['status'] == 'captured' and len(record['images']) != len(checkpoints):
        record.update(status='failed', error='Incomplete scheduled framebuffer captures')
    record['console'] = identity(out / 'console.txt')
    save()
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('build', 'input', 'output', 'websocket-wheel'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--checkpoints', default='2,6,12,20')
    parser.add_argument('--press', default='')
    parser.add_argument('--profile', action='store_true')
    args = parser.parse_args()
    result = run(args)
    print(json.dumps({k: result[k] for k in ('status', 'game', 'exit_code', 'wall_seconds_including_observer')}, indent=2))
    if result.get('error'):
        print(result['error'])
    return 0 if result['status'] == 'captured' else 1


if __name__ == '__main__':
    raise SystemExit(main())
