# SPDX-License-Identifier: GPL-3.0-only
"""Which plans the Mods page lists, and that listing changes nothing about how a plan is checked and handed over."""
import contextlib,copy,io,json,sys,tempfile,unittest
from pathlib import Path
HERE=Path(__file__).resolve().parent
sys.path[:0]=[str(HERE),str(HERE/'psp_launcher')]
import pspllr_launcher as launcher,pspllr_mods as mods,pspllr_plans as plans
from pspllr_title import load as load_title
from title_fixture import TITLE

BUILTIN={'psp.rendering.internal-resolution','psp.rendering.supersampling','psp.diagnostics.recording','test.widescreen'}


class PlanList(unittest.TestCase):
    def setUp(self):
        folder=tempfile.TemporaryDirectory();self.addCleanup(folder.cleanup);self.root=Path(folder.name)
        self.package,self.profile=self.root/'package',self.root/'profile';self.title=copy.deepcopy(TITLE)

    def plan(self,root,name,space='ram',address=0x08900000,**feature):
        folder=root/'mods/plans';folder.mkdir(parents=True,exist_ok=True)
        patch=dict(space=space,address=address,expected='00000000',replacement='0000b4c2')
        value=dict(schema='pspllr.mod-package.v1',target=self.title['target'],original_sha256=self.title['input']['sha256'],
            feature=dict(id=name,title=name+' title',description='x',enabled_by_default=False,options=[]),
            plan=dict(id=name,phase='boot' if space=='image' else 'frame',patches=[patch]))
        (folder/(name+'.json')).write_text(json.dumps(value),encoding='utf-8');return value['plan']

    def found(self,**more):return plans.discover(self.package,self.profile,self.title,**more)

    def page(self,packages):
        """The ids of every row the launcher gets for its Mods page."""
        state=dict(image='',nand_source='n',memstick='m',audio_enabled=True,volume=50,input={'source':'keyboard','gamepad_index':0},mods={})
        text=launcher.catalog_text(self.title['target'],state,'',self.title,packages.features())
        return {launcher.unhex(row.split()[1]) for row in text.splitlines() if row.startswith('feature ')}

    def handed_over(self,packages,*names):
        path=self.root/'launch/mod-plan.json';path.parent.mkdir(exist_ok=True)
        made=plans.selected(packages,{name:{'enabled':True} for name in names},self.title,path)
        return json.loads(made.read_text('utf-8')) if made else None

    def test_a_title_with_examples_lists_none_of_them(self):
        self.plan(self.package,'made.example.ram');self.plan(self.package,'made.example.image','image')
        packages=self.found();self.assertEqual(packages.notices,[]);self.assertTrue(BUILTIN>=self.page(packages))
        self.assertFalse(any(x.startswith('made.') for x in self.page(packages)));self.assertEqual(set(packages.unlisted),{'made.example.ram','made.example.image'})

    def test_a_title_without_plans_lists_its_own_features(self):
        self.assertEqual(self.page(self.found()),{x['id'] for x in mods.catalog(self.title['target'],self.title)['features']})

    def test_a_plan_the_title_names_is_listed(self):
        self.plan(self.package,'made.for-players');self.plan(self.package,'made.example.ram');self.title['player_plans']=['made.for-players']
        self.assertEqual({x for x in self.page(self.found()) if x.startswith('made.')},{'made.for-players'})

    def test_a_developer_sees_the_examples_and_they_still_run(self):
        ram,image=self.plan(self.package,'made.example.ram'),self.plan(self.package,'made.example.image','image',0x08901000)
        packages=self.found(every=True);self.assertTrue({'made.example.ram','made.example.image'}<=self.page(packages))
        made=self.handed_over(packages,'made.example.ram','made.example.image')
        self.assertEqual(sorted(made['plans'],key=lambda x:x['id']),[image,ram]);self.assertEqual(made['original_sha256'],self.title['input']['sha256'])

    def test_plans_of_the_player_are_listed_and_run(self):
        ram,image=self.plan(self.profile,'own.ram'),self.plan(self.profile,'own.image','image',0x08901000);packages=self.found()
        self.assertTrue({'own.ram','own.image'}<=self.page(packages))
        self.assertEqual(sorted(self.handed_over(packages,'own.ram','own.image')['plans'],key=lambda x:x['id']),[image,ram])

    def test_a_copy_of_an_example_in_the_profile_is_the_players(self):
        self.plan(self.package,'made.example.ram');own=self.plan(self.profile,'made.example.ram',address=0x08902000);packages=self.found()
        self.assertIn('made.example.ram',self.page(packages));self.assertEqual(self.handed_over(packages,'made.example.ram')['plans'],[own])
        self.assertEqual(packages.left_out({'made.example.ram':{'enabled':True}}),'')

    def test_conflicts_and_guards_stay(self):
        self.plan(self.profile,'own.one');self.plan(self.profile,'own.two');packages=self.found()
        self.assertEqual(packages.conflicts,{'own.one':['own.two'],'own.two':['own.one']})
        with self.assertRaises(ValueError):self.handed_over(packages,'own.one','own.two')
        path=self.profile/'mods/plans/own.two.json';value=json.loads(path.read_text('utf-8'));value['original_sha256']='0'*64;path.write_text(json.dumps(value),'utf-8')
        notice,=self.found().notices;self.assertIn('own.two.json',notice['title'])

    def test_a_choice_from_an_older_version_is_off_and_said(self):
        self.plan(self.package,'made.example.ram');self.plan(self.package,'made.example.image','image');packages=self.found()
        saved={'made.example.ram':{'enabled':True,'options':{}},'made.example.image':{'enabled':False,'options':{}}}
        said=packages.left_out(saved);self.assertIn('made.example.ram title',said);self.assertNotIn('made.example.image',said)
        self.assertEqual(packages.left_out({}),'');self.assertIsNone(self.handed_over(packages,*saved))

    def test_the_build_names_unlisted_plans_and_refuses_unknown_ones(self):
        game=self.root/'game';game.mkdir();(game/'plans.json').write_text(json.dumps(dict(schema='pspllr.plan-recipes.v1',plans=[
            dict(id=x,title=x,description='x',phase='frame') for x in ('made.for-players','made.example.ram')])),'utf-8')
        toml=game/'game.toml';toml.write_text('[build]\nmod_plans = "plans.json"\n','utf-8')
        inputs=self.root/'inputs.json';inputs.write_text('{"modules":[]}','utf-8');generation=self.root/'generation.json';generation.write_text(json.dumps(dict(input_record=str(inputs))),'utf-8')
        self.title['player_plans']=['made.for-players'];out=io.StringIO()
        with contextlib.redirect_stdout(out):plans.emit_recipes(toml,generation,self.root/'cache',self.title)
        self.assertEqual([x for x in out.getvalue().splitlines() if 'not listed' in x],['Plan not listed for players: made.example.ram; name it in [launcher] player_plans, or leave it as an example'])
        self.title['player_plans']=['made.gone']
        with self.assertRaises(ValueError):plans.emit_recipes(toml,generation,self.root/'cache',self.title)
        toml.write_text('[build]\n','utf-8')
        with self.assertRaises(ValueError):plans.emit_recipes(toml,generation,self.root/'cache',self.title)


if __name__=='__main__':unittest.main()
