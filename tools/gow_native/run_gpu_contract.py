#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Run bounded, muted GPU packets and compare their actual output to the reference.

This never starts the game entry point. Driver-owned caches may use their
established locations; generated test data uses the selected F:/G: directory.
"""
from __future__ import annotations

import argparse
import ctypes
import json
from pathlib import Path
import struct
import subprocess
import time

import ge_contract
import gpu_contract


def write_json(path: Path, value: object) -> None:
    path.write_text(json.dumps(value, indent=2) + '\n', encoding='utf-8', newline='\n')


def require_file(item: dict, path_key: str = 'path', hash_key: str = 'sha256') -> Path:
    path = Path(item[path_key]).resolve(strict=True)
    if gpu_contract.digest(path) != item[hash_key]:
        raise ValueError('Frozen input changed: ' + str(path))
    return path


def compare_packet(case: str, reference: dict, observation: dict, raw: bytes) -> dict:
    result = ge_contract.compare_case(case, reference, observation, raw)
    # These are declared implementation differences, not caller-visible pixels,
    # inputs, guards or completion. Keep the original comparison in the receipt.
    backend_values = {'software_only': False, 'gpu_initialized': True,
                      'list_end_flush_jobs': 0}
    allowed = [d for d in result['differences']
               if d['field'] in backend_values and d['observed'] == backend_values[d['field']]]
    differences = [d for d in result['differences'] if d not in allowed]
    expected = {'schema': 'psprecomp.gow.ge-contract-native.v1', 'case': case,
                'dispatch': 'rt_hle', 'hle_nid': '0xAB49E76A', 'hle_library': 'sceGe_user',
                'hle_name': 'sceGeListEnQueue', 'hle_call_count': 1, 'hle_entered': True,
                'backend': 'rt_ge+rt_gesoft+rt_gpu', 'software_only': False,
                'gpu_initialized': True, 'gpu_guard_errors': 0,
                'gpu_draws': 0 if case.startswith('transfer') else 1,
                'gpu_target_texture_draws': 0, 'list_end_flush_jobs': 0}
    for field, value in expected.items():
        if observation.get(field) != value:
            differences.append({'field': field, 'expected': value, 'observed': observation.get(field)})
    return {'matched': not differences, 'eligible_for_contract': result['eligible_for_contract'],
            'differences': differences, 'declared_backend_differences': allowed,
            'unmodified_software_comparison': result}


def compare_rtt(reference: dict, observation: dict, raw: bytes) -> dict:
    spans = {item['name']: require_file(item) for item in reference['raw_spans']}
    expected = spans['destination-after-second-list.bin'].read_bytes()
    source = spans['source-texture-after-cpu-and-second-list.bin'].read_bytes()
    source_words = [f'0x{struct.unpack_from("<I", source, (y * 512 + x) * 4)[0]:08X}'
                    for y in range(8) for x in range(8)]
    differences = []
    if raw != expected:
        first = next((i for i, pair in enumerate(zip(expected, raw)) if pair[0] != pair[1]),
                     min(len(expected), len(raw)))
        differences.append({'field': 'destination_full_span', 'first_difference_offset': first,
                            'expected_size': len(expected), 'observed_size': len(raw),
                            'expected_sha256': gpu_contract.hash_bytes(expected),
                            'observed_sha256': gpu_contract.hash_bytes(raw)})
    checks = {'schema': 'psprecomp.gow.gpu-contract-rtt-partial.v1',
              'case': gpu_contract.RTT_PARTIAL_CASE, 'device_initialized': True,
              'dispatch': 'rt_hle.sceGeListEnQueue', 'renderer': 'rt_gesoft-to-rt_gpu',
              'readback': 'rt_gpu_sync_span', 'ge_transfer_invoked': False,
              'gpu_driver': 'vulkan', 'software_renderer': False,
              'thread_entries': 1, 'hle_calls': 2, 'thread_dormant': True,
              'scheduler_result': 7, 'gpu_draws': 2, 'target_texture_draws': 1,
              'guard_errors': 0, 'source_guards_preserved': True,
              'destination_guards_preserved': True, 'cpu_patch_exact': True,
              'source_gpu_color_pixels_exact': True, 'source_gpu_color_pixels_preserved': 32,
              'target_spans_disjoint': True, 'cpu_write_notified': True,
              'dispatch_and_guard_observations_ok': True, 'source_pixels': source_words}
    checks['destination_words'] = ([f'0x{struct.unpack_from("<I", raw, (y * 512 + x) * 4)[0]:08X}'
                                    for y in range(32) for x in range(32)]
                                   if len(raw) == 1048576 else [])
    for field, value in checks.items():
        if observation.get(field) != value:
            differences.append({'field': field, 'expected': value, 'observed': observation.get(field)})
    results = observation.get('hle_results', [])
    if len(results) != 2 or any(int(value, 16) & 0x80000000 for value in results):
        differences.append({'field': 'hle_results', 'expected': 'two nonnegative list IDs', 'observed': results})
    return {'matched': not differences, 'differences': differences,
            'destination_bytes_compared': len(expected), 'source_words_compared': 64,
            'source_full_spans_compared': False, 'callbacks_qualified': False}


def process_times(process: subprocess.Popen) -> dict:
    class FileTime(ctypes.Structure):
        _fields_ = [('low', ctypes.c_ulong), ('high', ctypes.c_ulong)]
    values = [FileTime() for _ in range(4)]
    get_times = ctypes.windll.kernel32.GetProcessTimes
    get_times.argtypes = [ctypes.c_void_p] + [ctypes.POINTER(FileTime)] * 4
    get_times.restype = ctypes.c_int
    if not get_times(int(process._handle), *[ctypes.byref(value) for value in values]):
        raise OSError('GetProcessTimes failed')
    seconds = lambda value: ((value.high << 32) | value.low) / 1e7
    return {'kernel_seconds': seconds(values[2]), 'user_seconds': seconds(values[3])}


def run(args: argparse.Namespace) -> dict:
    output = args.output.resolve()
    if output.drive.upper() not in {'F:', 'G:'}:
        raise ValueError('Use F:/G: for generated test data')
    build = json.loads(args.build_receipt.read_bytes())
    if build.get('schema') != 'psprecomp.gow.gpu-contract-build.v1' or build.get('status') != 'built-unexecuted':
        raise ValueError('Expected complete GPU packet build receipt')
    executable = require_file(build['build'], 'executable', 'executable_sha256')
    image = require_file(build['runtime_image'])
    for item in build['build']['linked_inputs']:
        require_file(item)
    require_file(build['build'], 'response', 'response_sha256')
    reference_path = require_file(build['reference_receipt'])
    reference = json.loads(reference_path.read_bytes())
    if reference.get('status') != 'passed':
        raise ValueError('Software packet reference did not pass')
    cases = {item['case']: item for item in reference['cases']}
    if len(reference['cases']) != len(cases) or set(cases) != set(gpu_contract.CORPUS):
        raise ValueError('Expected the complete, unique five-case packet reference')
    selected = (*gpu_contract.CORPUS, 'rtt-partial') if args.case == 'all' else (args.case,)
    rtt_reference = None
    if 'rtt-partial' in selected:
        selection = build.get('rtt_selection', {})
        if selection.get('case') != gpu_contract.RTT_PARTIAL_CASE:
            raise ValueError('RTT partial case requires the partial-preserve build')
        rtt_reference = json.loads(require_file(selection['software_reference_receipt']).read_bytes())
        if rtt_reference.get('status') != 'passed' or rtt_reference.get('case') != gpu_contract.RTT_PARTIAL_CASE:
            raise ValueError('Partial-preserve software reference did not pass')
    output.mkdir(parents=True, exist_ok=False)
    results = []
    for case in selected:
        task = output / case
        task.mkdir()
        env = gpu_contract.make_environment(task)
        env.update(SDL_AUDIODRIVER='dummy', SDL_AUDIO_DRIVER='dummy', RT_MUTE='1', RT_VOLUME='0')
        report_path, raw_path = task / 'observation.json', task / 'pixels.bin'
        command = ([str(executable), '--gpu-rtt-contract', str(image)] if case == 'rtt-partial'
                   else [str(executable), '--gpu-ge-contract', str(image), case])
        command += [str(report_path), str(raw_path)]
        started = time.perf_counter()
        process = subprocess.Popen(command, cwd=task, env=env, stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, creationflags=subprocess.CREATE_NO_WINDOW)
        timed_out = False
        try:
            stdout, stderr = process.communicate(timeout=45)
        except subprocess.TimeoutExpired:
            timed_out = True
            process.kill()
            stdout, stderr = process.communicate()
        wall = time.perf_counter() - started
        cpu = process_times(process)
        (task / 'stdout.txt').write_bytes(stdout)
        (task / 'stderr.txt').write_bytes(stderr)
        observation = json.loads(report_path.read_bytes()) if report_path.exists() else None
        comparison = None
        if observation is not None and raw_path.exists():
            comparison = (compare_rtt(rtt_reference, observation, raw_path.read_bytes()) if case == 'rtt-partial'
                          else compare_packet(case, cases[case], observation, raw_path.read_bytes()))
        row = {'case': case, 'command': command, 'exit_code': process.returncode,
               'timed_out': timed_out, 'wall_seconds': wall, 'process_cpu': cpu,
               'comparison': comparison,
               'eligible_for_contract': case != 'transfer',
               'comparison_match': process.returncode == 0 and not timed_out and comparison is not None and comparison['matched'],
               'accepted': case != 'transfer' and process.returncode == 0 and not timed_out and comparison is not None and comparison['matched'],
               'files': {p.name: {'path': str(p), 'size': p.stat().st_size, 'sha256': gpu_contract.digest(p)}
                         for p in task.iterdir() if p.is_file()},
               'environment': {key: env[key] for key in ('TEMP', 'TMP', 'LOCALAPPDATA', 'HOME', 'RT_GE_THREADS', 'SDL_AUDIODRIVER')}}
        write_json(task / 'receipt.json', row)
        results.append(row)
    result = {'schema': 'psprecomp.gpu-packet-comparison.v1',
              'build_receipt': {'path': str(args.build_receipt.resolve()), 'sha256': gpu_contract.digest(args.build_receipt)},
              'runner_sha256': gpu_contract.digest(Path(__file__)),
              'comparison_helper_sha256': gpu_contract.digest(Path(ge_contract.__file__)),
              'environment_helper_sha256': gpu_contract.digest(Path(gpu_contract.__file__)),
              'driver_cache_location': 'owner permits existing C: driver cache; redirection not proven',
              'full_game_playtest': False, 'psp_hardware_used': False,
              'product_performance_qualified': False, 'results': results,
              'all_observations_match': all(row['comparison_match'] for row in results),
              'accepted': any(row['eligible_for_contract'] for row in results) and all(
                  row['accepted'] for row in results if row['eligible_for_contract'])}
    write_json(output / 'receipt.json', result)
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-receipt', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--case', choices=('all', *gpu_contract.CORPUS, 'rtt-partial'), default='all')
    args = parser.parse_args()
    result = run(args)
    print(json.dumps({'accepted': result['accepted'], 'cases': [
        {'case': row['case'], 'accepted': row['accepted'], 'exit_code': row['exit_code'],
         'difference_fields': [d['field'] for d in (row['comparison'] or {}).get('differences', [])]}
        for row in result['results']]}))
    return 0 if result['accepted'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
