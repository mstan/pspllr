# SPDX-License-Identifier: GPL-3.0-only
"""Source-kit wiring/identity controls; no PSP/game/runtime is launched."""
from pathlib import Path
import tempfile
import unittest
import pspllr_shared_diagnostics as shared


class SharedDiagnosticsTest(unittest.TestCase):
    def test_corresponding_source_builds_get_one_owner_and_exact_provider_bytes(self):
        files = {
            'Common/Common.vcxproj': b'<Project>\n<AdditionalIncludeDirectories>base</AdditionalIncludeDirectories>\n</Project>',
            'Core/Core.vcxproj': b'<Project>\n<AdditionalIncludeDirectories>base</AdditionalIncludeDirectories>\n</Project>',
            'Common/CMakeLists.txt': b'add_library(Common STATIC original.cpp)\n',
            'Core/PspllrPlaytest.inl': ('static const char *Runtime="'+'a'*64+'";\n').encode(),
        }
        core = Path(__file__).resolve().parents[2] / 'external/recomp-diagnostics-core'
        with tempfile.TemporaryDirectory(prefix='psp-shared-owner-') as folder:
            result = shared.apply(files, folder, core)
            self.assertEqual(result['Common/Common.vcxproj'].count(b'opaque_writer.cpp'), 1)
            self.assertNotIn(b'opaque_writer.cpp', result['Core/Core.vcxproj'])
            self.assertIn(b'stdcpp17', result['Common/Common.vcxproj'])
            self.assertIn(b'target_sources(Common PRIVATE ../ext/recomp-diagnostics-core/src/opaque_writer.cpp)', result['Common/CMakeLists.txt'])
            for name in shared.FILES:
                self.assertEqual(result[shared.PREFIX+name], (core/name).read_bytes())
            self.assertNotEqual(result['Core/PspllrPlaytest.inl'], files['Core/PspllrPlaytest.inl'])
            self.assertEqual(result[shared.PREFIX+'revision.txt'], (shared.REVISION+'\n').encode())
            self.assertEqual(files['Common/CMakeLists.txt'], b'add_library(Common STATIC original.cpp)\n')

    def test_missing_provider_is_explicit(self):
        with tempfile.TemporaryDirectory(prefix='psp-missing-owner-') as folder:
            with self.assertRaisesRegex(ValueError, 'Initialize'):
                shared.apply({}, folder, Path(folder)/'absent')


if __name__ == '__main__':
    unittest.main()
