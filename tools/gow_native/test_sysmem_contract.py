#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Focused tests for the exact GoW SysMem contract fixture and comparator."""
from __future__ import annotations

import unittest

try:
    from .sysmem_contract import HARNESS_C, compare, fixture_text, inject_source, make_slot_reuse_source
except ImportError:
    from sysmem_contract import HARNESS_C, compare, fixture_text, inject_source, make_slot_reuse_source


def reference_fixture() -> dict:
    cases = [
        ('before.total', 0xF919F628, [], 0x00391600),
        ('before.largest', 0xA291F107, [], 0x00391600),
        ('low.one.allocate', 0x237DBD4F, [2, 0x09FFFC40, 0, 1, 0], 0x04298541),
        ('low.one.head', 0x9D9A5BA1, [0x04298541], 0x09C6D800),
        ('invalid.head', 0x9D9A5BA1, [0x12345678], 0),
    ]
    calls = []
    for index in range(35):
        case, nid, args, result = cases[index] if index < len(cases) else (f'fixture.{index}', 0xF919F628, [], 0x00391600)
        calls.append({'case': case, 'nid': f'0x{nid:08x}', 'args': [f'0x{x:08x}' for x in args],
                      'result': f'0x{result:08x}', 'instructions': 10,
                      'pages': {'0x08004000': 10}, 'callee_saved_preserved': True,
                      'interrupt_state_preserved': True, 'continuation': '0x0badf00c'})
    checks = [{'after_call': index, 'address': f'0x{0x09C6D800 + index * 4:08x}', 'write': index != 2,
               'expected': '0x715a390c', 'observed': '0x715a390c'} for index in range(1, 8)]
    return {'schema': 'psprecomp.sysmem.reference.v1', 'status': 'complete',
            'execution': 'original-firmware-interpreter', 'caller_sp': '0x09fffcc0',
            'caller_k1': '0x00000000', 'calls': calls, 'memory_checks': checks}


def native_fixture(reference: dict) -> dict:
    calls = []
    for call in reference['calls']:
        nid = call['nid']
        result = call['result']
        if nid == '0x237dbd4f' and int(result, 16) > 0:
            result = '0x00000001'
        calls.append({'case': call['case'], 'nid': nid, 'result': result,
                      'callee_saved_preserved': True, 'caller_k1_before': reference['caller_k1'],
                      'caller_k1_after': reference['caller_k1'], 'caller_k1_preserved': True,
                      'continuation': '0x0badf00c', 'hi_lo_preserved': True,
                      'fpr_callee_saved_preserved': True})
    return {'schema': 'psprecomp.gow.sysmem.native.v1', 'dispatch': 'rt_hle',
            'abi_model': {'interrupt_state': 'not-modeled-by-RtCtx'}, 'calls': calls,
            'memory_checks': [dict(item) for item in reference['memory_checks']]}


class SysMemContractTests(unittest.TestCase):
    def test_fixture_reconstructs_profile_and_call_arguments(self) -> None:
        fixture = fixture_text(reference_fixture()).splitlines()
        self.assertTrue(fixture[0].startswith('profile 09c6d800 00391600 09fffc40 09fffcc0 00000000 0badf00c'))
        self.assertIn('call low.one.allocate 237dbd4f 04298541 5 00000002 09fffc40 00000000 00000001 00000000', fixture)
        self.assertEqual(sum(row.startswith('memory ') for row in fixture), 7)

    def test_comparator_normalizes_live_uids_but_checks_payloads(self) -> None:
        reference = reference_fixture()
        self.assertEqual(compare(reference, native_fixture(reference)), [])
        native = native_fixture(reference)
        native['memory_checks'][0]['observed'] = '0x00000000'
        self.assertTrue(any(item['field'] == 'memory_checks' for item in compare(reference, native)))

    def test_comparator_rejects_injected_wrong_result(self) -> None:
        reference = reference_fixture()
        native = native_fixture(reference)
        native['calls'][4]['result'] = '0x800200cb'
        differences = compare(reference, native)
        self.assertTrue(any(item['case'] == 'invalid.head' and item['field'] == 'result' for item in differences))

    def test_injector_requires_every_exact_anchor(self) -> None:
        source = ('#include "rt_prof.h"\n'
                  'typedef struct { int x; } BootOptions;\n'
                  'int main(int argc, char **argv) {\n'
                  '    int boot = 0;\n'
                  '        else if (rt_debug_option(argc, argv, &i)) continue;\n'
                  '    if (extract) {\n')
        derived = inject_source(source)
        self.assertIn('rt_hle(&cpu, nid, "SysMemUserForUser", hle_name);', derived)
        with self.assertRaises(ValueError):
            inject_source(source.replace('    if (extract) {\n', '', 1))

    def test_freed_reference_uids_remain_translated_for_stale_checks(self) -> None:
        self.assertIn('handles[handle].actual_uid', HARNESS_C)
        self.assertNotIn('handle_count--', HARNESS_C)
        self.assertNotIn('handles[i - 1] = handles[i]', HARNESS_C)

    def test_slot_reuse_variant_restores_only_pinned_allocator_region(self) -> None:
        start = '/* --- objects ---------------------------------------------------------------- */\n'
        end = '/* --- user memory partition (first fit, sorted blocks) ---------------------- */'
        prepared = (start + 'static struct { ObjKind kind; int uid; void *p; } g_obj[MAX_OBJ];\n'
                    'static uint32_t g_next_object_uid = 1;\n' + end + '\n'
                    'static void hle_GetBlockHeadAddr(void) { RET(b ? b->addr : 0); }\n')
        upstream = (start + 'static struct { ObjKind kind; void *p; } g_obj[MAX_OBJ];\n'
                    'int k_obj_new(ObjKind kind, void *p) { return 1; }\n' + end + '\n'
                    'static void hle_GetBlockHeadAddr(void) { RET(b ? b->addr : 0); }\n')
        variant = make_slot_reuse_source(prepared, upstream)
        self.assertIn('static struct { ObjKind kind; void *p; } g_obj[MAX_OBJ];', variant)
        self.assertNotIn('g_next_object_uid', variant)
        self.assertIn('RET(b ? b->addr : 0);', variant)


if __name__ == '__main__':
    unittest.main()
