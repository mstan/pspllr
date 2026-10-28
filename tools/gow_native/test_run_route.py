"""Preserve the distinction between a requested frame stop and a native failure."""
import unittest
import hashlib
import json
import tempfile
from pathlib import Path
from unittest.mock import mock_open, patch
from run_route import classify_run, collect_perf, summarize_perf, validate_renderer_selection, comparison_frames, renderer_arguments, recorded_input


class RecordedInputTests(unittest.TestCase):
    def source(self, root):
        data = b'# input witness\nrtc=1793203102\n1200:cross:2\n1202@20000000:square:1202@20000100\nend=1300\n'
        (root / 'input-recorded.txt').write_bytes(data)
        receipt = dict(schema='psprecomp.gow.live-controller-route.v1', status='completed',
            return_code=0, scheduler_error_observed=False, no_cheats_content_bypass_or_movie_skip=True,
            executable_sha256='a' * 64, image_sha256='image', disc_sha256='disc',
            reported_frame_count=1300, max_frames=1300,
            artifacts={'input-recorded.txt': hashlib.sha256(data).hexdigest()})
        path = root / 'receipt.json'
        path.write_text(json.dumps(receipt), encoding='utf-8')
        return path, data, receipt

    def read(self, path, **overrides):
        args = dict(executable_sha256='a' * 64, image_sha256='image', disc_sha256='disc', frame_budget=1300)
        return recorded_input(path, **(args | overrides))

    def test_exact_input_and_within_frame_times_survive(self):
        with tempfile.TemporaryDirectory(prefix='psp-recording-') as directory:
            path, data, _ = self.source(Path(directory))
            replay, identity = self.read(path)
            self.assertEqual(replay, data)
            self.assertEqual(identity['observed_rtc'], 1793203102)

    def test_candidate_build_allowed_but_changed_bytes_and_owned_image_rejected(self):
        with tempfile.TemporaryDirectory(prefix='psp-recording-') as directory:
            path, data, _ = self.source(Path(directory))
            replay, identity = self.read(path, executable_sha256='b' * 64)
            self.assertEqual(replay, data)
            self.assertFalse(identity['same_executable'])
            with self.assertRaises(ValueError):self.read(path, image_sha256='other-game')
            (path.parent / 'input-recorded.txt').write_bytes(data.replace(b'cross', b'circle'))
            with self.assertRaises(ValueError):self.read(path)

    def test_failed_source_and_short_prefix_retain_scope_but_running_source_rejects(self):
        with tempfile.TemporaryDirectory(prefix='psp-recording-') as directory:
            path, _, receipt = self.source(Path(directory))
            _, identity = self.read(path, frame_budget=1299)
            self.assertFalse(identity['whole_recording_within_bound'])
            self.assertEqual(identity['replay_frame_bound'], 1299)
            receipt.update(status='scheduler_stopped', scheduler_error_observed=True)
            path.write_text(json.dumps(receipt), encoding='utf-8')
            _, identity = self.read(path)
            self.assertEqual(identity['source_run_status'], 'scheduler_stopped')
            receipt['status'] = 'running'
            path.write_text(json.dumps(receipt), encoding='utf-8')
            with self.assertRaises(ValueError):self.read(path)

    def test_guest_time_skip_cannot_be_admitted_by_just_updating_digest(self):
        with tempfile.TemporaryDirectory(prefix='psp-recording-') as directory:
            path, data, receipt = self.source(Path(directory))
            for forbidden in [b'skip=1:2:100000', b'  skip=1:2:100000', b'fps=120', b'warp=1', b'1250:unknown:2']:
                with self.subTest(forbidden=forbidden):
                    candidate = data + forbidden + b'\n'
                    (path.parent / 'input-recorded.txt').write_bytes(candidate)
                    receipt['artifacts']['input-recorded.txt'] = hashlib.sha256(candidate).hexdigest()
                    path.write_text(json.dumps(receipt), encoding='utf-8')
                    with self.assertRaises(ValueError):self.read(path)


class RouteCompletionTests(unittest.TestCase):
    def test_job_capture_cannot_claim_a_gpu_owned_initial_state(self):
        capture = {'ge_job_capture': {'required_renderer': 'soft'},
                   'renderer_candidate': {'kind': 'gow-vulkan-through-contract-candidate', 'driver': 'vulkan'},
                   'packet_test_entries_linked': False}
        validate_renderer_selection('soft', capture)
        for renderer in ['gpu', 'both']:
            with self.subTest(renderer=renderer), self.assertRaises(ValueError):
                validate_renderer_selection(renderer, capture)

    def test_gpu_requires_explicit_game_candidate_not_packet_main(self):
        validate_renderer_selection('soft', None)
        good={'renderer_candidate':{'kind':'gow-vulkan-through-contract-candidate','driver':'vulkan'},
              'packet_test_entries_linked':False}
        validate_renderer_selection('gpu', good)
        validate_renderer_selection('both', good)
        for bad in [None, {}, dict(good,packet_test_entries_linked=True),
                    dict(good,renderer_candidate={'kind':'gow-vulkan-through-contract-candidate','driver':'direct3d12'})]:
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                validate_renderer_selection('gpu', bad)

    def test_comparison_needs_real_software_output_and_a_bounded_selection(self):
        self.assertEqual(comparison_frames('both', '1199', 1200), [1199])
        self.assertEqual(comparison_frames('gpu', None, 1200), [])
        for mode,value in [('gpu','1199'),('soft','1199'),('both',None),
                           ('both','1200'),('both','1,1'),('both','-1'),
                           ('both','1,2,3,4,5')]:
            with self.subTest(mode=mode,value=value), self.assertRaises(ValueError):
                comparison_frames(mode,value,1200)

    def test_gpu_launch_pins_the_admitted_driver_instead_of_os_default(self):
        good={'renderer_candidate':{'kind':'gow-vulkan-through-contract-candidate','driver':'vulkan'},
              'packet_test_entries_linked':False}
        self.assertEqual(renderer_arguments('soft', None), ['--renderer','soft'])
        for mode in ['gpu','both']:
            self.assertEqual(renderer_arguments(mode, good), ['--renderer',mode,'--gpu-driver','vulkan'])
        with self.assertRaises(ValueError):renderer_arguments('gpu', None)

    def classify(self, text, count=6000, code=0):
        return classify_run(timed_out=False, return_code=code, reported_frame_count=count,
                            frame_budget=6000, stdout_text=text)

    def test_actual_requested_stop_is_complete(self):
        self.assertEqual(self.classify('[sched] stopped: frame limit reached (at 00000000, extra 00001770)'),
                         ('completed', False))

    def test_missing_function_rejected_even_with_zero_exit_and_full_count(self):
        self.assertEqual(self.classify('[sched] stopped: function not in this build (at 08A15908, extra 08A15908)'),
                         ('scheduler_stopped', True))

    def test_early_frame_limit_or_exit_is_incomplete(self):
        self.assertEqual(self.classify('[sched] stopped: frame limit reached (at 0, extra 1)', 1)[0],
                         'early_exit_before_frame_budget')

    def test_unparsed_stop_fails_closed(self):
        self.assertEqual(self.classify('[sched] stopped: unknown failure'), ('scheduler_stopped', True))

    def test_nonzero_process_cannot_complete(self):
        self.assertEqual(self.classify('', code=2)[0], 'runtime_error')

    def test_native_budget_stop_with_zero_exit_is_not_a_completed_route(self):
        self.assertEqual(classify_run(timed_out=False, return_code=0,
            reported_frame_count=54708, frame_budget=60000,
            stdout_text='[942.520] [sched] stopped: CPU time limit reached (at 00000000, extra 00000000)'),
            ('scheduler_stopped', True))

    def test_requested_stop_is_not_completion_or_runtime_failure(self):
        status, _ = classify_run(timed_out=False, return_code=1, reported_frame_count=6000,
            frame_budget=6000, stdout_text='', stop_reason='requested')
        self.assertEqual(status, 'stopped_by_request')

    def test_measured_virtual_span_is_independent_of_callback_budget(self):
        data = ('virtual_ms,host_frame_ms,ge_ms,present_ms,io_ms,gpu_ms\n'
                '10,5,2,0,1,0\n1510,20,12,0,0,0\n')
        with patch.object(Path, 'open', mock_open(read_data=data)):
            measured = summarize_perf(Path('perf.csv'))
        self.assertEqual(measured['virtual_clock_span_seconds'], 1.5)
        self.assertEqual(measured['display_callback_count'], 2)
        self.assertEqual(measured['ge_wall_ms_sum'], 14)
        self.assertEqual(measured['host_callback_interval_ms']['p99'], 20)
        self.assertFalse(measured['fresh_frame_performance_qualified'])

    def test_nonfinite_performance_cannot_be_reported_as_measurement(self):
        data = 'virtual_ms,host_frame_ms,ge_ms,present_ms,io_ms,gpu_ms\n0,nan,0,0,0,0\n'
        with patch.object(Path, 'open', mock_open(read_data=data)), self.assertRaises(ValueError):
            summarize_perf(Path('perf.csv'))

    def test_partial_csv_preserves_final_receipt_with_explicit_failure(self):
        data = ('virtual_ms,host_frame_ms,ge_ms,present_ms,io_ms,gpu_ms\n'
                '10,5,2,0,1,0\n11,,')
        with patch.object(Path, 'is_file', return_value=True), patch.object(Path, 'open', mock_open(read_data=data)):
            measured = collect_perf(Path('perf.csv'))
        self.assertEqual(measured['status'], 'invalid_or_incomplete')
        self.assertFalse(measured['fresh_frame_performance_qualified'])
        self.assertNotIn('display_callback_count', measured)

    def test_missing_csv_is_explicitly_unqualified(self):
        with patch.object(Path, 'is_file', return_value=False):
            self.assertEqual(collect_perf(Path('perf.csv')),
                {'status': 'missing', 'fresh_frame_performance_qualified': False})


if __name__ == '__main__':
    unittest.main()
