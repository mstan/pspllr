# SPDX-License-Identifier: GPL-3.0-only
"""Shared PSP plan-package adapter; byte guards are generated from original inputs."""
from pathlib import Path
import copy,hashlib,json,shutil,struct,tomllib
from pspllr_title import source_file,token,text,sha

def read_package(path,descriptor):
    value=json.loads(source_file(path.parent,path.name,16*1024*1024))
    if value.get('schema')!='pspllr.mod-package.v1' or value.get('target')!=descriptor['target'] or value.get('original_sha256')!=descriptor['input']['sha256']:
        raise ValueError('Mod package target/original-image mismatch: '+path.name)
    feature=value.get('feature',{});plan=value.get('plan',{})
    if (set(feature)!={'id','title','description','enabled_by_default','options'} or not token(feature.get('id')) or
        not text(feature.get('title')) or not text(feature.get('description'),2048) or
        feature.get('enabled_by_default') is not False or feature.get('options')!=[] or plan.get('id')!=feature['id']):
        raise ValueError('Invalid runtime-plan feature')
    return value

def discover(package_root,profile,descriptor):
    result={}
    # A user's installed copy replaces a bundled example with the same id.
    # Its actual operations/resources, rather than its path, enter identity.
    for root in (Path(package_root)/'mods/plans',Path(profile)/'mods/plans'):
        if not root.exists():continue
        for path in sorted(root.glob('*.json')):
            value=read_package(path,descriptor)
            result[value['feature']['id']]=(path,value)
            if len(result)>512:raise ValueError('Too many runtime mod packages')
    return result

def selected(packages,state,descriptor,destination):
    plans=[]
    for identity,(path,value) in sorted(packages.items()):
        if not state.get(identity,{}).get('enabled',False):continue
        plan=copy.deepcopy(value['plan'])
        for overlay in plan.get('overlays',[]):
            relative=overlay['file'];data=source_file(path.parent,relative,256*1024*1024)
            digest=hashlib.sha256(data).hexdigest()
            if digest!=overlay['sha256']:raise ValueError('Changed mod resource')
            resource=Path(destination).parent/'resources'/digest
            resource.parent.mkdir(parents=True,exist_ok=True);resource.write_bytes(data)
            overlay['file']='resources/'+digest
        plans.append(plan)
    if not plans:return None
    result=dict(schema='pspllr.mod-plan.v1',target=descriptor['target'],original_sha256=descriptor['input']['sha256'],plans=plans)
    Path(destination).write_text(json.dumps(result,sort_keys=True,indent=2,allow_nan=False)+'\n',encoding='utf-8')
    return Path(destination)

def emit_recipes(title,generation,cache,descriptor):
    if title is None:return None
    title=Path(title);metadata=tomllib.loads(title.read_text(encoding='utf-8'));relative=metadata.get('build',{}).get('mod_plans')
    if not relative:return None
    raw=source_file(title.parent,relative,262144);recipes=json.loads(raw)
    if recipes.get('schema')!='pspllr.plan-recipes.v1':raise ValueError('Invalid plan recipe')
    record=Path(json.loads(Path(generation).read_text(encoding='utf-8'))['input_record'])
    inputs=json.loads(record.read_text(encoding='utf-8'))
    modules={row['name']:(row,record.parent/('module-'+str(i))/'module-linked.bin') for i,row in enumerate(inputs['modules'])}
    key=hashlib.sha256(raw+record.read_bytes()+Path(__file__).read_bytes()).hexdigest()
    output=Path(cache)/'mod-plans'/key;output.mkdir(parents=True,exist_ok=True)
    def original(spec):
        module,path=modules[spec['module']];address=spec['address'];size=spec.get('size',4)
        if type(address) is not int or type(size) is not int or size<1 or address<module['address'] or address+size>module['address']+module['size']:
            raise ValueError('Plan guard is outside its original module')
        with path.open('rb') as stream:stream.seek(address-module['address']);data=stream.read(size)
        if len(data)!=size:raise ValueError('Incomplete original plan guard')
        if spec.get('decode')=='lui-f32':
            word=struct.unpack('<I',data)[0]
            if word>>26!=15:raise ValueError('Plan guard expects an original LUI instruction')
            data=struct.pack('<I',(word&65535)<<16)
        return data
    def encode(spec,expected=None):
        if 'u32' in spec:return struct.pack('<I',spec['u32'])
        if 'f32' in spec:return struct.pack('<f',spec['f32'])
        if 'lui_f32' in spec:
            word=struct.unpack('<I',expected)[0];bits=struct.unpack('<I',struct.pack('<f',spec['lui_f32']))[0]
            if word>>26!=15 or bits&65535:raise ValueError('LUI replacement needs an exactly representable upper-half float')
            return struct.pack('<I',(word&0xffff0000)|(bits>>16))
        raise ValueError('Unknown authored replacement encoding')
    for recipe in recipes['plans']:
        feature={k:recipe[k] for k in ('id','title','description')}
        if not token(feature['id']):raise ValueError('Invalid plan id')
        feature.update(enabled_by_default=False,options=[])
        plan={k:copy.deepcopy(v) for k,v in recipe.items() if k not in ('title','description')}
        for condition in plan.get('conditions',[]):
            if 'expected' in condition:condition['expected']=encode(condition['expected']).hex()
        for patch in plan.get('patches',[]):
            expected=original(patch.pop('expected_from'))
            patch['expected']=expected.hex();patch['replacement']=encode(patch['replacement'],expected).hex()
        for overlay in plan.get('overlays',[]):
            data=overlay.pop('content').encode('utf-8');digest=hashlib.sha256(data).hexdigest()
            resource=output/'resources'/digest;resource.parent.mkdir(exist_ok=True);resource.write_bytes(data)
            overlay.update(file='resources/'+digest,sha256=digest)
        value=dict(schema='pspllr.mod-package.v1',target=descriptor['target'],original_sha256=descriptor['input']['sha256'],feature=feature,plan=plan)
        (output/(feature['id']+'.json')).write_text(json.dumps(value,indent=2,allow_nan=False)+'\n',encoding='utf-8')
    return output
