#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run and control an isolated, muted game through its normal host input latch."""
from __future__ import annotations
import argparse
import ctypes
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import time
import uuid

from run_route import (EXPECTED_DISC_SHA256, FORBIDDEN_ENV_KEYS, classify_run,
                       collect_perf, make_input_script, validate_route, write_json,
                       validate_renderer_selection, renderer_arguments, recorded_input)
from runner_control import process_cpu_usage, renderer_thread_budget, request_stop, wait_owned_process
from sysmem_contract import PIN

BUTTONS = dict(select=0x1, start=0x8, up=0x10, right=0x20, down=0x40, left=0x80,
               l=0x100, r=0x200, triangle=0x1000, circle=0x2000, cross=0x4000, square=0x8000)
NEUTRAL = 0x80800000


def sha(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def api():
    if os.name != 'nt':
        raise ValueError('Named controller channel requires Windows; portable scripted input remains available')
    k = ctypes.WinDLL('kernel32', use_last_error=True)
    k.CreateFileMappingW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ulong,
                                    ctypes.c_ulong, ctypes.c_ulong, ctypes.c_wchar_p]
    k.CreateFileMappingW.restype = ctypes.c_void_p
    k.OpenFileMappingW.argtypes = [ctypes.c_ulong, ctypes.c_int, ctypes.c_wchar_p]
    k.OpenFileMappingW.restype = ctypes.c_void_p
    k.MapViewOfFile.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_ulong, ctypes.c_ulong, ctypes.c_size_t]
    k.MapViewOfFile.restype = ctypes.c_void_p
    k.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
    k.CloseHandle.argtypes = [ctypes.c_void_p]
    return k


class Channel:
    def __init__(self, name, create=False):
        if not re.fullmatch(r'Local\\PSPRecompController_[0-9a-f]{32}', name):
            raise ValueError('Unexpected controller channel identity')
        self.k, self.handle, self.pointer = api(), None, None
        self.handle = (self.k.CreateFileMappingW(ctypes.c_void_p(-1), None, 4, 0, 12, name) if create else
                       self.k.OpenFileMappingW(6, False, name))
        if not self.handle:
            raise OSError(ctypes.get_last_error(), 'Controller mapping is unavailable')
        self.pointer = self.k.MapViewOfFile(self.handle, 6, 0, 0, 12)
        if not self.pointer:
            self.close()
            raise OSError(ctypes.get_last_error(), 'Controller view is unavailable')
        if create:
            ctypes.memset(self.pointer, 0, 12)
            self.write(NEUTRAL)

    def write(self, value):
        # Windows guarantees atomic aligned32-bit scalar loads/stores. This
        # word is the entire sample, so it has no separate publication payload.
        if self.pointer % 4:
            raise ValueError('Controller word is not aligned')
        ctypes.c_uint32.from_address(self.pointer).value = value

    def count(self):
        return ctypes.c_uint32.from_address(self.pointer + 8).value

    def wait_sample(self, value, previous_count, deadline):
        while time.monotonic() < deadline:
            if (ctypes.c_uint32.from_address(self.pointer + 4).value == value
                    and self.count() != previous_count):
                return self.count()
            time.sleep(0.005)
        raise TimeoutError('Game did not acknowledge the controller sample')

    def close(self):
        if self.pointer:
            self.k.UnmapViewOfFile(self.pointer)
            self.pointer = None
        if self.handle:
            self.k.CloseHandle(self.handle)
            self.handle = None


def require_g(path):
    path = Path(path).resolve()
    if path.drive.upper() != 'G:':
        raise ValueError('Use G: for live-route inputs/output')
    return path


def run(args):
    output = require_g(args.output)
    build_path = require_g(args.build_receipt)
    build = json.loads(build_path.read_bytes())
    if (build['schema'] != 'psprecomp.gow.controller-build.v1' or build['game_id'] != 'UCUS98653'
            or build['pin'] != PIN or build.get('controller_protocol') != 'pad-state-ack-v2'):
        raise ValueError('Selected controller-enabled game build required')
    pace_after = args.headless_realtime_after_ms
    if pace_after is not None and (not 0 <= pace_after <= 3600000 or build.get('headless_realtime_supported') is not True):
        raise ValueError('Headless pacing requires its explicit capable build and a bounded threshold')
    for key, path in [('profile_build_sha256', Path(build['profile_build'])),
                      ('coroutine_contract_sha256', Path(build['coroutine_contract'])),
                      ('source_derived_sha256', build_path.parent / 'rt_host.c'),
                      ('controller_header_sha256', build_path.parent / 'controller_channel.h'),
                      ('link_response_sha256', build_path.parent / 'link-controller.rsp')]:
        if sha(path) != build[key]:
            raise ValueError('Selected controller component provenance changed: ' + key)
    for item in build['replacement_objects'].values():
        if sha(item['path']) != item['sha256']:
            raise ValueError('Selected controller replacement object changed')
    validate_renderer_selection(args.renderer, build)
    if args.renderer == 'gpu':
        item=build['gpu_game_build']
        if sha(item['path']) != item['sha256'] or build.get('unchanged_gpu_game_inputs') != 131:
            raise ValueError('Selected GPU controller base changed')
        for item in build['linked_inputs']:
            if sha(item['path']) != item['sha256']:
                raise ValueError('Selected GPU controller link input changed')
    exe, image, disc = map(require_g, (build['executable'], args.image, args.disc))
    if sha(exe) != build['executable_sha256'] or sha(image) != build['owned_image_sha256'] or sha(disc) != EXPECTED_DISC_SHA256:
        raise ValueError('Selected executable/image/disc identity changed')
    if not 1 <= args.frames_every <= 600 or not 1 <= args.max_frames <= 60000 or not 1000 <= args.wall_ms <= 3600000:
        raise ValueError('Unbounded live route')
    replay = None
    if args.replay_receipt:
        replay = recorded_input(require_g(args.replay_receipt),
            executable_sha256=build['executable_sha256'], image_sha256=build['owned_image_sha256'],
            disc_sha256=EXPECTED_DISC_SHA256, frame_budget=args.max_frames)
    output.mkdir(parents=True, exist_ok=False)
    environment = os.environ.copy()
    for key in list(environment):
        if key.casefold() in FORBIDDEN_ENV_KEYS:
            environment.pop(key)
    for key, child in [('TEMP', 'tmp'), ('TMP', 'tmp'), ('TMPDIR', 'tmp'), ('APPDATA', 'appdata'),
                       ('LOCALAPPDATA', 'localappdata'), ('XDG_CACHE_HOME', 'cache'),
                       ('HOME', 'home'), ('USERPROFILE', 'home'),
                       ('XDG_CONFIG_HOME', 'config'), ('XDG_DATA_HOME', 'data')]:
        path = output / child
        path.mkdir(exist_ok=True)
        environment[key] = str(path)
    for child in ('frames', 'ms0', 'commands'):
        (output / child).mkdir()
    environment.update(SDL_AUDIODRIVER='dummy', PYTHONDONTWRITEBYTECODE='1')
    # Never inherit a QA limiter into an ordinary or measured run.
    environment.pop('PSPRECOMP_QA_REALTIME_AFTER_US', None)
    if pace_after is not None:
        environment['PSPRECOMP_QA_REALTIME_AFTER_US'] = str(pace_after * 1000)
    resource_budget = renderer_thread_budget(environment, args.ge_threads)
    channel_name = 'Local\\PSPRecompController_' + uuid.uuid4().hex
    channel = Channel(channel_name, create=True)
    environment['PSPRECOMP_CONTROLLER_MAP'] = channel_name
    # Ordinary menu buttons on the already-reviewed complete opening route.
    initial = output / 'initial-input.txt'
    initial_route = None
    if replay:
        initial.write_bytes(replay[0])
    elif args.initial_route_config:
        config_path = require_g(args.initial_route_config)
        initial_route = json.loads(config_path.read_bytes())
        actions, _ = validate_route(initial_route, build['executable_sha256'])
        if initial_route['fps_hz'] != 60 or initial_route['max_frames'] > args.max_frames:
            raise ValueError('Initial route must match the selected refresh/budget')
        initial_text = make_input_script(60, actions)
        write_json(output / 'initial-route.json', initial_route)
    else:
        initial_text = 'fps=60\n1200:cross:2\n1320:cross:2\n4700:cross:2\n'
    if not replay:
        initial.write_text(initial_text, encoding='utf-8', newline='\n')
    command = [str(exe), '--image', str(image), '--boot', '--disc', str(disc), '--ms0', str(output / 'ms0'),
        '--input', str(initial), '--record-input', str(output / 'input-recorded.txt'),
        '--mute', '--fps', '60', '--max-frames', str(args.max_frames),
        '--wall-ms', str(args.wall_ms), '--cpu-ms', str(args.wall_ms), '--frames-dir', str(output / 'frames'),
        '--frames-every', str(args.frames_every), '--perf-csv', str(output / 'perf.csv')]
    command += renderer_arguments(args.renderer, build)
    receipt_path = output / 'receipt.json'
    receipt = {'schema': 'psprecomp.gow.live-controller-route.v1', 'status': 'starting',
        'session_token': uuid.uuid4().hex, 'host_resource_budget': resource_budget,
        'channel': channel_name, 'build_receipt_sha256': sha(build_path), 'executable_sha256': sha(exe),
        'image_sha256': sha(image), 'disc_sha256': EXPECTED_DISC_SHA256, 'command': command,
        'no_cheats_content_bypass_or_movie_skip': True, 'renderer': args.renderer,
        'gpu_driver': 'vulkan' if args.renderer == 'gpu' else None, 'muted': True, 'window': False,
        'headless_realtime_after_ms': pace_after,
        'qa_pacing_qualifies_product_performance': False,
        'controller': 'acknowledged normal host buttons/axes at existing once-per-frame/vblank latch; original input recorder is actual game-read witness',
        'started_utc': datetime.now(timezone.utc).isoformat(), 'isolated_output': str(output),
        'frames_every': args.frames_every, 'max_frames': args.max_frames, 'wall_ms': args.wall_ms}
    receipt['initial_route_sha256'] = sha(output / 'initial-route.json') if initial_route else None
    receipt['replay_source'] = replay[1] if replay else None
    start = time.monotonic()
    write_json(receipt_path, receipt)
    try:
        with (output / 'stdout.log').open('wb') as stdout, (output / 'stderr.log').open('wb') as stderr:
            child = subprocess.Popen(command, cwd=output, env=environment, stdin=subprocess.DEVNULL,
                stdout=stdout, stderr=stderr, creationflags=subprocess.CREATE_NO_WINDOW)
            receipt.update(status='running', pid=child.pid)
            write_json(receipt_path, receipt)
            outcome = wait_owned_process(child, timeout_seconds=args.wall_ms / 1000 + 60,
                stop_path=output / 'stop-request.json', session_token=receipt['session_token'])
            code = outcome.return_code
            timed_out = outcome.stop_reason == 'timeout'
            receipt['host_process_cpu'] = process_cpu_usage(child)
        text = (output / 'stdout.log').read_text(errors='replace')
        counts = re.findall(r'\[perf\]\s+(\d+)\s+frames', text)
        count = int(counts[-1]) if counts else None
        status, error = classify_run(timed_out=timed_out, return_code=code,
            reported_frame_count=count, frame_budget=args.max_frames, stdout_text=text,
            stop_reason=outcome.stop_reason)
        receipt.update(status=status, return_code=code, reported_frame_count=count,
                       stop_reason=outcome.stop_reason, termination_escalated=outcome.termination_escalated,
                       scheduler_stop_reasons=re.findall(r'\[sched\]\s+stopped:\s*(.*?)\s*\(at\s', text, re.IGNORECASE),
                       scheduler_error_observed=error, elapsed_wall_seconds=time.monotonic() - start,
                       completed_utc=datetime.now(timezone.utc).isoformat())
        receipt['measured_performance'] = collect_perf(output / 'perf.csv')
        receipt['artifacts'] = {name: sha(output / name) for name in
            ('stdout.log', 'stderr.log', 'perf.csv', 'initial-input.txt', 'input-recorded.txt',
             'stop-request.json') if (output / name).is_file()}
        write_json(receipt_path, receipt)
        print(json.dumps({'status': status, 'receipt': str(receipt_path)}))
        return 0 if status == 'completed' else 1
    finally:
        channel.write(NEUTRAL)
        channel.close()


def state(args):
    session = require_g(args.session)
    receipt = json.loads(session.read_bytes())
    if receipt['schema'] != 'psprecomp.gow.live-controller-route.v1' or receipt['status'] != 'running':
        raise ValueError('Live session is not running')
    names = [] if args.buttons == 'none' else args.buttons.split(',')
    if set(names) - BUTTONS.keys() or not 0 <= args.lx <= 255 or not 0 <= args.ly <= 255:
        raise ValueError('Unknown button or invalid axis')
    if (not 0 <= args.hold_ms <= 60000 or not 1 <= args.repeats <= 100
            or not 0 <= args.release_ms <= 60000 or not 0 <= args.hold_samples <= 3600):
        raise ValueError('Unbounded input request')
    if args.hold_ms and args.hold_samples:
        raise ValueError('Choose wall-time hold or acknowledged guest-latch count')
    if not args.hold_ms and not args.hold_samples and (args.repeats != 1 or args.release_ms):
        raise ValueError('An explicit held state cannot also request repeated release intervals')
    if args.repeats * (args.hold_ms + args.release_ms) > 60000:
        raise ValueError('A controller command must finish within60seconds')
    word = sum(BUTTONS[name] for name in set(names)) | (args.lx << 16) | (args.ly << 24)
    channel = Channel(receipt['channel'])
    event = {'buttons': names, 'lx': args.lx, 'ly': args.ly, 'hold_ms': args.hold_ms,
             'repeats': args.repeats, 'release_ms': args.release_ms, 'hold_samples': args.hold_samples,
             'issued_utc': datetime.now(timezone.utc).isoformat()}
    path = session.parent / 'commands' / (uuid.uuid4().hex + '.json')
    completed = False
    try:
        deadline = time.monotonic() + 60
        event['acknowledgements'] = []
        for _ in range(args.repeats):
            previous = channel.count()
            channel.write(word)
            sampled = channel.wait_sample(word, previous, min(deadline, time.monotonic() + 5))
            event['acknowledgements'].append(sampled)
            if args.hold_samples:
                while (channel.count() - sampled) & 0xFFFFFFFF < args.hold_samples:
                    if time.monotonic() >= deadline:
                        raise TimeoutError('Controller hold exceeded the bounded command deadline')
                    time.sleep(0.005)
            elif args.hold_ms:
                time.sleep(args.hold_ms / 1000)
            if args.hold_ms or args.hold_samples:
                previous = channel.count()
                channel.write(NEUTRAL)
                channel.wait_sample(NEUTRAL, previous, min(deadline, time.monotonic() + 5))
                if args.release_ms:
                    time.sleep(args.release_ms / 1000)
        event['completed_utc'] = datetime.now(timezone.utc).isoformat()
        write_json(path, event)
        completed = True
    finally:
        if not completed or args.hold_ms or args.hold_samples:
            channel.write(NEUTRAL)
        channel.close()
    print(json.dumps({'command_receipt': str(path)}))
    return 0


def stop(args):
    path = request_stop(require_g(args.session))
    print(json.dumps({'stop_request': str(path), 'status': 'requested'}))
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subs = parser.add_subparsers(dest='action', required=True)
    launch = subs.add_parser('run')
    for key in ('build-receipt', 'image', 'disc', 'output'):
        launch.add_argument('--' + key, type=Path, required=True)
    launch.add_argument('--frames-every', type=int, default=120)
    launch.add_argument('--max-frames', type=int, default=30000)
    launch.add_argument('--wall-ms', type=int, default=1200000)
    launch.add_argument('--ge-threads', type=int, default=2,
                        help='software GE thread budget including caller (default 2)')
    launch.add_argument('--renderer', choices=['soft','gpu'], default='soft',
                        help='GPU requires the explicit combined whole-game/controller receipt')
    launch.add_argument('--headless-realtime-after-ms', type=int,
                        help='QA only: wait on existing virtual deadlines after this guest-time threshold; no clock changes or work skipping')
    initial = launch.add_mutually_exclusive_group()
    initial.add_argument('--initial-route-config', type=Path)
    initial.add_argument('--replay-receipt', type=Path,
                         help='replay exact actual-input bytes/observed RTC from a terminal owned-game route, including candidate builds; --max-frames can select a bounded prefix')
    control = subs.add_parser('state')
    control.add_argument('--session', type=Path, required=True)
    control.add_argument('--buttons', default='none')
    control.add_argument('--lx', type=int, default=128)
    control.add_argument('--ly', type=int, default=128)
    control.add_argument('--hold-ms', type=int, default=0)
    control.add_argument('--hold-samples', type=int, default=0)
    control.add_argument('--release-ms', type=int, default=0)
    control.add_argument('--repeats', type=int, default=1)
    cancel = subs.add_parser('stop', help='request owned-child shutdown without launching a game')
    cancel.add_argument('--session', type=Path, required=True)
    args = parser.parse_args()
    try:
        return {'run': run, 'state': state, 'stop': stop}[args.action](args)
    except (ValueError, OSError, KeyError, TimeoutError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    raise SystemExit(main())
