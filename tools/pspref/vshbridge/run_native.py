#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build and compare one bounded native sceVshBridge family.

The default registration family uses the three completed DB7C3D5A traces;
``power-wakeup`` uses one reached C949966C -> Power BA566CD0 case. Both use
the frozen native Kernel scheduler and Runtime.invoke_import without starting
a game or graphics device.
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
REFERENCE_BRIDGE_RUNNER_SHA256S = (
    'fa75494491699e4a88cfa2d62b8314ead8818772107b89137ffd19a5e9559d40',
    # Root reproduced the default family's unchanged Java with this wrapper.
    '73730d2b88987451df23451fb95a34cc3043640d693ad3c2d121322d6774ac78',
)
REFERENCE_JAR_SHA256 = '7df37ee1276cb07171960a0450f295137e566182c34926f93c978749e2121270'
REFERENCE_PRX_SHA256 = '19e0b1c563adf1a691065c9643bcd533f834eba11c140dadf168610268c03788'
POWER_PRX_SHA256 = 'c36d6c1cfdef309d1062fcc0d9a9d3dd570a17c5ff658efbdbf0d9872c615d2b'
POWER_REFERENCE_RUNNER_SHA256 = '73730d2b88987451df23451fb95a34cc3043640d693ad3c2d121322d6774ac78'
POWER_REFERENCE_COMPILED_FIXTURE_SHA256 = '4d9e14308dd4c7a93016559d418d7054b4e7cf9f98cc1809d20733be7fed7b91'
POWER_REFERENCE_GENERATED_FIXTURE_SHA256 = '4d9e14308dd4c7a93016559d418d7054b4e7cf9f98cc1809d20733be7fed7b91'
REFERENCE_TEMPLATE_SHA256 = '4a5eb2ed0349f4ada2f9257628b37673092a1af383b21ef44dcec1b453a787a9'
REFERENCE_SCHEMA = 'psprecomp.vshbridge.original-export-reference.v1'
RECEIPT_SCHEMA = 'psprecomp.vshbridge.original-export-reference-receipt.v1'
NATIVE_SCHEMA = 'psprecomp.vshbridge.registration.native.v1'
DISPATCH_EXPORT = 'original.sceVshBridge.DB7C3D5A.'
POWER_CASE = 'original.sceVshBridge.C949966C.scePower_driver.BA566CD0.args_0x28.v1'
POWER_RAW_TRACE_WORDS = ('0x3c030000', '0x00001021', '0x03e00008', '0xac640298')
POWER_C949_RAW_WORDS = (
    '0x27bdfff0', '0xafb10004', '0xafb00000', '0xafbf0008',
    '0x0c001566', '0x00808021', '0x28430004', '0x03608821',
    '0x14600009', '0x02002021', '0x0c001658', '0x001bdac0',
    '0x0220d821', '0x8fbf0008', '0x8fb10004', '0x8fb00000',
    '0x03e00008', '0x27bd0010',
)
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
    if (reference.get('mode') != 'scheduled' or reference.get('caller_profile') != 'vsh-created-worker'
            or reference.get('family', 'registration') != 'registration'):
        raise ValueError('Reference is outside the scheduled VSH-created worker profile')
    if receipt.get('family', 'registration') != 'registration':
        raise ValueError('Original receipt is not the pinned registration family')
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
    # Original captures self-bind to this previously qualified wrapper.
    # Keep that behavior identity stable when the current wrapper gains a
    # separately selected Power-family mode; report bytes remain receipt-bound.
    if receipt.get('runner_sha256') not in REFERENCE_BRIDGE_RUNNER_SHA256S:
        raise ValueError('Original bridge receipt differs from the pinned historical wrapper identity')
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


def u32(value: object, field: str) -> int:
    if isinstance(value, bool):
        raise ValueError('Invalid boolean in original Power witness: ' + field)
    if isinstance(value, str):
        try:
            number = int(value, 0)
        except ValueError as error:
            raise ValueError('Invalid u32 in original Power witness: ' + field) from error
    elif isinstance(value, int):
        number = value
    else:
        raise ValueError('Invalid u32 in original Power witness: ' + field)
    if number < 0 or number > 0xFFFFFFFF:
        raise ValueError('Out-of-range u32 in original Power witness: ' + field)
    return number


def word(value: object, field: str) -> str:
    return f'0x{u32(value, field):08x}'


def validate_power_reference(reference_path: Path, receipt_path: Path,
                             bridge_runner_path: Path) -> tuple[dict, dict, list[dict]]:
    reference = json.loads(reference_path.read_bytes())
    receipt = json.loads(receipt_path.read_bytes())
    if reference.get('schema') != REFERENCE_SCHEMA or reference.get('status') != 'complete':
        raise ValueError('Expected the completed original Power wakeup report')
    if (reference.get('family') != 'power-wakeup' or reference.get('mode') != 'scheduled'
            or reference.get('case') != 'power-wakeup'):
        raise ValueError('Power reference is outside the scheduled VSH-created worker family')
    if receipt.get('schema') != RECEIPT_SCHEMA or receipt.get('status') != 'complete':
        raise ValueError('Expected the completed original Power wakeup receipt')
    if receipt.get('family') != 'power-wakeup':
        raise ValueError('Original receipt is not explicitly pinned to the Power wakeup family')
    power_pins = {
        'source_revision': REFERENCE_REVISION,
        'rtc_runner_sha256': REFERENCE_RTC_HELPER_SHA256,
        'build_helper_sha256': REFERENCE_BUILD_HELPER_SHA256,
        'compiled_fixture_sha256': POWER_REFERENCE_COMPILED_FIXTURE_SHA256,
        'generated_fixture_sha256': POWER_REFERENCE_GENERATED_FIXTURE_SHA256,
        'base_jar_sha256': REFERENCE_JAR_SHA256,
        'staged_prx_sha256': REFERENCE_PRX_SHA256,
        'template_sha256': REFERENCE_TEMPLATE_SHA256,
    }
    if any(not expected for expected in (POWER_REFERENCE_RUNNER_SHA256,
                                          POWER_REFERENCE_COMPILED_FIXTURE_SHA256,
                                          POWER_REFERENCE_GENERATED_FIXTURE_SHA256)):
        raise ValueError('Power reference identity pins have not been frozen in the native runner')
    for key, expected in power_pins.items():
        if receipt.get(key) != expected:
            raise ValueError(f'Original Power receipt pin differs: {key}')
    if receipt.get('runner_sha256') != POWER_REFERENCE_RUNNER_SHA256:
        raise ValueError('Original Power receipt differs from the pinned wrapper identity')
    if receipt.get('runner_sha256') != digest(bridge_runner_path):
        raise ValueError('Current original Power wrapper differs from its frozen identity')
    if receipt.get('reference_sha256') != digest(reference_path):
        raise ValueError('Original Power report bytes do not match the frozen receipt')
    if receipt.get('staged_power_prx_sha256') != POWER_PRX_SHA256:
        raise ValueError('Original receipt does not pin the owned Power module bytes')
    if (receipt.get('reference_status') != 'complete'
            or receipt.get('caller_profile') != 'vsh-created-worker'):
        raise ValueError('Original Power receipt does not attest the completed worker profile')
    for flag in ('cli_accepted', 'contract_matched', 'report_contents_matched',
                 'cpu_only', 'audio_muted', 'renderer_initialization_forbidden'):
        if receipt.get(flag) is not True:
            raise ValueError('Original Power receipt did not qualify its bounded run: ' + flag)
    if receipt.get('timed_out') is not False or receipt.get('reference_error') is not None:
        raise ValueError('Original Power receipt records a timeout or execution error')

    module = reference.get('power_module', {})
    if module.get('prx_sha256') != POWER_PRX_SHA256 or module.get('name') != 'scePower_Service':
        raise ValueError('Unexpected original scePower_driver module identity')
    export = module.get('export', {})
    if (export.get('library') != 'scePower_driver'
            or u32(export.get('nid'), 'power_module.export.nid') != 0xBA566CD0
            or u32(export.get('relative_vaddr'), 'power_module.export.relative_vaddr') != 0x2E0C
            or u32(export.get('file_offset'), 'power_module.export.file_offset') != 0x2EAC
            or export.get('owner') != 'scePower_Service'):
        raise ValueError('Original BA566CD0 export/loaded segment identity differs')
    export_address = u32(export.get('address'), 'power_module.export.address')
    text = module.get('text', {})
    text_start = u32(text.get('start'), 'power_module.text.start')
    text_size = u32(text.get('size'), 'power_module.text.size')
    if export_address != (text_start + 0x2E0C) & 0xFFFFFFFF:
        raise ValueError('Original Power export address does not match loaded text base plus export offset')
    if text_size == 0 or export_address + 4 > text_start + text_size:
        raise ValueError('Original Power export is outside its loaded text range')
    pt_loads = module.get('pt_loads', [])
    if not isinstance(pt_loads, list) or not pt_loads:
        raise ValueError('Original Power module has no runtime PT_LOAD ownership table')
    load_ranges: dict[int, tuple[int, int]] = {}
    for segment in pt_loads:
        index = u32(segment.get('index'), 'power_module.pt_loads.index')
        start = u32(segment.get('start'), 'power_module.pt_loads.start')
        size = u32(segment.get('size'), 'power_module.pt_loads.size')
        if (index in load_ranges or size == 0 or start + size > 0x1_0000_0000):
            raise ValueError('Original Power runtime PT_LOAD range is empty, duplicate, or wrapped')
        load_ranges[index] = (start, size)
    if not any(start <= export_address and export_address + 4 <= start + size
               for start, size in load_ranges.values()):
        raise ValueError('Original Power export address is outside every runtime PT_LOAD')

    bridge_module = reference.get('module', {})
    if (bridge_module.get('name') != 'sceVshBridge_Driver'
            or receipt.get('staged_prx_sha256') != REFERENCE_PRX_SHA256
            or u32(bridge_module.get('text_start'), 'module.text_start') != 0x08000100):
        raise ValueError('Original VSH bridge import owner module identity differs')
    bridge_runtime = reference.get('vshbridge_module', {})
    imported = bridge_runtime.get('import', {})
    c949_address = u32(bridge_runtime.get('c949_address'), 'vshbridge_module.c949_address')
    c949_file_offset = u32(bridge_runtime.get('c949_file_offset'),
                            'vshbridge_module.c949_file_offset')
    c949_raw_words = [word(value, 'vshbridge_module.c949_raw_words')
                      for value in bridge_runtime.get('c949_raw_words', [])]
    if (c949_address != 0x08001890 or c949_file_offset != 0x1830
            or c949_raw_words[:len(POWER_C949_RAW_WORDS)] != list(POWER_C949_RAW_WORDS)):
        raise ValueError('Original C949966C loaded address/file/body differs from the owned VSH bridge PRX')
    if (imported.get('owner_module') != 'sceVshBridge_Driver'
            or imported.get('library') != 'scePower_driver'
            or u32(imported.get('nid'), 'vshbridge_module.import.nid') != 0xBA566CD0
            or u32(imported.get('stub_vaddr'), 'vshbridge_module.import.stub_vaddr') != 0x5960
            or u32(imported.get('stub_file_offset'), 'vshbridge_module.import.stub_file_offset') != 0x5A00
            or u32(imported.get('address'), 'vshbridge_module.import.address') != 0x08005A60
            or u32(imported.get('resolved_target'), 'vshbridge_module.import.resolved_target') != export_address):
        raise ValueError('C949966C Power import is not resolved to the owned BA566CD0 export')
    raw_stub = [word(value, 'vshbridge_module.import.raw_prx_words')
                for value in imported.get('raw_prx_words', [])]
    loaded_stub = [word(value, 'vshbridge_module.import.loaded_pre_patch_words')
                   for value in imported.get('loaded_pre_patch_words', [])]
    patched_stub = [word(value, 'vshbridge_module.import.post_patch_words')
                    for value in imported.get('post_patch_words', [])]
    if (raw_stub != ['0x03e00008', '0x00000000'] or len(loaded_stub) != 2
            or len(patched_stub) != 2
            or loaded_stub[0] != '0x03e00008'
            or u32(loaded_stub[1], 'vshbridge_module.import.loaded_pre_patch_words[1]') & 0x3F != 0x0C
            or patched_stub != ['0x0a003143', '0x00000000']
            or (((u32(patched_stub[0], 'vshbridge_module.import.post_patch_words[0]') & 0x03FFFFFF) << 2)
                | ((u32(imported.get('address'), 'vshbridge_module.import.address') + 4) & 0xF0000000))
            != export_address
            or not imported.get('fixture_action')):
        raise ValueError('Original Power import stub bytes do not match the owned VSH bridge PRX')

    power_imports = [item for item in reference.get('imports', [])
                     if isinstance(item, dict) and item.get('library') == 'scePower_driver'
                     and u32(item.get('nid'), 'imports.scePower_driver.nid') == 0xBA566CD0]
    if len(power_imports) != 1:
        raise ValueError('Original run did not record exactly one resolved Power driver import')
    resolved_import = power_imports[0]
    if (u32(resolved_import.get('stub'), 'imports.scePower_driver.stub') != 0x08005A60
            or resolved_import.get('provider_module') != 'scePower'
            or resolved_import.get('method') != 'scePowerSetWakeupCondition'
            or u32(resolved_import.get('registered_target'), 'imports.scePower_driver.registered_target')
            != export_address
            or u32(resolved_import.get('syscall_dispatch_target_before_fixture_policy'),
                   'imports.scePower_driver.syscall_dispatch_target_before_fixture_policy') != export_address):
        raise ValueError('Power import did not resolve to the authenticated loaded export')

    power_trace = reference.get('power_trace', {})
    loaded_words = [word(value, 'power_trace.loaded_words')
                    for value in power_trace.get('loaded_words', [])]
    executed_words = [word(value, 'power_trace.executed_words')
                      for value in power_trace.get('executed_words', [])]
    loaded_first = u32(loaded_words[0], 'power_trace.loaded_words[0]') if len(loaded_words) == 4 else 0
    loaded_store = u32(loaded_words[3], 'power_trace.loaded_words[3]') if len(loaded_words) == 4 else 0
    instruction_addresses = [u32(value, 'power_trace.instruction_addresses')
                             for value in power_trace.get('instruction_addresses', [])]
    trace_entry = u32(power_trace.get('entry'), 'power_trace.entry')
    if (power_trace.get('trace_complete') is not True
            or len(loaded_words) != 4 or executed_words != loaded_words
            or loaded_first & 0xFFFF0000 != 0x3C030000
            or loaded_words[1] != POWER_RAW_TRACE_WORDS[1]
            or loaded_words[2] != POWER_RAW_TRACE_WORDS[2]
            or loaded_store & 0xFFFF0000 != 0xAC640000
            or trace_entry != export_address
            or u32(power_trace.get('file_offset'), 'power_trace.file_offset') != 0x2EAC
            or instruction_addresses != [trace_entry + 4 * offset for offset in range(4)]):
        raise ValueError('Original Power export trace is incomplete or differs from the owned four-word body')
    signed_store_offset = loaded_store & 0xFFFF
    if signed_store_offset & 0x8000:
        signed_store_offset -= 0x10000
    derived_global = (((loaded_first & 0xFFFF) << 16) + signed_store_offset) & 0xFFFFFFFF
    target = module.get('global', {})
    global_address = u32(target.get('address'), 'power_module.global.address')
    segment_start = u32(target.get('segment_start'), 'power_module.global.segment_start')
    segment_size = u32(target.get('segment_size'), 'power_module.global.segment_size')
    segment_index = u32(target.get('segment_index'), 'power_module.global.segment_index')
    pre_write_word = word(target.get('pre_write_word'), 'power_module.global.pre_write_word')
    owned_range = load_ranges.get(segment_index)
    derivation = target.get('derived_from_loaded')
    if (not (derivation is True or (isinstance(derivation, str)
                                    and 'LUI' in derivation and 'sign-extended' in derivation
                                    and 'SW' in derivation))
            or global_address != derived_global or segment_size == 0
            or owned_range != (segment_start, segment_size)
            or not (segment_start <= global_address and global_address + 4 <= segment_start + segment_size)
            ):
        raise ValueError('Relocated Power global is not derived from the loaded store inside its owned PT_LOAD')

    if reference.get('provider_order') != ['C949966C', 'F6427665', 'BA566CD0']:
        raise ValueError('Original Power provider order does not record the reached wrapper-to-export path')
    calls = reference.get('power_calls', [])
    if len(calls) != 1:
        raise ValueError('Expected exactly one completed C949966C -> BA566CD0 call')
    call = calls[0]
    args = [word(value, 'power_calls.args') for value in call.get('args', [])]
    if call.get('label') != POWER_CASE or u32(call.get('nid'), 'power_calls.nid') != 0xC949966C or args != [
            '0x00000028', '0x00000000', '0x00000000', '0x00000000', '0x00000000']:
        raise ValueError('Original Power wakeup call label/NID/arguments differ from the reached tuple')
    entry, returned = call.get('entry', {}), call.get('return', {})
    scheduled = reference.get('scheduled_thread', {})
    scheduled_uid = u32(scheduled.get('uid'), 'scheduled_thread.uid')
    stack_start = u32(scheduled.get('stack_start'), 'scheduled_thread.stack_start')
    stack_size = u32(scheduled.get('stack_size'), 'scheduled_thread.stack_size')
    caller_sp = u32(entry.get('caller_sp'), 'power_calls.entry.caller_sp')
    caller_gp = u32(entry.get('caller_gp'), 'power_calls.entry.caller_gp')
    caller_uid = u32(entry.get('caller_uid'), 'power_calls.entry.caller_uid')
    caller_attr = u32(entry.get('caller_attr'), 'power_calls.entry.caller_attr')
    caller_cpu = u32(entry.get('cpu_identity'), 'power_calls.entry.cpu_identity')
    caller_k1 = u32(entry.get('caller_k1'), 'power_calls.entry.caller_k1')
    scheduled_runtime_uid = u32(scheduled.get('current_uid'), 'scheduled_thread.current_uid')
    if (u32(entry.get('user_level'), 'power_calls.entry.user_level') != 8
            or u32(entry.get('user_level_provider_raw_result'),
                   'power_calls.entry.user_level_provider_raw_result') != 4
            or caller_attr != 0x00105000
            or caller_uid != scheduled_uid or caller_uid != scheduled_runtime_uid or caller_uid == 0
            or caller_sp % 16 != 0 or stack_size == 0
            or not (stack_start <= caller_sp < stack_start + stack_size)
            or caller_gp != u32(scheduled.get('gp'), 'scheduled_thread.gp')
            or caller_gp != u32(bridge_module.get('gp'), 'module.gp')
            or caller_cpu == 0
            or caller_k1 != 0x00100000
            or scheduled.get('requested_attr') != '0x00104000'
            or scheduled.get('attr') != '0x00105000'
            or scheduled.get('requested_profile_observed') is not True
            or scheduled.get('sp_inside_owned_stack') is not True
            or scheduled.get('gp_matches_module') is not True
            or scheduled.get('start_result') != '0x00000000'
            or scheduled.get('sleep_result') != '0x00000000'):
        raise ValueError('Original Power entry caller profile/CPU witness is incomplete')
    caller_ra = u32(entry.get('caller_ra'), 'power_calls.entry.caller_ra')
    if caller_ra == 0:
        raise ValueError('Original Power caller continuation is not a live address')
    saved = entry.get('callee_saved', [])
    if len(saved) != 9 or any(word(value, 'power_calls.entry.callee_saved') != '0xdeadbeef'
                              for value in saved):
        raise ValueError('Original Power fixture did not preserve the authored callee-saved sentinels')
    if (returned.get('result') != '0x00000000'
            or word(returned.get('global_before'), 'power_calls.return.global_before') != pre_write_word
            or word(returned.get('global_after'), 'power_calls.return.global_after') != args[0]):
        raise ValueError('Original Power return/global witnesses disagree with captured module state')
    for flag in ('same_cpu', 'same_thread_uid', 'sp_preserved', 'gp_preserved',
                 'k1_preserved', 'callee_saved_preserved'):
        if returned.get(flag) is not True:
            raise ValueError('Original Power caller preservation witness failed: ' + flag)
    continuation = returned.get('continuation', {})
    entry_ra = word(caller_ra, 'power_calls.entry.caller_ra')
    if (not isinstance(continuation, dict)
            or word(continuation.get('expected'), 'power_calls.return.continuation.expected') != entry_ra
            or word(continuation.get('actual'), 'power_calls.return.continuation.actual') != entry_ra):
        raise ValueError('Original Power call continuation witness is missing')

    provider_events = [item for item in reference.get('provider_calls', [])
                       if isinstance(item, dict) and item.get('nid') is not None
                       and u32(item.get('nid'), 'provider_calls.nid') == 0xF6427665]
    by_phase = {phase: [item for item in provider_events if item.get('phase') == phase]
                for phase in ('enter', 'return', 'explicit_get_user_level_fixture_input')}
    if any(len(items) != 1 for items in by_phase.values()):
        raise ValueError('Original Power fixture is missing one GetUserLevel dependency witness phase')
    provider_entry = by_phase['enter'][0]
    provider_return = by_phase['return'][0]
    effective_input = by_phase['explicit_get_user_level_fixture_input'][0]
    entry_banks = provider_entry.get('execution_banks', {})
    return_banks = provider_return.get('execution_banks', {})
    if (provider_entry.get('library') != 'ThreadManForKernel'
            or provider_entry.get('method') != 'sceKernelGetUserLevel'
            or u32(provider_entry.get('stub'), 'provider_calls.get_user_level.stub') != 0x08005698
            or entry_banks.get('java_thread_class') != 'jpcsp.Allegrex.compiler.RuntimeThread'
            or entry_banks.get('java_thread_name') != reference.get('runtime_thread', {}).get('name')
            or u32(entry_banks.get('compiled_cpu_identity'),
                   'provider_calls.enter.compiled_cpu_identity') != caller_cpu
            or u32(entry_banks.get('runtime_cpu_identity'),
                   'provider_calls.enter.runtime_cpu_identity') != caller_cpu
            or u32(entry_banks.get('processor_cpu_identity'),
                   'provider_calls.enter.processor_cpu_identity') != caller_cpu
            or u32(return_banks.get('compiled_cpu_identity'),
                   'provider_calls.return.compiled_cpu_identity') != caller_cpu
            or u32(return_banks.get('runtime_cpu_identity'),
                   'provider_calls.return.runtime_cpu_identity') != caller_cpu
            or u32(return_banks.get('processor_cpu_identity'),
                   'provider_calls.return.processor_cpu_identity') != caller_cpu
            or provider_return.get('result') != '0x00000004'
            or provider_return.get('compiled_result_in_caller_bank') is not True
            or u32(effective_input.get('raw_pinned_jpcsp_result'),
                   'provider_calls.explicit_get_user_level.raw_pinned_jpcsp_result') != 4
            or u32(effective_input.get('supplied_before_original_branch'),
                   'provider_calls.explicit_get_user_level.supplied_before_original_branch') != 8
            or u32(effective_input.get('caller_uid'), 'provider_calls.explicit_get_user_level.caller_uid')
            != caller_uid
            or u32(effective_input.get('caller_attr'), 'provider_calls.explicit_get_user_level.caller_attr')
            != caller_attr
            or u32(effective_input.get('nid'), 'provider_calls.explicit_get_user_level.nid') != 0xF6427665
            or effective_input.get('not_original_threadman_permission_qualification') is not True):
        raise ValueError('Original Power GetUserLevel raw/effective provider inputs are inconsistent')

    c949_traces = [item for item in reference.get('original_export_traces', [])
                   if item.get('export') == 'original.sceVshBridge.C949966C']
    if len(c949_traces) != 1:
        raise ValueError('Original Power report must contain exactly one C949966C instruction trace')
    c949_trace = c949_traces[0]
    c949_instructions = c949_trace.get('instructions', [])
    if (c949_trace.get('instruction_count') != len(POWER_C949_RAW_WORDS)
            or c949_trace.get('trace_truncated') is not False
            or len(c949_instructions) != len(POWER_C949_RAW_WORDS)):
        raise ValueError('Original C949966C execution trace is incomplete')
    c949_trace_words = list(POWER_C949_RAW_WORDS)
    for index, target_address in ((4, 0x08005698), (10, 0x08005A60)):
        raw_jump = u32(POWER_C949_RAW_WORDS[index], 'C949 raw JAL')
        jump_pc = c949_address + 4 * index
        if ((raw_jump & 0xFC000000) != 0x0C000000
                or ((jump_pc + 4) & 0xF0000000) != (target_address & 0xF0000000)):
            raise ValueError('Original C949 JAL relocation is outside its loaded jump region')
        c949_trace_words[index] = f'0x{((raw_jump & 0xFC000000) | ((target_address >> 2) & 0x03FFFFFF)):08x}'
    for index, (instruction, expected_word) in enumerate(zip(c949_instructions, c949_trace_words)):
        expected_pc = c949_address + 4 * index
        if (u32(instruction.get('pc'), 'original_export_traces.C949.pc') != expected_pc
                or word(instruction.get('opcode'), 'original_export_traces.C949.opcode') != expected_word
                or word(instruction.get('memory_word'), 'original_export_traces.C949.memory_word') != expected_word
                or instruction.get('instruction_class') != 'Processor.step'):
            raise ValueError('Original C949966C trace differs from its owned loaded instructions')
    if (word(c949_instructions[6].get('v0'), 'original_export_traces.C949.branch.v0') != '0x00000008'
            or word(c949_instructions[6].get('opcode'), 'original_export_traces.C949.branch.opcode')
            != '0x28430004'):
        raise ValueError('Original C949 permission branch did not consume the effective level 8')

    interpreter_execution = reference.get('interpreter_execution', {})
    guards = interpreter_execution.get('guarded_instruction_fetches_including_delay_slots', [])
    if (interpreter_execution.get('backend') != 'Processor.step on same scheduled RuntimeThread'
            or u32(interpreter_execution.get('top_level_steps'),
                   'interpreter_execution.top_level_steps') != 38
            or interpreter_execution.get('complete') is not True
            or interpreter_execution.get('c949_trace_complete') is not True
            or interpreter_execution.get('c949_instruction_count') != 18
            or interpreter_execution.get('terminal_helper_observed_before_execution') is not True
            or interpreter_execution.get('instruction_count') != 46
            or not isinstance(guards, list) or len(guards) != 46):
        raise ValueError('Original Power report lacks bounded same-thread Processor.step execution')
    guarded_by_pc: dict[int, list[tuple[int, dict]]] = {}
    for index, guard in enumerate(guards):
        pc = u32(guard.get('pc'), 'interpreter_execution.guarded.pc')
        guarded_by_pc.setdefault(pc, []).append((index, guard))

    def guarded_once(address: int, expected_word: str, field: str) -> int:
        matches = guarded_by_pc.get(address, [])
        if len(matches) != 1:
            raise ValueError('Original Processor.step trace does not uniquely fetch ' + field)
        index, guard = matches[0]
        if (word(guard.get('word'), field + '.word') != expected_word
                or word(guard.get('memory_word'), field + '.memory_word') != expected_word):
            raise ValueError('Original Processor.step fetched different bytes at ' + field)
        return index

    c949_guard_indices = [guarded_once(c949_address + 4 * index, expected_word,
                                       'interpreter_execution.C949')
                          for index, expected_word in enumerate(c949_trace_words)]
    provider_syscall_code = u32(provider_entry.get('syscall'), 'provider_calls.enter.syscall')
    if provider_syscall_code > 0xFFFFF:
        raise ValueError('Original GetUserLevel syscall code exceeds its Allegrex encoding')
    provider_syscall_word = f'0x{((provider_syscall_code << 6) | 0x0C):08x}'
    provider_stub_index = guarded_once(0x08005698, '0x03e00008',
                                       'interpreter_execution.GetUserLevel.stub')
    provider_syscall_index = guarded_once(0x0800569C, provider_syscall_word,
                                          'interpreter_execution.GetUserLevel.syscall')
    import_jump_index = guarded_once(0x08005A60, patched_stub[0],
                                     'interpreter_execution.Power.import')
    import_delay_index = guarded_once(0x08005A64, patched_stub[1],
                                      'interpreter_execution.Power.import.delay')
    power_guard_indices = [guarded_once(trace_entry + 4 * index, loaded_words[index],
                                        'interpreter_execution.Power.export')
                           for index in range(4)]
    helper_call_index = guarded_once(caller_ra - 8, '0x0320f809',
                                     'interpreter_execution.helper.JALR')
    helper_delay_index = guarded_once(caller_ra - 4, '0x00000000',
                                      'interpreter_execution.helper.delay')
    if (guards[helper_delay_index].get('slot') != 'delay'
            or guards[helper_delay_index].get('step') != guards[helper_call_index].get('step')
            or guards[power_guard_indices[3]].get('slot') != 'delay'
            or guards[power_guard_indices[3]].get('step') != guards[power_guard_indices[2]].get('step')
            or power_guard_indices != sorted(power_guard_indices)
            or not (helper_call_index < helper_delay_index < c949_guard_indices[0])):
        raise ValueError('Original caller link or Power store delay-slot execution is not witnessed')
    if (c949_guard_indices != sorted(c949_guard_indices)
            or not (c949_guard_indices[4] < provider_stub_index < provider_syscall_index
                    < c949_guard_indices[6] < c949_guard_indices[10]
                    < c949_guard_indices[11] < import_jump_index < import_delay_index
                    < power_guard_indices[0] < power_guard_indices[3] < c949_guard_indices[12])):
        raise ValueError('Original Power/provider execution order does not follow the C949 call path')

    summaries = [item for item in reference.get('calls', [])
                 if isinstance(item, dict) and item.get('case') == 'power_wakeup_summary']
    witnesses = [item for item in reference.get('calls', [])
                 if isinstance(item, dict) and item.get('case') == 'power_import_resolution_witness']
    routed_providers = [item for item in reference.get('calls', [])
                        if isinstance(item, dict) and item.get('case') == 'interpreter_routed_hle_dependency']
    if (len(summaries) != 1 or len(witnesses) != 1
            or len(routed_providers) != 1
            or witnesses[0].get('hle_provider') != 'scePowerSetWakeupCondition'
            or u32(witnesses[0].get('target'), 'calls.power_import_resolution_witness.target')
            != export_address):
        raise ValueError('Original Power report lacks its resolved-import or completed-call summary')
    routed_provider = routed_providers[0]
    if (u32(routed_provider.get('nid'), 'calls.interpreter_routed_hle_dependency.nid') != 0xF6427665
            or routed_provider.get('provider') != 'ThreadManForUser.sceKernelGetUserLevel'
            or u32(routed_provider.get('stub'), 'calls.interpreter_routed_hle_dependency.stub') != 0x08005698
            or u32(routed_provider.get('syscall_instruction'),
                   'calls.interpreter_routed_hle_dependency.syscall_instruction') != 0x0800569C
            or word(routed_provider.get('raw_result'),
                    'calls.interpreter_routed_hle_dependency.raw_result') != '0x00000004'
            or word(routed_provider.get('effective_input'),
                    'calls.interpreter_routed_hle_dependency.effective_input') != '0x00000008'
            or u32(routed_provider.get('cpu_identity'),
                   'calls.interpreter_routed_hle_dependency.cpu_identity') != caller_cpu
            or u32(routed_provider.get('caller_uid'),
                   'calls.interpreter_routed_hle_dependency.caller_uid') != caller_uid
            or u32(routed_provider.get('entry_sp'),
                   'calls.interpreter_routed_hle_dependency.entry_sp') != u32(provider_entry.get('sp'),
                   'provider_calls.enter.sp')
            or u32(routed_provider.get('entry_gp'),
                   'calls.interpreter_routed_hle_dependency.entry_gp') != caller_gp
            or u32(routed_provider.get('entry_k1'),
                   'calls.interpreter_routed_hle_dependency.entry_k1') != caller_k1
            or u32(routed_provider.get('pc_after_syscall_return'),
                   'calls.interpreter_routed_hle_dependency.pc_after_syscall_return')
            != c949_address + 0x18):
        raise ValueError('Original interpreter did not resume C949 with the witnessed permission-provider input')
    summary = summaries[0]
    if (summary.get('complete') is not True or summary.get('trace_complete') is not True
            or summary.get('abi_matched') is not True or summary.get('provider_input_witnessed') is not True
            or summary.get('provider_order') != reference.get('provider_order')
            or word(summary.get('result'), 'calls.power_wakeup_summary.result') != '0x00000000'
            or word(summary.get('global_before'), 'calls.power_wakeup_summary.global_before') != pre_write_word
            or word(summary.get('global_after'), 'calls.power_wakeup_summary.global_after') != args[0]):
        raise ValueError('Original Power summary does not bind captured ABI, provider, and state effects')

    validated = [{
        'case': call['label'], 'args': args, 'result': word(returned['result'], 'power_calls.return.result'),
        'global_before': word(returned['global_before'], 'power_calls.return.global_before'),
        'global_after': word(returned['global_after'], 'power_calls.return.global_after'),
        'original_entry': entry, 'original_return': returned,
        'power_module': module, 'power_trace': power_trace,
        'effective_user_level': 8,
    }]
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


def compare(reference_calls: list[dict], native: dict, family: str = 'registration') -> list[dict]:
    differences: list[dict] = []

    def check(case: str, field: str, expected: object, observed: object) -> None:
        if expected != observed:
            differences.append({'case': case, 'field': field,
                                'expected': expected, 'observed': observed})

    expected_schema = (NATIVE_SCHEMA if family == 'registration'
                       else 'psprecomp.vshbridge.power-wakeup.native.v1')
    check('report', 'schema', expected_schema, native.get('schema'))
    check('report', 'status', 'complete', native.get('status'))
    check('report', 'dispatch', 'Runtime.invoke_import', native.get('dispatch'))
    check('report', 'call_count', 3 if family == 'registration' else 1,
          len(native.get('calls', [])))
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

    if family == 'power-wakeup':
        if len(reference_calls) != 1 or len(native.get('calls', [])) != 1:
            return differences
        expected, observed = reference_calls[0], native['calls'][0]
        case = expected['case']
        args = expected['args']
        check(case, 'case', case, observed.get('case'))
        check(case, 'args', args, observed.get('args'))
        check(case, 'result', expected['result'], observed.get('result'))
        check(case, 'caller_uid', child_uid, observed.get('caller_uid'))
        check(case, 'user_level', 8, observed.get('user_level'))
        check(case, 'continuation', '0x0badf00c', observed.get('continuation'))
        check(case, 'context_preserved', True, observed.get('context_preserved'))
        check(case, 'callee_saved_preserved', True, observed.get('callee_saved_preserved'))
        check(case, 'wakeup_state_before.valid', False,
              observed.get('wakeup_state_before', {}).get('valid'))
        check(case, 'wakeup_state_before.value', None,
              observed.get('wakeup_state_before', {}).get('value'))
        check(case, 'wakeup_state_after.valid', True,
              observed.get('wakeup_state_after', {}).get('valid'))
        check(case, 'wakeup_state_after.value', expected['global_after'],
              observed.get('wakeup_state_after', {}).get('value'))
        check(case, 'stack_arg5_before', args[4], observed.get('stack_arg5_before'))
        check(case, 'stack_arg5_after', args[4], observed.get('stack_arg5_after'))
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
        check('report', 'final_wakeup_state.valid', True,
              native.get('final_wakeup_state', {}).get('valid'))
        check('report', 'final_wakeup_state.value', expected['global_after'],
              native.get('final_wakeup_state', {}).get('value'))
        return differences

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
    parser.add_argument('--family', choices=('registration', 'power-wakeup'), default='registration',
                        help='bounded native service family; default preserves DB7 registration')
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
    if args.family == 'registration':
        reference, reference_receipt, reference_calls = validate_reference(
            args.reference, args.reference_receipt, reference_runner)
    else:
        reference, reference_receipt, reference_calls = validate_power_reference(
            args.reference, args.reference_receipt, reference_runner)
    family, host, overlay_include, archives = validate_family(args.family_build)
    source_dir = Path(__file__).resolve().parent
    profile_dir = repo / 'tools/native_vsh'
    source = source_dir / 'native_fixture.cpp'
    profile = profile_dir / 'profile.hpp'
    source_snapshot = args.output / 'source-inputs'
    source_snapshot.mkdir()
    staged = {
        'native_fixture.cpp': source,
        'profile.hpp': profile,
    }
    if args.family == 'registration':
        adapter = profile_dir / 'bridge_registration.hpp'
        staged['bridge_registration.hpp'] = adapter
    else:
        adapter = profile_dir / 'power_wakeup.hpp'
        staged['power_wakeup.hpp'] = adapter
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
    profile_define = ('PSPRECOMP_VSH_BRIDGE_REGISTRATION_PROFILE=1'
                      if args.family == 'registration' else 'PSPRECOMP_VSH_POWER_WAKEUP_PROFILE=1')
    variants = (
        ('positive', None),
        ('wrong-return', 'PSPRECOMP_BRIDGE_INJECT_WRONG_RETURN=1'
         if args.family == 'registration' else 'PSPRECOMP_POWER_INJECT_WRONG_RETURN=1'),
        ('omitted-store', 'PSPRECOMP_BRIDGE_INJECT_OMITTED_STORE=1'
         if args.family == 'registration' else 'PSPRECOMP_POWER_INJECT_OMITTED_GLOBAL_STORE=1'),
    )
    for name, injected_define in variants:
        variant = args.output / name
        variant.mkdir()
        obj = variant / 'native_fixture.o'
        binary = variant / 'native-fixture'
        report_path = variant / 'report.json'
        command = [*common, '-D' + profile_define]
        if injected_define:
            command.append('-D' + injected_define)
        command += ['-c', builder.wsl_path(source_snapshot / 'native_fixture.cpp'),
                    '-o', builder.wsl_path(obj)]
        compiled = builder.run_wsl(command, capture=True, check=False)
        (variant / 'compile.stderr').write_text(compiled.stderr, encoding='utf-8', newline='\n')
        compile_records.append({'variant': name, 'command': command, 'exit_code': compiled.returncode,
                               'object_sha256': digest(obj) if obj.is_file() else None})
        if compiled.returncode != 0:
            raise RuntimeError('Native VSH fixture compile failed: ' + args.family + '/' + name)
        objects = [Path(item['path']) for item in family['objects']]
        link = ['/usr/bin/c++', '-pthread', '-o', builder.wsl_path(binary),
                builder.wsl_path(obj), *[builder.wsl_path(path) for path in objects],
                *[builder.wsl_path(path) for path in archives], '-lEGL', '-lGLESv2', *libraries]
        linked = builder.run_wsl(link, capture=True, check=False)
        (variant / 'link.stderr').write_text(linked.stderr, encoding='utf-8', newline='\n')
        link_records.append({'variant': name, 'command': link, 'exit_code': linked.returncode,
                             'binary_sha256': digest(binary) if binary.is_file() else None})
        if linked.returncode != 0:
            raise RuntimeError('Native VSH fixture link failed: ' + args.family + '/' + name)
        execute = [builder.wsl_path(binary), builder.wsl_path(input_file), builder.wsl_path(report_path)]
        executed = builder.run_wsl(execute, env={'SDL_AUDIODRIVER': 'dummy', 'SDL_VIDEODRIVER': 'dummy'},
                                   capture=True, check=False)
        (variant / 'process.stdout').write_text(executed.stdout, encoding='utf-8', newline='\n')
        (variant / 'process.stderr').write_text(executed.stderr, encoding='utf-8', newline='\n')
        run_records.append({'variant': name, 'command': execute, 'exit_code': executed.returncode,
                            'report_sha256': digest(report_path) if report_path.is_file() else None})
        if executed.returncode != 0 or not report_path.is_file():
            raise RuntimeError('Native VSH fixture execution failed: ' + args.family + '/' + name)
        native = json.loads(report_path.read_bytes())
        differences = compare(reference_calls, native, args.family)
        if name == 'positive' and differences:
            write_json(args.output / 'positive-differences.json', differences)
            raise RuntimeError('Native VSH ' + args.family + ' positive comparison differs')
        if name == 'wrong-return':
            if not any(item['case'] == reference_calls[0]['case'] and item['field'] == 'result'
                       for item in differences):
                raise RuntimeError('Wrong-return injection was not rejected for the witnessed success return')
        if name == 'omitted-store':
            expected_field = ('table_after' if args.family == 'registration'
                              else 'wakeup_state_after.value')
            if not any(item['case'] == reference_calls[0]['case'] and item['field'] == expected_field
                       for item in differences):
                raise RuntimeError('Omitted-store injection was not rejected for the captured state effect')
        write_json(variant / 'comparison.json', {'accepted': not differences,
                                                  'differences': differences})

    for name, path in staged.items():
        if digest(path) != source_hashes[name] or digest(source_snapshot / name) != source_hashes[name]:
            raise ValueError('A native fixture source input changed during the run: ' + name)

    receipt = {
        'schema': ('psprecomp.vshbridge.registration.native-build.v1' if args.family == 'registration'
                   else 'psprecomp.vshbridge.power-wakeup.native-build.v1'),
        'status': 'complete',
        'family': args.family,
        'qualification': ('three original DB7C3D5A branch cases through native Kernel scheduler and Runtime.invoke_import; conditional level-8 profile only'
                          if args.family == 'registration'
                          else 'one original C949966C -> Power BA566CD0 state write through native Kernel scheduler and Runtime.invoke_import; conditional level-8 profile only'),
        'runner_sha256': digest(Path(__file__).resolve()),
        'native_build_helper_sha256': digest(repo / 'tools/native_player/build_player.py'),
        'limitations': ([
            'No PSP hardware or original ThreadMan permission inheritance qualification.',
            'No callback invocation, notification, type query, or other VSH bridge exports are covered.',
            'The original callback IDs are opaque values; only the observed table slot/result branches are checked.',
            'No game, graphics device, GPU, or rendered frame was executed.',
        ] if args.family == 'registration' else [
            'Only the reached synchronous level-8 C949966C caller is covered; other caller levels and Power exports remain unsupported.',
            'Native pre-first-write state is invalid and carries no fabricated private BSS seed.',
            'No original ThreadMan permission inheritance or PSP hardware behavior is qualified.',
            'No game, graphics device, GPU, or rendered frame was executed.',
        ]),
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
        'reference_power_module_sha256': (reference['power_module']['prx_sha256']
                                         if args.family == 'power-wakeup' else None),
        'fixture_source_path': str(source.resolve()),
        'fixture_source_sha256': source_hashes['native_fixture.cpp'],
        'adapter_source_path': str(adapter.resolve()),
        'adapter_source_sha256': source_hashes['bridge_registration.hpp' if args.family == 'registration'
                                                 else 'power_wakeup.hpp'],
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
