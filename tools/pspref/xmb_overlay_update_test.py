# SPDX-License-Identifier: MIT
"""Retirement must preserve tracked source when the Git read fails."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
from xmb_live_overlay import retire_source


class RetirementTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='psprecomp-overlay-retire-')
        self.addCleanup(self.temp.cleanup);self.root=Path(self.temp.name)
        self.file=self.root/'source.cpp';self.file.write_bytes(b'applied authored source')
    def test_git_failure_preserves_tracked_source(self):
        with patch('subprocess.check_output',side_effect=subprocess.CalledProcessError(128,['git'])):
            with self.assertRaises(subprocess.CalledProcessError):retire_source(self.root,'source.cpp',True)
        self.assertEqual(self.file.read_bytes(),b'applied authored source')
    def test_restore_tracked_and_remove_known_generated(self):
        with patch('subprocess.check_output',return_value=b'original authored source') as git:
            retire_source(self.root,'source.cpp',True);git.assert_called_once()
        self.assertEqual(self.file.read_bytes(),b'original authored source')
        with patch('subprocess.check_output') as git:
            retire_source(self.root,'source.cpp',False);git.assert_not_called()
        self.assertFalse(self.file.exists())
    def test_outside_cache_is_rejected(self):
        with self.assertRaises(ValueError):retire_source(self.root,'../outside.cpp',False)
        self.assertEqual(self.file.read_bytes(),b'applied authored source')


if __name__=='__main__':unittest.main()
