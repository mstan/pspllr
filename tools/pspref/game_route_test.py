# SPDX-License-Identifier: MIT
"""Guard source identities and batched reached-code selection without a game."""
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import Mock, patch
import wave

from game_input import identity
from game_route import audio_capture, code_page_selection, input_schedule, reach_checkpoint, retained_build, route_limits, terminal_policy, wait_for_stop
from xmb_aot import selection
from xmb_foundation import REVISION


class GameRouteTests(unittest.TestCase):
    def test_runtime_code_page_capture_is_bounded_to_exact_main_ram_pages(self):
        self.assertEqual(code_page_selection([0x08000000, 0x08027000, 0x083fd000]),
                         [0x08000000, 0x08027000, 0x083fd000])
        for pages in ([0x04000000], [0x08000001], [0x0a000000], [0x08000000] * 2,
                      list(range(0x08000000, 0x08009000, 4096))):
            with self.subTest(pages=pages), self.assertRaises(ValueError):
                code_page_selection(pages)

    def test_terminal_report_retains_rejection_and_rejects_hidden_interpretation(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'terminal.json'
            value = dict(schema='pspllr.cpu-terminal.v1', owner='PSPLLR', cpuPolicy='aot-only',
                         interpreterDispatches=0, aotCoverageRejected=True,
                         cpuBackendRejected=False, aotRejectedPC=0x08800004)
            path.write_text(json.dumps(value), encoding='utf-8')
            self.assertEqual(terminal_policy(path, dict(cpu_policy='aot-only')), value)
            for key, changed in (('cpuPolicy', 'capture'), ('interpreterDispatches', 1),
                                 ('interpreterDispatches', True), ('aotCoverageRejected', 'true'),
                                 ('aotRejectedPC', 0x100000000), ('owner', 'PPSSPP')):
                with self.subTest(key=key, changed=changed), self.assertRaises(ValueError):
                    path.write_text(json.dumps(dict(value, **{key: changed})), encoding='utf-8')
                    terminal_policy(path, dict(cpu_policy='aot-only'))
            value.update(cpuPolicy='capture', interpreterDispatches=12,
                         aotCoverageRejected=False, aotRejectedPC=0)
            path.write_text(json.dumps(value), encoding='utf-8')
            self.assertEqual(terminal_policy(path, dict(cpu_policy='capture')), value)

    def test_debugger_input_retains_overlapping_holds_and_releases_all_buttons(self):
        states = input_schedule('1:0x20:2,2:0x20:2,2:0x8000:0.2', 5)
        self.assertTrue(states[3000000]['right'])
        self.assertTrue(states[2000000]['square'])
        self.assertFalse(states[2200000]['square'])
        self.assertFalse(any(states[4000000].values()))
        self.assertEqual(input_schedule('', 5), {})
        for script in ('0:0x20:1', '1:0x20:0', '1:0x20:-1', '1:0x20:6',
                       'nan:0x20:1', '1:0x20:inf', '1:0x4:1', '1:0x0:1',
                       '1:0x20:0.00000001', '0.0000001:0x20:1'):
            with self.subTest(script=script), self.assertRaises(ValueError):
                input_schedule(script, 5)

    def test_deadline_requires_actual_time_and_never_bypasses_other_stops(self):
        calls = []
        def request(event, **args):
            calls.append((event, args))
        observations = iter([({'us': 43999998}, {'reason': 'cpu.runUntilTime'}),
                             ({'us': 44000000}, {'reason': 'cpu.runUntilTime'})])
        status, stops = reach_checkpoint(request, lambda: next(observations), 44000000)
        self.assertEqual(status['us'], 44000000)
        self.assertEqual(len(stops), 2)
        self.assertEqual(calls, [('cpu.runUntilTime', {'us': 44000000})] * 2)
        for reason in ('breakpoint', 'exception', None):
            for observed_us in (43999998, 44000000, 44000001):
                with self.subTest(reason=reason, observed_us=observed_us):
                    calls.clear()
                    with self.assertRaises(ValueError):
                        reach_checkpoint(request, lambda: ({'us': observed_us}, {'reason': reason}), 44000000)
                    self.assertEqual(len(calls), 1)
        calls.clear()
        with self.assertRaises(ValueError):
            reach_checkpoint(request, lambda: ({'us': 43999998}, {'reason': 'cpu.runUntilTime'}), 44000000)
        self.assertEqual(len(calls), 4)

    def test_checkpoint_observer_uses_remaining_wall_budget_and_detects_exit(self):
        event = {'event': 'cpu.stepping', 'reason': 'cpu.runUntilTime'}
        status = {'stepping': True, 'us': 370000000}
        receive = Mock(side_effect=[TimeoutError(), event])
        request = Mock(return_value=status)
        poll = Mock(return_value=None)
        with patch('game_route.time.monotonic', side_effect=[0, 80]):
            self.assertEqual(wait_for_stop(receive, request, poll, TimeoutError, 600),
                             (status, event))
        self.assertEqual(receive.call_count, 2)
        poll.assert_called_once_with()
        request.assert_called_once_with('cpu.status')

        receive = Mock(side_effect=TimeoutError)
        poll = Mock(return_value=1)
        with patch('game_route.time.monotonic', return_value=80):
            with self.assertRaisesRegex(RuntimeError, 'process ended'):
                wait_for_stop(receive, request, poll, TimeoutError, 600)
        receive.assert_called_once_with()

        receive = Mock()
        with patch('game_route.time.monotonic', return_value=600):
            with self.assertRaisesRegex(TimeoutError, 'Game checkpoint'):
                wait_for_stop(receive, request, poll, TimeoutError, 600)
        receive.assert_not_called()

    def test_long_routes_are_bounded_and_invalid_deadlines_reject(self):
        self.assertEqual(route_limits('2,70,370', 600), [2, 70, 370])
        self.assertEqual(route_limits('2,3600', 7200), [2, 3600])
        for checkpoints in ('0,70', '2,2', '70,2', '2,86401', 'nan', 'inf', '-inf', '',
                            '0.0000001', '2,2.0000001'):
            with self.subTest(checkpoints=checkpoints), self.assertRaises(ValueError):
                route_limits(checkpoints, 600)
        for wall in (0, 29, 86401):
            with self.subTest(wall=wall), self.assertRaises(ValueError):
                route_limits('2,70,370', wall)

    def test_audio_requires_complete_nonempty_stereo_pcm(self):
        with tempfile.TemporaryDirectory() as name:
            path = Path(name) / 'audio.wav'
            for channels, samples in ((2, b'\0\0\0\0' * 100), (1, b'\0\0' * 100), (2, b'')):
                with wave.open(str(path), 'wb') as target:
                    target.setnchannels(channels)
                    target.setsampwidth(2)
                    target.setframerate(44100)
                    target.writeframes(samples)
                if channels == 2 and samples:
                    self.assertEqual(audio_capture(path)['frames'], 100)
                    complete = path.read_bytes()
                    for removed in (1, 4):
                        path.write_bytes(complete[:-removed])
                        with self.subTest(removed=removed), self.assertRaises(ValueError):
                            audio_capture(path)
                else:
                    with self.assertRaises(ValueError):
                        audio_capture(path)

    def test_retained_build_rejects_changed_executable_and_missing_sources(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            for leaf in ('source.cpp', 'program.exe', 'builder.py', 'overlay.json'):
                (root / leaf).write_text('fixture ' + leaf)
            build = dict(schema='psprecomp.xmb-source-build.v1', exit_code=0, revision=REVISION,
                         frontend='headless', source_root=str(root), injected_wrong_return=False,
                         injected_wrong_store=False, selected_source_pins=[identity(root / 'source.cpp')],
                         extra_sources=[], frozen_sources=[dict(relative='source.cpp', file=identity(root / 'source.cpp'))],
                         executable=identity(root / 'program.exe'), builder=identity(root / 'builder.py'),
                         overlay=identity(root / 'overlay.json'))
            path = root / 'build.json'
            path.write_text(json.dumps(build))
            self.assertEqual(retained_build(path)['exit_code'], 0)
            with self.assertRaises(ValueError):
                retained_build(path, 'desktop')
            (root / 'program.exe').write_text('altered')
            with self.assertRaises(ValueError):
                retained_build(path)
            (root / 'program.exe').write_text('fixture program.exe')
            build['frozen_sources'] = []
            path.write_text(json.dumps(build))
            with self.assertRaises(ValueError):
                retained_build(path)

    def test_retained_build_checks_frozen_sources_and_tools_without_live_source(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            source = root / 'source.cpp'
            frozen = root / 'frozen.cpp'
            source.write_bytes(b'original source')
            frozen.write_bytes(source.read_bytes())
            for leaf in ('program.exe', 'builder.py', 'overlay.json'):
                (root / leaf).write_text('fixture ' + leaf)
            build = dict(schema='psprecomp.xmb-source-build.v1', exit_code=0, revision=REVISION,
                         frontend='headless', source_root=str(root), injected_wrong_return=False,
                         injected_wrong_store=False, selected_source_pins=[identity(source)],
                         extra_sources=[], frozen_sources=[dict(relative='source.cpp', file=identity(frozen))],
                         executable=identity(root / 'program.exe'), builder=identity(root / 'builder.py'),
                         overlay=identity(root / 'overlay.json'))
            path = root / 'build.json'
            path.write_text(json.dumps(build))
            source.unlink()
            self.assertEqual(retained_build(path)['exit_code'], 0)
            for artifact in (frozen, root / 'builder.py', root / 'overlay.json'):
                original = artifact.read_bytes()
                artifact.write_bytes(b'changed')
                with self.subTest(artifact=artifact.name), self.assertRaises(ValueError):
                    retained_build(path)
                artifact.write_bytes(original)
            build['frozen_sources'][0]['file']['sha256'] = '0' * 64
            path.write_text(json.dumps(build))
            with self.assertRaisesRegex(ValueError, 'metadata differs'):
                retained_build(path)

    def profile(self, root):
        module = dict(name='fixture', address=0x08800000, size=16, isActive=True)
        code = root / 'code.bin'
        code.write_bytes(struct.pack('<4I', 0x24020001, 0x03e00008, 0, 0))
        counters = dict(enabled=True, saturated=0, droppedEdges=0, droppedServices=0,
                        visitedPcs=2, exportedPcs=2, pcs=[[module['address'], 5], [module['address'] + 4, 3]],
                        opcodes=[3] + [0] * 8 + [5] + [0] * 54, outsideRam=0, instructions=8)
        record = dict(schema='psprecomp.game-route.v1', status='captured', profiles=[counters],
                      module_captures=[dict(module=module, file=identity(code))])
        path = root / 'route.json'
        path.write_text(json.dumps(record))
        return path, record

    def test_game_batch_contains_actual_words_and_branch_delay(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            path, _ = self.profile(root)
            module, targets = selection(path, path, 1, scope='whole', reached_blocks=True)
            self.assertEqual(module['name'], 'fixture')
            self.assertEqual(len(targets), 1)
            self.assertEqual(targets[0]['words'][:3], [0x24020001, 0x03e00008, 0])
            self.assertEqual(targets[0]['instructions'], 8)
            self.assertLessEqual(targets[0]['address'] + targets[0]['size'], module['address'] + module['size'])

    def test_game_batch_rejects_altered_code_and_incomplete_counters(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            path, record = self.profile(root)
            (root / 'code.bin').write_bytes(b'changed')
            with self.assertRaises(ValueError):
                selection(path, path, 1, scope='whole', reached_blocks=True)
            path, record = self.profile(root)
            record['profiles'][0]['exportedPcs'] -= 1
            path.write_text(json.dumps(record))
            with self.assertRaises(ValueError):
                selection(path, path, 1, scope='whole', reached_blocks=True)

    def test_game_batch_rejects_failed_routes_and_missing_whole_scope(self):
        with tempfile.TemporaryDirectory() as name:
            path, record = self.profile(Path(name))
            with self.assertRaises(ValueError):
                selection(path, path, 1, reached_blocks=True)
            record['status'] = 'failed'
            path.write_text(json.dumps(record))
            with self.assertRaises(ValueError):
                selection(path, path, 1, scope='whole', reached_blocks=True)


if __name__ == '__main__':
    unittest.main()
