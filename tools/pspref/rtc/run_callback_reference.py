#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run bounded original sceRtc callback exports with pinned Jpcsp dependencies."""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import time
import types

sys.dont_write_bytecode = True
OUTPUTS_CREATED_BY_THIS_RUN: set[Path] = set()

REFERENCE_REVISION = 'cd20cf312b358b4260f26f6754f9c62926c70ba6'
JAR_SHA256 = '7df37ee1276cb07171960a0450f295137e566182c34926f93c978749e2121270'
RTC_PRX_SHA256 = '001a8aa4f5bded1109fcd52cce569c2fb192cd371dca6f0eb327e5c13186347d'
RTC_OBSERVED_WINDOW_RELATIVE = 0x46F0
RTC_OBSERVED_WINDOW_LENGTH = 0x70
RTC_REGISTRATION_SLOT_OFFSET = 0x6C
REGISTRY_HELPER_SHA256 = '131efabcc239ce0376453c5840625c9dc32c0ba343a443e02749a9eb408f80a7'
RTC_HLE_SOURCE_SHA256 = '13accfcd977876791dd339ae57dd1790804643cc57dce8d991889290159d45b6'
JDK_DEFAULT = Path(r'C:\Program Files\Eclipse Adoptium\jdk-17.0.19.10-hotspot')
BASE_SOURCES = {
    'src/jpcsp/Processor.java': 'ea9982f17681ed6f95173a76a8769c1a0ff784d7417dbd2d34d2b7a46823184e',
    'src/jpcsp/MainGUI.java': '99581864b3460c7b5d78370c64b176cf4dc26c004901bf653f4866f2b63bc0de',
}
PROVIDER_SOURCE_SHA256 = {
    'src/jpcsp/HLE/modules/InitForKernel.java': '4f2067bf688047cd7ae0318f1de4c60eae754f8b570ac763b3fd0d3eebbc1708',
    'src/jpcsp/HLE/modules/InterruptManager.java': 'd56cc9024eb2be0dcc8ab3da45c9ab9316660889b0f7fbaf68bf5a31fe9bfab8',
    'src/jpcsp/HLE/modules/sceSyscon.java': 'a9f4292fc412e9882bbd3a0bfded0a7930e17ad12306a94bc29068ff922b61dc',
    'src/jpcsp/HLE/modules/sceSysEventForKernel.java': 'a92fa334c24945cd7103ee21a110ae9422be70b3d58c4ac1b09272656d46201e',
    'src/jpcsp/HLE/modules/SysclibForKernel.java': 'cb71495cd575f1036645d4df16b5712bf10353c7e6e6360059d9684bc0fad8bf',
    'src/jpcsp/HLE/modules/SysMemForKernel.java': 'a35e2a1650b5aa1d2e16da68fa53beff1eee4040d4a4e0496ab3d3a8c89d6e6c',
    'src/jpcsp/HLE/modules/SysMemUserForUser.java': '4bd5e75ca19608204fee3b37bc6183a812b252b3a10934a13ba6fbc75d534d6b',
    'src/jpcsp/HLE/modules/ThreadManForUser.java': 'e2106abd57d904f07391494e28d8ea405966e12eb34911a129d08fd0f6594e4c',
    'src/jpcsp/HLE/modules/UtilsForKernel.java': 'c00612c579f77fda5513c720f390583206a2a6c10c28012576cd430060c1730b',
    'src/jpcsp/HLE/kernel/types/SceKernelCallbackInfo.java': '26df9ef16bcd794f0bd3350faf7bc6f88901e1a4879f8a25ce01d78f8698e167',
    'src/jpcsp/HLE/kernel/types/SceKernelThreadInfo.java': 'c13a258f5b5d7339aac581132421303cd4538f28c30b520231c7bb3be281a5eb',
    'src/jpcsp/HLE/kernel/types/pspBaseCallback.java': '2be9f69c63afa200db81f134e4ec52c0acfa7b814c2153e207d62aee66d4094d',
    'src/jpcsp/HLE/kernel/managers/SceUidManager.java': '5a9378576345ff5d9cfd17f3caf3f324ad723d647b3558346d8593c08e715aa0',
    'src/jpcsp/HLE/kernel/managers/IntrManager.java': '47c8fecbeabbbb8aed9db00c84d34468d252e0696f33b22e384634c4e9bb9151',
}
# NOTE: all pin values are validated against the pinned source tree before build.


def digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def write_text(path: Path, value: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(value, encoding='utf-8', newline='\n')


def write_json(path: Path, value: object) -> None:
    write_text(path, json.dumps(value, indent=2, sort_keys=True) + '\n')


def load_local_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f'Could not load local helper module: {path}')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference-root', required=True, type=Path,
                        help='Pinned Jpcsp reference root containing source-trace/ and inputs-01/.')
    parser.add_argument('--output', required=True, type=Path,
                        help='Fresh output directory on G:; all generated data stays below it.')
    parser.add_argument('--jdk', type=Path, default=JDK_DEFAULT)
    parser.add_argument('--seconds', type=int, default=30,
                        help='Maximum emulator run time in seconds (1..30).')
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--deny-writealarm', action='store_true',
                       help='Expect exact provider policy rejection before sceSysconWriteAlarm.')
    group.add_argument('--inject-helper-word-mismatch', action='store_true',
                       help='Expect the first corrupted authored helper instruction to be rejected.')
    group.add_argument('--invalid-deny-nid', action='store_true',
                       help='Expect an out-of-u32 provider-policy NID to fail before provider effects.')
    parser.add_argument('--smoke-only', action='store_true',
                        help='Build the pinned overlays and run the RTC report JSON serializer only.')
    args = parser.parse_args(argv)
    if not 1 <= args.seconds <= 30:
        parser.error('--seconds must be between 1 and 30')
    args.reference_root = args.reference_root.resolve()
    args.output = args.output.resolve()
    args.jdk = args.jdk.resolve()
    if args.output.drive.upper() != 'G:':
        parser.error('--output must be on G:')
    if args.output.exists():
        parser.error('--output must be a fresh directory; existing evidence is never overwritten')
    if not args.reference_root.is_dir():
        parser.error('--reference-root must name an existing pinned reference directory')
    if not (args.jdk / 'bin' / 'javac.exe').is_file() or not (args.jdk / 'bin' / 'java.exe').is_file():
        parser.error('--jdk must contain bin/javac.exe and bin/java.exe')
    return args


def verify_provider_pins(source: Path) -> dict[str, str]:
    actual: dict[str, str] = {}
    for relative, expected in PROVIDER_SOURCE_SHA256.items():
        actual[relative] = digest(source / relative)
        if actual[relative].lower() != expected.lower():
            raise ValueError(f'Pinned provider source changed: {relative}')
    rtc_hle = digest(source / 'src/jpcsp/HLE/modules/sceRtc.java')
    if rtc_hle.lower() != RTC_HLE_SOURCE_SHA256.lower():
        raise ValueError('Pinned tested RTC HLE rejection source changed')
    actual['src/jpcsp/HLE/modules/sceRtc.java (rejected tested API HLE)'] = rtc_hle
    return actual


def verify_rtc_prx_segments(path: Path) -> dict:
    image = path.read_bytes()
    if len(image) < 52 or image[:4] != b'\x7fELF' or image[4:6] != b'\x01\x01':
        raise ValueError('Pinned RTC PRX is not a little-endian ELF32 image')
    (elf_type, machine, version, entry, phoff, _shoff, _flags, _ehsize,
     phentsize, phnum, _shentsize, _shnum, _shstrndx) = struct.unpack_from('<HHIIIIIHHHHHH', image, 16)
    if machine != 8 or version != 1 or phentsize != 32 or phnum > 32:
        raise ValueError('Pinned RTC PRX has unexpected ELF program-header metadata')
    if phoff + phentsize * phnum > len(image):
        raise ValueError('Pinned RTC PRX program-header table is truncated')
    loads = []
    for index in range(phnum):
        p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz, p_flags, p_align = struct.unpack_from(
            '<IIIIIIII', image, phoff + index * phentsize)
        if p_type == 1:
            if p_offset + p_filesz > len(image) or p_filesz > p_memsz:
                raise ValueError(f'Pinned RTC PT_LOAD[{index}] has invalid file/memory bounds')
            loads.append({'index': index, 'offset': p_offset, 'vaddr': p_vaddr, 'paddr': p_paddr,
                          'filesz': p_filesz, 'memsz': p_memsz, 'flags': p_flags, 'align': p_align})
    expected = [
        {'index': 0, 'offset': 0xA0, 'vaddr': 0, 'paddr': 0x80003EE8,
         'filesz': 0x46B0, 'memsz': 0x46B0, 'flags': 5, 'align': 0x10},
        {'index': 1, 'offset': 0x4750, 'vaddr': 0x46B0, 'paddr': 0,
         'filesz': 0x40, 'memsz': 0xB0, 'flags': 6, 'align': 0x10},
    ]
    if loads != expected:
        raise ValueError(f'Pinned RTC PT_LOAD layout changed: {loads!r}')
    window = RTC_OBSERVED_WINDOW_RELATIVE
    end = window + RTC_OBSERVED_WINDOW_LENGTH
    containing = [segment for segment in loads
                  if segment['vaddr'] <= window and end <= segment['vaddr'] + segment['memsz']]
    if len(containing) != 1 or containing[0]['index'] != 1:
        raise ValueError('Observed RTC RAM window is not wholly within the pinned second PT_LOAD')
    return {'elf_type': elf_type, 'machine': machine, 'entry': entry,
            'pt_loads': loads,
            'observed_ram_window': {'relative_address': window, 'length': RTC_OBSERVED_WINDOW_LENGTH,
                                    'segment_index': containing[0]['index'],
                                    'segment_offset': window - containing[0]['vaddr'],
                                    'ownership_scope': 'sampled within hash-pinned PT_LOAD1 data/BSS bounds'}}


def parse_hex(value: object) -> int:
    if not isinstance(value, str) or not value.startswith('0x'):
        raise ValueError(f'Expected a hexadecimal address/value, got {value!r}')
    return int(value, 16)


def verify_loaded_rtc_segments(result: dict, segments: dict) -> dict:
    module = result.get('module') or {}
    text_start = parse_hex(module.get('text_start'))
    text_size = parse_hex(module.get('text_size'))
    data_start = parse_hex(module.get('data_start'))
    data_size = parse_hex(module.get('data_size'))
    loads = segments['pt_loads']
    if (text_size != loads[0]['memsz']
            or data_start != text_start + loads[1]['vaddr']
            or data_size != loads[1]['memsz']):
        raise ValueError('Loaded RTC module text/data mapping does not match the pinned PT_LOAD headers')
    windows = []
    for call in result.get('rtc_calls', []):
        for key in ('state_before', 'state_after'):
            state = call.get(key)
            window = state.get('observed_ram_window') if isinstance(state, dict) else None
            if window is None:
                continue
            address = parse_hex(window.get('address'))
            length = window.get('length')
            if (window.get('scope') != 'sampled bytes inside the hash-pinned RTC PRX PT_LOAD1 data/BSS segment'
                    or address != text_start + RTC_OBSERVED_WINDOW_RELATIVE
                    or length != RTC_OBSERVED_WINDOW_LENGTH
                    or len(bytes.fromhex(window.get('bytes_hex', ''))) != RTC_OBSERVED_WINDOW_LENGTH
                    or address < data_start or address + length > data_start + data_size):
                raise ValueError('RTC operation RAM sample is outside the validated loaded PT_LOAD segment')
            windows.append(window)
    return {'text_start': f'0x{text_start:08x}', 'text_size': text_size,
            'data_start': f'0x{data_start:08x}', 'data_size': data_size,
            'observed_window_samples': len(windows), 'segment_match': True}


def run_serializer_smoke(helper, jdk: Path, source: Path, classes: Path, cp: str,
                         output: Path, temp: Path, env: dict[str, str]) -> dict:
    report = output / 'serializer-smoke.json'
    command = helper.java_base(jdk, source, classes, cp, output, temp)
    command += ['-Dpsprecomp.registry.output=' + str(report),
                'jpcsp.trace.RegistrySubsystemReference', '--serializer-smoke']
    result = subprocess.run(command, cwd=output, env=env, capture_output=True, timeout=30)
    (output / 'serializer-smoke.stdout').write_bytes(result.stdout)
    (output / 'serializer-smoke.stderr').write_bytes(result.stderr)
    if result.returncode != 0 or not report.is_file():
        raise RuntimeError(f'RTC serializer smoke failed; inspect {output / "serializer-smoke.stderr"}')
    data = json.loads(report.read_bytes())
    if (data.get('schema') != 'psprecomp.rtc.callback-reference.v1'
            or data.get('status') != 'complete'
            or data.get('error') != 'smoke "quoted" value'
            or data.get('module', {}).get('name') != 'serializer "smoke"'
            or 'RTC PRX' not in data.get('qualification', '')):
        raise ValueError('RTC serializer smoke decoded unexpected fixture values')
    return {'returncode': result.returncode, 'report_sha256': digest(report), 'json_roundtrip': True}


def output_summary(result: dict, negative: str | None) -> tuple[bool, dict]:
    status = result.get('status')
    error = result.get('error')
    provider_calls = result.get('provider_calls', [])
    calls = result.get('rtc_calls', [])
    traces = result.get('original_export_traces', [])
    summary = next((item for item in calls if item.get('case') == 'rtc_operation_summary'), None)
    if negative is None:
        expected = {
            'forged_register_7fffffff': '0x80000100',
            'register_noncallback_worker': '0x80000100',
            'register_callback_first': '0x00000000',
            'unregister_callback_first': '0x00000000',
            'duplicate_unregister_first': '0x80000025',
            'forged_unregister_7fffffff': '0x80000025',
            'register_callback_second_after_clear': '0x00000000',
            'unregister_callback_second': '0x00000000',
        }
        resumes = {item.get('export'): item for item in calls if item.get('case') == 'rtc_export_resume'}
        entries = {item.get('export'): item for item in calls if item.get('case') == 'rtc_export_entry'}
        expected_labels = {
            'original.sceRtc_Service.module_start',
            'original.sceRtcRegisterCallback.forged_7fffffff',
            'original.sceRtcRegisterCallback.noncallback_worker',
            'original.sceRtcRegisterCallback.callback_first',
            'original.sceRtcUnregisterCallback.callback_first',
            'original.sceRtcUnregisterCallback.duplicate_first',
            'original.sceRtcUnregisterCallback.forged_7fffffff',
            'original.sceRtcRegisterCallback.callback_second_after_clear',
            'original.sceRtcUnregisterCallback.callback_second',
        }
        expected_export_results = {
            'original.sceRtc_Service.module_start': '0x00000000',
            'original.sceRtcRegisterCallback.forged_7fffffff': expected['forged_register_7fffffff'],
            'original.sceRtcRegisterCallback.noncallback_worker': expected['register_noncallback_worker'],
            'original.sceRtcRegisterCallback.callback_first': expected['register_callback_first'],
            'original.sceRtcUnregisterCallback.callback_first': expected['unregister_callback_first'],
            'original.sceRtcUnregisterCallback.duplicate_first': expected['duplicate_unregister_first'],
            'original.sceRtcUnregisterCallback.forged_7fffffff': expected['forged_unregister_7fffffff'],
            'original.sceRtcRegisterCallback.callback_second_after_clear': expected['register_callback_second_after_clear'],
            'original.sceRtcUnregisterCallback.callback_second': expected['unregister_callback_second'],
        }

        def observed_state(resume: dict, side: str) -> dict:
            state = resume.get(side)
            if not isinstance(state, dict) or not isinstance(state.get('observed_ram_window'), dict):
                raise ValueError(f"Missing {side} RTC state/RAM witness for {resume.get('export')}")
            return state

        def ram_slot(state: dict) -> int:
            window = state['observed_ram_window']
            raw = bytes.fromhex(window['bytes_hex'])
            start = RTC_REGISTRATION_SLOT_OFFSET
            return int.from_bytes(raw[start:start + 4], 'little')

        expected_error_labels = (
            'original.sceRtcRegisterCallback.forged_7fffffff',
            'original.sceRtcRegisterCallback.noncallback_worker',
            'original.sceRtcUnregisterCallback.duplicate_first',
            'original.sceRtcUnregisterCallback.forged_7fffffff',
        )
        error_states_unchanged = True
        for label in expected_error_labels:
            resume = resumes.get(label)
            if resume is None:
                error_states_unchanged = False
                break
            before = observed_state(resume, 'state_before')
            after = observed_state(resume, 'state_after')
            projection = ('callback_arg_state', 'callback_first', 'callback_second')
            if (any(before.get(key) != after.get(key) for key in projection)
                    or before['observed_ram_window']['bytes_hex'] != after['observed_ram_window']['bytes_hex']):
                error_states_unchanged = False
                break

        callback_uid_first = summary.get('callback_uid_first') if summary else None
        callback_uid_second = summary.get('callback_uid_second') if summary else None
        worker_uid = summary.get('worker_uid') if summary else None

        def valid_register(label: str, uid: str | None) -> bool:
            resume = resumes.get(label)
            entry = entries.get(label)
            if resume is None or entry is None or uid is None:
                return False
            before = observed_state(resume, 'state_before')
            after = observed_state(resume, 'state_after')
            callback_before = before.get('callback_arg_state', {})
            callback_after = after.get('callback_arg_state', {})
            return (entry.get('args', [None])[0] == uid
                    and resume.get('input_arg_uid') == uid
                    and callback_before.get('exists') is True
                    and callback_before.get('notify_count') == 0
                    and callback_after.get('exists') is True
                    and callback_after.get('uid') == uid
                    and callback_after.get('notify_count') == 1
                    and callback_after.get('notify_arg') == '0x00000000'
                    and callback_after.get('owner_thread_uid') == worker_uid
                    and ram_slot(before) == 0xFFFFFFFF
                    and ram_slot(after) == parse_hex(uid))

        def valid_unregister(label: str, uid: str | None) -> bool:
            resume = resumes.get(label)
            entry = entries.get(label)
            if resume is None or entry is None or uid is None:
                return False
            before = observed_state(resume, 'state_before')
            after = observed_state(resume, 'state_after')
            callback_before = before.get('callback_arg_state', {})
            callback_after = after.get('callback_arg_state', {})
            return (entry.get('args', [None])[0] == uid
                    and resume.get('input_arg_uid') == uid
                    and callback_before.get('exists') is True
                    and callback_before.get('notify_count') == 1
                    and callback_after.get('exists') is True
                    and callback_after.get('notify_count') == 1
                    and callback_after.get('notify_arg') == '0x00000000'
                    and ram_slot(before) == parse_hex(uid)
                    and ram_slot(after) == 0xFFFFFFFF)

        transition_checks = {
            'error_states_unchanged': error_states_unchanged,
            'first_register_state_and_slot': valid_register('original.sceRtcRegisterCallback.callback_first', callback_uid_first),
            'first_unregister_clears_slot_preserves_pending_callback': valid_unregister('original.sceRtcUnregisterCallback.callback_first', callback_uid_first),
            'second_register_state_and_slot': valid_register('original.sceRtcRegisterCallback.callback_second_after_clear', callback_uid_second),
            'second_unregister_clears_slot_preserves_pending_callback': valid_unregister('original.sceRtcUnregisterCallback.callback_second', callback_uid_second),
            'all_expected_export_entry_resume_pairs': set(entries) == expected_labels and set(resumes) == expected_labels,
            'return_abi_preserved': all(item.get('same_cpu_object') is True and item.get('same_thread_uid') is True
                                        and item.get('callee_saved_preserved') is True
                                        for label, item in resumes.items() if label != 'original.sceRtc_Service.module_start'),
            'no_callback_leaf_execution': not any(item.get('case') == 'rtc_callback_leaf_entered' for item in calls),
        }
        def resume_bank_matches(label: str) -> bool:
            entry = entries.get(label, {}).get('runtime_cpu_state')
            resume = resumes.get(label, {})
            returned = resume.get('runtime_cpu_state')
            if not isinstance(entry, dict) or not isinstance(returned, dict):
                return False
            try:
                same_bank = all(parse_hex(entry[key]) == parse_hex(returned[key]) for key in ('gp', 'sp', 'k1'))
                marker_pc = parse_hex(resume.get('actual_marker_pc'))
                return same_bank and parse_hex(resume.get('ra')) == marker_pc
            except (KeyError, TypeError, ValueError):
                return False

        transition_checks['resume_gp_sp_k1_and_jalr_ra_match_entry'] = all(
            resume_bank_matches(label) for label in expected_labels)
        transition_checks['resume_results_match_summary'] = (
            set(resumes) == expected_labels
            and all(resumes[label].get('result') == expected_export_results[label] for label in expected_labels)
            and summary is not None
            and summary.get('module_start_result') == expected_export_results['original.sceRtc_Service.module_start']
            and all(summary.get('results', {}).get(key) == value for key, value in expected.items()))
        module = result.get('module') or {}
        try:
            text_start = parse_hex(module.get('text_start'))
            text_end = text_start + parse_hex(module.get('text_size'))
            trace_labels = {trace.get('export') for trace in traces}
            trace_rows_valid = (trace_labels == expected_labels and all(
                trace.get('instruction_count', 0) > 0
                and trace.get('instruction_count') == len(trace.get('instructions', []))
                and not trace.get('trace_truncated')
                and all(row.get('instruction_class') == 'jpcsp.Allegrex.compiler.CodeInstruction'
                        and text_start <= parse_hex(row.get('pc')) < text_end
                        for row in trace.get('instructions', []))
                for trace in traces))
        except (KeyError, TypeError, ValueError):
            trace_rows_valid = False
        transition_checks['nine_nonempty_traces_inside_loaded_rtc_text'] = trace_rows_valid
        ok = (status == 'complete' and error is None and summary is not None
              and summary.get('complete') is True and summary.get('module_start_result') == '0x00000000'
              and summary.get('results') == expected and summary.get('all_calls_reached') is True
              and summary.get('original_export_traces_complete') is True
              and summary.get('callback_cleanup_succeeded') is True
              and len(traces) == 9
              and not result.get('compiler_fallbacks')
              and not any(item.get('case') == 'rtc_callback_leaf_entered' for item in calls)
              and all(transition_checks.values())
              and result.get('graphics', {}).get('rejected_calls') == 0)
        return ok, {'normal_positive_complete': ok, 'rtc_operation_summary': summary,
                    'observed_transition_checks': transition_checks}

    if negative == 'deny-writealarm':
        rejected = [item for item in provider_calls
                    if item.get('phase') == 'rtc_provider_rejected_before_invocation'
                    and str(item.get('nid', '')).lower() == '0x80711575']
        entered = [item for item in provider_calls
                   if str(item.get('nid', '')).lower() == '0x80711575'
                   and item.get('phase') in ('enter', 'return_before_postSyscall', 'return')]
        ok = (status == 'error' and 'policy rejected before method invocation' in str(error)
              and len(rejected) == 1 and not entered
              and rejected[0].get('method_invoked') is False
              and rejected[0].get('provider_enter_event_emitted') is False
              and rejected[0].get('provider_state_before') == rejected[0].get('provider_state_after'))
        return ok, {'writealarm_rejection': rejected[0] if rejected else None,
                    'writealarm_enter_or_return_events': entered}

    if negative == 'inject-helper-word-mismatch':
        corruption = [item for item in calls if item.get('case') == 'authored_helper_word_corruption_injected']
        first = next((item for item in calls if item.get('case') == 'first_hash_bound_helper_instruction'), None)
        callbacks = [item for item in calls if item.get('case') == 'rtc_callback_objects_created_on_worker']
        ok = (status == 'error' and 'fixture MIPS helper differs from its hash-bound instruction at 0x08804000' in str(error)
              and len(corruption) == 1 and first is not None
              and first.get('expected_word') == '0x27bdff00'
              and first.get('compiled_opcode') == '0x27bdfe00'
              and first.get('memory_word_at_guard') == '0x27bdfe00'
              and result.get('scheduled_guest_instructions') == 1
              and provider_calls == [] and traces == [] and callbacks == [])
        return ok, {'helper_corruption': corruption[0] if corruption else None,
                    'first_helper_instruction': first, 'callback_setup_events': callbacks}

    if negative == 'invalid-deny-nid':
        ok = (status == 'error' and 'outside uint32 range' in str(error)
              and provider_calls == [] and traces == []
              and result.get('scheduled_guest_instructions') == 0
              and not any(item.get('case') == 'rtc_callback_objects_created_on_worker' for item in calls))
        return ok, {'invalid_policy_error': error, 'provider_calls': len(provider_calls),
                    'original_export_traces': len(traces),
                    'scheduled_guest_instructions': result.get('scheduled_guest_instructions')}
    raise ValueError(f'unknown run mode {negative}')


def run(args: argparse.Namespace) -> tuple[dict, int]:
    out = args.output
    task_tmp = out / 'tmp'
    out.mkdir(parents=True, exist_ok=False)
    OUTPUTS_CREATED_BY_THIS_RUN.add(out)
    task_tmp.mkdir()
    for key, relative in {
        'TEMP': 'tmp', 'TMP': 'tmp', 'TMPDIR': 'tmp',
        'LOCALAPPDATA': 'localappdata', 'APPDATA': 'appdata',
        'USERPROFILE': 'home', 'HOME': 'home', 'XDG_CACHE_HOME': 'xdg-cache',
        'PYTHONPYCACHEPREFIX': 'python-cache',
    }.items():
        target = out / relative
        target.mkdir(exist_ok=True)
        os.environ[key] = str(target)
    os.environ['PYTHONDONTWRITEBYTECODE'] = '1'
    helper_path = Path(__file__).resolve().parents[1] / 'registry' / 'run_subsystem_reference.py'
    if digest(helper_path).lower() != REGISTRY_HELPER_SHA256.lower():
        raise ValueError('Pinned Registry build/instrumentation helper changed')
    helper = load_local_module('pspref_rtc_registry_build_helper', helper_path)
    common = types.SimpleNamespace(JAR_SHA256=JAR_SHA256, BASE_SOURCES=BASE_SOURCES)
    source, inputs, manifest = helper.verify_reference(args.reference_root, common)
    if manifest.get('source_revision') != REFERENCE_REVISION:
        raise ValueError('Pinned Jpcsp source revision changed')
    provider_hashes = verify_provider_pins(source)
    rtc_input = inputs / 'flash0-decrypted' / 'kd' / 'rtc.prx'
    if digest(rtc_input).lower() != RTC_PRX_SHA256.lower():
        raise ValueError('Pinned decrypted RTC PRX identity changed')
    rtc_segments = verify_rtc_prx_segments(rtc_input)
    flash1_input = inputs / 'hardware-660me-flash1-02' / 'flash1'
    if not flash1_input.is_dir():
        raise ValueError('Pinned private flash1 fixture is absent')

    env = os.environ.copy()
    env['__GL_SHADER_DISK_CACHE'] = '0'
    env['MESA_SHADER_CACHE_DISABLE'] = 'true'
    env['PYTHONPYCACHEPREFIX'] = str(out / 'python-cache')
    env['PYTHONDONTWRITEBYTECODE'] = '1'
    fixture_path = Path(__file__).with_name('RegistryContractReference.java')
    fixture_source = fixture_path.read_text(encoding='utf-8')
    negative_mode = ('deny-writealarm' if args.deny_writealarm else
                     'inject-helper-word-mismatch' if args.inject_helper_word_mismatch else
                     'invalid-deny-nid' if args.invalid_deny_nid else None)
    helper_mutation = None
    if args.inject_helper_word_mismatch:
        helper_mutation = {'target': 'authored helper first instruction', 'xor_mask': '0x00000100',
                           'phase': 'fixture property corrupts loaded helper after normal write/readback and before first fetch',
                           'expected_words_unchanged': True, 'firmware_unchanged': True}

    receipt = {
        'schema': 'psprecomp.rtc.callback-reference-receipt.v1',
        'status': 'building', 'mode': negative_mode or 'positive',
        'command': sys.argv,
        'reference_root': str(args.reference_root), 'output': str(out),
        'source_revision': manifest['source_revision'],
        'base_jar_sha256': digest(source / 'bin/jpcsp.jar'),
        'registry_build_helper_sha256': digest(helper_path),
        'rtc_prx_sha256': digest(rtc_input),
        'rtc_prx_load_segments': rtc_segments,
        'tested_rtc_hle_source_sha256': digest(source / 'src/jpcsp/HLE/modules/sceRtc.java'),
        'provider_source_sha256': provider_hashes,
        'base_source_sha256': BASE_SOURCES,
        'seconds': args.seconds,
        'expected_negative_matched': None,
        'renderer_initialization_forbidden': True,
        'audio_muted': True,
        'firmware_reboot': False,
        'cpu_only': True,
        'tested_rtc_exports': {'register_callback_nids': ['0xFB3B18CD', '0x530A903E'],
                                'unregister_callback_nids': ['0x6A676D2D'],
                                'hle_dispatch': 'rejected', 'required_execution': 'original RTC PRX text'},
        'unqualified_inputs': 'pinned HLE Syscon scratchpad/clock/alarm values and modeled HLE provider effects are fixture inputs, not PSP hardware qualification',
    }
    write_json(out / 'launch.json', receipt)
    settings_home = out / 'home'
    work = out / 'work'
    work.mkdir()
    compiler_xml = work / 'Compiler.xml'
    if compiler_xml.exists():
        raise ValueError('Compiler.xml must be absent for this instruction-witness build')
    flash1_files_before = helper.file_identities(flash1_input)
    flash1 = work / 'flash1'
    shutil.copytree(flash1_input, flash1)
    if helper.file_identities(flash1) != flash1_files_before:
        raise ValueError('Private flash1 staging differs from owned input')
    for name in ('flash0', 'flash2', 'ms0'):
        (work / name).mkdir()
    staged_prx = work / 'rtc.prx'
    shutil.copyfile(rtc_input, staged_prx)
    settings = work / 'Settings.properties'
    helper.write(settings, 'emu.model=0\nemu.compiler=1\nemu.language=en_US\n'
                 'emu.mutesound=1\ngui.fullscreen=0\ngui.openLogwindow=0\ngui.saveWindowPos=0\n')
    log_settings = work / 'LogSettings.xml'
    helper.write(log_settings, '<?xml version="1.0"?>\n'
                 '<!DOCTYPE log4j:configuration SYSTEM "log4j.dtd">\n'
                 '<log4j:configuration xmlns:log4j="http://jakarta.apache.org/log4j/">'
                 '<root><level value="off"/></root></log4j:configuration>\n')

    classes, cp, overlay_provenance = helper.build(
        source, out, fixture_source, common, args.jdk, env)
    smoke = run_serializer_smoke(helper, args.jdk, source, classes, cp, out, task_tmp, env)
    receipt.update({
        'java_fixture_sha256': hashlib.sha256(fixture_source.encode('utf-8')).hexdigest(),
        'tracked_fixture_sha256': digest(fixture_path),
        'tracked_runner_sha256': digest(Path(__file__)),
        'overlays': overlay_provenance,
        'flash1_source_files': flash1_files_before,
        'serializer_smoke': smoke,
        'authored_helper_mutation': helper_mutation,
        'native_code_sequences': {'Compiler.xml_absent_before': True,
                                  'whole_block_native_substitutions': False},
        'working_directory': str(work),
        'environment': {key: env.get(key) for key in
                        ('TEMP', 'TMP', 'TMPDIR', 'LOCALAPPDATA', 'APPDATA', 'USERPROFILE',
                         'HOME', 'PYTHONPYCACHEPREFIX')},
    })
    if args.smoke_only:
        receipt['status'] = 'complete'
        receipt['expected_negative_matched'] = None
        write_json(out / 'smoke-receipt.json', receipt)
        return receipt, 0

    report_path = out / 'reference.json'
    command = helper.java_base(args.jdk, source, classes, cp, out, task_tmp)
    command += [
        '-Dpsprecomp.registry.output=' + str(report_path),
        '-Dpsprecomp.registry.sha256=' + RTC_PRX_SHA256,
        '-Dpsprecomp.registry.mode=scheduled',
        '-Dpsprecomp.registry.case=rtc-callback',
        '-Dpsprecomp.registry.caller_profile=vsh-created-worker',
        '-Dpsprecomp.registry.trace_limit=1000000',
    ]
    if args.deny_writealarm:
        command.append('-Dpsprecomp.registry.deny_nid=0x80711575')
    if args.inject_helper_word_mismatch:
        command.append('-Dpsprecomp.registry.inject_helper_word_mismatch=true')
    if args.invalid_deny_nid:
        command.append('-Dpsprecomp.registry.deny_nid=0x100000000')
    command += [
        'jpcsp.MainGUI', '--flash0', str(work / 'flash0'), '--flash1', str(flash1),
        '--flash2', str(work / 'flash2'), '--ms0', str(work / 'ms0'),
        '--logsettings', str(log_settings), '--settingsFileName', str(settings),
        '--loadfile', str(staged_prx),
    ]
    receipt.update({'command': command, 'timeout_seconds': args.seconds,
                    'rtc_prx_staged_sha256': digest(staged_prx),
                    'flash1_staged_before': helper.file_identities(flash1),
                    'provider_policy_negative': {
                        'deny_writealarm': args.deny_writealarm,
                        'helper_word_mismatch': args.inject_helper_word_mismatch,
                        'invalid_deny_nid': args.invalid_deny_nid,
                    }})
    write_json(out / 'launch.json', receipt)
    start = time.monotonic()
    timed_out = False
    with (out / 'process.stdout').open('wb') as stdout, (out / 'process.stderr').open('wb') as stderr:
        child = subprocess.Popen(command, cwd=work, env=env, stdout=stdout, stderr=stderr,
                                 creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        try:
            java_code = child.wait(timeout=args.seconds)
        except subprocess.TimeoutExpired:
            child.terminate()
            java_code = child.wait(timeout=5)
            timed_out = True
    receipt['timed_out'] = timed_out
    receipt['java_return_code'] = java_code
    receipt['elapsed_seconds'] = round(time.monotonic() - start, 3)
    receipt['process_stdout_sha256'] = digest(out / 'process.stdout')
    receipt['process_stderr_sha256'] = digest(out / 'process.stderr')
    receipt['owned_flash1_unchanged'] = helper.file_identities(flash1_input) == flash1_files_before
    receipt['native_code_sequences']['Compiler.xml_absent_after'] = not compiler_xml.exists()
    if compiler_xml.exists():
        receipt['error'] = 'Compiler.xml appeared during the run'
        receipt['status'] = 'error'
        receipt['cli_accepted'] = False
        write_json(out / 'receipt.json', receipt)
        return receipt, 2
    if not receipt['owned_flash1_unchanged']:
        receipt['error'] = 'Owned flash1 input changed during the fixture'
        receipt['status'] = 'error'
        receipt['cli_accepted'] = False
        write_json(out / 'receipt.json', receipt)
        return receipt, 2

    observed = None
    if report_path.is_file():
        receipt['reference_sha256'] = digest(report_path)
        observed = json.loads(report_path.read_bytes())
        receipt['loaded_rtc_segments'] = verify_loaded_rtc_segments(observed, rtc_segments)
        receipt['reference_status'] = observed.get('status')
        receipt['reference_error'] = observed.get('error')
        receipt['rtc_operation_summary'] = next((item for item in observed.get('rtc_calls', [])
                                                 if item.get('case') == 'rtc_operation_summary'), None)
    expected, evidence = (False, {'report_missing': True}) if observed is None else output_summary(observed, negative_mode)
    process_accepted = bool(expected and not timed_out
                            and java_code == (2 if negative_mode else 0))
    receipt['report_contents_matched'] = expected
    receipt['expected_negative_matched'] = process_accepted if negative_mode else None
    receipt['acceptance_evidence'] = evidence
    receipt['graphics'] = observed.get('graphics') if observed else None
    receipt['status'] = 'complete' if process_accepted else 'error'
    receipt['cli_accepted'] = process_accepted
    if not receipt['cli_accepted']:
        receipt['error'] = ('bounded RTC process timed out' if timed_out
                            else 'expected bounded RTC result did not match the report' if not expected
                            else f'unexpected Java exit code {java_code}')
    write_json(out / 'receipt.json', receipt)
    return receipt, 0 if receipt['cli_accepted'] else 2


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    try:
        receipt, code = run(args)
    except Exception as failure:
        receipt = {'schema': 'psprecomp.rtc.callback-reference-receipt.v1',
                   'status': 'error', 'error': f'{type(failure).__name__}: {failure}',
                   'output': str(args.output), 'command': sys.argv}
        if args.output in OUTPUTS_CREATED_BY_THIS_RUN and args.output.is_dir():
            try:
                write_json(args.output / 'receipt.json', receipt)
            except Exception as receipt_failure:
                print(f'Could not preserve failure receipt: {receipt_failure}', file=sys.stderr)
        print(json.dumps(receipt, indent=2), file=sys.stderr)
        return 2
    print(json.dumps({'status': receipt.get('status'),
                      'cli_accepted': receipt.get('cli_accepted', code == 0),
                      'expected_negative_matched': receipt.get('expected_negative_matched'),
                      'elapsed_seconds': receipt.get('elapsed_seconds'),
                      'reference_sha256': receipt.get('reference_sha256'),
                      'output': str(args.output)}, indent=2))
    return code


if __name__ == '__main__':
    raise SystemExit(main())
