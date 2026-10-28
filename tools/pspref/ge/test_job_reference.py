"""Caller-visible bytes/completion decide agreement, never child exit or fetch history."""
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

import job_reference as job


class JobComparisonTests(unittest.TestCase):
    def test_exact_bytes_then_injected_vram_write_reject(self):
        with tempfile.TemporaryDirectory(prefix='ge-job-') as directory:
            a, b = Path(directory) / 'native', Path(directory) / 'reference'
            a.write_bytes(bytes(range(64))); b.write_bytes(a.read_bytes())
            complete = dict(status=0, done=True, finished=True, ended=True)
            rows = [job.compare(a, b), job.compare(a, b)]
            self.assertTrue(job.evaluate(complete, rows))
            damaged = bytearray(b.read_bytes()); damaged[31] ^= 1; b.write_bytes(damaged)
            rows[0] = job.compare(a, b)
            self.assertEqual(rows[0]['first_differing_byte'], 31)
            self.assertEqual(rows[0]['different_bytes'], 1)
            self.assertFalse(job.evaluate(complete, rows))

    def test_truncation_and_append_report_first_missing_byte(self):
        with tempfile.TemporaryDirectory(prefix='ge-job-') as directory:
            a, b = Path(directory) / 'a', Path(directory) / 'b'
            a.write_bytes(b'abcd')
            for data, offset in [(b'abc', 3), (b'abcde', 4)]:
                b.write_bytes(data)
                row = job.compare(a, b)
                self.assertFalse(row['exact'])
                self.assertEqual(row['first_differing_byte'], offset)

    def test_zero_exit_or_matching_memory_cannot_hide_incomplete_list(self):
        rows = [{'exact': True}, {'exact': True}]
        complete = dict(status=0, done=True, finished=True, ended=True)
        for key, value in [('done', False), ('finished', False), ('ended', False), ('status', 3)]:
            with self.subTest(key=key):
                self.assertFalse(job.evaluate(complete | {key: value}, rows))
        self.assertFalse(job.evaluate(complete, rows[:1]))

    def fixture(self, root):
        capture, build = root / 'capture', root / 'build'
        capture.mkdir(); build.mkdir()
        # Small spans exercise the same length checks without allocating game data.
        for phase in ['pre', 'post']:
            for kind in job.SPANS:
                (capture / ('ge-job-' + phase + '.' + kind)).write_bytes(b'abcd')
        meta = [0x314A4547, 4505, 0x084801F0, 0, 2708, 0x08000000, 0x02000000,
                0x04000000, 0x00200000, 2, 0, 1, 0, 0, 0, 0]
        (capture / 'ge-job-meta.bin').write_bytes(struct.pack('<16I', *meta))
        (capture / 'ge-job-commands.bin').write_bytes(struct.pack('<4I', meta[2], 0x0F000000, meta[2] + 4, 0x0C000000))
        exe = build / 'game.exe'; exe.write_bytes(b'fixture-executable')
        source = build / 'source'; source.write_bytes(b'fixture-input')
        pin = dict(path=str(source), sha256=job.sha256(source))
        receipt = dict(schema='psprecomp.gow.profile-build.v1', executable_sha256=job.sha256(exe),
            packet_test_entries_linked=False, linked_inputs=[pin] * 132, response=pin,
            ge_job_capture=dict(ordinal=4505, required_renderer='soft', sources=[pin], base=pin))
        (build / 'receipt.json').write_text(json.dumps(receipt), encoding='utf-8')
        route = dict(schema='psprecomp.gow-native-route-receipt.v1', status='completed', return_code=0,
            scheduler_error_observed=False, renderer='soft', executable=str(exe),
            executable_sha256=job.sha256(exe), build_receipt_sha256=job.sha256(build / 'receipt.json'))
        (capture / 'receipt.json').write_text(json.dumps(route), encoding='utf-8')
        return capture, meta

    def test_capture_rejects_missing_span_or_failed_route_and_changed_executable(self):
        with tempfile.TemporaryDirectory(prefix='ge-job-') as directory, patch.object(job, 'SPANS', {k: 4 for k in job.SPANS}):
            capture, _ = self.fixture(Path(directory))
            job.validate_capture(capture)
            span = capture / 'ge-job-post.vram'; span.write_bytes(b'abc')
            with self.assertRaises(ValueError): job.validate_capture(capture)
            span.write_bytes(b'abcd')
            route_path = capture / 'receipt.json'; route = json.loads(route_path.read_bytes())
            route_path.write_text(json.dumps(route | {'status': 'scheduler_stopped'}), encoding='utf-8')
            with self.assertRaises(ValueError): job.validate_capture(capture)
            route_path.write_text(json.dumps(route), encoding='utf-8')
            Path(route['executable']).write_bytes(b'changed')
            with self.assertRaises(ValueError): job.validate_capture(capture)

    def test_capture_rejects_ring_overflow_stall_gpu_and_wrong_layout(self):
        with tempfile.TemporaryDirectory(prefix='ge-job-') as directory, patch.object(job, 'SPANS', {k: 4 for k in job.SPANS}):
            capture, original = self.fixture(Path(directory))
            for index, value in [(3, 1), (4, 2704), (9, 1000001), (10, 16), (11, 2), (15, 1)]:
                meta = original.copy(); meta[index] = value
                (capture / 'ge-job-meta.bin').write_bytes(struct.pack('<16I', *meta))
                with self.subTest(index=index), self.assertRaises(ValueError): job.validate_capture(capture)
            (capture / 'ge-job-meta.bin').write_bytes(struct.pack('<16I', *original))
            for commands in [b'bad', struct.pack('<4I', original[2], 0x0F000000, original[2] + 4, 0),
                             struct.pack('<4I', original[2] + 4, 0x0F000000, original[2] + 8, 0x0C000000)]:
                (capture / 'ge-job-commands.bin').write_bytes(commands)
                with self.subTest(commands=commands), self.assertRaises(ValueError): job.validate_capture(capture)


if __name__ == '__main__':
    unittest.main()
