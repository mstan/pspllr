#!/usr/bin/env python3
"""Adversarial tests of contract comparison and legal fixture construction."""
import copy
import unittest

from compare import compare
from run_native import fixture


class ContractComparisonTests(unittest.TestCase):
    def setUp(self):
        self.reference = {
            'status': 'complete', 'execution': 'original-firmware-interpreter',
            'calls': [{'case': 'invalid.head', 'nid': '0x9d9a5ba1', 'args': ['0x12345678'],
                       'result': '0x00000000', 'instructions': 123,
                       'pages': {'0x08007000': 123}, 'callee_saved_preserved': True,
                       'interrupt_state_preserved': True, 'continuation': '0x0badf00c'}],
            'memory_checks': [{'after_call': 1, 'address': '0x09000000', 'write': False,
                               'expected': '0x12345678', 'observed': '0x12345678'}]}
        self.native = {'dispatch': 'Runtime.invoke_import',
                       'calls': [{key: value for key, value in self.reference['calls'][0].items()
                                  if key in ('case', 'nid', 'result', 'callee_saved_preserved', 'continuation')}],
                       'memory_checks': copy.deepcopy(self.reference['memory_checks'])}

    def test_matching_observations(self):
        self.assertEqual(compare(self.reference, self.native), [])

    def test_injected_result_is_rejected(self):
        self.native['calls'][0]['result'] = '0x800200cb'
        self.assertEqual(compare(self.reference, self.native)[0]['field'], 'result')

    def test_payload_corruption_is_rejected(self):
        self.native['memory_checks'][0]['observed'] = '0x00000000'
        self.assertTrue(compare(self.reference, self.native))

    def test_missing_call_is_rejected(self):
        self.native['calls'].clear()
        self.assertTrue(compare(self.reference, self.native))

    def test_wrong_continuation_is_rejected(self):
        self.native['calls'][0]['continuation'] = '0x00000000'
        self.assertTrue(compare(self.reference, self.native))

    def test_nonexecuted_reference_is_rejected(self):
        self.reference['calls'][0]['instructions'] = 0
        self.assertTrue(compare(self.reference, self.native))

    def test_changed_interrupt_state_is_rejected(self):
        self.reference['calls'][0]['interrupt_state_preserved'] = False
        self.assertTrue(compare(self.reference, self.native))

    def test_opaque_uid_may_differ(self):
        self.reference['calls'][0].update(nid='0x237dbd4f', result='0x01010101')
        self.native['calls'][0].update(nid='0x237dbd4f', result='0x00000008')
        self.assertEqual(compare(self.reference, self.native), [])

    def test_two_live_objects_cannot_share_uid(self):
        self.test_opaque_uid_may_differ()
        self.reference['calls'].append(copy.deepcopy(self.reference['calls'][0]))
        self.reference['calls'][1].update(case='second', result='0x01010103')
        self.native['calls'].append(copy.deepcopy(self.native['calls'][0]))
        self.native['calls'][1]['case'] = 'second'
        self.assertTrue(compare(self.reference, self.native))

    def test_error_codes_are_not_normalized(self):
        self.reference['calls'][0].update(nid='0x237dbd4f', result='0x80020190')
        self.native['calls'][0].update(nid='0x237dbd4f', result='0x800200cb')
        self.assertTrue(compare(self.reference, self.native))

    def test_missing_memory_witness_rejected(self):
        self.reference['memory_checks'] = self.native['memory_checks'] = []
        self.assertTrue(compare(self.reference, self.native))

    def test_reference_bootstrap_must_complete(self):
        self.reference['status'] = 'error'
        with self.assertRaises(ValueError):
            fixture(self.reference)


if __name__ == '__main__':
    unittest.main()
