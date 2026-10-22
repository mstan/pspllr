#!/usr/bin/env python3
"""Compare the exercised allocator contract; only opaque positive UIDs vary."""
from __future__ import annotations

import argparse
import json
from pathlib import Path

from run_reference import digest, write


def compare(reference: dict, native: dict) -> list[dict]:
    differences = []

    def check(case: str, field: str, expected: object, observed: object) -> None:
        if expected != observed:
            differences.append({'case': case, 'field': field, 'expected': expected, 'observed': observed})

    check('report', 'reference.status', 'complete', reference.get('status'))
    check('report', 'reference.execution', 'original-firmware-interpreter', reference.get('execution'))
    check('report', 'native.dispatch', 'Runtime.invoke_import', native.get('dispatch'))
    expected_calls = reference.get('calls', [])
    observed_calls = native.get('calls', [])
    check('report', 'call_count', len(expected_calls), len(observed_calls))
    if not expected_calls:
        differences.append({'case': 'report', 'field': 'calls', 'expected': 'nonempty', 'observed': []})
    handles = {}
    for expected, observed in zip(expected_calls, observed_calls):
        name = expected['case']
        check(name, 'case', name, observed.get('case'))
        check(name, 'nid', expected['nid'], observed.get('nid'))
        check(name, 'reference.callee_saved_preserved', True, expected.get('callee_saved_preserved'))
        check(name, 'reference.interrupt_state_preserved', True, expected.get('interrupt_state_preserved'))
        check(name, 'native.callee_saved_preserved', True, observed.get('callee_saved_preserved'))
        check(name, 'native.continuation', '0x0badf00c', observed.get('continuation'))
        check(name, 'reference.continuation', '0x0badf00c', expected.get('continuation'))
        instructions = expected.get('instructions', 0)
        check(name, 'reference.interpreter_witness', True,
              instructions > 0 and sum(expected.get('pages', {}).values()) == instructions)
        expected_result = int(expected['result'], 16)
        observed_result = int(observed['result'], 16)
        if expected['nid'] == '0x237dbd4f' and 0 < expected_result < 0x80000000:
            check(name, 'allocated_uid_positive', True, 0 < observed_result < 0x80000000)
            # Handles are implementation-private identities, but distinct live
            # objects cannot collapse onto the same native identity.
            for original, replacement in handles.items():
                if original != expected_result:
                    check(name, 'live_uid_distinct', True, replacement != observed_result)
            handles[expected_result] = observed_result
        else:
            check(name, 'result', expected['result'], observed.get('result'))
        if expected['nid'] == '0xb6d61d02' and expected_result == 0:
            handles.pop(int(expected['args'][0], 16), None)
    check('report', 'memory_checks', reference.get('memory_checks'), native.get('memory_checks'))
    if not reference.get('memory_checks'):
        differences.append({'case': 'report', 'field': 'memory_checks', 'expected': 'nonempty', 'observed': []})
    return differences


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference', type=Path, required=True)
    parser.add_argument('--native', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    differences = compare(json.loads(args.reference.read_bytes()), json.loads(args.native.read_bytes()))
    receipt = {'schema': 'psprecomp.sysmem.comparison.v1', 'matched': not differences,
               'reference_sha256': digest(args.reference), 'native_sha256': digest(args.native),
               'normalization': 'positive allocation UIDs are opaque identities; all observed addresses, sizes and errors compare exactly',
               'differences': differences}
    write(args.output, json.dumps(receipt, indent=2) + '\n')
    print(json.dumps({'matched': not differences, 'differences': differences}))
    raise SystemExit(0 if not differences else 1)


if __name__ == '__main__':
    main()
