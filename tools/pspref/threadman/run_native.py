#!/usr/bin/env python3
"""Compare a reached lightweight-mutex family through a scheduled native thread."""
from __future__ import annotations

import argparse
import importlib.util
import json
import os
from pathlib import Path
import shlex
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'sysmem'))
from run_reference import digest, write


def compare(reference: dict, native: dict) -> list[dict]:
    differences = []

    def check(case, field, expected, observed):
        if expected != observed:
            differences.append({'case': case, 'field': field, 'expected': expected, 'observed': observed})

    check('report', 'reference.status', 'complete', reference.get('status'))
    check('report', 'reference.execution', 'original-firmware-interpreter', reference.get('execution'))
    check('report', 'native.status', 'complete', native.get('status'))
    check('report', 'native.dispatch', 'Runtime.invoke_import', native.get('dispatch'))
    calls = reference.get('calls', [])
    other = native.get('calls', [])
    check('report', 'call_count', len(calls), len(other))
    if not calls:
        check('report', 'nonempty_calls', True, False)
        return differences
    original_thread = calls[0]['result']
    native_thread = other[0]['result'] if other else ''
    check('caller.thread_id', 'positive_native_thread', True,
          bool(native_thread) and 0 < int(native_thread, 16) < 0x80000000)
    for left, right in zip(calls, other):
        case = left['case']
        for field in ('case', 'nid'):
            check(case, field, left[field], right.get(field))
        if case != 'caller.thread_id':
            check(case, 'result', left['result'], right.get('result'))
        for side, call in (('reference', left), ('native', right)):
            check(case, side + '.callee_saved_preserved', True, call.get('callee_saved_preserved'))
            check(case, side + '.continuation', '0x0badf00c', call.get('continuation'))
        check(case, 'reference.interrupt_state_preserved', True, left.get('interrupt_state_preserved'))
        check(case, 'reference.interpreter_witness', True,
              left.get('instructions', 0) > 0 and sum(left.get('pages', {}).values()) == left['instructions'])
    areas = reference.get('workareas', [])
    other_areas = native.get('workareas', [])
    check('report', 'workarea_count', len(areas), len(other_areas))
    check('report', 'nonempty_workareas', True, bool(areas))
    identities = {}
    for left, right in zip(areas, other_areas):
        case = left['case']
        check(case, 'workarea.case', case, right.get('case'))
        check(case, 'workarea.after_call', left['after_call'], right.get('after_call'))
        expected = left['words']
        observed = right.get('words', [])
        check(case, 'workarea.word_count', 8, len(observed))
        for index, (value, actual) in enumerate(zip(expected, observed)):
            if index == 4 and 0 < int(value, 16) < 0x80000000:
                check(case, 'workarea.uid_positive', True, 0 < int(actual, 16) < 0x80000000)
                if value not in identities:
                    identities[value] = actual
                value = identities[value]
            elif index == 1 and value == original_thread:
                value = native_thread
            check(case, 'workarea.word.' + str(index), value, actual)
    return differences


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--family-build', type=Path, required=True)
    parser.add_argument('--reference', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    if output.drive.upper() not in {'F:', 'G:'}:
        parser.error('Use F:/G: output')
    output.mkdir(parents=True, exist_ok=False)
    receipt = json.loads(args.family_build.read_bytes())
    if receipt['schema'] != 'native-kernel-family-build.v1':
        raise ValueError('Unexpected host closure schema')
    for item in receipt['sources'] + receipt['objects']:
        if digest(Path(item['path'])) != item['sha256']:
            raise ValueError('Host closure identity changed: ' + item['path'])
    repo = Path(__file__).resolve().parents[3]
    spec = importlib.util.spec_from_file_location('native_player_builder', repo / 'tools/native_player/build_player.py')
    builder = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(builder)
    os.environ['PSPRECOMP_WSL_SCRATCH'] = str(output / 'scratch')
    reference = json.loads(args.reference.read_bytes())
    if reference['status'] != 'complete' or reference['schema'] != 'psprecomp.lwmutex.reference.v1':
        raise ValueError('Complete original lightweight-mutex fixture required')
    create = reference['calls'][1]
    rows = ['setup ' + create['args'][0] + ' ' + create['args'][1]]
    for call in reference['calls']:
        library = 'ThreadManForUser' if call['nid'] in ('0x293b45b8', '0x19cff145', '0x60107536') else 'Kernel_Library'
        rows.append(' '.join(['call', call['case'], library, call['nid'], f'{len(call["args"]):x}', *call['args']]))
    write(output / 'fixture.txt', '\n'.join(rows) + '\n')
    host = Path(receipt['header']).parent
    overlay = Path(receipt['candidate']) / 'overlay/PSPRecomp'
    source = Path(__file__).with_name('native_dispatcher.cpp')
    snapshot = output / source.name
    write(snapshot, source.read_text(encoding='utf-8'))
    cflags = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--cflags', 'sdl2'], capture=True).stdout)
    libraries = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--libs', 'sdl2'], capture=True).stdout)
    command = ['/usr/bin/c++', '-O2', '-std=c++20', '-Wall', '-Wextra',
               '-I' + builder.wsl_path(host), '-I' + builder.wsl_path(overlay / 'include'), *cflags,
               '-c', builder.wsl_path(snapshot), '-o', builder.wsl_path(output / 'native_dispatcher.o')]
    builder.run_wsl(command)
    objects = [item['path'] for item in receipt['objects']]
    archives = []
    for item in receipt['frozen_inputs']['artifacts']:
        if item['role'] not in ('archive:core', 'archive:at3'):
            continue
        path = Path(receipt['candidate']) / item['path']
        if digest(path) != item['sha256']:
            raise ValueError('Core archive changed')
        archives.append(str(path))
    link = ['/usr/bin/c++', '-pthread', '-o', builder.wsl_path(output / 'native-dispatcher'),
            builder.wsl_path(output / 'native_dispatcher.o'),
            *[builder.wsl_path(Path(path)) for path in objects + archives], '-lEGL', '-lGLESv2', *libraries]
    builder.run_wsl(link)
    results = []
    for name, extra in (('native', []), ('injected-native', ['--inject-unlock-result'])):
        execute = [builder.wsl_path(output / 'native-dispatcher'), builder.wsl_path(output / 'fixture.txt'),
                   builder.wsl_path(output / (name + '.json')), *extra]
        result = builder.run_wsl(execute, env={'SDL_AUDIODRIVER': 'dummy'}, capture=True, check=False)
        write(output / (name + '.stdout'), result.stdout)
        write(output / (name + '.stderr'), result.stderr)
        if result.returncode:
            raise RuntimeError('Native fixture failed; inspect preserved diagnostics')
        native = json.loads((output / (name + '.json')).read_bytes())
        differences = compare(reference, native)
        comparison = {'matched': not differences, 'differences': differences,
                      'reference_sha256': digest(args.reference), 'native_sha256': digest(output / (name + '.json'))}
        write(output / (name + '-comparison.json'), json.dumps(comparison, indent=2) + '\n')
        results.append(comparison)
        print(json.dumps({'run': name, **comparison}), flush=True)
    build_receipt = {'schema': 'psprecomp.lwmutex.native-build.v1', 'family_build_sha256': digest(args.family_build),
                     'source_sha256': digest(snapshot), 'binary_sha256': digest(output / 'native-dispatcher'),
                     'compile_command': command, 'link_command': link, 'results': results}
    write(output / 'receipt.json', json.dumps(build_receipt, indent=2) + '\n')
    if not results[0]['matched'] or not results[1]['differences']:
        raise SystemExit(2)


if __name__ == '__main__':
    main()
