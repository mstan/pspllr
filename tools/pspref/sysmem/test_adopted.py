#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Adversarial checks using retained actual original/adopted observations."""
import argparse
import copy
import json
from pathlib import Path
import sys
import unittest

from run_adopted import compare


class Contract(unittest.TestCase):
    def setUp(self):
        if not globals().get('PAIRS'):self.skipTest('Requires retained evidence via --evidence-root')
        self.actual=copy.deepcopy(PAIRS[0][1]);self.reference=copy.deepcopy(PAIRS[0][0])

    def differences(self):
        d=self.actual;h=d['header']
        return compare(self.reference,d['rows'],h[8],h[11],d['memory_checks'],d['setup'],d['guards'])

    def test_two_actual_pairs(self):
        for r,d in PAIRS:
            h=d['header']
            self.assertEqual(compare(r,d['rows'],h[8],h[11],d['memory_checks'],d['setup'],d['guards']),[])

    def test_missing_original_payload_rejected(self):
        self.reference['memory_checks'].pop()
        with self.assertRaisesRegex(ValueError,'payload witnesses'):self.differences()

    def test_reordered_original_payload_rejected(self):
        self.reference['memory_checks'].reverse()
        with self.assertRaisesRegex(ValueError,'payload witnesses'):self.differences()

    def test_missing_original_fetch_rejected(self):
        self.reference['calls'][4]['pages']={}
        with self.assertRaisesRegex(ValueError,'instruction/ABI witness'):self.differences()

    def test_wrong_original_nid_rejected(self):
        self.reference['calls'][4]['nid']='0x00000000'
        with self.assertRaisesRegex(ValueError,'instruction/ABI witness'):self.differences()

    def test_wrong_error(self):
        self.actual['rows'][13]['result']=0
        self.assertTrue(self.differences())

    def test_wrong_arguments(self):
        self.actual['rows'][4]['args'][3]=258
        self.assertTrue(self.differences())

    def test_stale_uid_reused(self):
        self.actual['rows'][17]['result']=self.actual['rows'][2]['result']
        self.assertTrue(self.differences())

    def test_wrong_placement(self):
        self.actual['rows'][26]['result']+=256
        self.assertTrue(self.differences())

    def test_wrong_payload(self):
        self.actual['memory_checks'][2]['observed']^=1
        self.assertTrue(self.differences())

    def test_wrong_abi(self):
        self.actual['rows'][7]['abi_mismatch']=1
        self.assertTrue(self.differences())

    def test_wrong_guard(self):
        self.actual['guards'][8]^=1
        self.assertTrue(self.differences())

    def test_nonpage_relocation(self):
        self.actual['header'][8]+=256
        self.assertTrue(self.differences())

    def test_time_reversal(self):
        self.actual['rows'][3]['after_us']=self.actual['rows'][3]['before_us']-1
        self.assertTrue(self.differences())

    def test_missing_call(self):
        self.actual['rows'].pop()
        self.assertTrue(self.differences())

    def test_missing_setup(self):
        self.actual['setup']=[]
        self.assertTrue(self.differences())


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--evidence-root',type=Path,required=True);args=p.parse_args()
    PAIRS=[]
    for i in (1,2):
        d=json.loads((args.evidence_root/f'adopted-sysmem-pair-{i:02}/receipt.json').read_bytes())
        PAIRS.append((json.loads(Path(d['reference']['path']).read_bytes()),d))
    unittest.main(argv=[sys.argv[0]],verbosity=2)
