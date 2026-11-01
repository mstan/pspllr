# SPDX-License-Identifier: GPL-3.0-only
"""Reuse compiled entry/state admission checks for the fixed movie group."""
import json
import hashlib
import importlib.util
import os
from pathlib import Path
import shutil
import tempfile
import unittest

import pspllr_services_test as service_tests
from pspllr_services import apply as services_apply, owned_library
from pspllr_movie import BACKENDS, FILES, apply, package
from pspllr_references import apply as references_apply, inventory, selection, validate_report


class FrozenMovieAssets(unittest.TestCase):
    def test_changed_or_missing_frozen_source_is_rejected_without_fallback(self):
        with tempfile.TemporaryDirectory(prefix='pspllr-movie-freeze-') as tmp:
            root = Path(tmp)
            helper = root / 'pspllr_movie.py'
            shutil.copyfile(Path(__file__).with_name('pspllr_movie.py'), helper)
            name = FILES[0]
            target = root / name
            target.parent.mkdir(parents=True)
            raw = (package() / name).read_bytes()
            target.write_bytes(raw)
            (root / 'receipt.json').write_text(json.dumps(dict(files=[dict(
                path=str(target), bytes=len(raw), sha256=hashlib.sha256(raw).hexdigest())])))
            spec = importlib.util.spec_from_file_location('frozen_movie_asset_test', helper)
            frozen = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(frozen)
            self.assertEqual(frozen.asset_bytes(name), raw)
            # An added repo-shaped directory cannot bypass the frozen receipt.
            shadow = root / 'movie' / name
            shadow.parent.mkdir(parents=True)
            shadow.write_bytes(raw)
            target.write_bytes(b'changed\n' + raw)
            with self.assertRaises(ValueError):
                frozen.asset_bytes(name)
            target.unlink()
            with self.assertRaises((ValueError, FileNotFoundError)):
                frozen.asset_bytes(name)


class CompiledMovieTests(unittest.TestCase):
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
        cls.tmp = tempfile.TemporaryDirectory(prefix='pspllr-movie-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.folder = Path(cls.tmp.name)
        for backend in BACKENDS:
            folder = cls.folder / backend
            folder.mkdir()
            files = {name: (Path(base) / name).read_bytes() for name in
                     ('headless/Headless.cpp', 'Core/HLE/HLE.cpp')}
            files = services_apply(files, cls.donor, 'native')
            files = references_apply(files, 'native', backend)
            files = apply(files, cls.donor, backend, 'native')
            for name in ('Core/HLE/PspllrServices.h', 'Core/HLE/PspllrReferences.h'):
                target = folder / name
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(files[name])
            for name in FILES:
                if files[name] != (package() / name).read_bytes():
                    raise AssertionError('Movie source changed during composition: ' + name)
            text = files['headless/Headless.cpp'].decode()
            entry = ('#include <cstdio>\n#define PPSSPP_PLATFORM(x) 0\n'
                'namespace PspllrCpuPolicy { const char *const name="aot-with-residual"; }\n'
                'static int PspllrAdoptedHostMain(int,const char *[]) '
                '{ std::puts("adopted-host-entered"); return 0; }\n' +
                text[text.index('// PSPLLR session entry.'):])
            cls.compile(folder, 'entry', entry,
                [cls.donor / 'ext/gason/gason.cpp', cls.donor / 'Common/Crypto/sha256.cpp'])
            cls.compile(folder, 'state', r'''
#include <cassert>
struct Wrap {enum {MODE_READ,MODE_WRITE,ERROR_FAILURE};int mode=MODE_READ,error=-1,reads=0;
    int values[2]={0,0};bool Failed()const{return error==ERROR_FAILURE;}
    void SetError(int value){error=value;}};
void Do(Wrap &p,int &v){if(p.mode==p.MODE_READ)v=p.values[p.reads];else p.values[p.reads]=v;++p.reads;}
#include "Core/HLE/PspllrServices.h"
int main(){
    const int expectedMovie=PspllrServices::originalMovie?28:0;
    for(int flags=0;flags<1024;++flags){int actual=PspllrServices::SelectFlags(flags);
        assert((actual&30)==expectedMovie);assert((actual&~30)==(flags&~30));
        assert(PspllrServices::AdmittedFlags(actual));
        assert(!PspllrServices::AdmittedFlags(actual^4));}
    Wrap old;assert(!PspllrServices::StateSelection(old,7)&&old.reads==0);
    Wrap good;good.values[1]=PspllrServices::originalMovie?1:0;
    assert(PspllrServices::StateSelection(good,8)&&good.reads==2);
    Wrap wrong;wrong.values[1]=PspllrServices::originalMovie?0:1;
    assert(!PspllrServices::StateSelection(wrong,8)&&wrong.Failed());
    Wrap write;write.mode=Wrap::MODE_WRITE;
    assert(PspllrServices::StateSelection(write,8)&&write.values[0]==0&&write.values[1]==(PspllrServices::originalMovie?1:0));
}
''')

    def test_fixed_group_report_and_request_rejection_before_host(self):
        for backend in BACKENDS:
            with self.subTest(backend=backend):
                described = self.probe(backend)
                self.assertEqual(described.returncode, 0, described.stderr)
                report = json.loads(described.stdout)
                self.assertEqual(report['serviceGroups'], {'atrac-streaming': 'native', 'movie': backend})
                self.assertFalse(report['referenceInventory']['wholeGameLleAvailable'])
                data = self.session(backend)
                data.update(atrac_backend='native', movie_backend=backend,
                            reference_selections={'movie': backend})
                accepted = self.probe(backend, data)
                self.assertEqual(accepted.returncode, 0, accepted.stderr)
                self.assertEqual(accepted.stdout.count('adopted-host-entered'), 1)
                validate_report(json.loads(Path(data['entry_report']).read_bytes()), 0,
                    dict(atrac_streaming_backend='native', movie_backend=backend,
                         reference_inventory=selection('native', backend)))
                for bad in ('lle', 2, 'native' if backend != 'native' else 'original-library'):
                    rejected = self.probe(backend, dict(data, movie_backend=bad))
                    self.assertEqual(rejected.returncode, 2)
                    self.assertNotIn('adopted-host-entered', rejected.stdout)
                rejected = self.probe(backend, dict(data,
                    reference_selections={'movie': 'native' if backend != 'native' else 'original-library'}))
                self.assertEqual(rejected.returncode, 2)
                self.assertNotIn('adopted-host-entered', rejected.stdout)

    def test_compiled_state_profile_and_flags(self):
        for backend in BACKENDS:
            result = self.probe(backend, host='state')
            self.assertEqual(result.returncode, 0, result.stderr)

    def test_original_movie_outputs_cannot_overwrite_firmware_or_hardlink_alias(self):
        for hardlink in (False, True):
            with self.subTest(hardlink=hardlink):
                data = self.session('original-library')
                firmware = Path(data['nand']) / 'flash0/kd/mpeg.prx'
                content = b'input preservation fixture, not executable firmware'
                firmware.write_bytes(content)
                target = firmware
                if hardlink:
                    target = self.folder / 'mpeg-output-link'
                    os.link(firmware, target)
                result = self.probe('original-library', dict(data, entry_report=str(target)))
                self.assertEqual(result.returncode, 2, result.stderr)
                self.assertNotIn('adopted-host-entered', result.stdout)
                self.assertEqual(firmware.read_bytes(), content)

    def test_image_only_original_movie_accepts_missing_nand(self):
        data = self.session('original-library')
        nand = self.folder / 'image-only-nand'
        self.assertFalse(nand.exists())
        data['nand'] = str(nand)
        result = self.probe('original-library', data)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.count('adopted-host-entered'), 1)


if __name__ == '__main__':
    unittest.main()
