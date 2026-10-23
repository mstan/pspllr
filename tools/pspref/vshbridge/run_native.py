#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build and compare the actual native sceVshBridge registration dispatcher.

The run is limited to the three completed, pinned DB7C3D5A original traces.
The executable uses the frozen native Kernel scheduler and Runtime.invoke_import;
it does not initialize a graphics device or execute a game.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shlex
import shutil
import sys

sys.dont_write_bytecode = True

FAMILY_SHA256 = '59579bde7fc83628bec786bf992d324ed909217bebd52443c5903dcd4f3d3c2b'
FAMILY_HEADER_SHA256 = '2440a73def0c1df2112ebf082c80a3291bac3d4f12f98f09840c320ad643a815'
REFERENCE_REVISION = 'cd20cf312b358b4260f26f6754f9c62926c70ba6'
REFERENCE_RTC_HELPER_SHA256 = '95c877fcd0456916a6214521b98fb430f3dffa86e88e730456e3ef8f3cdac798'
REFERENCE_BUILD_HELPER_SHA256 = '131efabcc239ce0376453c5840625c9dc32c0ba343a443e02749a9eb408f80a7'
REFERENCE_COMPILED_FIXTURE_SHA256 = 'eca1971dc13e4961a983b24bdd5d37b87f9c015b0bab5039aa6d92790e42e240'
REFERENCE_JAR_SHA256 = '7df37ee1276cb07171960a0450f295137e566182c34926f93c978749e2121270'
REFERENCE_PRX_SHA256 = '19e0b1c563adf1a691065c9643bcd533f834eba11c140dadf168610268c03788'
REFERENCE_TEMPLATE_SHA256 = '4a5eb2ed0349f4ada2f9257628b37673092a1af383b21ef44dcec1b453a787a9'
REFERENCE_SCHEMA = 'psprecomp.vshbridge.original-export-reference.v1'
RECEIPT_SCHEMA = 'psprecomp.vshbridge.original-export-reference-receipt.v1'
NATIVE_SCHEMA = 'psprecomp.vshbridge.registration.native.v1'
DISPATCH_EXPORT = 'original.sceVshBridge.DB7C3D5A.'
TRACE_CASES = (
    ('original.sceVshBridge.DB7C3D5A.slot1_callback_0x122', 40, 0x00000000),
    ('original.sceVshBridge.DB7C3D5A.invalid_slot4_callback_0x124', 22, 0x80000102),
    ('original.sceVshBridge.DB7C3D5A.occupied_slot1_callback_0x123', 38, 0x80000020),
)
EXPECTED_ARGS = (
    (0x00000001, 0x00000122, 0xDEADBEEF, 0xDEADBEEF),
    (0x00000004, 0x00000124, 0xDEADBEEF, 0xDEADBEEF),
    (0x00000001, 0x00000123, 0xDEADBEEF, 0xDEADBEEF),
)


def digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def write_json(path: Path, value: object) -> None:
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + '\n',
                    encoding='utf-8', newline='\n')


def prepare_environment(output: Path) -> None:
    directories = {
        'TEMP': 'tmp', 'TMP': 'tmp', 'APPDATA': 'appdata', 'LOCALAPPDATA': 'localappdata',
        'HOME': 'home', 'USERPROFILE': 'home', 'XDG_CACHE_HOME': 'xdg-cache',
        'XDG_CONFIG_HOME': 'xdg-config', 'XDG_DATA_HOME': 'xdg-data',
        'XDG_STATE_HOME': 'xdg-state',
    }
    for key, child in directories.items():
        path = output / child
        path.mkdir(parents=True, exist_ok=True)
        os.environ[key] = str(path)
    os.environ['PSPRECOMP_WSL_SCRATCH'] = str(output / 'wsl-scratch')


def validate_reference(reference_path: Path, receipt_path: Path,
                       bridge_runner_path: Path) -> tuple[dict, dict, list[dict]]:
    reference = json.loads(reference_path.read_bytes())
    receipt = json.loads(receipt_path.read_bytes())
    if reference.get('schema') != REFERENCE_SCHEMA or reference.get('status') != 'complete':
        raise ValueError('Expected the completed pinned original-export report')
    if reference.get('mode') != 'scheduled' or reference.get('caller_profile') != 'vsh-created-worker':
        raise ValueError('Reference is outside the scheduled VSH-created worker profile')
    if receipt.get('schema') != RECEIPT_SCHEMA or receipt.get('status') != 'complete':
        raise ValueError('Expected the completed original-export receipt')
    pinned = {
        'source_revision': REFERENCE_REVISION,
        'rtc_runner_sha256': REFERENCE_RTC_HELPER_SHA256,
        'build_helper_sha256': REFERENCE_BUILD_HELPER_SHA256,
        'compiled_fixture_sha256': REFERENCE_COMPILED_FIXTURE_SHA256,
        'generated_fixture_sha256': REFERENCE_COMPILED_FIXTURE_SHA256,
        'base_jar_sha256': REFERENCE_JAR_SHA256,
        'staged_prx_sha256': REFERENCE_PRX_SHA256,
        'template_sha256': REFERENCE_TEMPLATE_SHA256,
    }
    for key, expected in pinned.items():
        if receipt.get(key) != expected:
            raise ValueError(f'Original reference receipt pin differs: {key}')
    if receipt.get('runner_sha256') != digest(bridge_runner_path):
        raise ValueError('Original bridge reference receipt does not bind the current frozen wrapper')
    if receipt.get('reference_sha256') != digest(reference_path):
        raise ValueError('Original reference bytes do not match the frozen receipt')
    if receipt.get('reference_status') != 'complete' or receipt.get('caller_profile') != 'vsh-created-worker':
        raise ValueError('Original reference receipt does not attest the selected completed profile')
    module = reference.get('module', {})
    if module.get('name') != 'sceVshBridge_Driver' or module.get('text_start') != '0x08000100':
        raise ValueError('Unexpected original VSH bridge module identity')
    if not any(item.get('library') == 'sceVshBridge' and item.get('nid') == '0xdb7c3d5a'
               and item.get('address') == '0x08000f30' for item in reference.get('original_exports', [])):
        raise ValueError('Pinned original DB7C3D5A export identity is missing')

    traces = reference.get('original_export_traces', [])
    if len(traces) != len(TRACE_CASES):
        raise ValueError('Expected exactly three original DB7C3D5A traces')
    witnesses = [item for item in reference.get('bridge_calls', [])
                 if item.get('case') in ('vshbridge_call_entry', 'vshbridge_call_return')]
    if len(witnesses) != 2 * len(traces):
        raise ValueError('Expected one original entry/return witness pair per trace')

    def words(value: object) -> list[str]:
        if (not isinstance(value, list) or len(value) != 4
                or any(not isinstance(word, str) or len(word) != 10
                       or not word.startswith('0x') for word in value)):
            raise ValueError('Original bridge table witness must contain four u32 words')
        return [f'0x{int(word, 16):08x}' for word in value]

    validated = []
    for index, (trace, (name, instruction_count, result), expected_args) in enumerate(
            zip(traces, TRACE_CASES, EXPECTED_ARGS)):
        if trace.get('export') != name or trace.get('instruction_count') != instruction_count:
            raise ValueError('Original bridge trace names/order/counts differ from the frozen batch')
        if trace.get('trace_truncated') or len(trace.get('instructions', [])) != instruction_count:
            raise ValueError('Original bridge trace is truncated or incomplete')
        first, last = trace['instructions'][0], trace['instructions'][-1]
        actual_args = tuple(int(first[f'a{i}'], 16) for i in range(4))
        if actual_args != expected_args or int(last['v0'], 16) != result:
            raise ValueError('Original bridge trace arguments or final return differ from the witnessed cases')
        entry, returned = witnesses[2 * index:2 * index + 2]
        if (entry.get('case') != 'vshbridge_call_entry'
                or returned.get('case') != 'vshbridge_call_return'
                or entry.get('label') != name or returned.get('label') != name):
            raise ValueError('Original bridge entry/return witness order or labels differ')
        for item in (entry, returned):
            if (item.get('slot') != f'0x{actual_args[0]:08x}'
                    or item.get('callback_id') != f'0x{actual_args[1]:08x}'):
                raise ValueError('Original bridge witness arguments differ from the instruction trace')
        if returned.get('result') != last['v0']:
            raise ValueError('Original bridge return witness differs from the instruction trace')
        abi_flags = ('same_cpu_object', 'same_thread_uid', 'sp_preserved', 'gp_preserved',
                     'k1_preserved', 'ra_continuation_matched', 'callee_saved_preserved')
        if any(returned.get(flag) is not True for flag in abi_flags):
            raise ValueError('Original bridge caller preservation witness failed')
        before, after = words(entry.get('table_before')), words(returned.get('table_after'))
        if validated and before != validated[-1]['table_after']:
            raise ValueError('Original bridge table witnesses are discontinuous')
        if entry.get('thread_uid') != returned.get('current_thread_uid'):
            raise ValueError('Original bridge caller UID changed across the call')
        for register in ('sp', 'gp', 'k1'):
            if entry.get(register + '_before') != returned.get('cpu_after', {}).get(register):
                raise ValueError('Original bridge raw ABI witness differs: ' + register)
        if (entry.get('callee_saved_before') != returned.get('callee_saved_after')
                or returned.get('continuation_expected') != returned.get('continuation_actual_ra')
                or returned.get('cpu_after', {}).get('ra') != returned.get('continuation_actual_ra')):
            raise ValueError('Original bridge raw saved-register/continuation witness differs')
        validated.append({'case': name, 'instruction_count': instruction_count,
                          'args': [f'0x{value:08x}' for value in actual_args],
                          'result': returned['result'],
                          'table_before': before, 'table_after': after,
                          'abi_witnesses': {flag: returned[flag] for flag in abi_flags}})
    return reference, receipt, validated


def validate_family(family_path: Path) -> tuple[dict, Path, Path, list[Path]]:
    family = json.loads(family_path.read_bytes())
    if family.get('schema') != 'native-kernel-family-build.v1' or digest(family_path) != FAMILY_SHA256:
        raise ValueError('Expected the exact frozen RTC-rooted native Kernel family receipt')
    header = Path(family['header'])
    if digest(header) != FAMILY_HEADER_SHA256:
        raise ValueError('Frozen native Kernel family header identity changed')
    for item in family['sources'] + family['objects']:
        path = Path(item['path'])
        if not path.is_file() or digest(path) != item['sha256']:
            raise ValueError('Frozen native Kernel source/object changed: ' + str(path))
    candidate = Path(family['candidate'])
    archives = []
    for item in family.get('frozen_inputs', {}).get('artifacts', []):
        if item.get('role') not in ('archive:core', 'archive:at3'):
            continue
        archive = candidate / item['path']
        if not archive.is_file() or digest(archive) != item['sha256']:
            raise ValueError('Frozen native Kernel archive changed: ' + str(archive))
        archives.append(archive)
    if {p.name for p in archives} != {'libpsprecomp_core.a', 'libpspweb_at3.a'}:
        raise ValueError('Frozen core/AT3 link closure is incomplete')
    if len(family['objects']) != 20:
        raise ValueError('Expected the frozen 20-object RTC Kernel closure')
    overlay = candidate / 'overlay/PSPRecomp'
    include = overlay / 'include'
    for relative in ('psprecomp/runtime.hpp', 'psprecomp/allegrex_context.hpp'):
        if not (include / relative).is_file():
            raise ValueError('Frozen runtime interface is missing: ' + relative)
    return family, header.parent, include, archives


def compare(reference_calls: list[dict], native: dict) -> list[dict]:
    differences: list[dict] = []

    def check(case: str, field: str, expected: object, observed: object) -> None:
        if expected != observed:
            differences.append({'case': case, 'field': field,
                                'expected': expected, 'observed': observed})

    check('report', 'schema', NATIVE_SCHEMA, native.get('schema'))
    check('report', 'status', 'complete', native.get('status'))
    check('report', 'dispatch', 'Runtime.invoke_import', native.get('dispatch'))
    check('report', 'call_count', 3, len(native.get('calls', [])))
    thread = native.get('thread', {})
    parent_uid = thread.get('parent_uid')
    child_uid = thread.get('created_uid')
    check('thread', 'parent_uid_positive', True, isinstance(parent_uid, int) and parent_uid > 0)
    check('thread', 'created_uid_positive', True, isinstance(child_uid, int) and child_uid > 0)
    check('thread', 'parent_child_uid_distinct', True, parent_uid != child_uid)
    check('thread', 'worker_get_thread_id', child_uid, thread.get('worker_get_thread_id'))
    check('thread', 'worker_user_level', 8, thread.get('worker_user_level'))
    check('thread', 'worker_attr_request', '0x00104000', thread.get('worker_attr_request'))
    check('thread', 'worker_attr_observed', '0x00104000', thread.get('worker_attr_observed'))
    check('thread', 'worker_stack_owned', True, thread.get('worker_stack_owned'))
    check('thread', 'parent_stack_owned', True, thread.get('parent_stack_owned'))
    check('thread', 'start_thread_preempted', True, thread.get('start_thread_preempted'))
    check('thread', 'worker_exit_resumed_parent', True, thread.get('worker_exit_resumed_parent'))
    check('thread', 'parent_resume_get_thread_id', parent_uid,
          thread.get('parent_resume_get_thread_id'))
    check('thread', 'parent_gp_restored', True, thread.get('parent_gp_restored'))
    check('thread', 'parent_sp_restored', True, thread.get('parent_sp_restored'))
    check('thread', 'parent_gp', '0x08f01000', thread.get('parent_gp'))
    check('thread', 'worker_gp_inherited', thread.get('parent_gp'), thread.get('worker_gp'))

    for expected, observed in zip(reference_calls, native.get('calls', [])):
        case = expected['case']
        args = expected['args']
        check(case, 'case', case, observed.get('case'))
        check(case, 'args', args, observed.get('args'))
        check(case, 'slot', args[0], observed.get('slot'))
        check(case, 'callback_id', args[1], observed.get('callback_id'))
        check(case, 'result', expected['result'], observed.get('result'))
        check(case, 'caller_uid', child_uid, observed.get('caller_uid'))
        check(case, 'user_level', 8, observed.get('user_level'))
        check(case, 'continuation', '0x0badf00c', observed.get('continuation'))
        check(case, 'context_preserved', True, observed.get('context_preserved'))
        check(case, 'callee_saved_preserved', True, observed.get('callee_saved_preserved'))
        check(case, 'table_before', expected['table_before'], observed.get('table_before'))
        check(case, 'table_after', expected['table_after'], observed.get('table_after'))
        abi_before, abi_after = observed.get('abi_before', {}), observed.get('abi_after', {})
        for index, label in enumerate(('a0', 'a1', 'a2', 'a3')):
            check(case, 'abi_before.' + label, args[index], abi_before.get(label))
            check(case, 'abi_after.' + label, args[index], abi_after.get(label))
        for label in ('gp', 'k1', 'sp', 'fp', 'ra'):
            check(case, 'abi_after_preserves.' + label, abi_before.get(label), abi_after.get(label))
        check(case, 'abi_before.pc', '0x08f00300', abi_before.get('pc'))
        check(case, 'abi_after.pc', '0x0badf00c', abi_after.get('pc'))
        check(case, 'stack_alignment', True,
              isinstance(abi_before.get('sp'), str) and int(abi_before['sp'], 16) % 16 == 0)
    check('report', 'final_table', reference_calls[-1]['table_after'],
          native.get('final_table'))
    return differences


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--family-build', type=Path, required=True)
    parser.add_argument('--reference', type=Path, required=True)
    parser.add_argument('--reference-receipt', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    args.output = args.output.resolve()
    if args.output.drive.upper() != 'G:' or args.output.exists():
        parser.error('--output must be a fresh directory on G:')
    return args


def main() -> int:
    args = parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    prepare_environment(args.output)
    repo = Path(__file__).resolve().parents[3]
    builder_spec = importlib.util.spec_from_file_location(
        'native_player_builder', repo / 'tools/native_player/build_player.py')
    if builder_spec is None or builder_spec.loader is None:
        raise RuntimeError('Could not load the existing G-only WSL build helper')
    builder = importlib.util.module_from_spec(builder_spec)
    builder_spec.loader.exec_module(builder)

    reference_runner = repo / 'tools/pspref/vshbridge/run_reference.py'
    reference, reference_receipt, reference_calls = validate_reference(
        args.reference, args.reference_receipt, reference_runner)
    family, host, overlay_include, archives = validate_family(args.family_build)
    source_dir = Path(__file__).resolve().parent
    profile_dir = repo / 'tools/native_vsh'
    source = source_dir / 'native_fixture.cpp'
    profile = profile_dir / 'profile.hpp'
    adapter = profile_dir / 'bridge_registration.hpp'
    source_snapshot = args.output / 'source-inputs'
    source_snapshot.mkdir()
    staged = {
        'native_fixture.cpp': source,
        'profile.hpp': profile,
        'bridge_registration.hpp': adapter,
    }
    source_hashes = {name: digest(path) for name, path in staged.items()}
    for name, path in staged.items():
        shutil.copyfile(path, source_snapshot / name)
        if digest(source_snapshot / name) != source_hashes[name]:
            raise ValueError('Native fixture source staging changed bytes: ' + name)
    input_file = args.output / 'reference-fixture.txt'
    input_file.write_text(''.join(
        f"{call['case']} " + ' '.join(value[2:] for value in call['args']) + '\n'
        for call in reference_calls), encoding='utf-8', newline='\n')

    cflags = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--cflags', 'sdl2'], capture=True).stdout)
    libraries = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--libs', 'sdl2'], capture=True).stdout)
    include_flags = ['-I' + builder.wsl_path(host), '-I' + builder.wsl_path(overlay_include),
                     '-I' + builder.wsl_path(source_snapshot)]
    common = ['/usr/bin/c++', '-O2', '-std=c++20', '-Wall', '-Wextra', *include_flags, *cflags]
    compile_records = []
    link_records = []
    run_records = []
    variants = (
        ('positive', None),
        ('wrong-return', 'PSPRECOMP_BRIDGE_INJECT_WRONG_RETURN=1'),
        ('omitted-store', 'PSPRECOMP_BRIDGE_INJECT_OMITTED_STORE=1'),
    )
    for name, injected_define in variants:
        variant = args.output / name
        variant.mkdir()
        obj = variant / 'native_fixture.o'
        binary = variant / 'native-fixture'
        report_path = variant / 'report.json'
        command = [*common, '-DPSPRECOMP_VSH_BRIDGE_REGISTRATION_PROFILE=1']
        if injected_define:
            command.append('-D' + injected_define)
        command += ['-c', builder.wsl_path(source_snapshot / 'native_fixture.cpp'),
                    '-o', builder.wsl_path(obj)]
        compiled = builder.run_wsl(command, capture=True, check=False)
        (variant / 'compile.stderr').write_text(compiled.stderr, encoding='utf-8', newline='\n')
        compile_records.append({'variant': name, 'command': command, 'exit_code': compiled.returncode,
                               'object_sha256': digest(obj) if obj.is_file() else None})
        if compiled.returncode != 0:
            raise RuntimeError('Native bridge fixture compile failed: ' + name)
        objects = [Path(item['path']) for item in family['objects']]
        link = ['/usr/bin/c++', '-pthread', '-o', builder.wsl_path(binary),
                builder.wsl_path(obj), *[builder.wsl_path(path) for path in objects],
                *[builder.wsl_path(path) for path in archives], '-lEGL', '-lGLESv2', *libraries]
        linked = builder.run_wsl(link, capture=True, check=False)
        (variant / 'link.stderr').write_text(linked.stderr, encoding='utf-8', newline='\n')
        link_records.append({'variant': name, 'command': link, 'exit_code': linked.returncode,
                             'binary_sha256': digest(binary) if binary.is_file() else None})
        if linked.returncode != 0:
            raise RuntimeError('Native bridge fixture link failed: ' + name)
        execute = [builder.wsl_path(binary), builder.wsl_path(input_file), builder.wsl_path(report_path)]
        executed = builder.run_wsl(execute, env={'SDL_AUDIODRIVER': 'dummy', 'SDL_VIDEODRIVER': 'dummy'},
                                   capture=True, check=False)
        (variant / 'process.stdout').write_text(executed.stdout, encoding='utf-8', newline='\n')
        (variant / 'process.stderr').write_text(executed.stderr, encoding='utf-8', newline='\n')
        run_records.append({'variant': name, 'command': execute, 'exit_code': executed.returncode,
                            'report_sha256': digest(report_path) if report_path.is_file() else None})
        if executed.returncode != 0 or not report_path.is_file():
            raise RuntimeError('Native bridge fixture execution failed: ' + name)
        native = json.loads(report_path.read_bytes())
        differences = compare(reference_calls, native)
        if name == 'positive' and differences:
            write_json(args.output / 'positive-differences.json', differences)
            raise RuntimeError('Native bridge positive comparison differs')
        if name == 'wrong-return':
            if not any(item['case'] == reference_calls[0]['case'] and item['field'] == 'result'
                       for item in differences):
                raise RuntimeError('Wrong-return injection was not rejected for the witnessed success return')
        if name == 'omitted-store':
            if not any(item['case'] == reference_calls[0]['case'] and item['field'] == 'table_after'
                       for item in differences):
                raise RuntimeError('Omitted-store injection was not rejected for the observed table write')
        write_json(variant / 'comparison.json', {'accepted': not differences,
                                                  'differences': differences})

    for name, path in staged.items():
        if digest(path) != source_hashes[name] or digest(source_snapshot / name) != source_hashes[name]:
            raise ValueError('A native fixture source input changed during the run: ' + name)

    receipt = {
        'schema': 'psprecomp.vshbridge.registration.native-build.v1',
        'status': 'complete',
        'qualification': 'three original DB7C3D5A branch cases through native Kernel scheduler and Runtime.invoke_import; conditional level-8 profile only',
        'runner_sha256': digest(Path(__file__).resolve()),
        'native_build_helper_sha256': digest(repo / 'tools/native_player/build_player.py'),
        'limitations': [
            'No PSP hardware or original ThreadMan permission inheritance qualification.',
            'No callback invocation, notification, type query, or other VSH bridge exports are covered.',
            'The original callback IDs are opaque values; only the observed table slot/result branches are checked.',
            'No game, graphics device, GPU, or rendered frame was executed.',
        ],
        'family_build_path': str(args.family_build.resolve()),
        'family_build_sha256': digest(args.family_build),
        'family_header_sha256': digest(Path(family['header'])),
        'reference_path': str(args.reference.resolve()),
        'reference_sha256': digest(args.reference),
        'reference_receipt_path': str(args.reference_receipt.resolve()),
        'reference_receipt_sha256': digest(args.reference_receipt),
        'reference_source_revision': reference_receipt['source_revision'],
        'reference_rtc_helper_sha256': reference_receipt['rtc_runner_sha256'],
        'reference_build_helper_sha256': reference_receipt['build_helper_sha256'],
        'reference_compiled_fixture_sha256': reference_receipt['compiled_fixture_sha256'],
        'reference_generated_fixture_sha256': reference_receipt['generated_fixture_sha256'],
        'reference_template_sha256': reference_receipt['template_sha256'],
        'reference_bridge_runner_sha256': reference_receipt['runner_sha256'],
        'reference_prx_sha256': reference_receipt['staged_prx_sha256'],
        'fixture_source_path': str(source.resolve()),
        'fixture_source_sha256': source_hashes['native_fixture.cpp'],
        'adapter_source_path': str(adapter.resolve()),
        'adapter_source_sha256': source_hashes['bridge_registration.hpp'],
        'profile_source_path': str(profile.resolve()),
        'profile_source_sha256': source_hashes['profile.hpp'],
        'source_snapshot_paths': {name: str((source_snapshot / name).resolve()) for name in staged},
        'fixture_input_sha256': digest(input_file),
        'reference_calls': reference_calls,
        'compile': compile_records,
        'link': link_records,
        'run': run_records,
        'positive_accepted': True,
        'wrong_return_rejected': True,
        'omitted_store_rejected': True,
        'linux_environment': builder.wsl_environment(),
    }
    write_json(args.output / 'receipt.json', receipt)
    print(json.dumps({'status': 'complete', 'output': str(args.output),
                      'receipt_sha256': digest(args.output / 'receipt.json')}))
    return 0


if __name__ == '__main__':
    try:
        raise SystemExit(main())
    except Exception as error:
        print(json.dumps({'status': 'failed', 'error': str(error)}), file=sys.stderr)
        raise
