# SPDX-License-Identifier: MIT
"""Exercise cancellation against real owned children without launching a game."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import uuid

from runner_control import process_cpu_usage, renderer_thread_budget, request_stop, wait_owned_process


class RunnerControlTests(unittest.TestCase):
    def setUp(self):
        # Inherit the caller's verified non-C: TEMP/TMP location.
        if os.name == 'nt' and Path(tempfile.gettempdir()).drive.upper() == 'C:':
            self.fail('Set TEMP/TMP to F: or G: before running lifecycle checks')
        self.directory = tempfile.TemporaryDirectory(prefix='runner-control-')
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.token = uuid.uuid4().hex

    def child(self, code):
        child = subprocess.Popen([sys.executable, '-I', '-c', code],
            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        def reap():
            if child.poll() is None:
                child.kill()
            child.wait(timeout=10)
        self.addCleanup(reap)
        return child

    def wait(self, child, timeout=3):
        return wait_owned_process(child, timeout_seconds=timeout,
            stop_path=self.root / 'stop-request.json', session_token=self.token)

    def receipt(self, **overrides):
        data = dict(schema='psprecomp.gow.live-controller-route.v1', status='running',
                    session_token=self.token, pid=0)
        data.update(overrides)
        path = self.root / 'receipt.json'
        path.write_text(json.dumps(data), encoding='utf-8')
        return path

    def test_normal_child_exit_is_preserved(self):
        outcome = self.wait(self.child('raise SystemExit(7)'))
        self.assertEqual((outcome.return_code, outcome.stop_reason), (7, None))

    @unittest.skipUnless(os.name == 'nt', 'Windows process accounting')
    def test_final_cpu_accounting_uses_owned_handle_after_exit(self):
        child = self.child('import time; until=time.process_time()+0.06\nwhile time.process_time()<until: pass')
        self.assertEqual(self.wait(child).return_code, 0)
        # A damaged receipt/PID cannot redirect collection to another process.
        child.pid = 0
        usage = process_cpu_usage(child)
        self.assertEqual(usage['status'], 'complete', usage)
        self.assertGreater(usage['cpu_seconds'], 0)
        self.assertGreater(usage['elapsed_process_seconds'], 0)
        self.assertGreater(usage['host_logical_processors'], 0)
        self.assertAlmostEqual(usage['average_cores_used'],
            usage['cpu_seconds'] / usage['elapsed_process_seconds'])
        self.assertAlmostEqual(usage['average_machine_cpu_percent'],
            100 * usage['average_cores_used'] / usage['host_logical_processors'])
        self.assertFalse(usage['game_performance_qualified'])

    @unittest.skipUnless(os.name == 'nt', 'Windows process accounting')
    def test_unfinished_process_is_not_reported_as_complete_measurement(self):
        child = self.child('import time; time.sleep(20)')
        self.assertEqual(process_cpu_usage(child)['status'], 'unavailable')

    def test_other_host_keeps_explicit_unavailable_measurement(self):
        with mock.patch('runner_control.os.name', 'posix'):
            usage = process_cpu_usage(object())
        self.assertEqual(usage['status'], 'unavailable')
        self.assertIn('not implemented', usage['reason'])

    def test_request_reaps_only_owned_child_and_never_uses_receipt_pid(self):
        unrelated = self.child('import time; time.sleep(20)')
        owned = self.child('import time; time.sleep(20)')
        request_stop(self.receipt(pid=unrelated.pid))
        outcome = self.wait(owned)
        self.assertEqual(outcome.stop_reason, 'requested')
        self.assertIsNotNone(owned.poll())
        self.assertIsNone(unrelated.poll())

    def test_stale_session_token_cannot_cancel_new_child(self):
        request_stop(self.receipt(session_token=uuid.uuid4().hex))
        outcome = self.wait(self.child('import time; time.sleep(0.15)'))
        self.assertEqual((outcome.return_code, outcome.stop_reason), (0, None))

    def test_malformed_stop_is_ignored_and_deadline_reaps_child(self):
        (self.root / 'stop-request.json').write_text('{', encoding='utf-8')
        child = self.child('import time; time.sleep(20)')
        outcome = self.wait(child, timeout=0.15)
        self.assertEqual(outcome.stop_reason, 'timeout')
        self.assertIsNotNone(child.poll())

    def test_old_or_finished_session_does_not_get_stop_request(self):
        for fields in ({'session_token': None}, {'status': 'completed'}, {'schema': 'other'}):
            with self.subTest(fields=fields), self.assertRaises(ValueError):
                request_stop(self.receipt(**fields))
        self.assertFalse((self.root / 'stop-request.json').exists())

    def test_thread_budget_overrides_inherited_all_cpu_setting(self):
        environment = {'RT_GE_THREADS': '16'}
        budget = renderer_thread_budget(environment, 2)
        self.assertEqual(environment['RT_GE_THREADS'], '2')
        self.assertEqual(budget['software_renderer_threads'], 2)
        self.assertFalse(budget['game_performance_qualified'])
        for count in (0, 33, True):
            with self.subTest(count=count), self.assertRaises(ValueError):
                renderer_thread_budget(environment, count)


if __name__ == '__main__':
    unittest.main()
