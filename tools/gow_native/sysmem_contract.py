#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run the frozen SysMem reference cases through the exact GoW rt_hle dispatcher.

The source tree, firmware-derived references, and all build products stay outside
the repository. The runner derives one rt_main.c copy with guarded anchors and
links it against the existing Release objects; it never rebuilds generated game
translation units or edits the donor checkout.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from typing import Any


PIN = 'ef886b037bf936921835f563e03008dea87dfa3e'
PINNED_RT_MAIN_SHA256 = 'f0b658e6d5db4e9b2187127a05255991dfa72db4a8a8ada4a90aae43ceae502e'
PREPARED_SOURCE_HASHES = {
    'runtime/rt_hle.c': {
        'original_sha256': '595dacb71e97f3dc8c3b51387ab4ca4a9fa988af8ee7d8ad43ad4ed518c43ae0',
        'derived_sha256': 'dc5df5b54f9a153d08d28f1df938c7c73f142cd305068af2122c86ca5e1edd0e',
    },
    'runtime/rt_thread.c': {
        'original_sha256': '6ae23f6e51dd82b31d7776d12fbd552bdca9078ae48a129e1ce44d31dcb6ec04',
        'derived_sha256': '625c07ffc4ea1a19fa2cd2cefcff1e7927691aa171901879288c5f797f286603',
    },
}
NAMES = {
    0xF919F628: 'sceKernelTotalFreeMemSize',
    0xA291F107: 'sceKernelMaxFreeMemSize',
    0x237DBD4F: 'sceKernelAllocPartitionMemory',
    0x9D9A5BA1: 'sceKernelGetBlockHeadAddr',
    0xB6D61D02: 'sceKernelFreePartitionMemory',
}
EXPECTED_CASES = 35
EXPECTED_MEMORY_CHECKS = 7
OUTPUT_PREFIX = Path(r'G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022\allocator-contract-')


def digest(path: Path) -> str:
    h = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def write_json(path: Path, value: Any) -> None:
    path.write_text(json.dumps(value, indent=2, sort_keys=True) + '\n', encoding='utf-8', newline='\n')


def require_reference(reference: dict[str, Any]) -> None:
    if reference.get('schema') != 'psprecomp.sysmem.reference.v1':
        raise ValueError('Expected a pspref SysMem reference v1 record')
    if reference.get('status') != 'complete' or reference.get('execution') != 'original-firmware-interpreter':
        raise ValueError('Only complete original-firmware-interpreter references are accepted')
    calls = reference.get('calls')
    checks = reference.get('memory_checks')
    if not isinstance(calls, list) or len(calls) != EXPECTED_CASES:
        raise ValueError(f'The bounded fixture must contain exactly {EXPECTED_CASES} calls')
    if not isinstance(checks, list) or len(checks) != EXPECTED_MEMORY_CHECKS:
        raise ValueError(f'The bounded fixture must contain exactly {EXPECTED_MEMORY_CHECKS} payload checks')
    for call in calls:
        nid = int(call['nid'], 16)
        if nid not in NAMES:
            raise ValueError(f'Fixture includes an unapproved SysMem NID: {call["nid"]}')
        if not call.get('callee_saved_preserved') or not call.get('interrupt_state_preserved'):
            raise ValueError(f'Reference ABI observations did not pass for {call["case"]}')
        if call.get('continuation') != '0x0badf00c':
            raise ValueError(f'Unexpected caller continuation for {call["case"]}')
        if not call.get('instructions', 0) or sum(call.get('pages', {}).values()) != call.get('instructions'):
            raise ValueError(f'No interpreter execution witness for {call["case"]}')
        if not re.fullmatch(r'[A-Za-z0-9._-]+', call['case']):
            raise ValueError('Fixture case names must be simple ASCII tokens')
    by_name = {call['case']: call for call in calls}
    start = int(by_name['low.one.head']['result'], 16)
    total = int(by_name['before.total']['result'], 16)
    largest = int(by_name['before.largest']['result'], 16)
    end = start + total
    if total != largest:
        raise ValueError('The measured reference profile is not one contiguous free extent')
    if not 0x08804000 <= start < end <= 0x0A000000 or ((start | end | total) & 0xFF):
        raise ValueError('Measured reference extent is outside the supported aligned user partition')
    alloc = by_name['low.one.allocate']
    if len(alloc.get('args', [])) != 5:
        raise ValueError('The low allocation fixture must use the five observed ABI arguments')
    name_addr = int(alloc['args'][1], 16)
    if not 0x08000000 <= name_addr <= 0x09FFFFDF:
        raise ValueError('Observed allocation name pointer is outside mapped guest memory')
    caller_sp = int(reference['caller_sp'], 16)
    caller_k1 = int(reference['caller_k1'], 16)
    if not 0x08000000 <= caller_sp <= 0x09FFFFFC:
        raise ValueError('Observed caller stack pointer is outside mapped guest memory')
    if any(not isinstance(check.get('after_call'), int) or not 1 <= check['after_call'] <= len(calls)
           for check in checks):
        raise ValueError('Payload observation has an invalid call boundary')
    for check in checks:
        address = int(check['address'], 16)
        if not 0x08000000 <= address <= 0x09FFFFFC:
            raise ValueError('Payload observation address is outside mapped guest memory')
        if check.get('observed') != check.get('expected'):
            raise ValueError('Reference payload observation failed')
    if caller_k1 > 0xFFFFFFFF:
        raise ValueError('Observed caller k1 is outside 32-bit range')


def fixture_text(reference: dict[str, Any]) -> str:
    """Encode one private reference as the tiny harness protocol."""
    require_reference(reference)
    by_name = {call['case']: call for call in reference['calls']}
    start = int(by_name['low.one.head']['result'], 16)
    size = int(by_name['before.total']['result'], 16)
    name_addr = int(by_name['low.one.allocate']['args'][1], 16)
    continuation = int(reference['calls'][0]['continuation'], 16)
    rows = [f'profile {start:08x} {size:08x} {name_addr:08x} '
            f'{int(reference["caller_sp"], 16):08x} {int(reference["caller_k1"], 16):08x} {continuation:08x}']
    checks_by_call: dict[int, list[dict[str, Any]]] = {}
    for check in reference['memory_checks']:
        checks_by_call.setdefault(check['after_call'], []).append(check)
    for index, call in enumerate(reference['calls'], 1):
        nid = int(call['nid'], 16)
        args = [int(arg, 16) for arg in call['args']]
        rows.append(' '.join([f'call {call["case"]}', f'{nid:08x}', f'{int(call["result"], 16):08x}',
                              str(len(args)), *(f'{arg:08x}' for arg in args)]))
        for check in checks_by_call.get(index, []):
            rows.append(f'memory {index} {int(check["address"], 16):08x} '
                        f'{int(check["expected"], 16):08x} {int(bool(check["write"]))}')
    return '\n'.join(rows) + '\n'


def compare(reference: dict[str, Any], native: dict[str, Any]) -> list[dict[str, Any]]:
    """Compare actual dispatcher output; allocation UIDs alone are opaque."""
    require_reference(reference)
    differences: list[dict[str, Any]] = []

    def check(case: str, field: str, expected: Any, observed: Any) -> None:
        if expected != observed:
            differences.append({'case': case, 'field': field, 'expected': expected, 'observed': observed})

    check('report', 'schema', 'psprecomp.gow.sysmem.native.v1', native.get('schema'))
    check('report', 'dispatch', 'rt_hle', native.get('dispatch'))
    check('report', 'abi_model.interrupt_state', 'not-modeled-by-RtCtx',
          native.get('abi_model', {}).get('interrupt_state'))
    expected_calls = reference['calls']
    observed_calls = native.get('calls', [])
    check('report', 'call_count', len(expected_calls), len(observed_calls))
    if len(observed_calls) != len(expected_calls):
        return differences
    live_handles: dict[int, int] = {}
    for expected, observed in zip(expected_calls, observed_calls):
        name = expected['case']
        check(name, 'case', name, observed.get('case'))
        check(name, 'nid', expected['nid'], observed.get('nid'))
        check(name, 'reference.callee_saved_preserved', True, expected.get('callee_saved_preserved'))
        check(name, 'reference.interrupt_state_preserved', True, expected.get('interrupt_state_preserved'))
        check(name, 'native.callee_saved_preserved', True, observed.get('callee_saved_preserved'))
        check(name, 'native.caller_k1_preserved', True, observed.get('caller_k1_preserved'))
        check(name, 'native.continuation', '0x0badf00c', observed.get('continuation'))
        check(name, 'reference.continuation', '0x0badf00c', expected.get('continuation'))
        check(name, 'native.hi_lo_preserved', True, observed.get('hi_lo_preserved'))
        check(name, 'native.fpr_callee_saved_preserved', True, observed.get('fpr_callee_saved_preserved'))
        check(name, 'native.caller_k1_value', reference['caller_k1'], observed.get('caller_k1_before'))
        check(name, 'native.caller_k1_after', reference['caller_k1'], observed.get('caller_k1_after'))
        expected_result = int(expected['result'], 16)
        observed_result = int(observed['result'], 16)
        nid = int(expected['nid'], 16)
        if nid == 0x237DBD4F and 0 < expected_result < 0x80000000:
            check(name, 'allocated_uid_positive', True, 0 < observed_result < 0x80000000)
            for ref_uid, actual_uid in live_handles.items():
                if ref_uid != expected_result:
                    check(name, 'live_uid_distinct', True, actual_uid != observed_result)
            live_handles[expected_result] = observed_result
        else:
            check(name, 'result', expected['result'], observed.get('result'))
        if nid == 0xB6D61D02 and expected_result == 0:
            live_handles.pop(int(expected['args'][0], 16), None)
    check('report', 'memory_checks', reference['memory_checks'], native.get('memory_checks'))
    if not native.get('memory_checks'):
        differences.append({'case': 'report', 'field': 'memory_checks', 'expected': 'nonempty', 'observed': []})
    return differences


HARNESS_C = r'''/* Generated into a private derived rt_main.c; uses the donor's actual rt_hle. */
#include <errno.h>
#include <inttypes.h>

typedef struct { uint32_t reference_uid, actual_uid; } SysMemHandle;

static int contract_u32(const char *text, int base, uint32_t *value) {
    char *end = NULL;
    unsigned long parsed;
    if (!text || !*text) return 0;
    errno = 0;
    parsed = strtoul(text, &end, base);
    if (errno || !end || *end || parsed > UINT32_MAX) return 0;
    *value = (uint32_t)parsed;
    return 1;
}

static const char *contract_name(uint32_t nid) {
    switch (nid) {
    case 0xF919F628u: return "sceKernelTotalFreeMemSize";
    case 0xA291F107u: return "sceKernelMaxFreeMemSize";
    case 0x237DBD4Fu: return "sceKernelAllocPartitionMemory";
    case 0x9D9A5BA1u: return "sceKernelGetBlockHeadAddr";
    case 0xB6D61D02u: return "sceKernelFreePartitionMemory";
    default: return NULL;
    }
}

static int contract_handle_find(SysMemHandle *items, unsigned count, uint32_t reference_uid) {
    for (unsigned i = 0; i < count; ++i)
        if (items[i].reference_uid == reference_uid) return (int)i;
    return -1;
}

static int run_sysmem_contract(const char *fixture_path, const char *output_path, int inject_wrong_head) {
    FILE *fixture = NULL, *output = NULL;
    char line[2048];
    uint32_t mem_start = 0, mem_size = 0, name_address = 0, caller_sp = 0, caller_k1 = 0, continuation = 0;
    uint32_t call_count = 0, memory_count = 0;
    char calls[64][640], memories[16][320];
    /* Keep freed UIDs mapped so stale references still reach the freed native UID. */
    SysMemHandle handles[64];
    unsigned handle_count = 0;
    int have_profile = 0;

    fixture = fopen(fixture_path, "rb");
    if (!fixture) { fprintf(stderr, "sysmem fixture open failed\n"); return 2; }
    if (!rt_mem) rt_mem_init();
    rt_hle_init(RT_HLE_BOOT, 0, 0);

    while (fgets(line, sizeof(line), fixture)) {
        char *context = NULL;
        char *op = strtok_s(line, " \t\r\n", &context);
        if (!op) continue;
        if (!strcmp(op, "profile")) {
            char *tokens[6];
            for (unsigned i = 0; i < 6; ++i) tokens[i] = strtok_s(NULL, " \t\r\n", &context);
            if (have_profile || !tokens[5] || strtok_s(NULL, " \t\r\n", &context) ||
                !contract_u32(tokens[0], 16, &mem_start) || !contract_u32(tokens[1], 16, &mem_size) ||
                !contract_u32(tokens[2], 16, &name_address) || !contract_u32(tokens[3], 16, &caller_sp) ||
                !contract_u32(tokens[4], 16, &caller_k1) || !contract_u32(tokens[5], 16, &continuation) ||
                mem_start < 0x08804000u || mem_start >= 0x0A000000u || !mem_size ||
                (mem_start & 0xFFu) || (mem_size & 0xFFu) ||
                mem_start + mem_size < mem_start || mem_start + mem_size > 0x0A000000u ||
                name_address < 0x08000000u || name_address > 0x09FFFFDFu ||
                caller_sp < 0x08000000u || caller_sp > 0x09FFFFFCu) {
                fclose(fixture); return 3;
            }
            have_profile = 1;
            k_mem_init(mem_start, mem_start + mem_size);
            {
                static const char name[] = "PSPRecomp-contract";
                for (unsigned i = 0; i < sizeof(name); ++i) rt_w8(name_address + i, (uint8_t)name[i]);
            }
        } else if (!strcmp(op, "call")) {
            char *case_name = strtok_s(NULL, " \t\r\n", &context);
            char *nid_text = strtok_s(NULL, " \t\r\n", &context);
            char *expected_text = strtok_s(NULL, " \t\r\n", &context);
            char *count_text = strtok_s(NULL, " \t\r\n", &context);
            uint32_t nid, expected_result, argument_count;
            uint32_t args[6] = { 0 };
            const char *hle_name;
            RtCtx cpu, before;
            int preserved = 1, k1_preserved, hilo_preserved, fpr_saved;
            if (!have_profile || call_count >= 64 || !case_name || !nid_text || !expected_text || !count_text ||
                !contract_u32(nid_text, 16, &nid) || !contract_u32(expected_text, 16, &expected_result) ||
                !contract_u32(count_text, 10, &argument_count) || argument_count > 6) {
                fclose(fixture); return 4;
            }
            hle_name = contract_name(nid);
            if (!hle_name) { fclose(fixture); return 5; }
            for (uint32_t i = 0; i < argument_count; ++i) {
                char *arg_text = strtok_s(NULL, " \t\r\n", &context);
                if (!contract_u32(arg_text, 16, &args[i])) { fclose(fixture); return 6; }
            }
            if (strtok_s(NULL, " \t\r\n", &context)) { fclose(fixture); return 7; }
            if ((nid == 0x9D9A5BA1u || nid == 0xB6D61D02u) && argument_count) {
                int handle = contract_handle_find(handles, handle_count, args[0]);
                if (handle >= 0) args[0] = handles[handle].actual_uid;
            }
            rt_ctx_init(&cpu);
            cpu.r[29] = caller_sp;
            cpu.r[27] = caller_k1;
            cpu.r[31] = continuation;
            cpu.r[28] = 0x13579BDFu;
            cpu.r[30] = 0x2468ACE0u;
            cpu.r[2] = 0xCAFEBABEu;
            cpu.r[3] = 0xC001D00Du;
            for (unsigned reg = 16; reg <= 23; ++reg) cpu.r[reg] = 0x12340000u + reg;
            cpu.hi = 0x89ABCDEFu;
            cpu.lo = 0x76543210u;
            cpu.fcr31 = 0x01810000u;
            cpu.fpcond = 1;
            for (unsigned reg = 20; reg <= 31; ++reg) cpu.fpr[reg].i = 0x3F000000u + reg;
            for (uint32_t i = 0; i < argument_count; ++i) cpu.r[4 + i] = args[i];
            before = cpu;
            rt_hle(&cpu, nid, "SysMemUserForUser", hle_name);
            if (inject_wrong_head && !strcmp(case_name, "invalid.head")) cpu.r[2] = 0x800200CBu;
            for (unsigned reg = 16; reg <= 23; ++reg) preserved &= cpu.r[reg] == before.r[reg];
            preserved &= cpu.r[28] == before.r[28] && cpu.r[29] == before.r[29] && cpu.r[30] == before.r[30];
            for (unsigned reg = 20; reg <= 31; ++reg) preserved &= cpu.fpr[reg].i == before.fpr[reg].i;
            k1_preserved = cpu.r[27] == before.r[27];
            hilo_preserved = cpu.hi == before.hi && cpu.lo == before.lo;
            fpr_saved = 1;
            for (unsigned reg = 20; reg <= 31; ++reg) fpr_saved &= cpu.fpr[reg].i == before.fpr[reg].i;
            if (nid == 0x237DBD4Fu && (int32_t)expected_result > 0 && (int32_t)cpu.r[2] > 0) {
                if (handle_count >= 64 || contract_handle_find(handles, handle_count, expected_result) >= 0) {
                    fclose(fixture); return 8;
                }
                handles[handle_count].reference_uid = expected_result;
                handles[handle_count].actual_uid = cpu.r[2];
                handle_count++;
            }
            if (snprintf(calls[call_count], sizeof(calls[call_count]),
                         "{\"case\":\"%s\",\"nid\":\"0x%08x\",\"result\":\"0x%08x\","
                         "\"callee_saved_preserved\":%s,\"caller_k1_before\":\"0x%08x\","
                         "\"caller_k1_after\":\"0x%08x\",\"caller_k1_preserved\":%s,"
                         "\"continuation\":\"0x%08x\",\"hi_lo_preserved\":%s,"
                         "\"fpr_callee_saved_preserved\":%s}",
                         case_name, nid, cpu.r[2], preserved ? "true" : "false", before.r[27], cpu.r[27],
                         k1_preserved ? "true" : "false", cpu.r[31], hilo_preserved ? "true" : "false",
                         fpr_saved ? "true" : "false") >= (int)sizeof(calls[call_count])) {
                fclose(fixture); return 9;
            }
            call_count++;
        } else if (!strcmp(op, "memory")) {
            char *after_text = strtok_s(NULL, " \t\r\n", &context);
            char *address_text = strtok_s(NULL, " \t\r\n", &context);
            char *expected_text = strtok_s(NULL, " \t\r\n", &context);
            char *write_text = strtok_s(NULL, " \t\r\n", &context);
            uint32_t after_call, address, expected, write_value, observed;
            if (memory_count >= 16 || !after_text || !address_text || !expected_text || !write_text ||
                strtok_s(NULL, " \t\r\n", &context) || !contract_u32(after_text, 10, &after_call) ||
                !contract_u32(address_text, 16, &address) || !contract_u32(expected_text, 16, &expected) ||
                !contract_u32(write_text, 10, &write_value) || write_value > 1 || after_call != call_count ||
                address < 0x08000000u || address > 0x09FFFFFCu) {
                fclose(fixture); return 10;
            }
            if (write_value) rt_w32(address, expected);
            observed = rt_r32(address);
            snprintf(memories[memory_count], sizeof(memories[memory_count]),
                     "{\"after_call\":%u,\"address\":\"0x%08x\",\"write\":%s,"
                     "\"expected\":\"0x%08x\",\"observed\":\"0x%08x\"}",
                     after_call, address, write_value ? "true" : "false", expected, observed);
            memory_count++;
        } else {
            fclose(fixture); return 11;
        }
    }
    fclose(fixture);
    if (!have_profile || call_count != 35 || memory_count != 7) return 12;
    output = fopen(output_path, "wb");
    if (!output) { fprintf(stderr, "sysmem output open failed\n"); return 13; }
    fprintf(output, "{\"schema\":\"psprecomp.gow.sysmem.native.v1\",\"dispatch\":\"rt_hle\","
                    "\"abi_model\":{\"interrupt_state\":\"not-modeled-by-RtCtx\"},"
                    "\"injection\":\"%s\",\"calls\":[", inject_wrong_head ? "invalid-head-result" : "none");
    for (uint32_t i = 0; i < call_count; ++i) fprintf(output, "%s%s", i ? "," : "", calls[i]);
    fprintf(output, "],\"memory_checks\":[");
    for (uint32_t i = 0; i < memory_count; ++i) fprintf(output, "%s%s", i ? "," : "", memories[i]);
    fprintf(output, "]}\n");
    if (fclose(output)) return 14;
    return 0;
}
'''


def inject_source(original: str) -> str:
    """Add the private CLI without changing any donor file or helper semantics."""
    inserts = [
        ('int main(int argc, char **argv) {',
         HARNESS_C + '\n\nint main(int argc, char **argv) {'),
        ('    int boot = 0;\n',
         '    int boot = 0;\n    const char *sysmem_contract_fixture = NULL, *sysmem_contract_output = NULL;\n'
         '    int sysmem_contract_inject = 0;\n'),
        ('        else if (rt_debug_option(argc, argv, &i)) continue;\n',
         '        else if (!strcmp(argv[i], "--sysmem-contract") && i + 2 < argc) {\n'
         '            sysmem_contract_fixture = argv[++i]; sysmem_contract_output = argv[++i];\n'
         '        }\n'
         '        else if (!strcmp(argv[i], "--sysmem-contract-inject-invalid-head")) sysmem_contract_inject = 1;\n'
         '        else if (rt_debug_option(argc, argv, &i)) continue;\n'),
        ('    if (extract) {\n',
         '    if (sysmem_contract_inject && !sysmem_contract_fixture) return 64;\n'
         '    if (sysmem_contract_fixture) {\n'
         '        if (image || cases || boot || extract) return 64;\n'
         '        return run_sysmem_contract(sysmem_contract_fixture, sysmem_contract_output, sysmem_contract_inject);\n'
         '    }\n'
         '    if (extract) {\n'),
    ]
    derived = original
    for anchor, replacement in inserts:
        count = derived.count(anchor)
        if count != 1:
            raise ValueError(f'Donor rt_main.c anchor must occur once: {anchor.splitlines()[0]!r}, found {count}')
        derived = derived.replace(anchor, replacement, 1)
    return derived


def require_prepared_donor(source: Path, git: str, adaptation_receipt: Path) -> dict[str, Any]:
    head = subprocess.run([git, '-C', str(source), 'rev-parse', 'HEAD'], capture_output=True, check=True).stdout.decode().strip()
    if head != PIN:
        raise ValueError(f'Expected pinned exact-game donor {PIN}, found {head}')
    receipt = json.loads(adaptation_receipt.read_bytes())
    if receipt.get('schema') != 'psprecomp.exact-game-adaptation.v1' or receipt.get('pin') != PIN:
        raise ValueError('Adaptation receipt does not describe the pinned exact-game source')
    if Path(receipt.get('source', '')).resolve() != source.resolve():
        raise ValueError('Adaptation receipt source path does not match the selected donor tree')
    receipt_changes = {item.get('path'): item for item in receipt.get('changes', []) if item.get('path')}
    if set(receipt_changes) != set(PREPARED_SOURCE_HASHES):
        raise ValueError('Adaptation receipt must bind exactly rt_hle.c and rt_thread.c')
    for relative, hashes in PREPARED_SOURCE_HASHES.items():
        item = receipt_changes[relative]
        if any(item.get(key) != value for key, value in hashes.items()):
            raise ValueError(f'Adaptation receipt has an unexpected source identity for {relative}')
    changed = subprocess.run([git, '-C', str(source), 'diff', '--name-only', PIN, '--'],
                             capture_output=True, check=True).stdout.decode().splitlines()
    if set(changed) != set(PREPARED_SOURCE_HASHES):
        raise ValueError(f'Prepared donor has unexpected changed paths: {changed}')
    hle_path = source / 'runtime/rt_hle.c'
    thread_path = source / 'runtime/rt_thread.c'
    main_path = source / 'runtime/rt_main.c'
    main_from_pin = subprocess.run([git, '-C', str(source), 'show', f'{PIN}:runtime/rt_main.c'],
                                   capture_output=True, check=True).stdout
    main_hash = digest(main_path)
    if hashlib.sha256(main_from_pin).hexdigest() != PINNED_RT_MAIN_SHA256 or main_hash != PINNED_RT_MAIN_SHA256:
        raise ValueError('rt_main.c must remain byte-identical to the pinned donor revision')
    for relative, hashes in PREPARED_SOURCE_HASHES.items():
        if digest(source / relative) != hashes['derived_sha256']:
            raise ValueError(f'Prepared source does not match its exact receipt hash: {relative}')
    hle_text = hle_path.read_text(encoding='utf-8')
    thread_text = thread_path.read_text(encoding='utf-8')
    if 'rt_abort(RT_ABORT_HLE, nid, c->r[31], name);' not in hle_text or 'c->r[2] = 0;\n        c->r[3] = 0;' in hle_text:
        raise ValueError('Prepared unknown-import abort behavior is missing or regressed')
    if 'static struct { ObjKind kind; int uid; void *p; } g_obj[MAX_OBJ];' not in thread_text or \
       'static uint32_t g_next_object_uid = 1;' not in thread_text:
        raise ValueError('Prepared stale-UID identity protection is missing or regressed')
    if thread_text.count('RET(b ? b->addr : 0);') != 1:
        raise ValueError('Prepared unknown/freed block-head null result is missing or ambiguous')
    return {'head': head, 'rt_main_sha256': main_hash, 'rt_hle_sha256': digest(hle_path),
            'rt_thread_sha256': digest(thread_path), 'adaptation_receipt': str(adaptation_receipt.resolve()),
            'adaptation_receipt_sha256': digest(adaptation_receipt)}


def make_slot_reuse_source(prepared: str, pinned_upstream: str) -> str:
    """Restore only the pinned object-slot allocator for a private rejection build."""
    start = '/* --- objects ---------------------------------------------------------------- */\n'
    end = '/* --- user memory partition (first fit, sorted blocks) ---------------------- */'
    if prepared.count(start) != 1 or pinned_upstream.count(start) != 1 or \
       prepared.count(end) != 1 or pinned_upstream.count(end) != 1:
        raise ValueError('rt_thread.c slot-reuse probe anchors changed or are ambiguous')
    prepared_start, prepared_end = prepared.index(start), prepared.index(end)
    upstream_start, upstream_end = pinned_upstream.index(start), pinned_upstream.index(end)
    derived = prepared[:prepared_start] + pinned_upstream[upstream_start:upstream_end] + prepared[prepared_end:]
    if 'static struct { ObjKind kind; void *p; } g_obj[MAX_OBJ];' not in derived or \
       'static uint32_t g_next_object_uid' in derived or \
       derived.count('RET(b ? b->addr : 0);') != 1:
        raise ValueError('Slot-reuse probe must restore pinned UID reuse and retain corrected null-head behavior')
    return derived


def vs_environment(output: Path, base_env: dict[str, str]) -> tuple[dict[str, str], Path, Path]:
    vs_root = Path(r'C:\Program Files\Microsoft Visual Studio\2022\Community')
    vcvars = vs_root / 'VC/Auxiliary/Build/vcvars64.bat'
    if not vcvars.is_file():
        raise FileNotFoundError(f'Missing Visual Studio x64 setup: {vcvars}')
    environment_batch = output / 'capture-vs-environment.cmd'
    environment_batch.write_text(f'@echo off\r\ncall "{vcvars}" >nul\r\n'
                                  'if errorlevel 1 exit /b %errorlevel%\r\nset\r\n',
                                  encoding='ascii', newline='')
    result = subprocess.run([os.environ.get('COMSPEC', r'C:\Windows\System32\cmd.exe'),
                             '/d', '/c', str(environment_batch)],
                            capture_output=True, env=base_env)
    if result.returncode:
        raise RuntimeError(f'Visual Studio environment initialization failed ({result.returncode}): '
                           f'{result.stderr.decode("mbcs", errors="replace")[-1000:]}')
    initialized = base_env.copy()
    for line in result.stdout.decode('mbcs', errors='replace').splitlines():
        if '=' in line and not line.startswith('='):
            key, value = line.split('=', 1)
            initialized[key] = value
    for key in list(initialized):
        if any(marker in key.upper() for marker in ('TOKEN', 'SECRET', 'PASSWORD', 'CREDENTIAL', 'AES_KEY')):
            initialized.pop(key, None)
    cl = shutil.which('cl.exe', path=initialized.get('PATH'))
    linker = shutil.which('link.exe', path=initialized.get('PATH'))
    if not cl or not linker:
        raise FileNotFoundError('vcvars64 did not expose cl.exe and link.exe')
    return initialized, Path(cl), Path(linker)


def read_tlog(path: Path) -> list[str]:
    return path.read_text(encoding='utf-16le', errors='replace').splitlines()


def compile_command_from_tlog(tlog: Path, original_source: Path, derived_source: Path, output: Path,
                              *, stem: str) -> tuple[list[str], str]:
    lines = read_tlog(tlog)
    selected: str | None = None
    original_norm = os.path.normcase(str(original_source.resolve()))
    for index, line in enumerate(lines[:-1]):
        source_line = line.lstrip('\ufeff')
        if source_line.startswith('^'):
            source_line = source_line[1:]
        if os.path.normcase(source_line) == original_norm:
            selected = lines[index + 1]
            break
    if selected is None:
        raise ValueError(f'Could not find {original_source.name} in the frozen Release compile log')
    original_token = str(original_source.resolve())
    if not selected.lower().endswith(original_token.lower()):
        raise ValueError('Frozen rt_main compiler command changed its final source argument')
    derived_line = selected[:-len(original_token)] + f'"{derived_source.resolve()}"'
    fo_value = f'/Fo"{output.resolve()}' + '\\\\' + '"'
    fd_value = f'/Fd"{output.resolve()}\\{stem}-vc143.pdb"'
    derived_line = re.sub(r'(?i)/Fo"[^"]*"', lambda _: fo_value, derived_line, count=1)
    derived_line = re.sub(r'(?i)/Fd"[^"]*"', lambda _: fd_value, derived_line, count=1)
    if derived_line == selected or not re.search(r'(?i)/Fo"', derived_line) or not re.search(r'(?i)/Fd"', derived_line):
        raise ValueError('Could not redirect object and compiler PDB paths')
    rsp = output / f'compile-{stem}.rsp'
    rsp.write_text(derived_line + '\n', encoding='utf-8', newline='\n')
    return ['cl.exe', '@' + str(rsp)], derived_line


def direct_link_inputs(tlog: Path, build: Path) -> list[Path]:
    lines = read_tlog(tlog)
    if len(lines) < 4:
        raise ValueError('Frozen Release link log is incomplete')
    candidates = list(lines[2:])
    for match in re.finditer(r'(?i)(?:"([^"\r\n]+\.(?:obj|res))"|([^\s]+\.res))', lines[1]):
        candidates.append(match.group(1) or match.group(2))
    result: list[Path] = []
    seen: set[str] = set()
    for candidate in candidates:
        value = candidate.strip().strip('"')
        if Path(value).suffix.lower() not in {'.obj', '.res'}:
            continue
        path = Path(value)
        if not path.is_absolute():
            path = build / path
        path = path.resolve()
        key = os.path.normcase(str(path))
        if key in seen:
            continue
        if not path.is_file():
            raise FileNotFoundError(f'Frozen link input is missing: {path}')
        seen.add(key)
        result.append(path)
    return result


def link_response(tlog: Path, output: Path, build: Path, *, stem: str = 'contract',
                  derived_main_obj: Path, derived_thread_obj: Path | None = None
                  ) -> tuple[Path, list[str], list[dict[str, str]]]:
    lines = read_tlog(tlog)
    if len(lines) < 4:
        raise ValueError('Frozen Release link log is incomplete')
    args = lines[1]
    replacements = [
        (r'(?i)/OUT:"[^"]+"', f'/OUT:"{output / f"gow-sysmem-{stem}.exe"}"'),
        (r'(?i)/PDB:"[^"]+"', f'/PDB:"{output / f"gow-sysmem-{stem}.pdb"}"'),
        (r'(?i)/IMPLIB:"[^"]+"', f'/IMPLIB:"{output / f"gow-sysmem-{stem}.lib"}"'),
    ]
    for pattern, replacement in replacements:
        args, count = re.subn(pattern, lambda _: replacement, args, count=1)
        if count != 1:
            raise ValueError(f'Frozen Release link log missing {pattern}')
    objects = lines[2:]
    main_matches = [index for index, line in enumerate(objects)
                    if line.replace('/', '\\').lower().endswith('gow_rt.dir\\release\\rt_main.obj')]
    if len(main_matches) != 1:
        raise ValueError(f'Expected one rt_main.obj link input, found {len(main_matches)}')
    original_main = build / 'gow_rt.dir/Release/rt_main.obj'
    objects[main_matches[0]] = str(derived_main_obj.resolve())
    if derived_thread_obj is not None:
        thread_matches = [index for index, line in enumerate(objects)
                          if line.replace('/', '\\').lower().endswith('gow_rt.dir\\release\\rt_thread.obj')]
        if len(thread_matches) != 1:
            raise ValueError(f'Expected one rt_thread.obj link input, found {len(thread_matches)}')
        objects[thread_matches[0]] = str(derived_thread_obj.resolve())
    rsp = output / f'link-{stem}.rsp'
    rsp.write_text('\n'.join([args, *objects]) + '\n', encoding='utf-8', newline='\n')
    linked: list[dict[str, str]] = []
    original_inputs = direct_link_inputs(tlog, build)
    for path in original_inputs:
        normalized = os.path.normcase(str(path))
        if normalized == os.path.normcase(str(original_main.resolve())):
            actual = derived_main_obj.resolve()
            role = 'derived-harness'
        elif derived_thread_obj is not None and path.name.lower() == 'rt_thread.obj':
            actual = derived_thread_obj.resolve()
            role = 'derived-slot-reuse-probe'
        else:
            actual = path
            role = 'donor-object'
        if not actual.is_file():
            raise FileNotFoundError(f'Linked input is missing: {actual}')
        linked.append({'path': str(actual), 'sha256': digest(actual), 'role': role})
    expected_count = len(original_inputs)
    if len(linked) != expected_count:
        raise ValueError('Unable to construct one hash record for every direct link input')
    rsp_text = rsp.read_text(encoding='utf-8')
    for path in (derived_main_obj, derived_thread_obj):
        if path is not None and str(path.resolve()) not in rsp_text:
            raise ValueError(f'Link response does not reference derived object {path}')
    response_paths: list[Path] = []
    response_candidates = list(objects)
    for match in re.finditer(r'(?i)(?:"([^"\r\n]+\.(?:obj|res))"|([^\s]+\.res))', args):
        response_candidates.append(match.group(1) or match.group(2))
    for candidate in response_candidates:
        value = candidate.strip().strip('"')
        if Path(value).suffix.lower() not in {'.obj', '.res'}:
            continue
        path = Path(value)
        if not path.is_absolute():
            path = build / path
        response_paths.append(path.resolve())
    response_keys = [os.path.normcase(str(path)) for path in response_paths]
    linked_keys = [os.path.normcase(item['path']) for item in linked]
    if len(response_keys) != len(set(response_keys)) or set(response_keys) != set(linked_keys):
        raise ValueError('Hashed link inputs do not exactly match the emitted response file')
    return rsp, ['/MACHINE:X64', '@' + str(rsp)], linked


def run_process(command: list[str], *, cwd: Path, env: dict[str, str], output: Path, label: str) -> None:
    result = subprocess.run(command, cwd=cwd, env=env, capture_output=True)
    (output / f'{label}.stdout').write_bytes(result.stdout)
    (output / f'{label}.stderr').write_bytes(result.stderr)
    if result.returncode:
        raise RuntimeError(f'{label} failed with exit code {result.returncode}; see {output / (label + ".stderr")}')


def select_profile(response: Path, linked: list[dict[str, str]], profile_path: Path | None,
                   source_info: dict[str, Any]) -> dict | None:
    if profile_path is None:
        return None
    profile = json.loads(profile_path.read_bytes())
    if (profile.get('schema') != 'psprecomp.gow.profile-build.v1' or profile.get('pin') != PIN or
            profile.get('prepared_identity') != source_info or profile.get('game_id') != 'UCUS98653' or
            profile.get('changed_generated_files') != ['code_059.c', 'module_info.c']):
        raise ValueError('Selected game profile does not match the prepared native source')
    lines = response.read_text(encoding='utf-8').splitlines()
    for name, expected in profile['objects'].items():
        object_name = Path(name).stem + '.obj'
        path = profile_path.parent / object_name
        if digest(path) != expected:
            raise ValueError('Selected profile object changed: ' + name)
        matches = [index for index, line in enumerate(lines[1:], 1)
                   if Path(line.strip('"')).name.lower() == object_name.lower()]
        records = [item for item in linked if Path(item['path']).name.lower() == object_name.lower()]
        if len(matches) != 1 or len(records) != 1:
            raise ValueError('Selected profile object is not unique in the link closure')
        lines[matches[0]] = '"' + str(path.resolve()) + '"'
        records[0].update(path=str(path.resolve()), sha256=expected, role='selected-game-profile')
    response.write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')
    return {'path': str(profile_path.resolve()), 'sha256': digest(profile_path),
            'game_id': profile['game_id'], 'executable_sha256': profile['executable_sha256']}


def run(args: argparse.Namespace) -> dict[str, Any]:
    output = args.output.resolve()
    if output.drive.upper() != 'G:' or not str(output).lower().startswith(str(OUTPUT_PREFIX).lower()):
        raise ValueError(f'Private harness output must be under {OUTPUT_PREFIX}')
    output.mkdir(parents=True, exist_ok=False)
    for name in ('tmp', 'appdata', 'localappdata', 'home', 'cache'):
        (output / name).mkdir()
    env = os.environ.copy()
    env.update({'TEMP': str(output / 'tmp'), 'TMP': str(output / 'tmp'), 'TMPDIR': str(output / 'tmp'),
                'APPDATA': str(output / 'appdata'), 'LOCALAPPDATA': str(output / 'localappdata'),
                'HOME': str(output / 'home'), 'PYTHONPYCACHEPREFIX': str(output / 'cache' / 'pycache')})
    for name in ('CL', '_CL_', 'LINK', '_LINK_'):
        env.pop(name, None)
    if any(Path(env[name]).drive.upper() == 'C:' for name in ('TEMP', 'TMP', 'TMPDIR', 'APPDATA', 'LOCALAPPDATA', 'HOME')):
        raise ValueError('Build and scratch paths must stay off C:')

    git = shutil.which('git')
    if not git:
        raise FileNotFoundError('git.exe is required to verify the pinned donor revision')
    source = args.source.resolve()
    adaptation_receipt = args.adaptation_receipt.resolve()
    source_info = require_prepared_donor(source, git, adaptation_receipt)
    build = source / 'build/cmake_full'
    main_source = source / 'runtime/rt_main.c'
    main_obj = build / 'gow_rt.dir/Release/rt_main.obj'
    baseline_exe = build / 'Release/gow_rt_UCUS98653_full.exe'
    hle_obj = build / 'gow_rt.dir/Release/rt_hle.obj'
    thread_obj = build / 'gow_rt.dir/Release/rt_thread.obj'
    for path in (baseline_exe, main_obj, hle_obj, thread_obj):
        if not path.is_file():
            raise FileNotFoundError(path)
    link_inputs = direct_link_inputs(build / 'gow_rt.dir/Release/gow_rt.tlog/link.command.1.tlog', build)
    normalized_inputs = {os.path.normcase(str(path)) for path in link_inputs}
    required_inputs = {os.path.normcase(str(path.resolve())) for path in (main_obj, hle_obj, thread_obj)}
    if not required_inputs.issubset(normalized_inputs):
        raise ValueError('Frozen direct link inputs do not contain rt_main.obj, rt_hle.obj and rt_thread.obj')
    baseline_inputs = [{'path': str(path), 'sha256': digest(path)} for path in link_inputs]
    baseline_input_hashes = {os.path.normcase(item['path']): item['sha256'] for item in baseline_inputs}
    baseline_core = {str(baseline_exe): digest(baseline_exe)}
    baseline_core.update({str(path): digest(path) for path in (main_obj, hle_obj, thread_obj)})
    main_text = main_source.read_text(encoding='utf-8')
    derived_source = output / 'rt_main_contract.c'
    derived_source.write_text(inject_source(main_text), encoding='utf-8', newline='\n')
    derived_hash = digest(derived_source)

    initialized_env, cl_path, link_path = vs_environment(output, env)
    cl_tlog = build / 'gow_rt.dir/Release/gow_rt.tlog/CL.command.1.tlog'
    link_tlog = build / 'gow_rt.dir/Release/gow_rt.tlog/link.command.1.tlog'
    compile_invocation, compile_line = compile_command_from_tlog(
        cl_tlog, main_source, derived_source, output, stem='rt-main-contract')
    compile_invocation[0] = str(cl_path)
    run_process(compile_invocation, cwd=build, env=initialized_env, output=output, label='compile')
    derived_obj = output / 'rt_main_contract.obj'
    if not derived_obj.is_file():
        raise FileNotFoundError(f'Compiler did not produce the derived main object: {derived_obj}')
    link_rsp, link_invocation, positive_linked_inputs = link_response(
        link_tlog, output, build, stem='contract', derived_main_obj=derived_obj)
    selected_profile = select_profile(link_rsp, positive_linked_inputs, args.profile_build, source_info)
    link_invocation[0] = str(link_path)
    link_invocation[1] = '@' + str(link_rsp)
    run_process(link_invocation, cwd=build, env=initialized_env, output=output, label='link')
    executable = output / 'gow-sysmem-contract.exe'

    comparisons = []
    references = [('reference-05', args.reference_05.resolve()), ('reference-06', args.reference_06.resolve())]
    for label, reference_path in references:
        reference = json.loads(reference_path.read_bytes())
        fixture_path = output / f'{label}.fixture.txt'
        fixture_path.write_text(fixture_text(reference), encoding='ascii', newline='\n')
        native_path = output / f'{label}.native.json'
        run_process([str(executable), '--sysmem-contract', str(fixture_path), str(native_path)],
                    cwd=output, env=initialized_env, output=output, label=f'{label}-run')
        native = json.loads(native_path.read_bytes())
        differences = compare(reference, native)
        comparison = {'schema': 'psprecomp.gow.sysmem.comparison.v1', 'matched': not differences,
                      'reference_sha256': digest(reference_path), 'fixture_sha256': digest(fixture_path),
                      'native_sha256': digest(native_path),
                      'normalization': 'positive live allocation UIDs are opaque; all other results and payload observations compare exactly',
                      'differences': differences}
        comparison_path = output / f'{label}.comparison.json'
        write_json(comparison_path, comparison)
        if differences:
            raise RuntimeError(f'{label} actual-dispatch comparison failed: {json.dumps(differences[:8])}')
        comparisons.append({'label': label, 'reference': str(reference_path), 'fixture': str(fixture_path),
                            'native': str(native_path), 'comparison': str(comparison_path),
                            'reference_sha256': digest(reference_path), 'fixture_sha256': digest(fixture_path),
                            'native_sha256': digest(native_path), 'matched': True})

    reference_path = args.reference_05.resolve()
    reference = json.loads(reference_path.read_bytes())
    fixture_path = output / 'reference-05.fixture.txt'
    injected_path = output / 'reference-05.injected-native.json'
    run_process([str(executable), '--sysmem-contract', str(fixture_path), str(injected_path),
                 '--sysmem-contract-inject-invalid-head'], cwd=output, env=initialized_env,
                output=output, label='injected-run')
    injected_differences = compare(reference, json.loads(injected_path.read_bytes()))
    injected_comparison = {'schema': 'psprecomp.gow.sysmem.comparison.v1', 'matched': not injected_differences,
                           'reference_sha256': digest(reference_path), 'native_sha256': digest(injected_path),
                           'differences': injected_differences}
    write_json(output / 'reference-05.injected-comparison.json', injected_comparison)
    if not any(item.get('case') == 'invalid.head' and item.get('field') == 'result'
               for item in injected_differences):
        raise RuntimeError('Injected wrong-result probe was not rejected at invalid.head/result')

    upstream_thread = subprocess.run([git, '-C', str(source), 'show', f'{PIN}:runtime/rt_thread.c'],
                                     capture_output=True, check=True).stdout
    upstream_thread_text = upstream_thread.decode('utf-8')
    if hashlib.sha256(upstream_thread).hexdigest() != PREPARED_SOURCE_HASHES['runtime/rt_thread.c']['original_sha256']:
        raise ValueError('Pinned upstream rt_thread.c does not match the adaptation receipt input hash')
    reuse_source = make_slot_reuse_source((source / 'runtime/rt_thread.c').read_text(encoding='utf-8'),
                                          upstream_thread_text)
    reuse_source_path = output / 'rt_thread_slot_reuse_probe.c'
    reuse_source_path.write_text(reuse_source, encoding='utf-8', newline='\n')
    reuse_source_hash = digest(reuse_source_path)
    reuse_compile, reuse_compile_line = compile_command_from_tlog(
        cl_tlog, source / 'runtime/rt_thread.c', reuse_source_path, output, stem='rt-thread-slot-reuse')
    reuse_compile[0] = str(cl_path)
    run_process(reuse_compile, cwd=build, env=initialized_env, output=output, label='compile-slot-reuse')
    reuse_obj = output / 'rt_thread_slot_reuse_probe.obj'
    if not reuse_obj.is_file():
        raise FileNotFoundError(f'Compiler did not produce the slot-reuse object: {reuse_obj}')
    reuse_link_rsp, reuse_link, reuse_linked_inputs = link_response(
        link_tlog, output, build, stem='slot-reuse-probe', derived_main_obj=derived_obj,
        derived_thread_obj=reuse_obj)
    select_profile(reuse_link_rsp, reuse_linked_inputs, args.profile_build, source_info)
    reuse_link[0] = str(link_path)
    reuse_link[1] = '@' + str(reuse_link_rsp)
    run_process(reuse_link, cwd=build, env=initialized_env, output=output, label='link-slot-reuse')
    reuse_executable = output / 'gow-sysmem-slot-reuse-probe.exe'
    reuse_native_path = output / 'reference-05.slot-reuse-native.json'
    run_process([str(reuse_executable), '--sysmem-contract', str(fixture_path), str(reuse_native_path)],
                cwd=output, env=initialized_env, output=output, label='slot-reuse-run')
    reuse_differences = compare(reference, json.loads(reuse_native_path.read_bytes()))
    reuse_mismatch = next((item for item in reuse_differences
                           if item.get('case') == 'low.reused.stale_head' and item.get('field') == 'result'), None)
    if reuse_mismatch is None or reuse_mismatch.get('expected') == reuse_mismatch.get('observed'):
        raise RuntimeError('Slot-reuse negative probe did not reject low.reused.stale_head/result')
    reuse_comparison = {'schema': 'psprecomp.gow.sysmem.comparison.v1', 'matched': False,
                        'expected_negative': True, 'reference_sha256': digest(reference_path),
                        'native_sha256': digest(reuse_native_path), 'differences': reuse_differences}
    reuse_comparison_path = output / 'reference-05.slot-reuse-comparison.json'
    write_json(reuse_comparison_path, reuse_comparison)

    source_info_after = require_prepared_donor(source, git, adaptation_receipt)
    if source_info_after != source_info:
        raise RuntimeError('Prepared source or adaptation receipt changed during private build')
    if {os.path.normcase(str(path)): digest(path) for path in link_inputs} != baseline_input_hashes:
        raise RuntimeError('A direct donor object or resource input changed during private linking')
    if {str(path): digest(path) for path in (baseline_exe, main_obj, hle_obj, thread_obj)} != baseline_core:
        raise RuntimeError('Baseline executable or core donor object changed during private harness build')
    receipt = {
        'schema': 'psprecomp.gow.exact-sysmem-contract-build.v1',
        'pin': PIN,
        'source': str(source),
        'source_identity': source_info,
        'adaptation_receipt': {'path': str(adaptation_receipt), 'sha256': source_info['adaptation_receipt_sha256']},
        'selected_game_profile': selected_profile,
        'donor_objects': baseline_inputs,
        'baseline_executable': {'path': str(baseline_exe), 'sha256': baseline_core[str(baseline_exe)]},
        'derived': {'source': str(derived_source), 'source_sha256': derived_hash,
                    'object': str(derived_obj), 'object_sha256': digest(derived_obj),
                    'executable': str(executable), 'executable_sha256': digest(executable),
                    'linked_inputs': positive_linked_inputs},
        'negative_slot_reuse_probe': {
            'source': str(reuse_source_path), 'source_sha256': reuse_source_hash,
            'upstream_rt_thread_sha256': hashlib.sha256(upstream_thread).hexdigest(),
            'object': str(reuse_obj), 'object_sha256': digest(reuse_obj),
            'executable': str(reuse_executable), 'executable_sha256': digest(reuse_executable),
            'linked_inputs': reuse_linked_inputs,
            'native': str(reuse_native_path), 'native_sha256': digest(reuse_native_path),
            'comparison': str(reuse_comparison_path), 'rejected': True, 'difference': reuse_mismatch},
        'toolchain': {'cl': str(cl_path), 'cl_version': initialized_env.get('VCToolsVersion'),
                      'link': str(link_path), 'compile_source_sha256': digest(main_source),
                      'compile_flags_from': str(cl_tlog), 'compile_command': compile_invocation,
                      'compile_response_sha256': digest(output / 'compile-rt-main-contract.rsp'),
                      'compile_line': compile_line, 'link_inputs_from': str(link_tlog),
                      'link_command': link_invocation, 'link_response_sha256': digest(link_rsp),
                      'slot_reuse_compile_command': reuse_compile,
                      'slot_reuse_compile_response_sha256': digest(output / 'compile-rt-thread-slot-reuse.rsp'),
                      'slot_reuse_compile_line': reuse_compile_line,
                      'slot_reuse_link_command': reuse_link,
                      'slot_reuse_link_response_sha256': digest(reuse_link_rsp)},
        'scratch_environment': {name: initialized_env[name] for name in
                                ('TEMP', 'TMP', 'TMPDIR', 'APPDATA', 'LOCALAPPDATA', 'HOME', 'PYTHONPYCACHEPREFIX')},
        'dispatch_contract': {'entry': 'rt_hle(&cpu, nid, "SysMemUserForUser", exact_registered_function_name)',
                              'allocator': 'actual rt_thread.c SysMem handlers and k_mem_init/k_alloc/k_free',
                              'memory_profile': 'measured reference single free extent supplied to k_mem_init',
                              'reference_abi': 'original callee-saved, caller k1, continuation and CP0 interrupt observations checked',
                              'native_abi_limit': 'donor RtCtx has no CP0 Status/interrupt-state field; reported as not modeled',
                              'uid_tolerance': 'positive live partition UIDs are opaque; reference-to-native mappings persist after free so stale-handle probes exercise actual donor lifetime behavior',
                              'scope': '35 original-firmware calls, seven payload observations; no game or graphics execution'},
        'comparisons': comparisons,
        'injected_rejection': {'native': str(injected_path),
                               'comparison': str(output / 'reference-05.injected-comparison.json'),
                               'rejected': True,
                               'difference': next(item for item in injected_differences
                                                 if item.get('case') == 'invalid.head' and item.get('field') == 'result')},
        'slot_reuse_rejection': {'native': str(reuse_native_path),
                                 'comparison': str(reuse_comparison_path),
                                 'rejected': True, 'difference': reuse_mismatch},
        'harness_sha256': digest(Path(__file__).resolve()),
    }
    write_json(output / 'receipt.json', receipt)
    return receipt


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True, help='Private pinned GoW upstream source tree')
    parser.add_argument('--adaptation-receipt', type=Path, required=True,
                        help='Private receipt that binds the exact prepared source hashes')
    parser.add_argument('--reference-05', type=Path, required=True)
    parser.add_argument('--reference-06', type=Path, required=True)
    parser.add_argument('--profile-build', type=Path, help='selected corrected game-profile receipt')
    parser.add_argument('--output', type=Path, required=True, help='New G:/Temp/Codex/.../allocator-contract-* folder')
    args = parser.parse_args()
    try:
        receipt = run(args)
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f'sysmem contract harness failed: {error}', file=sys.stderr)
        return 1
    print(json.dumps({'status': 'matched', 'comparisons': receipt['comparisons'],
                      'injected_rejection': receipt['injected_rejection']['difference'],
                      'executable_sha256': receipt['derived']['executable_sha256'],
                      'receipt': str(args.output.resolve() / 'receipt.json')}))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
