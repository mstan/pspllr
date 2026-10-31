# SPDX-License-Identifier: GPL-3.0-only
"""Real owned admission/parser, gason and library hashing; lifecycle is a spy."""
import copy
import hashlib
import json
import os
from pathlib import Path
import tempfile
import unittest

from pspllr_services import BACKENDS, apply as services_apply, owned_library
import pspllr_services_test as service_tests
from pspllr_references import HEADER, apply, inventory, selection, validate_report


class CompiledReferenceTests(unittest.TestCase):
    compile = classmethod(service_tests.CompiledServiceTests.compile.__func__)
    session = service_tests.CompiledServiceTests.session
    probe = service_tests.CompiledServiceTests.probe

    @classmethod
    def setUpClass(cls):
        donor = os.environ.get('PSPLLR_ENTRY_DONOR_ROOT')
        base = os.environ.get('PSPLLR_WINDOW_BASE_ROOT')
        library = os.environ.get('PSPLLR_ATRAC_LIBRARY')
        if not all((donor, base, library)):
            raise unittest.SkipTest('Set pinned donor/base and owned ATRAC library')
        cls.donor = Path(donor)
        cls.library = owned_library(library, 'original-library')
        cls.tmp = tempfile.TemporaryDirectory(prefix='pspllr-references-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.folder = Path(cls.tmp.name)
        from pspllr_window import apply as window_apply
        for backend in BACKENDS:
            folder = cls.folder/backend
            folder.mkdir()
            for window in (False, True):
                files = {'headless/Headless.cpp': (Path(base)/'headless/Headless.cpp').read_bytes()}
                if window:
                    files = window_apply(files, cls.donor)
                files = apply(services_apply(files, cls.donor, backend, windowed=window), backend)
                for name in (HEADER, 'Core/HLE/PspllrServices.h', *(['headless/PspllrWindow.h'] if window else [])):
                    p = folder/name
                    p.parent.mkdir(parents=True, exist_ok=True)
                    p.write_bytes(files[name])
                text = files['headless/Headless.cpp'].decode()
                source = ('#include <cstdio>\n#define PPSSPP_PLATFORM(x) 0\n'
                    'namespace PspllrCpuPolicy { const char *const name="aot-with-residual"; }\n'
                    'namespace PspllrWindow { void Shutdown() {} bool Unattended() { return false; } }\n'
                    'static int PspllrAdoptedHostMain(int,const char *[]) '
                    '{ std::puts("adopted-host-entered"); return 0; }\n'+
                    text[text.index('// PSPLLR session entry.'):])
                cls.compile(folder, 'window-entry' if window else 'entry', source,
                    [cls.donor/'ext/gason/gason.cpp', cls.donor/'Common/Crypto/sha256.cpp'])

    def test_real_descriptions_identify_scope_dependencies_and_unavailable_groups(self):
        for backend in BACKENDS:
            for host in ('entry', 'window-entry'):
                with self.subTest(backend=backend, host=host):
                    result = self.probe(backend, host=host)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    value = json.loads(result.stdout)
                    expected = inventory(backend)
                    self.assertEqual(value['referenceInventory'], expected)
                    serialized = json.dumps(expected, sort_keys=True, separators=(',', ':'))
                    self.assertEqual(value['referenceInventorySha256'], hashlib.sha256(serialized.encode()).hexdigest())
                    self.assertFalse(expected['wholeGameLleAvailable'])
                    self.assertEqual(expected['boundaries']['movie']['selectable'], [])
                    self.assertEqual(expected['boundaries']['sas-synthesis']['selectable'], ['native'])
                    self.assertIn('sceAudiocodec', expected['boundaries']['atrac-streaming']['sharedNative'])
                    self.assertNotIn('adopted-host-entered', result.stdout)

    def test_supported_requests_bind_the_compiled_group_and_complete_once(self):
        for backend in BACKENDS:
            for host in ('entry', 'window-entry'):
                for request in ({}, {'atrac-streaming': backend, 'sas-synthesis': 'native'}):
                    with self.subTest(backend=backend, host=host, request=request):
                        data = self.session(backend)
                        if host == 'window-entry':
                            data.update(debugger_port=0, wall_seconds=0, guest_seconds=0)
                        data['reference_selections'] = request
                        result = self.probe(backend, data, host)
                        self.assertEqual(result.returncode, 0, result.stderr)
                        self.assertEqual(result.stdout.count('adopted-host-entered'), 1)
                        report = json.loads(Path(data['entry_report']).read_bytes())
                        runtime = dict(atrac_streaming_backend=backend, reference_inventory=selection(backend))
                        if host == 'window-entry':
                            runtime['owned_window'] = 'pspllr-win32-session-v1'
                        validate_report(report, 0, runtime)

    def assert_early_rejection(self, backend, request, host='entry', raw=None):
        data = self.session(backend)
        data['reference_selections'] = request
        folder = self.folder/backend
        data['dump_audio'] = str(folder/'audio.wav')
        screenshot = folder/'screen.png'
        data['screenshots'] = '2:'+str(screenshot)
        outputs = [Path(data[k]) for k in ('entry_report', 'cpu_report', 'dump_audio')]+[screenshot]
        for p in outputs:
            p.write_bytes(b'existing output must survive rejected policy')
        inputs = [Path(data[k]) for k in ('image', 'config')]+[folder/'nand/flash0/kd/libatrac3plus.prx']
        before = {p: p.read_bytes() for p in outputs+inputs}
        if raw is None:
            result = self.probe(backend, data, host)
        else:
            import subprocess
            path = folder/'session.json'
            path.write_text(raw(json.dumps(data)), encoding='utf-8')
            result = subprocess.run([str(folder/(host+'.exe')), '--session', str(path)],
                capture_output=True, text=True, timeout=10,
                creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertNotIn('adopted-host-entered', result.stdout)
        self.assertTrue(all(p.read_bytes() == b for p, b in before.items()))

    def test_unavailable_requests_preserve_all_inputs_outputs_before_lifecycle(self):
        for backend in BACKENDS:
            requests = [{'movie': b} for b in ('native', 'original-library')]+[
                {'sas-synthesis': 'original-library'}, {'whole-game': 'lle'},
                {'atrac-streaming': 'native' if backend != 'native' else 'original-library'},
                {'unknown': 'native'}, {'sas-synthesis': None}, {'sas-synthesis': True},
                {'sas-synthesis': ['native']}, {'sas-synthesis': ''}, None, True, [], 'native']
            for host in ('entry', 'window-entry'):
                for request in requests:
                    with self.subTest(backend=backend, host=host, request=request):
                        self.assert_early_rejection(backend, request, host)

    def test_nested_duplicates_encoded_nul_and_whole_game_lle_reject_early(self):
        for backend in BACKENDS:
            for mutation in (
                lambda s: s.replace('"reference_selections": {}',
                    '"reference_selections":{"sas-synthesis":"native","sas-synthesis":"original-library"}'),
                lambda s: s.replace('"reference_selections": {}',
                    '"reference_selections":{"sas-synthesis\\u0000other":"native"}'),
                lambda s: s[:-1]+',"services":"lle"}',
            ):
                self.assert_early_rejection(backend, {}, raw=mutation)

    def test_report_validation_rejects_forged_availability_scope_selection_and_identity(self):
        for backend in BACKENDS:
            data = self.session(backend)
            self.assertEqual(self.probe(backend, data).returncode, 0)
            report = json.loads(Path(data['entry_report']).read_bytes())
            mutations = [
                lambda r: r['referenceInventory'].__setitem__('wholeGameLleAvailable', True),
                lambda r: r['referenceInventory']['boundaries']['movie'].__setitem__('selectable', ['original-library']),
                lambda r: r['referenceInventory']['boundaries']['atrac-streaming'].__setitem__('sharedNative', []),
                lambda r: r['referenceInventory']['boundaries']['sas-synthesis'].__setitem__('selected', 'original-library'),
                lambda r: r.__setitem__('referenceInventorySha256', '0'*64),
            ]
            for mutation in mutations:
                bad = copy.deepcopy(report)
                mutation(bad)
                with self.assertRaises(ValueError):
                    validate_report(bad, 0, dict(atrac_streaming_backend=backend, reference_inventory=selection(backend)))

    def test_retained_identity_survives_current_catalog_edits_and_rejects_foreign_digest(self):
        from unittest.mock import patch
        for backend in BACKENDS:
            data = self.session(backend)
            self.assertEqual(self.probe(backend, data).returncode, 0)
            report = json.loads(Path(data['entry_report']).read_bytes())
            runtime = dict(atrac_streaming_backend=backend, reference_inventory=selection(backend))
            with patch('pspllr_references.EVIDENCE', {'future-catalog': 'different'}):
                validate_report(report, 0, runtime)
            runtime['reference_inventory']['sha256'] = '0'*64
            with self.assertRaises(ValueError):
                validate_report(report, 0, runtime)


if __name__ == '__main__':
    unittest.main()
