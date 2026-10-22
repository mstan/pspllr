#!/usr/bin/env python3
"""Compare reached profile calls on the same Kernel selected by the VSH consumer."""
from __future__ import annotations
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shlex
import shutil


def digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def compare(reference: dict, native: dict) -> list[dict]:
    differences = []
    def check(case, field, expected, observed):
        if expected != observed:
            differences.append(dict(case=case, field=field, expected=expected, observed=observed))
    calls = [call for call in reference.get('calls', [])
             if call['case'].startswith('vsh.') or call['case'] == 'profile.total_mem_size']
    check('report', 'reference.status', 'complete', reference.get('status'))
    check('report', 'execution', 'original-firmware-interpreter', reference.get('execution'))
    check('report', 'native.status', 'complete', native.get('status'))
    check('report', 'dispatch', 'Runtime.invoke_import', native.get('dispatch'))
    check('report', 'expected_call_count', 6, len(calls))
    check('report', 'call_count', len(calls), len(native.get('calls', [])))
    for left, right in zip(calls, native.get('calls', [])):
        for field in ('case', 'nid', 'result'):
            check(left['case'], field, left[field], right.get(field))
        check(left['case'], 'interpreter_witness', True,
              left.get('instructions', 0) > 0 and sum(left.get('pages', {}).values()) == left['instructions'])
        check(left['case'], 'reference.interrupt_state_preserved', True, left.get('interrupt_state_preserved'))
        for side, item in (('reference', left), ('native', right)):
            check(left['case'], side + '.continuation', '0x0badf00c', item.get('continuation'))
            check(left['case'], side + '.callee_saved_preserved', True, item.get('callee_saved_preserved'))
    return differences


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--family-build', type=Path, required=True)
    parser.add_argument('--reference', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    if output.drive.upper() not in {'F:', 'G:'}:
        parser.error('Use F:/G: output')
    output.mkdir(parents=True, exist_ok=False)
    family = json.loads(args.family_build.read_bytes())
    if family['schema'] != 'native-kernel-family-build.v1':
        raise ValueError('Invalid native Kernel family schema')
    for item in family['sources'] + family['objects']:
        if digest(Path(item['path'])) != item['sha256']:
            raise ValueError('Selected Kernel closure changed')
    reference = json.loads(args.reference.read_bytes())
    calls = [call for call in reference.get('calls', [])
             if call['case'].startswith('vsh.') or call['case'] == 'profile.total_mem_size']
    if reference.get('status') != 'complete' or len(calls) != 6:
        raise ValueError('Complete six-call original VSH profile required')
    rows = []
    for call in calls:
        library = 'ThreadManForKernel' if call['case'] == 'vsh.caller_user_level' else \
                  'sceVshBridge' if call['case'] == 'vsh.get_model' else 'SysMemUserForUser'
        rows.append(' '.join([call['case'], library, call['nid'], f'{len(call["args"]):x}', *call['args']]))
    (output / 'fixture.txt').write_text('\n'.join(rows) + '\n', encoding='utf-8', newline='\n')
    repo = Path(__file__).resolve().parents[2]
    spec = importlib.util.spec_from_file_location('player_builder', repo / 'tools/native_player/build_player.py')
    builder = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(builder)
    os.environ['PSPRECOMP_WSL_SCRATCH'] = str(output / 'scratch')
    for name in ('profile_contract.cpp', 'profile.hpp'):
        shutil.copyfile(Path(__file__).with_name(name), output / name)
    overlay = Path(family['candidate']) / 'overlay/PSPRecomp'
    host = Path(family['header']).parent
    cflags = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--cflags', 'sdl2'], capture=True).stdout)
    libraries = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--libs', 'sdl2'], capture=True).stdout)
    compile = ['/usr/bin/c++', '-O2', '-std=c++20', '-Wall', '-Wextra', '-I' + builder.wsl_path(host),
               '-I' + builder.wsl_path(overlay / 'include'), *cflags, '-c', builder.wsl_path(output / 'profile_contract.cpp'),
               '-o', builder.wsl_path(output / 'profile_contract.o')]
    builder.run_wsl(compile)
    archives = []
    for item in family['frozen_inputs']['artifacts']:
        if item['role'] not in ('archive:core', 'archive:at3'):
            continue
        path = Path(family['candidate']) / item['path']
        if digest(path) != item['sha256']:
            raise ValueError('Frozen core changed')
        archives.append(path)
    link = ['/usr/bin/c++', '-pthread', '-o', builder.wsl_path(output / 'profile-contract'),
            builder.wsl_path(output / 'profile_contract.o'),
            *[builder.wsl_path(Path(item['path'])) for item in family['objects']],
            *map(builder.wsl_path, archives), '-lEGL', '-lGLESv2', *libraries]
    builder.run_wsl(link)
    observed = []
    for name, flags in (('native', []), ('injected', ['--inject-model-mismatch'])):
        command = [builder.wsl_path(output / 'profile-contract'), builder.wsl_path(output / 'fixture.txt'),
                   builder.wsl_path(output / (name + '.json')), *flags]
        builder.run_wsl(command, env={'SDL_AUDIODRIVER': 'dummy'}, capture=True)
        path = output / (name + '.json')
        differences = compare(reference, json.loads(path.read_bytes()))
        result = {'schema': 'psprecomp.vsh-profile.comparison.v1', 'matched': not differences,
                  'reference_sha256': digest(args.reference), 'native_sha256': digest(path), 'differences': differences}
        (output / (name + '-comparison.json')).write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8', newline='\n')
        observed.append(bool(differences))
    receipt = {'schema': 'psprecomp.vsh-profile.contract-build.v1', 'family_sha256': digest(args.family_build),
               'reference_sha256': digest(args.reference), 'binary_sha256': digest(output / 'profile-contract'),
               'sources': {name: digest(output / name) for name in ('profile.hpp', 'profile_contract.cpp')},
               'compile_command': compile, 'link_command': link, 'linux_environment': builder.wsl_environment(),
               'positive_match': not observed[0], 'negative_rejected': observed[1]}
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8', newline='\n')
    if observed != [False, True]:
        raise SystemExit('VSH profile qualification failed; see preserved comparison')
    print(json.dumps({'positive_match': True, 'negative_rejected': True}))


if __name__ == '__main__':
    main()
