# SPDX-License-Identifier: MIT
"""Owner launch isolation and normal input/audio defaults, without a game window."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import native_preview as preview


class NativePreviewTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory();self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name).resolve();self.profile=self.root/'profile';self.profile.mkdir()
        self.data=dict(schema='psprecomp.gow.native-preview-profile.v1',profile_root=str(self.profile))
        for name in ('build','executable','image','disc','launcher'):
            path=self.root/(name+'.fixture');path.write_bytes(name.encode());self.data[name]=preview.pin(path)
        preview.write_json(self.profile/'prepared.json',self.data)
        self.patch=patch.object(preview,'ROOT',self.root);self.patch.start();self.addCleanup(self.patch.stop)

    def test_preflight_does_not_launch_or_create_run(self):
        with patch.object(preview.subprocess,'Popen',side_effect=AssertionError('unexpected process')):
            result=preview.launch(self.profile,True)
        self.assertEqual(result['status'],'ready');self.assertFalse(result['application_launched'])
        self.assertFalse((self.profile/'runs').exists())

    def test_altered_owned_input_rejects_before_launch(self):
        Path(self.data['image']['path']).write_bytes(b'changed')
        with patch.object(preview.subprocess,'Popen',side_effect=AssertionError('unexpected process')):
            with self.assertRaises(ValueError):preview.launch(self.profile)
        self.assertFalse((self.profile/'runs').exists())

    @unittest.skipUnless(os.name=='nt','Windows owner launcher')
    def test_normal_window_audio_recording_and_environment(self):
        real_popen=subprocess.Popen;seen={}
        def fixture(command,**kwargs):
            seen.update(command=command,environment=kwargs['env'])
            # Exercise real Windows process accounting with a silent owned
            # Python child. Never launch the requested game/GUI command.
            return real_popen([sys.executable,'--version'],**kwargs)
        with (patch.dict(os.environ,dict(SDL_AUDIODRIVER='dummy',RT_FAST_FORWARD='1',GOW_SKIP_MOVIES='1')),
                patch.object(preview.subprocess,'Popen',side_effect=fixture)):
            result=preview.launch(self.profile)
        self.assertEqual(result['status'],'closed')
        self.assertIn('--window',seen['command']);self.assertNotIn('--fullscreen',seen['command'])
        self.assertNotIn('--mute',seen['command']);self.assertIn('--record-input',seen['command'])
        self.assertIn('--perf-csv',seen['command'])
        for key in ('SDL_AUDIODRIVER','RT_FAST_FORWARD','GOW_SKIP_MOVIES'):
            self.assertNotIn(key,seen['environment'])
        self.assertEqual(seen['environment']['RT_GE_THREADS'],'2')
        self.assertGreaterEqual(result['process_cpu_seconds'],0)


if __name__=='__main__':unittest.main()
