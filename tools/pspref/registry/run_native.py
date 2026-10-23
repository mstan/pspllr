#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare reached Registry handle operations through the actual native Kernel."""
from __future__ import annotations

import argparse
import importlib.util
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'sysmem'))
from run_reference import JAR_SHA256, digest, write


def compare(reference: dict, native: dict) -> list[dict]:
    differences = []

    def check(case, field, expected, actual):
        if expected != actual:
            differences.append({'case': case, 'field': field, 'expected': expected, 'observed': actual})

    check('report', 'reference.status', 'complete', reference.get('status'))
    check('report', 'reference.mode', 'scheduled', reference.get('mode'))
    check('report', 'reference.case', 'handle-lifetime', reference.get('case'))
    check('report', 'reference.execution',
          'original-registry-prx-on-pinned-jpcsp-runtime-thread+exact-hle-import-dependencies',
          reference.get('execution'))
    check('report', 'native.status', 'complete', native.get('status'))
    check('report', 'native.dispatch', 'Runtime.invoke_import', native.get('dispatch'))
    profile = reference.get('caller_profile', 'vsh')
    check('report', 'caller_profile', profile, native.get('caller_profile', 'vsh'))
    if profile == 'vsh-created-worker':
        caller = native.get('caller', {})
        check('report', 'reference.requested_attr', '0x00104000',
              reference.get('scheduled_thread', {}).get('requested_attr'))
        check('report', 'native.requested_attr', '0x00104000', caller.get('requested_attr'))
        check('report', 'native.created_by', 'Runtime.invoke_import', caller.get('created_by'))
        check('report', 'native.sp_in_owned_stack', True, caller.get('sp_in_owned_stack'))
        check('report', 'native.distinct_scheduled_child', True,
              caller.get('uid', -1) > 0 and caller.get('uid') != caller.get('parent_uid'))
        # Attr/K1/GP/SP are recorded private setup; API effects below compare
        # exactly. This is Registry coverage with declared ThreadMan providers.
    planned = reference.get('registry_operations', [])
    calls = [item for item in planned if item.get('executed', True)]
    skipped = [item for item in planned if not item.get('executed', True)]
    others = native.get('operations', [])
    check('report', 'nonempty_operations', True, bool(calls))
    check('report', 'profile_invoked_count', 14, len(calls))
    check('report', 'profile_skipped_cases', ['original.sceRegCloseRegistry.invalid_mode_value_after_success'],
          [item.get('case') for item in skipped])
    for item in skipped:
        check(item['case'], 'skipped.complete', True, item.get('complete'))
    check('report', 'operation_count', len(calls), len(others))
    for left, right in zip(calls, others):
        case = left['case']
        for field in ('case', 'library', 'nid', 'args', 'result'):
            check(case, field, left[field], right.get(field))
        check(case, 'reference.complete', True, left.get('complete'))
        guards = left['guards']
        other_guards = right.get('guards', {})
        for field in ('window_address', 'window_length', 'before_hex', 'after_hex'):
            check(case, 'guards.' + field, guards[field], other_guards.get(field))
        for side, call in (('reference', left), ('native', right)):
            check(case, side + '.callee_saved_preserved', True,
                  call.get('witness', {}).get('callee_saved_preserved'))
        witness = left['witness']
        check(case, 'reference.instruction_witness', True, witness.get('instruction_count', 0) > 0)
        check(case, 'reference.same_cpu_object', True, witness.get('same_cpu_object'))
        check(case, 'reference.stack_preserved', witness['entry_sp'], witness.get('return_sp'))
        check(case, 'reference.gp_preserved', witness['entry_gp'], witness.get('return_gp'))
        check(case, 'reference.continuation', witness['continuation_pc'], witness.get('actual_resume_pc'))
        check(case, 'native.k1_preserved', True, right.get('witness', {}).get('k1_preserved'))
        check(case, 'native.continuation', '0x0badf00c', right.get('witness', {}).get('continuation'))
    return differences


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--family-build', type=Path, required=True)
    parser.add_argument('--reference', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--worker-caller', action='store_true',
                        help='compare the separately selected naturally created worker caller')
    args = parser.parse_args()
    output = args.output.resolve()
    if output.drive.upper() not in {'F:', 'G:'}:
        parser.error('Use F:/G: output')
    output.mkdir(parents=True, exist_ok=False)
    for key, relative in {'TEMP': 'tmp', 'TMP': 'tmp', 'LOCALAPPDATA': 'localappdata',
                          'APPDATA': 'appdata', 'USERPROFILE': 'home'}.items():
        target = output / relative
        target.mkdir(exist_ok=True)
        os.environ[key] = str(target)
    receipt = json.loads(args.family_build.read_bytes())
    if receipt['schema'] != 'native-kernel-family-build.v1':
        raise ValueError('Unexpected host closure schema')
    if 'registry-handle-candidate-v1' not in receipt.get('capabilities', []):
        raise ValueError('Select a host closure built with --registry-family')
    if args.worker_caller and 'registry-worker-caller-candidate-v1' not in receipt.get('capabilities', []):
        raise ValueError('Worker comparison requires --registry-worker-caller host closure')
    for item in receipt['sources'] + receipt['objects'] + receipt.get('licenses', []):
        if digest(Path(item['path'])) != item['sha256']:
            raise ValueError('Host closure identity changed: ' + item['path'])
    reference = json.loads(args.reference.read_bytes())
    reference_receipt = json.loads(args.reference.with_name('receipt.json').read_bytes())
    if (reference_receipt.get('reference_sha256') != digest(args.reference)
            or reference_receipt.get('base_jar_sha256') != JAR_SHA256
            or reference_receipt.get('registry_prx_sha256') !=
            'ac77f98393154b248e93f713b52d2bdfec4900f88856c72336bdf5a0257e74ff'
            or reference_receipt.get('exit_code') != 0):
        raise ValueError('Original Registry report/receipt identity mismatch')
    if (reference.get('schema') != 'psprecomp.registry.subsystem-reference.v1'
            or reference.get('status') != 'complete' or reference.get('case') != 'handle-lifetime'
            or not reference.get('registry_operations')):
        raise ValueError('Complete original Registry handle fixture required')
    expected_profile = 'vsh-created-worker' if args.worker_caller else 'vsh'
    if reference.get('caller_profile', 'vsh') != expected_profile:
        raise ValueError('Original/native caller-profile selection differs')
    rows = []
    for call in reference['registry_operations']:
        if not call.get('executed', True):
            continue
        if not re.fullmatch(r'[A-Za-z0-9_.-]+', call['case']) or call['library'] != 'sceReg':
            raise ValueError('Unexpected authored Registry fixture case/library')
        if call['nid'] not in ('0x92e41280', '0xfa8a5739') or len(call['args']) > 4:
            raise ValueError('Unexpected Registry operation')
        guards = call['guards']
        if not isinstance(guards, dict):
            raise ValueError('Every Registry operation requires an original caller-window witness')
        if len(bytes.fromhex(guards['before_hex'])) != guards['window_length']:
            raise ValueError('Invalid Registry guarded window')
        rows.append('window ' + guards['window_address'] + ' ' + guards['before_hex'])
        rows.append(' '.join(['call', call['case'], call['nid'], f'{len(call["args"]):x}', *call['args']]))
    write(output / 'fixture.txt', '\n'.join(rows) + '\n')

    # Copy only the two owned Registry inputs; never mount their source writable.
    flash1_source = args.reference.parent / 'work/flash1'
    flash1 = output / 'flash1'
    identities = []
    reference_files = {Path(item['path']).as_posix(): item['sha256']
                       for item in reference_receipt['flash1_files']}
    for relative in ('registry/system.dreg', 'registry/system.ireg'):
        original = flash1_source / relative
        if reference_files.get(relative) != digest(original):
            raise ValueError('Registry input differs from the original execution: ' + relative)
        staged = flash1 / relative
        staged.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(original, staged)
        if digest(original) != digest(staged):
            raise ValueError('Private Registry copy changed')
        identities.append({'relative': relative, 'source': str(original), 'sha256': digest(original)})
    repo = Path(__file__).resolve().parents[3]
    spec = importlib.util.spec_from_file_location('registry_native_player_builder', repo / 'tools/native_player/build_player.py')
    builder = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(builder)
    os.environ['PSPRECOMP_WSL_SCRATCH'] = str(output / 'scratch')
    host = Path(receipt['header']).parent
    overlay = Path(receipt['candidate']) / 'overlay/PSPRecomp'
    source = Path(__file__).with_name('native_dispatcher.cpp')
    snapshot = output / source.name
    write(snapshot, source.read_text(encoding='utf-8'))
    cflags = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--cflags', 'sdl2'], capture=True).stdout)
    libraries = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--libs', 'sdl2'], capture=True).stdout)
    compile_command = ['/usr/bin/c++', '-O2', '-std=c++20', '-Wall', '-Wextra',
                       '-I' + builder.wsl_path(host), '-I' + builder.wsl_path(overlay / 'include'), *cflags,
                       '-c', builder.wsl_path(snapshot), '-o', builder.wsl_path(output / 'native_dispatcher.o')]
    if args.worker_caller:
        compile_command.insert(1, '-DPSPRECOMP_REGISTRY_WORKER_CALLER=1')
    builder.run_wsl(compile_command)
    objects = [item['path'] for item in receipt['objects']]
    archives = []
    for item in receipt['frozen_inputs']['artifacts']:
        if item['role'] not in ('archive:core', 'archive:at3'):
            continue
        path = Path(receipt['candidate']) / item['path']
        if digest(path) != item['sha256']:
            raise ValueError('Core archive identity changed')
        archives.append(str(path))
    binary = output / 'native-dispatcher'
    link_command = ['/usr/bin/c++', '-pthread', '-o', builder.wsl_path(binary),
                    builder.wsl_path(output / 'native_dispatcher.o'),
                    *[builder.wsl_path(Path(path)) for path in objects + archives], '-lEGL', '-lGLESv2', *libraries]
    builder.run_wsl(link_command)
    results = []
    for name, extra in (('native', []), ('wrong-close', ['--inject-close-result']),
                        ('wrong-output', ['--inject-open-output'])):
        execute = [builder.wsl_path(binary), builder.wsl_path(output / 'fixture.txt'),
                   builder.wsl_path(output / (name + '.json')), builder.wsl_path(flash1), *extra]
        result = builder.run_wsl(execute, env={'SDL_AUDIODRIVER': 'dummy', 'RT_GE_GPU': '0',
                                             'RT_GE_THREADS': '2'}, capture=True, check=False)
        write(output / (name + '.stdout'), result.stdout)
        write(output / (name + '.stderr'), result.stderr)
        if result.returncode:
            raise RuntimeError('Native Registry fixture failed; inspect preserved diagnostics')
        native = json.loads((output / (name + '.json')).read_bytes())
        differences = compare(reference, native)
        comparison = {'matched': not differences, 'differences': differences,
                      'reference_sha256': digest(args.reference), 'native_sha256': digest(output / (name + '.json'))}
        write(output / (name + '-comparison.json'), json.dumps(comparison, indent=2) + '\n')
        results.append(comparison)
        print(json.dumps({'run': name, 'matched': not differences, 'difference_count': len(differences)}), flush=True)
    for item in identities:
        item['source_unchanged'] = digest(Path(item['source'])) == item['sha256']
        item['staged_after_sha256'] = digest(flash1 / item['relative'])
    build_receipt = {'schema': 'psprecomp.registry.native-build.v1',
                     'caller_profile': expected_profile,
                     'family_build': str(args.family_build.resolve()),
                     'family_build_sha256': digest(args.family_build), 'source_sha256': digest(snapshot),
                     'reference_receipt_sha256': digest(args.reference.with_name('receipt.json')),
                     'runner_sha256': digest(Path(__file__)), 'binary_sha256': digest(binary),
                     'compile_command': compile_command, 'link_command': link_command,
                     'flash1_files': identities, 'results': results}
    write(output / 'receipt.json', json.dumps(build_receipt, indent=2) + '\n')
    if (results[0]['differences'] or not results[1]['differences'] or not results[2]['differences']
            or not all(item['source_unchanged'] for item in identities)):
        raise SystemExit(2)


if __name__ == '__main__':
    main()
