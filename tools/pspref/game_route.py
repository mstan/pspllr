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
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import time
import wave

from game_input import identity
from xmb_foundation import REVISION, checked, cpu_times
from xmb_leaf_observe import WHEEL_SHA
from xmb_route_profile import validate_profile

BUTTONS = {0x1: 'select', 0x8: 'start', 0x10: 'up', 0x20: 'right',
           0x40: 'down', 0x80: 'left', 0x100: 'ltrigger', 0x200: 'rtrigger',
           0x1000: 'triangle', 0x2000: 'circle', 0x4000: 'cross', 0x8000: 'square'}


def input_schedule(script, last_checkpoint):
    """Turn bounded pulse inputs into complete debugger button states."""
    edges = {}
    pulses = script.split(',') if script else []
    if len(pulses) > 2048:
        raise ValueError('At most 2048 debugger input pulses')
    for pulse in pulses:
        start_text, mask_text, duration_text = pulse.split(':')
        start, duration = float(start_text), float(duration_text)
        mask = int(mask_text, 0)
        if (not math.isfinite(start) or not math.isfinite(duration) or
                start <= 0 or duration <= 0 or start + duration > last_checkpoint or
                mask <= 0 or mask & ~sum(BUTTONS)):
            raise ValueError('Debugger inputs require known buttons and bounded positive times')
        first, last = round(start * 1000000), round((start + duration) * 1000000)
        if first <= 0 or first == last:
            raise ValueError('Input edges require positive guest microseconds and a nonempty pulse')
        for at, delta in ((first, 1), (last, -1)):
            for bit in BUTTONS:
                if mask & bit:
                    edges.setdefault(at, []).append((bit, delta))
    counts = dict.fromkeys(BUTTONS, 0)
    states = {}
    for at, changes in sorted(edges.items()):
        for bit, delta in changes:
            counts[bit] += delta
        states[at] = {name: counts[bit] > 0 for bit, name in BUTTONS.items()}
    return states


# A route always states its own finite limits; this only rejects typing errors.
LONGEST_ROUTE_SECONDS = 24 * 60 * 60


def route_limits(checkpoint_text, wall_seconds):
    """Accept any stated finite length while rejecting invalid or unbounded jobs."""
    checkpoints = [float(v) for v in checkpoint_text.split(',')]
    if (not checkpoints or not all(math.isfinite(v) for v in checkpoints) or
            checkpoints != sorted(set(checkpoints)) or
            not 0 < checkpoints[0] <= checkpoints[-1] <= LONGEST_ROUTE_SECONDS):
        raise ValueError('Use increasing checkpoints within 24 guest hours')
    if (round(checkpoints[0] * 1000000) <= 0 or
            len({round(t * 1000000) for t in checkpoints}) != len(checkpoints)):
        raise ValueError('Checkpoints require distinct positive guest microseconds')
    if not 30 <= wall_seconds <= LONGEST_ROUTE_SECONDS:
        raise ValueError('Use a wall limit between 30 seconds and 24 hours')
    return checkpoints


def audio_capture(path):
    with wave.open(str(path), 'rb') as source:
        frames = source.getnframes()
        rate = source.getframerate()
        channels = source.getnchannels()
        width = source.getsampwidth()
        if not frames or (rate, channels, width) != (44100, 2, 2):
            raise ValueError('Require nonempty 44.1 kHz stereo PCM16 capture')
        remaining = frames * channels * width
        while remaining:
            block = source.readframes(min(65536, remaining // (channels * width)))
            if not block:
                raise ValueError('Truncated audio capture')
            remaining -= len(block)
    return dict(file=identity(path), frames=frames, rate=rate, channels=channels,
                sample_bytes=width, seconds=frames / rate,
                audible_quality_or_av_qualified=False)


def terminal_policy(path, runtime):
    value = json.loads(path.read_bytes())
    if (not isinstance(value, dict) or value.get('schema') not in ('pspllr.cpu-terminal.v1','pspllr.cpu-terminal.v2') or value.get('owner') != 'PSPLLR' or
            value.get('cpuPolicy') != runtime['cpu_policy'] or
            type(value.get('interpreterDispatches')) is not int or value['interpreterDispatches'] < 0 or
            type(value.get('aotCoverageRejected')) is not bool or
            type(value.get('cpuBackendRejected')) is not bool or
            type(value.get('aotRejectedPC')) is not int or not 0 <= value['aotRejectedPC'] <= 0xffffffff or
            (not value['aotCoverageRejected'] and value['aotRejectedPC'] != 0) or
            (runtime['cpu_policy'] == 'aot-only' and value['interpreterDispatches'] != 0)):
        raise ValueError('PSPLLR terminal policy identity/counts differ from selected execution')
    if value['schema']=='pspllr.cpu-terminal.v2' and (
            value.get('phase')!='exit' or value.get('fallbackLinked') is not True or
            any(type(value.get(key)) is not int or value[key]<0 for key in
                ('nativeInstructions','fallbacks','codeMisses','unsupportedData')) or
            value['fallbacks']!=value['interpreterDispatches']):
        raise ValueError('PSPLLR terminal path counts are invalid')
    return value


def code_page_selection(pages):
    if (len(pages) > 8 or len(set(pages)) != len(pages) or
            any(page & 4095 or not 0x08000000 <= page <= 0x09fff000 for page in pages)):
        raise ValueError('Use at most eight distinct aligned main-RAM code pages')
    return pages


def reach_checkpoint(request, stopped, target_us):
    stops = []
    # CoreTiming rebases integer microseconds during a long deadline. Its
    # tick deadline can therefore fire just before the reported target. Request
    # the remainder; never accept an early observation or bypass another stop.
    for _ in range(4):
        request('cpu.runUntilTime', us=target_us)
        status, event = stopped()
        stops.append(dict(target_us=target_us, status=status, stop=event))
        if event.get('reason') != 'cpu.runUntilTime':
            raise ValueError('Unexpected CPU stop before checkpoint: ' + str(event))
        if status['us'] >= target_us:
            return status, stops
    raise ValueError('Guest-time deadline remained early after four requests')


def wait_for_stop(receive, request, poll, timeout_error, deadline):
    """Observe a CPU stop within the run's remaining wall budget."""
    while time.monotonic() < deadline:
        try:
            event = receive()
        except timeout_error:
            if poll() is not None:
                raise RuntimeError('Game process ended before requested checkpoint')
            continue
        if event.get('event') == 'cpu.stepping':
            status = request('cpu.status')
            if status['stepping']:
                return status, event
    raise TimeoutError('Game checkpoint')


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
    runtime = json.loads(Path(build['overlay']['path']).read_bytes()).get('runtime')
    from pspllr_services import owned_library
    library = owned_library(getattr(args, 'atrac_library', None),
                            (runtime or {}).get('atrac_streaming_backend'))
    library_input = identity(library) if library else None
    source = json.loads(args.input.read_bytes())
    if source.get('schema') != 'psprecomp.game-input.v1' or source.get('status') != 'inspected':
        raise ValueError('Require inspected game ISO')
    image = checked(Path(source['image']['path']), source['image']['sha256'])
    if source['image']['bytes'] != image.stat().st_size:
        raise ValueError('ISO size changed')
    checkpoints = route_limits(args.checkpoints, args.wall_seconds)
    code_pages = code_page_selection(args.capture_code_page)
    if code_pages and not args.profile:
        raise ValueError('Runtime code-page capture requires profiling reached PCs')
    input_states = input_schedule(args.press, checkpoints[-1]) if args.debug_input else {}
    observation_times = {round(t * 1000000) for t in checkpoints}
    out = args.output.resolve()
    if out.exists() or out in image.parents:
        raise ValueError('Use a fresh private route directory')
    wheel = checked(args.websocket_wheel, WHEEL_SHA)
    sys.path.insert(0, str(wheel))
    import websocket
    out.mkdir(parents=True)
    if library:
        staged_library = out / 'nand/flash0/kd/libatrac3plus.prx'
        staged_library.parent.mkdir(parents=True)
        shutil.copyfile(library, staged_library)
        owned_library(staged_library, 'original-library')
    env = os.environ.copy()
    for key in list(env):
        if key.startswith(('PSPLLR_', 'PSPRECOMP_', 'RT_', 'PSPWEB_')) or key in ('SDL_AUDIODRIVER', 'SDL_AUDIO_DRIVER'):
            env.pop(key)
    for key, name in [('TEMP', 'tmp'), ('TMP', 'tmp'), ('APPDATA', 'appdata'),
                      ('LOCALAPPDATA', 'localappdata'), ('XDG_CACHE_HOME', 'cache')]:
        (out / name).mkdir(exist_ok=True)
        env[key] = str(out / name)
    env['SDL_AUDIODRIVER'] = 'dummy'
    if runtime:
        env['PSPLLR_CPU_REPORT'] = str(out / 'cpu-terminal.json')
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
               '--timeout-wall=' + str(args.wall_seconds), '--timeout-emulated=' + str(checkpoints[-1] + 1),
               '--screenshot-at=' + ','.join(str(t) + ':' + str(out / ('screen-' + str(t) + '.png')) for t in checkpoints)]
    if args.press and not args.debug_input:
        command.append('--press=' + args.press)
    if args.dump_audio:
        command.append('--dump-audio=' + str(out / 'audio.wav'))
    session_path = None
    if runtime and runtime.get('owned_entry'):
        session_path = out / 'session.json'
        session = dict(schema='pspllr.session.v1', cpu_policy=runtime['cpu_policy'],
            services='native-adopted', image=str(image), config=str(config),
            memstick=str(out / 'memstick'), nand=str(out / 'nand'),
            cpu_report=str(out / 'cpu-terminal.json'), entry_report=str(out / 'entry-report.json'),
            graphics='d3d11', debugger_port=port, wall_seconds=args.wall_seconds,
            guest_seconds=checkpoints[-1] + 1,
            screenshots=','.join(str(t) + ':' + str(out / ('screen-' + str(t) + '.png')) for t in checkpoints))
        if 'atrac_streaming_backend' in runtime:
            session['atrac_backend'] = runtime['atrac_streaming_backend']
        if 'movie_backend' in (runtime or {}):
            session['movie_backend'] = runtime['movie_backend']
        if args.press and not args.debug_input:
            session['press'] = args.press
        if args.dump_audio:
            session['dump_audio'] = str(out / 'audio.wav')
        session_path.write_text(json.dumps(session, indent=2), encoding='utf-8')
        command = [str(exe), '--session', str(session_path)]
    # Freeze the executed harness before later iterations change the worktree.
    # The ISO, generated native code and screenshots remain private artifacts.
    shutil.copyfile(__file__, out / 'runner.py')
    record = dict(schema='psprecomp.game-route.v1', status='running', build=identity(args.build),
                  input=identity(args.input), game=source['metadata'], command=command,
                  audio_output_muted=True, desktop_controlled=False, snapshots=[], profiles=[],
                  module_captures=[], messages=[], final_lle_comparison='deferred',
                  runner=identity(out / 'runner.py'), wall_started=time.time(), profiling=args.profile,
                  product_or_performance_or_lle_qualified=False,
                  input_script=args.press, checkpoint_reporting_tolerance_us=0,
                  checkpoint_stops=[])
    record['runtime_selection'] = runtime
    if library:
        record['atrac_library_input'] = library_input
        record['atrac_library_staged'] = identity(staged_library)
    if session_path:
        record['entry_session'] = identity(session_path)
    record['runtime_code_captures'] = []
    record['requested_code_pages'] = code_pages
    record['limits'] = dict(last_guest_checkpoint=checkpoints[-1], wall_seconds=args.wall_seconds)
    record['audio_capture_requested'] = args.dump_audio
    record['host_affinity_mask'] = args.affinity_mask
    record['input_transport'] = 'debugger' if args.debug_input else 'headless_script'
    record['input_changes'] = []

    def save():
        (out / 'receipt.json').write_text(json.dumps(record, indent=2) + '\n', encoding='utf-8')

    save()
    ws = None
    request = None
    started = time.monotonic()
    with (out / 'console.txt').open('wb') as console:
        # The retained frontend discovers bundled shaders/fonts from its cwd.
        # All writable fixtures/captures above use explicit private paths.
        child = subprocess.Popen(command, cwd=exe.parent, env=env, stdout=console, stderr=console,
                                 creationflags=subprocess.CREATE_NO_WINDOW | subprocess.BELOW_NORMAL_PRIORITY_CLASS)
        try:
            affinity = ctypes.windll.kernel32.SetProcessAffinityMask
            affinity.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
            if not affinity(int(child._handle), args.affinity_mask):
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
                return wait_for_stop(receive, request, child.poll,
                                     websocket.WebSocketTimeoutException,
                                     started + args.wall_seconds)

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
            if runtime:
                record['cpu_policy_initial'] = request('pspllr.cpu.policy')
            record['frame_service'] = request('native.xmb.frame.profile')
            if args.profile:
                request('native.xmb.profile.start')
            seen = set()
            for target_us in sorted(observation_times | set(input_states)):
                status, stops = reach_checkpoint(request, stopped, target_us)
                record['checkpoint_stops'].extend(stops)
                if target_us in input_states:
                    request('input.buttons.send', buttons=input_states[target_us])
                    record['input_changes'].append(dict(requested_us=target_us,
                        observed_us=status['us'], buttons=input_states[target_us]))
                if target_us not in observation_times:
                    continue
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
                    for page in code_pages:
                        reached = [pc for pc, count in profile['pcs'] if page <= pc < page + 4096 and count]
                        if not reached:
                            continue
                        raw = base64.b64decode(request('memory.read', address=page, size=4096)['base64'], validate=True)
                        if len(raw) != 4096:
                            raise ValueError('Incomplete runtime code page')
                        digest = hashlib.sha256(raw).hexdigest()
                        if any(row['page'] == page and row['file']['sha256'] == digest for row in record['runtime_code_captures']):
                            continue
                        if len(record['runtime_code_captures']) >= 128:
                            raise ValueError('Runtime code-page variant capture limit exceeded')
                        path = out / ('runtime-code-' + format(page, '08x') + '-' + str(len(record['runtime_code_captures'])) + '.bin')
                        path.write_bytes(raw)
                        record['runtime_code_captures'].append(dict(page=page, file=identity(path),
                            observation_us=status['us'], reached_pcs=reached,
                            words_are_paused_memory_observations=True))
                save()
            record['functions'] = request('hle.func.list')['functions'] if args.profile else []
            if runtime:
                record['cpu_policy_terminal'] = request('pspllr.cpu.policy')
            request('cpu.resume')
            child.wait(timeout=40)
            record['status'] = 'captured'
        except Exception as error:
            record['status'] = 'failed'
            record['error'] = type(error).__name__ + ': ' + str(error)
            if runtime and ws is not None and request is not None and child.poll() is None:
                try:
                    record['cpu_policy_terminal'] = request('pspllr.cpu.policy')
                except Exception as status_error:
                    record['cpu_policy_terminal_error'] = str(status_error)
        finally:
            if ws is not None:
                ws.close()
            if runtime and child.poll() is None and record['status'] == 'failed':
                # Runtime errors can close the socket before normal headless
                # teardown writes its terminal report. Keep a bounded grace
                # within the existing wall limit before terminating our child.
                grace = min(5, max(0, args.wall_seconds - (time.monotonic() - started)))
                record['terminal_exit_grace_seconds'] = grace
                try:
                    child.wait(timeout=grace)
                except subprocess.TimeoutExpired:
                    record['terminal_exit_grace_expired'] = True
            if child.poll() is None:
                child.terminate()
                child.wait(timeout=10)
                record['owned_child_terminated'] = True
            record['exit_code'] = child.returncode
            record['cpu'] = cpu_times(child)
            record['wall_seconds_including_observer'] = time.monotonic() - started
    record['images'] = [identity(p) for p in sorted(out.glob('screen-*.png'))]
    if runtime:
        terminal_path = out / 'cpu-terminal.json'
        if terminal_path.exists():
            try:
                record['cpu_policy_process_terminal'] = terminal_policy(terminal_path, runtime)
                record['cpu_policy_process_terminal_file'] = identity(terminal_path)
                if record['cpu_policy_process_terminal']['aotCoverageRejected']:
                    record.update(status='failed', error='PSPLLR AOT coverage rejected at ' +
                        hex(record['cpu_policy_process_terminal']['aotRejectedPC']))
                elif record['cpu_policy_process_terminal']['cpuBackendRejected']:
                    record.update(status='failed', error='PSPLLR rejected altered CPU backend')
            except (OSError, ValueError) as error:
                record.update(status='failed', cpu_policy_report_error=str(error))
        elif record['status'] == 'captured':
            record.update(status='failed', error='Missing requested PSPLLR terminal policy report')
    if record['exit_code'] != 0 and record['status'] == 'captured':
        record['status'] = 'failed'
    if session_path:
        try:
            path = out / 'entry-report.json'
            if 'reference_inventory' in runtime:
                from pspllr_references import validate_report
                record['entry_report'] = validate_report(json.loads(path.read_bytes()), record['exit_code'], runtime)
            elif 'atrac_streaming_backend' in runtime:
                from pspllr_services import validate_report
                record['entry_report'] = validate_report(json.loads(path.read_bytes()), record['exit_code'], runtime)
            else:
                from pspllr_entry import validate_report
                record['entry_report'] = validate_report(json.loads(path.read_bytes()), record['exit_code'])
            record['entry_report_file'] = identity(path)
        except (OSError, ValueError) as error:
            record.update(status='failed', entry_report_error=str(error))
    if library:
        try:
            record['atrac_library_input_after'] = identity(owned_library(library, 'original-library'))
            record['atrac_library_staged_after'] = identity(owned_library(staged_library, 'original-library'))
        except (OSError, ValueError) as error:
            record.update(status='failed', atrac_library_error=str(error))
    if record['status'] == 'captured' and len(record['images']) != len(checkpoints):
        record.update(status='failed', error='Incomplete scheduled framebuffer captures')
    if args.dump_audio:
        try:
            record['audio'] = audio_capture(out / 'audio.wav')
        except (OSError, EOFError, wave.Error, ValueError) as error:
            record['audio_error'] = str(error)
            if record['status'] == 'captured':
                record.update(status='failed', error='Invalid requested PCM capture: ' + str(error))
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
    parser.add_argument('--wall-seconds', type=int, default=180)
    parser.add_argument('--dump-audio', action='store_true', help='Capture mixed PCM without speaker output')
    parser.add_argument('--atrac-library', type=Path,
                        help='Pinned owned libatrac3plus.prx for an original-library build only')
    parser.add_argument('--debug-input', action='store_true',
                        help='Replay pulses through the debugger without a competing headless input script')
    parser.add_argument('--affinity-mask', type=lambda value: int(value, 0), choices=(3, 15), default=15,
                        help='Bound the diagnostic child to two or four local logical CPUs')
    parser.add_argument('--capture-code-page', type=lambda value: int(value, 0), action='append', default=[],
                        help='Retain a bounded reached main-RAM page absent from the module inventory')
    args = parser.parse_args()
    result = run(args)
    print(json.dumps({k: result[k] for k in ('status', 'game', 'exit_code', 'wall_seconds_including_observer')}, indent=2))
    if result.get('error'):
        print(result['error'])
    return 0 if result['status'] == 'captured' else 1


if __name__ == '__main__':
    raise SystemExit(main())
