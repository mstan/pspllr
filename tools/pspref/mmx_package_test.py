# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the real launcher writes; Start-Process is an explicit lifecycle spy."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

PS = r'C:/Windows/System32/WindowsPowerShell/v1.0/powershell.exe'
TEMPLATE = Path(__file__).with_name('mmx_package')/'Play.cmd'
NONCE = '0'*32
SPY = r'''
function Start-Process {
 param($FilePath,$ArgumentList,$WorkingDirectory,$WindowStyle,[switch]$PassThru)
 $value=@{file=$FilePath;arguments=@($ArgumentList);directory=$WorkingDirectory;style=$WindowStyle}
 [IO.File]::WriteAllText($env:PSPLLR_LAUNCH_SPY,($value|ConvertTo-Json),[Text.UTF8Encoding]::new($false))
 return [pscustomobject]@{Id=123}
}
'''


class LauncherTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix='pspllr-package-')
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.root = self.base/'MMX Ω [test] & ! %'
        self.root.mkdir()
        self.image = self.base/'owned Ω [image] & ! %.iso'
        self.image.write_bytes(b'owner-image-sentinel')
        self.log = self.base/'launch-spy.json'
        line = next(v for v in TEMPLATE.read_text().splitlines() if v.startswith('powershell.exe '))
        self.body = line.split(' -Command "', 1)[1][:-1]
        self.assertNotIn('"', self.body)

    def run_launcher(self, image=None, body=None, unattended=True):
        env = os.environ.copy()
        env.update(PSPLLR_PACKAGE_ROOT=str(self.root), PSPLLR_PACKAGE_IMAGE=str(image or self.image),
                   PSPLLR_LAUNCH_SPY=str(self.log), PSPLLR_UNATTENDED='1' if unattended else '')
        return subprocess.run([PS,'-NoLogo','-NoProfile','-NonInteractive','-Command',SPY+(body or self.body)],
            env=env, capture_output=True, timeout=30, creationflags=subprocess.CREATE_NO_WINDOW)

    def test_unicode_paths_and_ascii_session_argument(self):
        result = self.run_launcher()
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors='replace'))
        spy = json.loads(self.log.read_bytes())
        self.assertEqual(spy['style'], 'Hidden')
        self.assertEqual(spy['directory'], str(self.root).replace('`', '``').replace('[', '`[').replace(']', '`]'))
        self.assertEqual(spy['arguments'][0], '--session')
        relative = spy['arguments'][1]
        self.assertTrue(relative.isascii())
        self.assertFalse(Path(relative).is_absolute())
        session = json.loads((self.root/relative).read_bytes())
        self.assertEqual(session['image'], str(self.image))
        self.assertEqual(session['movie_backend'], 'native')
        self.assertEqual(session['atrac_backend'], 'native')
        self.assertEqual([session[k] for k in ('debugger_port','wall_seconds','guest_seconds')], [0,0,0])
        self.assertEqual(self.image.read_bytes(), b'owner-image-sentinel')

    def test_normal_window_audio_and_existing_settings_saves_preserved(self):
        data = self.root/'UserData'
        save = data/'memstick/PSP/SAVEDATA/test.bin'
        save.parent.mkdir(parents=True)
        save.write_bytes(b'progress')
        settings = data/'settings.ini'
        settings.write_bytes(b'owner-settings')
        result = self.run_launcher(unattended=False)
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors='replace'))
        self.assertEqual(json.loads(self.log.read_bytes())['style'], 'Normal')
        self.assertEqual(settings.read_bytes(), b'owner-settings')
        self.assertEqual(save.read_bytes(), b'progress')

    def test_new_settings_enable_audio_and_old_launcher_outputs_are_not_written(self):
        data = self.root/'UserData'
        data.mkdir()
        for name in ('session.json','process-id.txt'):
            os.link(self.image, data/name)
        result = self.run_launcher()
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors='replace'))
        self.assertIn('Enable=True', (data/'settings.ini').read_text())
        self.assertEqual(self.image.read_bytes(), b'owner-image-sentinel')
        self.assertEqual((data/'session.json').read_bytes(), self.image.read_bytes())
        self.assertEqual((data/'process-id.txt').read_bytes(), self.image.read_bytes())

    def test_missing_image_rejects_before_writes(self):
        result = self.run_launcher(self.base/'missing.iso')
        self.assertEqual(result.returncode, 2)
        self.assertFalse((self.root/'UserData').exists())
        self.assertFalse(self.log.exists())

    def test_image_inside_user_data_rejects_before_writes(self):
        image = self.root/'UserData/memstick/image.iso'
        image.parent.mkdir(parents=True)
        image.write_bytes(b'protected')
        result = self.run_launcher(image)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(image.read_bytes(), b'protected')
        self.assertFalse((self.root/'UserData/settings.ini').exists())
        self.assertFalse(self.log.exists())

    def test_launches_junction_rejects_before_writes(self):
        data = self.root/'UserData'
        data.mkdir()
        outside = self.base/'redirected-session-target'
        outside.mkdir()
        link = data/'Launches'
        env = dict(os.environ, PSPLLR_LINK=str(link), PSPLLR_TARGET=str(outside))
        made = subprocess.run([PS, '-NoProfile', '-NonInteractive', '-Command',
            "New-Item -ItemType Junction -Path $env:PSPLLR_LINK -Target $env:PSPLLR_TARGET | Out-Null"],
            env=env, capture_output=True, timeout=30, creationflags=subprocess.CREATE_NO_WINDOW)
        self.assertEqual(made.returncode, 0, made.stderr.decode(errors='replace'))
        try:
            result = self.run_launcher()
            redirected = list(outside.glob('*/session.json'))
            print(json.dumps(dict(launcher_exit=result.returncode,
                redirected_sessions=len(redirected), launch_spy_recorded=self.log.exists())), flush=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(redirected, [])
            self.assertFalse(self.log.exists())
            self.assertFalse((data/'settings.ini').exists())
        finally:
            # Remove this known fixture junction itself, never its target tree.
            os.rmdir(link)

    def collision(self, target, unsafe=False):
        data = self.root/'UserData'
        run = data/'Launches'/NONCE
        run.mkdir(parents=True)
        if target == 'image':
            os.link(self.image, run/'session.json')
        else:
            target_file = data/('settings.ini' if target == 'settings' else 'memstick/save.bin')
            target_file.parent.mkdir(exist_ok=True)
            target_file.write_bytes(b'protected-'+target.encode())
            os.link(target_file, run/'session.json')
        before = {v:hashlib.sha256(v.read_bytes()).digest() for v in (self.image,run/'session.json')}
        body = self.body.replace("[guid]::NewGuid().ToString('N')", repr(NONCE))
        if unsafe:
            body = body.replace('[IO.FileMode]::CreateNew','[IO.FileMode]::Create')
            body = body.replace('Directory -Path $run -ErrorAction','Directory -Force -Path $run -ErrorAction')
        result = self.run_launcher(body=body)
        after = {v:hashlib.sha256(v.read_bytes()).digest() for v in before}
        return result, before == after

    def test_existing_session_namespace_exact_image_rejects(self):
        result, preserved = self.collision('image')
        self.assertNotEqual(result.returncode, 0)
        self.assertTrue(preserved)
        self.assertFalse(self.log.exists())

    def test_existing_session_namespace_settings_alias_rejects(self):
        result, preserved = self.collision('settings')
        self.assertNotEqual(result.returncode, 0)
        self.assertTrue(preserved)

    def test_existing_session_namespace_save_alias_rejects(self):
        result, preserved = self.collision('save')
        self.assertNotEqual(result.returncode, 0)
        self.assertTrue(preserved)

    def test_unsafe_reuse_and_truncation_mutation_is_detected(self):
        result, preserved = self.collision('image', unsafe=True)
        self.assertEqual(result.returncode, 0, result.stderr.decode(errors='replace'))
        self.assertFalse(preserved)


if __name__ == '__main__':
    unittest.main()
