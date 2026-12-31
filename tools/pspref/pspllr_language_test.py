#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""The Language option from the build's packs to the plan a launch hands the runtime. No game data."""
import copy
import hashlib
import json
from pathlib import Path
import shutil
import tempfile
import unittest

import archive_fixture as fixture
import pspllr_archive as archive
import pspllr_launcher as launcher
import pspllr_localization as localization
import pspllr_mods as mods
import pspllr_plans as plans
from pspllr_localization_test import Game

ON={'psp.language':{'enabled':True,'options':{'language':'en'}}}


class LanguageTests(unittest.TestCase):
    def setUp(self):
        folder=tempfile.TemporaryDirectory();self.addCleanup(folder.cleanup);self.root=Path(folder.name);self.package=self.root/'package';self.package.mkdir()
        (self.root/'game').mkdir();self.game=Game(self.root/'game');image=self.game.iso.read_bytes()
        self.descriptor=dict(schema='pspllr.title.v1',target='made-up',title='Made up',disc_id='TEST00001',disc_version='1.00',region='Test',save_namespace='made-up',boot_target='image',
            input=dict(format='iso',byte_size=len(image),sha256=hashlib.sha256(image).hexdigest()),diagnostic_recording=False,frame_interpolation=False,widescreen_feature='',stick_camera_feature='',mod_features=[],player_plans=[],feature_defaults={},hook_producer=None,cover=None,system={})
        self.game.save('fr',dict(text={'a/text.bin':{'T|0':'Bonjour'}}));catalog=json.loads((self.game.source/'catalog.json').read_text('utf-8'))
        catalog['languages'].append(dict(id='fr',label='French',system_language='fr',credit='Nobody either.'));self.game.save('catalog',catalog)
        (self.game.source/'notices').mkdir();(self.game.source/'notices/CREDITS.txt').write_text('thanks','utf-8')
        (self.game.root/'game.toml').write_text('[launcher]\nlocalization = "translations"\n','utf-8')
        self.built=localization.emit(self.game.root/'game.toml',self.game.iso,self.root/'cache',self.descriptor)
        shutil.copytree(self.built,self.package/'mods/localization')

    def found(self):return plans.discover(self.package,self.root/'profile',self.descriptor)
    def launch(self,state,packages=None):
        path=self.root/'launch/mod-plan.json';path.parent.mkdir(exist_ok=True);path.unlink(missing_ok=True)
        plan=plans.selected(packages or self.found(),state,self.descriptor,path);return json.loads(plan.read_text('utf-8')) if plan else None
    def mod(self,name,**operations):
        folder=self.root/'profile/mods/plans';folder.mkdir(parents=True,exist_ok=True)
        (folder/(name+'.json')).write_text(json.dumps(dict(schema='pspllr.mod-package.v1',target='made-up',original_sha256=self.descriptor['input']['sha256'],
            feature=dict(id=name,title=name,description='x',enabled_by_default=False,options=[]),plan=dict(id=name,phase='boot',**operations))),'utf-8')
    def pack(self,name,member):
        read,size=self.game.reader();data=archive.write_pack(self.descriptor['input']['sha256'],archive.Cpk(read,size),{member:[(0,1,b'?')]});folder=self.root/'profile/mods/plans';folder.mkdir(parents=True,exist_ok=True);(folder/name).write_bytes(data)
        return [dict(path='disc0:/DATA/files.cpk',copies=[],format='cpk',file=name,sha256=hashlib.sha256(data).hexdigest())]

    def test_on_by_default_with_one_choice_per_catalog_entry(self):
        packages=self.found();self.assertEqual(packages.notices,[]);feature,=packages.features();option,=feature['options']
        self.assertEqual((feature['id'],feature['title'],feature['enabled_by_default'],option['default']),('psp.language','Language',True,'en'))
        self.assertEqual([c['label'] for c in option['choices']],['English','French']);self.assertNotIn('_status',feature);self.assertIn('Translation by nobody.',feature['description'])

    def test_choices_reach_the_plan(self):
        for state,name,number in (({},'en',1),(ON,'en',1),({'psp.language':{'enabled':True,'options':{'language':'fr'}}},'fr',2)):
            value=self.launch(state);plan,=value['plans'];entry,=plan['archives'];pack=(self.root/'launch'/entry['file']).read_bytes()
            self.assertEqual((plan['phase'],plan['dialog_language']),('boot',number));self.assertEqual(entry['path'],'disc0:/DATA/files.cpk');self.assertEqual(entry['copies'],['ms0:/PSP/SAVEDATA/COPY/FILES.CPK'])
            self.assertEqual(pack,(self.built/(name+'.pack')).read_bytes());self.assertEqual(entry['sha256'],hashlib.sha256(pack).hexdigest())
        self.assertIsNone(self.launch({'psp.language':{'enabled':False,'options':{'language':'en'}}}))

    def test_launcher_round_trip(self):
        packages=self.found();features=packages.features();state=dict(image='',nand_source='n',memstick='m',audio_enabled=True,volume=50,input={'source':'keyboard','gamepad_index':0},mods={})
        text=launcher.catalog_text('made-up',state,'',self.descriptor,features);wanted='feature '+' '.join(launcher.hx(x) for x in ('psp.language','Language',features[0]['description']))+' 1'
        self.assertIn(wanted,text.splitlines());self.assertTrue(all(len(line.split(' '))==len(line.split()) for line in text.splitlines() if launcher.hx('psp.language') in line))
        self.assertEqual(mods.resolve_selection('made-up',ON,descriptor=self.descriptor,extra_features=features)['target'],'made-up')

    def test_a_language_that_is_gone_falls_back(self):
        saved={'psp.language':{'enabled':True,'options':{'language':'xx'}}};packages=self.found();packages.forget_missing_choices(saved)
        self.assertEqual(saved,{'psp.language':{'enabled':True,'options':{}}});self.assertEqual(self.launch(saved)['plans'][0]['dialog_language'],1)

    def test_a_damaged_pack_is_a_notice_and_the_original_plays(self):
        path=self.package/'mods/localization/fr.pack';data=bytearray(path.read_bytes());data[-1]^=1;path.write_bytes(data)
        packages=self.found();notice,=packages.features();self.assertEqual((notice['_notice'],notice['_status']),(True,'Original language only'));self.assertIsNone(self.launch({},packages))

    def test_another_game_or_image_is_refused(self):
        for key,value in (('target','other'),('image','0'*64)):
            path=self.package/'mods/localization/catalog.json';kept=path.read_text('utf-8');path.write_text(json.dumps(dict(json.loads(kept),**{key:value})),'utf-8')
            self.assertNotIn('psp.language',self.found());path.write_text(kept,'utf-8')

    def test_mods_share_an_archive_unless_they_change_the_same_member(self):
        self.mod('other-member',archives=self.pack('p1','last.bin'));self.mod('same-member',archives=self.pack('p2','a/text.bin'));packages=self.found()
        self.assertEqual(packages.notices,[]);self.assertEqual(packages.conflicts,{'psp.language':['same-member'],'same-member':['psp.language']})
        state=dict(ON,**{'other-member':{'enabled':True}});self.assertEqual([p['id'] for p in self.launch(state,packages)['plans']],['other-member','psp.language'])
        with self.assertRaises(ValueError):self.launch({'same-member':{'enabled':True}},packages) # Language is on without being saved

    def test_a_whole_file_overlay_conflicts_with_archive_edits(self):
        folder=self.root/'profile/mods/plans';folder.mkdir(parents=True);(folder/'x').write_bytes(b'x')
        for i,path in enumerate(('disc0:/data/FILES.cpk','fatms0:/psp/savedata/copy/files.cpk','disc0:/DATA/other.cpk')):
            self.mod(f'whole{i}',overlays=[dict(path=path,expected_sha256='absent',file='x',sha256=hashlib.sha256(b'x').hexdigest())])
        self.assertEqual(self.found().conflicts['psp.language'],['whole0','whole1'])

    def test_bad_plans_are_skipped(self):
        good=self.pack('p1','last.bin')
        for name,operations in (('late',dict(archives=good,phase='frame')),('format',dict(archives=[dict(good[0],format='zip')])),('hash',dict(archives=[dict(good[0],sha256='0'*64)])),('dialogs',dict(dialog_language=12)),('twice',dict(archives=good*2))):
            operations=dict(operations);phase=operations.pop('phase','boot');self.mod(name,**operations);path=self.root/'profile/mods/plans'/(name+'.json');value=json.loads(path.read_text('utf-8'));value['plan']['phase']=phase;path.write_text(json.dumps(value),'utf-8')
        packages=self.found();self.assertEqual(list(packages),['psp.language']);self.assertEqual(len(packages.notices),5)
        self.mod('psp.language',dialog_language=3);self.assertEqual(len(self.found().notices),6)

    def test_an_unchanged_language_is_not_compiled_again(self):
        stamp=(self.built/'catalog.json').stat().st_mtime_ns;self.assertEqual(localization.emit(self.game.root/'game.toml',self.game.iso,self.root/'cache',self.descriptor),self.built);self.assertEqual((self.built/'catalog.json').stat().st_mtime_ns,stamp)
        self.assertEqual((self.built/'notices/CREDITS.txt').read_text('utf-8'),'thanks')
        self.game.save('fr',dict(text={'a/text.bin':{'T|1':'Sans code'}}))
        with self.assertRaises(localization.Refused):localization.emit(self.game.root/'game.toml',self.game.iso,self.root/'cache',self.descriptor)
        self.assertEqual([p.name for p in self.built.parent.iterdir()],[self.built.name])


if __name__=='__main__':unittest.main()
