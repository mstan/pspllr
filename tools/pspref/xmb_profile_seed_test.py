#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise private-profile replay boundaries with authored disposable files."""
import argparse
import ctypes
import json
import os
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import xmb_profile_seed as seed
from xmb_foundation import checked,pin,write


class SeedBoundary(unittest.TestCase):
    def setUp(self):
        if not globals().get('OUTPUT'):self.skipTest('Use --output for fresh retained fixture data')
        self.root=OUTPUT/self._testMethodName;self.root.mkdir()
        self.build={'sha256':'1'*64};self.foundation={'sha256':'2'*64}
        self.data={'schema':'psprecomp.xmb-debug-session.v1','status':'captured',
            'muted':True,'headless':True,'games_hardware_or_owner_profile_used':False,
            'native_terminated_by_harness':True,'native_exit_code':1,'server_exit_code':0,
            'native_pid':12345,'build':self.build,'foundation':self.foundation}
        self.receipt=self.root/'receipt.json'
        directory=self.root/'nand/flash1/registry';directory.mkdir(parents=True)
        (directory/'authored.bin').write_bytes(b'test')
        (self.root/'memstick').mkdir();(self.root/'memstick/authored.bin').write_bytes(b'data')
        (self.root/'ignored-debug-output').write_bytes(b'excluded')

    def freeze(self):
        write(self.receipt,self.data)
        with patch.object(seed,'process_live',return_value=False):
            return seed.freeze_seed(self.receipt,self.build,self.foundation)

    def test_only_persistent_files_and_hashes(self):
        result=self.freeze()
        self.assertEqual(len(result['files']),2);self.assertEqual(result['bytes'],8)
        for row in result['files']:checked(Path(row['source']['path']),row['source']['sha256'])
        self.assertFalse(result['save_state_or_guest_memory_used'])

    def test_running_metadata_rejected(self):
        self.data['status']='running'
        with self.assertRaisesRegex(ValueError,'terminal isolated'):self.freeze()

    def test_owner_profile_rejected(self):
        self.data['games_hardware_or_owner_profile_used']=True
        with self.assertRaisesRegex(ValueError,'terminal isolated'):self.freeze()

    def test_changed_build_rejected(self):
        self.data['build']={'sha256':'3'*64}
        with self.assertRaisesRegex(ValueError,'build/foundation'):self.freeze()

    def test_changed_foundation_rejected(self):
        self.data['foundation']={'sha256':'3'*64}
        with self.assertRaisesRegex(ValueError,'build/foundation'):self.freeze()

    def test_missing_exit_rejected(self):
        self.data.pop('native_exit_code')
        with self.assertRaisesRegex(ValueError,'terminal isolated'):self.freeze()

    def test_bad_pid_rejected(self):
        self.data['native_pid']=0
        with self.assertRaisesRegex(ValueError,'live or has invalid'):self.freeze()

    def test_actual_current_process_rejected(self):
        self.assertTrue(seed.process_live(os.getpid()))
        self.data['native_pid']=os.getpid();write(self.receipt,self.data)
        with self.assertRaisesRegex(ValueError,'live or has invalid'):
            seed.freeze_seed(self.receipt,self.build,self.foundation)

    def test_nested_repository_marker_rejected(self):
        (self.root/'memstick/.git').write_text('authored rejection marker')
        with self.assertRaisesRegex(ValueError,'nested repository'):self.freeze()

    def test_reparse_observation_rejected(self):
        # Exercise the Windows attribute guard without creating an actual link.
        original=Path.lstat
        def observed(path,*args,**kwargs):
            if path.name=='authored.bin':return SimpleNamespace(st_file_attributes=0x400)
            return original(path,*args,**kwargs)
        with patch.object(Path,'lstat',observed),self.assertRaisesRegex(ValueError,'reparse point'):
            self.freeze()

    def test_file_bound(self):
        with patch.object(seed,'MAX_FILES',1),self.assertRaisesRegex(ValueError,'storage'):
            self.freeze()

    def test_byte_bound(self):
        with patch.object(seed,'MAX_BYTES',3),self.assertRaisesRegex(ValueError,'storage'):
            self.freeze()

    def test_depth_bound(self):
        (self.root/'home'/('/'.join('d'+str(i) for i in range(14)))).mkdir(parents=True)
        with self.assertRaisesRegex(ValueError,'tree exceeds'):self.freeze()

    def test_mutation_after_freeze_rejected(self):
        row=self.freeze()['files'][0]
        Path(row['source']['path']).write_bytes(b'changed')
        with self.assertRaisesRegex(ValueError,'Pinned input changed'):
            checked(Path(row['source']['path']),row['source']['sha256'])


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output',type=Path,required=True);args=parser.parse_args()
    OUTPUT=args.output.resolve()
    if OUTPUT.exists():raise ValueError('Use fresh retained test output')
    OUTPUT.mkdir(parents=True)
    for name in ('xmb_profile_seed.py','xmb_profile_seed_test.py'):
        (OUTPUT/name).write_bytes(Path(__file__).with_name(name).read_bytes())
    result=unittest.TextTestRunner(verbosity=2).run(unittest.defaultTestLoader.loadTestsFromTestCase(SeedBoundary))
    write(OUTPUT/'receipt.json',{'schema':'psprecomp.xmb-profile-seed-tests.v1',
        'status':'passed' if result.wasSuccessful() else 'failed','tests_run':result.testsRun,
        'failures':len(result.failures),'errors':len(result.errors),
        'sources':[pin(OUTPUT/n) for n in ('xmb_profile_seed.py','xmb_profile_seed_test.py')],
        'role':'Authored terminal metadata/files; actual current PID rejection; simulated reparse attribute. Not firmware or LLE evidence.'})
    raise SystemExit(0 if result.wasSuccessful() else 1)
