# SPDX-License-Identifier: MIT
"""Prepared launches retain byte/identity guards without rerunning codegen."""
import copy
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from xmb_desktop import prepared_build
from xmb_foundation import pin
from xmb_build import REVISION


class PreparedBuildTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name)
        for name in ('sources/selected.cpp','builder.py','overlay.json','app.exe'):
            path=self.root/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(name.encode())
        self.build=dict(schema='psprecomp.xmb-source-build.v1',exit_code=0,frontend='desktop',
            revision=REVISION,source_root=str(self.root),kind='xmb-live',
            frozen_sources=[dict(relative='selected.cpp',file=pin(self.root/'sources/selected.cpp'))],
            builder=pin(self.root/'builder.py'),overlay=pin(self.root/'overlay.json'),
            executable=pin(self.root/'app.exe'))
        self.path=self.root/'receipt.json'
        self.path.write_text(json.dumps(self.build),encoding='utf-8')
        self.prepared=dict(build=pin(self.path),build_validation=dict(
            schema='psprecomp.prevalidated-frozen-build.v1',receipt_sha256=pin(self.path)['sha256'],source_count=1))

    def test_checked_preparation_is_reused_without_codegen(self):
        with patch('xmb_desktop.git',return_value=REVISION), patch('xmb_desktop.validate_build',side_effect=AssertionError('codegen repeated')):
            self.assertEqual(prepared_build(self.prepared,self.path),self.build)

    def test_mutated_retained_artifacts_reject(self):
        for name in ('sources/selected.cpp','builder.py','overlay.json','app.exe','receipt.json'):
            with self.subTest(name=name), patch('xmb_desktop.git',return_value=REVISION):
                path=self.root/name;before=path.read_bytes();path.write_bytes(before+b'x')
                try:
                    with self.assertRaises(ValueError):prepared_build(self.prepared,self.path)
                finally:path.write_bytes(before)

    def test_changed_validation_or_history_rejects(self):
        for key,value in (('schema','wrong'),('receipt_sha256','0'*64),('source_count',0)):
            with self.subTest(key=key), patch('xmb_desktop.git',return_value=REVISION):
                candidate=copy.deepcopy(self.prepared);candidate['build_validation'][key]=value
                with self.assertRaises(ValueError):prepared_build(candidate,self.path)
        with patch('xmb_desktop.git',return_value='changed'):
            with self.assertRaises(ValueError):prepared_build(self.prepared,self.path)

    def test_legacy_profiles_keep_full_validation(self):
        with patch('xmb_desktop.validate_build',return_value=self.build) as validate:
            candidate=dict(self.prepared);candidate.pop('build_validation')
            self.assertEqual(prepared_build(candidate,self.path),self.build)
            validate.assert_called_once_with(self.path,'desktop')


if __name__=='__main__':unittest.main()
