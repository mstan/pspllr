# SPDX-License-Identifier: MIT
import copy
import hashlib
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest import mock
from pspllr_title import load, validate, admit_image, XMB
from psp_launcher.title_fixture import TITLE

class TitleTests(unittest.TestCase):
    def test_game_owned_manifest_when_selected(self):
        path=os.environ.get('PSPLLR_TEST_GAME_MANIFEST')
        if not path:self.skipTest('optional real consumer manifest')
        value=load(path)
        game=__import__('tomllib').loads(Path(path).read_text(encoding='utf-8'))
        self.assertEqual(value['input'],{k:game['input'][k] for k in ('format','byte_size','sha256')})
        self.assertEqual(value['title'],game['game']['title'])
        self.assertEqual(value['save_namespace'],game['launcher']['save_namespace'])
        producer=game['launcher'].get('hook_producer')
        self.assertEqual(value['hook_producer'],producer and dict(path=producer,sha256=hashlib.sha256((Path(path).parent/producer).read_bytes()).hexdigest()))
        self.assertEqual(value['system'],game['launcher'].get('system',{}))
        self.assertEqual(value['feature_defaults'],game['launcher'].get('defaults',{}))
        with tempfile.TemporaryDirectory() as folder:
            p=Path(folder)/'title.json';p.write_text(json.dumps(value),encoding='utf-8')
            self.assertEqual(load(p,value['target']),value)
            with self.assertRaises(ValueError):load(p,'different-title')
    def test_descriptor_rejections(self):
        for key,bad in [('schema','other'),('target','../escape'),('save_namespace','other'),('boot_target','vsh'),('diagnostic_recording',1),('frame_interpolation',1),('title','nul\0title'),('widescreen_feature','unknown')]:
            value=copy.deepcopy(TITLE);value[key]=bad
            with self.subTest(key=key),self.assertRaises(ValueError):validate(value)
        for bad in [dict(format='iso',byte_size=True,sha256='a'*64),dict(format='iso',byte_size=2**32,sha256='a'*64),dict(format='iso',byte_size=42,sha256='A'*64)]:
            value=copy.deepcopy(TITLE);value['input']=bad
            with self.assertRaises(ValueError):validate(value)
        value=copy.deepcopy(TITLE);value['mod_features']*=2
        with self.assertRaises(ValueError):validate(value)
        value=copy.deepcopy(TITLE);value['hook_producer']=dict(path='../outside',sha256='a'*64)
        with self.assertRaises(ValueError):validate(value)
        with self.assertRaises(ValueError):load(target='unregistered-title')
        value=copy.deepcopy(XMB);value['input']['sha256']='a'*64
        with self.assertRaises(ValueError):validate(value)
    def test_feature_defaults_name_a_switch_and_a_value_the_engine_offers(self):
        inner='psp.rendering.internal-resolution';smooth='psp.presentation.frame-interpolation'
        good={inner:dict(enabled=True,options=dict(scale=2)),'psp.rendering.supersampling':dict(enabled=True)}
        self.assertEqual(validate(dict(copy.deepcopy(TITLE),feature_defaults=good))['feature_defaults'],good)
        self.assertEqual(TITLE['feature_defaults'],{})
        rate={smooth:dict(enabled=False,options=dict(rate='60'))}
        validate(dict(copy.deepcopy(TITLE),frame_interpolation=True,feature_defaults=rate))
        for bad in (None,[],rate,{'psp.diagnostics.recording':dict(enabled=True)},{'test.widescreen':dict(enabled=True)},{inner:True},{inner:dict(options=dict(scale=2))},
                    {inner:dict(enabled=1)},{inner:dict(enabled=True,scale=2)},{inner:dict(enabled=True,options=dict(scale=5))},{inner:dict(enabled=True,options=dict(scale='2'))},
                    {inner:dict(enabled=True,options=dict(scale=True))},{inner:dict(enabled=True,options=dict(size=2))}):
            with self.subTest(bad=bad),self.assertRaises(ValueError):validate(dict(copy.deepcopy(TITLE),feature_defaults=bad))
    def test_system_defaults_are_declared_values_for_new_profiles_only(self):
        from pspllr_launcher import system_defaults
        value=dict(copy.deepcopy(XMB),target='game',save_namespace='game',boot_target='image',
                   input=dict(format='iso',byte_size=1,sha256='a'*64),system=dict(language='ja',confirm_button='circle'))
        self.assertEqual(validate(value)['system'],dict(language='ja',confirm_button='circle'))
        for bad in (None,dict(language='jp'),dict(language=0),dict(nickname='x')):
            with self.assertRaises(ValueError):validate(dict(value,system=bad))
        text='[SystemParam]\nPSPModel=0\n'
        self.assertEqual(system_defaults(text,{}),text)
        self.assertEqual(system_defaults(text,value['system']),text+'GameLanguage=0\nButtonPreference=0\n')

    def test_original_image_whole_file_size_digest_and_mutation(self):
        with tempfile.TemporaryDirectory() as folder:
            p=Path(folder)/'owned.iso';raw=b'authored original input';p.write_bytes(raw)
            value=copy.deepcopy(TITLE);value['input'].update(byte_size=len(raw),sha256=hashlib.sha256(raw).hexdigest())
            self.assertEqual(admit_image(p,value),p.resolve());self.assertEqual(p.read_bytes(),raw)
            p.write_bytes(raw+b'x')
            with self.assertRaises(ValueError):admit_image(p,value)
            p.write_bytes(b'x'*len(raw))
            with self.assertRaises(ValueError):admit_image(p,value)
            p.write_bytes(raw)
            original=hashlib.file_digest
            def mutate(stream,kind):
                digest=original(stream,kind);p.write_bytes(raw+b'x');return digest
            with mock.patch('pspllr_title.hashlib.file_digest',side_effect=mutate),self.assertRaises(ValueError):admit_image(p,value)
            with self.assertRaises((ValueError,OSError)):admit_image(Path(folder),value)

if __name__=='__main__':unittest.main()
