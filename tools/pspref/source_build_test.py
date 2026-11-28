# SPDX-License-Identifier: MIT
import hashlib
from pathlib import Path
import tempfile
import unittest
from unittest import mock

import source_build


class SourceBuildTests(unittest.TestCase):
    def test_admitted_bytes_and_existing_kit_reuse(self):
        with tempfile.TemporaryDirectory(prefix='pspllr-build-test-') as directory:
            path = Path(directory) / 'Source/Build.cmd'
            source_build.emit_build_script(path)
            self.assertEqual(hashlib.sha256(path.read_bytes()).hexdigest(),
                             '9d7881829a75f2c151c9e6812fabd7f3df6302ffec5d6ce36f3a0ac1b0e09bb9')
            before = path.stat().st_mtime_ns
            source_build.emit_build_script(path)
            self.assertEqual(path.stat().st_mtime_ns, before)

    def test_different_existing_kit_is_preserved(self):
        with tempfile.TemporaryDirectory(prefix='pspllr-build-test-') as directory:
            path = Path(directory) / 'Build.cmd'
            path.write_bytes(b'existing kit')
            with self.assertRaises(FileExistsError):
                source_build.emit_build_script(path)
            self.assertEqual(path.read_bytes(), b'existing kit')

    def test_changed_template_is_rejected_before_output(self):
        with tempfile.TemporaryDirectory(prefix='pspllr-build-test-') as directory:
            template, output = Path(directory) / 'template', Path(directory) / 'Build.cmd'
            template.write_bytes(b'changed template')
            with mock.patch.object(source_build, 'TEMPLATE', template), self.assertRaises(ValueError):
                source_build.emit_build_script(output)
            self.assertFalse(output.exists())

    def test_concurrent_destination_is_preserved_and_pending_is_removed(self):
        with tempfile.TemporaryDirectory(prefix='pspllr-build-test-') as directory:
            path = Path(directory) / 'Build.cmd'
            operation = 'rename' if source_build.os.name == 'nt' else 'link'
            publish = getattr(source_build.os, operation)

            def competing_publish(source, destination):
                Path(destination).write_bytes(b'concurrent kit')
                return publish(source, destination)

            with mock.patch.object(source_build.os, operation, side_effect=competing_publish), self.assertRaises(FileExistsError):
                source_build.emit_build_script(path)
            self.assertEqual(path.read_bytes(), b'concurrent kit')
            self.assertEqual(list(Path(directory).glob('.pspllr-build-*')), [])


if __name__ == '__main__':
    unittest.main()
