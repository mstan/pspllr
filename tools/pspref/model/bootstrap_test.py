# SPDX-License-Identifier: MIT
"""Guard tests for retained bootstrap metadata, not original-firmware tests."""
import copy
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from run_adopted import validate_slim_bootstrap


def pin(path):
    return dict(path=str(path),sha256=hashlib.sha256(path.read_bytes()).hexdigest())


class BootstrapTests(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='psprecomp-model-guards-')
        self.addCleanup(self.temp.cleanup);self.root=Path(self.temp.name)
        sources=[]
        for i in range(3):
            path=self.root/f'producer-{i}';path.write_bytes(b'authored guard fixture');sources.append(pin(path))
        inputs=[];files=[]
        for name in ('loadexec_02g.prx','pspbtcnf_02g.bin'):
            source=self.root/name;source.write_bytes(b'~PSP'+bytes(0x14c))
            target=self.root/'run/flash0/kd'/name;target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(b'staged fixture')
            inputs.append(dict(relative='kd/'+name,source=pin(source)))
            files.append(dict(path='kd/'+name,raw_sha256=pin(source)['sha256'],staged_sha256=pin(target)['sha256'],
                              wrapper=True,actual_cmd8_roundtrip=True,mutation_rejected=True))
        sequence=['selected','kl4e-enter','kl4e-ready','kl3e-ready','loadexec-ready','reboot-ready','reboot-expanded','reboot-arguments','loader-return']
        self.boot=dict(schema='psprecomp.hardware-model.bootstrap.v1',stages=[dict(stage=n,first='0x00000000',second='0x00000000') for n in sequence])
        for i in (0,7):self.boot['stages'][i].update(first='0x00000001',second='0x04000000')
        self.boot['stages'][8].update(first='0x00000001',second='0x00000002')
        self.stage=dict(schema='psprecomp.model-input-stage.v1',files=files)
        self.original=dict(configured_model=1,entry_stage='loadexec',model_staging_sources=sources,model_inputs=inputs)

    def profile(self,boot=None,stage=None):
        result=copy.deepcopy(self.original)
        for key,name,data in [('bootstrap_observations','bootstrap.json',boot or self.boot),('model_input_stage','stage.json',stage or self.stage)]:
            path=self.root/name;path.write_text(json.dumps(data),encoding='utf-8');result[key]=pin(path)
        return result

    def test_valid_and_wrong_profile(self):
        validate_slim_bootstrap(self.profile(),self.root)
        for key,value in [('configured_model',0),('entry_stage','ipl'),('model_staging_sources',[]),('model_inputs',[])]:
            profile=self.profile();profile[key]=value
            with self.subTest(key=key),self.assertRaises(ValueError):validate_slim_bootstrap(profile,self.root)

    def test_boot_arguments_order_and_completion(self):
        changes=[(0,'first','0x00000000'),(7,'second','0x02000000'),(8,'first','0x00000000'),(8,'second','0x00000001')]
        for index,key,value in changes:
            boot=copy.deepcopy(self.boot);boot['stages'][index][key]=value
            with self.subTest(index=index,key=key),self.assertRaises(ValueError):validate_slim_bootstrap(self.profile(boot=boot),self.root)
        for stages in (self.boot['stages']+[self.boot['stages'][-1]],list(reversed(self.boot['stages']))):
            boot=copy.deepcopy(self.boot);boot['stages']=stages
            with self.subTest(sequence=True),self.assertRaises(ValueError):validate_slim_bootstrap(self.profile(boot=boot),self.root)

    def test_consumer_file_set_and_flags(self):
        for key,value in [('wrapper',False),('actual_cmd8_roundtrip',False),('mutation_rejected',False),('raw_sha256','0'*64)]:
            stage=copy.deepcopy(self.stage);stage['files'][0][key]=value
            with self.subTest(key=key),self.assertRaises(ValueError):validate_slim_bootstrap(self.profile(stage=stage),self.root)
        stage=copy.deepcopy(self.stage);stage['files'].append(stage['files'][0])
        with self.assertRaises(ValueError):validate_slim_bootstrap(self.profile(stage=stage),self.root)

    def test_retained_file_tampering(self):
        profile=self.profile()
        target=self.root/'run/flash0/kd/loadexec_02g.prx';target.write_bytes(b'changed staged fixture')
        with self.assertRaises(ValueError):validate_slim_bootstrap(profile,self.root)


if __name__=='__main__':unittest.main()
