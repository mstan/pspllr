#!/usr/bin/env python3
"""Contract negatives that must survive opaque UID normalization."""
import copy
import unittest

from run_native import compare


class WorkareaComparisonTests(unittest.TestCase):
    def setUp(self):
        self.reference = {'status': 'complete', 'execution': 'original-firmware-interpreter', 'calls': [], 'workareas': []}
        self.native = {'status': 'complete', 'dispatch': 'Runtime.invoke_import', 'calls': [], 'workareas': []}
        for name, nid, left_result, right_result in [('caller.thread_id', '0x293b45b8', '0x000000ab', '0x00000101'),
                                                   ('plain.create', '0x19cff145', '0x00000000', '0x00000000')]:
            base = {'case': name, 'nid': nid, 'callee_saved_preserved': True, 'continuation': '0x0badf00c'}
            self.reference['calls'].append({**base, 'result': left_result, 'instructions': 5,
                                            'pages': {'0x08003000': 5}, 'interrupt_state_preserved': True})
            self.native['calls'].append({**base, 'result': right_result})
        self.reference['workareas'] = [{'case': 'plain.create', 'after_call': 2,
                                       'words': ['0x00000001', '0x000000ab', '0x00000200', '0x00000000',
                                                 '0x00000123', '0x00000000', '0x00000000', '0x00000000']}]
        self.native['workareas'] = copy.deepcopy(self.reference['workareas'])
        self.native['workareas'][0]['words'][1] = '0x00000101'
        self.native['workareas'][0]['words'][4] = '0x00000201'

    def test_legal_identity_mapping(self):
        self.assertEqual(compare(self.reference, self.native), [])

    def test_count_is_never_normalized_as_uid(self):
        self.native['workareas'][0]['words'][0] = '0x00000201'
        self.assertTrue(compare(self.reference, self.native))

    def test_wrong_owner(self):
        self.native['workareas'][0]['words'][1] = '0x00000102'
        self.assertTrue(compare(self.reference, self.native))

    def test_changed_attributes(self):
        self.native['workareas'][0]['words'][2] = '0x00000000'
        self.assertTrue(compare(self.reference, self.native))

    def test_changed_waiter_count(self):
        self.native['workareas'][0]['words'][3] = '0x00000001'
        self.assertTrue(compare(self.reference, self.native))

    def test_corrupt_padding(self):
        self.native['workareas'][0]['words'][7] = '0x12345678'
        self.assertTrue(compare(self.reference, self.native))

    def test_changed_return(self):
        self.native['calls'][1]['result'] = '0x800201ca'
        self.assertTrue(compare(self.reference, self.native))

    def test_missing_workarea(self):
        self.native['workareas'].clear()
        self.assertTrue(compare(self.reference, self.native))

    def test_bad_continuation(self):
        self.native['calls'][1]['continuation'] = '0x00000000'
        self.assertTrue(compare(self.reference, self.native))

    def test_broken_interpreter_witness(self):
        self.reference['calls'][1]['instructions'] = 0
        self.assertTrue(compare(self.reference, self.native))


if __name__ == '__main__':
    unittest.main()
