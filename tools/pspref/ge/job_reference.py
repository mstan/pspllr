#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run an actual captured GE job through the retained software reference."""
import argparse
import json
import os
from pathlib import Path
import struct
import sys

from run_rtt_reference import (resolve_reference_root, redirected_environment, run, save_logs, sha256,
                               DEFAULT_REFERENCE_ROOT)

SPANS = {'state': 2708, 'vertex': 20, 'ram': 0x02000000, 'vram': 0x00200000}


def compare(a, b):
    x, y = a.read_bytes(), b.read_bytes()
    different = 0 if x == y else sum(u != v for u, v in zip(x, y)) + abs(len(x) - len(y))
    first = next((i for i, (u, v) in enumerate(zip(x, y)) if u != v), None) if different else None
    if first is None and different:
        first = min(len(x), len(y))
    return {'native': str(a), 'reference': str(b), 'native_sha256': sha256(a),
        'reference_sha256': sha256(b), 'same_size': len(x) == len(y),
        'exact': x == y, 'first_differing_byte': first,
        'different_bytes': different}


def validate_capture(capture):
    """Reject incomplete jobs and bind the observation to its actual game build."""
    meta = struct.unpack('<16I', (capture / 'ge-job-meta.bin').read_bytes())
    if (meta[0] != 0x314A4547 or not 1 <= meta[1] <= 60000 or meta[3] != 0 or
            meta[4:9] != (2708, 0x08000000, 0x02000000, 0x04000000, 0x00200000) or
            not 1 <= meta[9] <= 1000000 or meta[10] or meta[11] != 1 or
            meta[12:14] != meta[14:16]):
        raise ValueError('Capture is incomplete, non-software or stalled')
    for phase in ['pre', 'post']:
        for kind, size in SPANS.items():
            if (capture / ('ge-job-' + phase + '.' + kind)).stat().st_size != size:
                raise ValueError('Captured span has the wrong size: ' + phase + '.' + kind)
    commands = (capture / 'ge-job-commands.bin').read_bytes()
    if len(commands) != meta[9] * 8:
        raise ValueError('Captured command ring is truncated')
    if (struct.unpack_from('<I', commands)[0] != (meta[2] & 0x0FFFFFFF) or
            struct.unpack_from('<I', commands, len(commands) - 4)[0] >> 24 != 0x0C):
        raise ValueError('Captured job does not reach its END')
    route_path = capture / 'receipt.json'
    route = json.loads(route_path.read_bytes())
    if (route.get('schema') != 'psprecomp.gow-native-route-receipt.v1' or
            route.get('status') != 'completed' or route.get('return_code') != 0 or
            route.get('scheduler_error_observed') is not False or route.get('renderer') != 'soft'):
        raise ValueError('Expected a completed real software-game route')
    exe = Path(route['executable'])
    build_path = exe.parent / 'receipt.json'
    if sha256(build_path) != route['build_receipt_sha256']:
        raise ValueError('Capture game-build receipt changed')
    build = json.loads(build_path.read_bytes())
    observer = build.get('ge_job_capture', {})
    if (build.get('schema') != 'psprecomp.gow.profile-build.v1' or
            observer.get('ordinal') != meta[1] or observer.get('required_renderer') != 'soft' or
            build.get('packet_test_entries_linked') is not False or len(build.get('linked_inputs', [])) != 132 or
            build.get('executable_sha256') != route['executable_sha256'] or
            sha256(exe) != route['executable_sha256']):
        raise ValueError('Capture is not bound to the real game observer')
    for item in build['linked_inputs'] + observer['sources'] + [build['response'], observer['base']]:
        if sha256(Path(item['path'])) != item['sha256']:
            raise ValueError('Captured game input changed: ' + item['path'])
    return meta, {'route_receipt': str(route_path), 'route_sha256': sha256(route_path),
                  'build_receipt': str(build_path), 'build_sha256': sha256(build_path),
                  'executable_sha256': route['executable_sha256']}


def evaluate(observation, comparisons):
    # Fetch read-ahead and private instruction histories are diagnostic only.
    complete = all(observation.get(k) is True for k in ['done', 'finished', 'ended'])
    return complete and observation.get('status') == 0 and len(comparisons) == 2 and all(
        row['exact'] for row in comparisons)

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--capture', type=Path, required=True)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--reference-root', type=Path, default=DEFAULT_REFERENCE_ROOT)
    p.add_argument('--timeout', type=int, default=120)
    p.add_argument('--scheduling', choices=['queued', 'serial'], default='queued',
                   help='Serial retains original rasterization with guest-ordered execution; no timing qualification')
    a = p.parse_args()
    if not 10 <= a.timeout <= 300:
        raise ValueError('Reference execution must be bounded')
    capture = a.capture.resolve(strict=True); output = a.output.resolve()
    if output.exists() or output.drive.upper() != 'G:':
        raise ValueError('Use fresh private G: output')
    meta, provenance = validate_capture(capture)
    inputs = {p.name: sha256(p) for p in capture.glob('ge-job-*')}
    _, source, jar, manifest = resolve_reference_root(a.reference_root)
    output.mkdir(parents=True); build = output / 'build'; build.mkdir(); classes = build / 'classes'; classes.mkdir()
    env = redirected_environment(build)
    java = Path(manifest['java']); javac = java.with_name('javac.exe')
    classpath = os.pathsep.join([str(jar), str(source / 'lib/*'), str(source / 'lib/lwjgl-3.2.3/*')])
    fixture = Path(__file__).with_name('GeJobReference.java').resolve()
    command = [str(javac), '-encoding', 'UTF-8', '-classpath', classpath, '-d', str(classes), str(fixture)]
    compiled, _ = run(command, build, env, 60); save_logs(build, 'compile', compiled)
    if compiled.returncode:
        raise RuntimeError('Reference fixture compilation failed: ' + compiled.stderr[-2000:])
    case = output / 'run'; case.mkdir(); env = redirected_environment(case)
    (case / 'Settings.properties').write_text('emu.profiler=false\nemu.compiler=false\n', encoding='utf-8')
    log4j = case / 'log4j.properties'; log4j.write_text('log4j.rootLogger=OFF\n', encoding='utf-8')
    logging = case / 'logging.properties'; logging.write_text('.level=OFF\n', encoding='utf-8')
    command = [str(java), '-Xmx1024m', '-XX:ActiveProcessorCount=2', '-Djava.awt.headless=true', '-Djava.io.tmpdir=' + str(case / 'tmp'),
        '-Duser.home=' + str(case / 'home'), '-Dlog4j.configuration=file:' + str(log4j),
        '-Djava.util.logging.config.file=' + str(logging),
        '-classpath', str(classes) + os.pathsep + classpath, 'GeJobReference', str(capture), str(output), a.scheduling]
    result, seconds = run(command, case, env, a.timeout); save_logs(case, 'reference', result)
    receipt = {'schema': 'psprecomp.ge-job-reference.v1', 'capture': str(capture),
        'captured_metadata': list(meta), 'capture_inputs': inputs, 'provenance': provenance,
        'runner_sha256': sha256(Path(__file__)), 'reference_scheduling': a.scheduling,
        'adapter_sha256': sha256(fixture), 'jar_sha256': sha256(jar), 'command': command,
        'returncode': result.returncode, 'seconds': seconds, 'stdout': result.stdout,
        'scope': 'Original GE list execution/raster memory only; callback bodies and time excluded',
        'comparisons': [], 'contract_pass': False, 'diagnostics': {}}
    if result.returncode == 0:
        for native, reference in [('ge-job-post.vram', 'reference-post.vram'),
                                  ('ge-job-post.ram', 'reference-post.ram')]:
            receipt['comparisons'].append(compare(capture / native, output / reference))
        receipt['observation'] = json.loads((output / 'observation.json').read_bytes())
        receipt['contract_pass'] = evaluate(receipt['observation'], receipt['comparisons'])
        receipt['diagnostics']['fetch_trace'] = compare(capture / 'ge-job-commands.bin', output / 'reference-commands.bin')
        receipt['diagnostics']['fetch_trace']['acceptance_gate'] = False
        receipt['diagnostics']['fetch_trace']['reason'] = 'Original interpreter performs look-ahead reads; internal histories need not match'
    if inputs != {p.name: sha256(p) for p in capture.glob('ge-job-*')}:
        raise ValueError('Capture changed during comparison')
    receipt['status'] = 'matched' if receipt['contract_pass'] else ('mismatch' if result.returncode == 0 else 'reference_error')
    (output / 'receipt.json').write_bytes((json.dumps(receipt, indent=2) + '\n').encode())
    print(json.dumps({'status': receipt['status'], 'contract_pass': receipt['contract_pass'], 'comparisons': receipt['comparisons']}))
    return 0 if receipt['contract_pass'] else (result.returncode or 1)

if __name__ == '__main__':
    raise SystemExit(main())
