# SPDX-License-Identifier: GPL-3.0-only
"""Shared PSP plan-package adapter; byte guards are generated from original inputs."""
from pathlib import Path
import copy,hashlib,json,re,shutil,struct,tomllib
from pspllr_title import SYSTEM,source_file,token,text,sha

LANGUAGE='psp.language'
PACKED='pspllr.localization-packs.v1'
RESOURCES=256*1024*1024

# Trusted hooks that read their own data. Such a package keeps that data in a
# folder beside its JSON file with the same stem; see docs/VISUAL_REMIX.md.
HOOK_DATA={'pspllr.visual_remix':'remix.json'}


def _hook_data(path,plan):
    """Package data folder of a hook listed in HOOK_DATA, checked link-free."""
    entries=[HOOK_DATA[hook] for hook in plan.get('hooks',[]) if hook in HOOK_DATA]
    if not entries:return None
    for entry in entries:source_file(path.parent,path.stem+'/'+entry,16*1024*1024)
    return path.parent/path.stem


def _object(pairs):
    result={}
    for key,value in pairs:
        if key in result:raise ValueError('Duplicate package field: '+key)
        result[key]=value
    return result


def _hex(value):
    if type(value) is not str or not value or len(value)>512*1024*1024 or len(value)%2 or not re.fullmatch('[0-9a-f]+',value):
        raise ValueError('Invalid mod byte extent')
    return len(value)//2


def _address(value):
    address,offset,pointer=value.get('address'),value.get('offset',0),value.get('pointer',False)
    if any(type(n) is not int or not 0<=n<=0xffffffff for n in (address,offset)) or type(pointer) is not bool:
        raise ValueError('Invalid mod address/offset')
    if not pointer and address+offset>0xffffffff:raise ValueError('Mod address overflow')
    return pointer,address,offset


def _path(value):
    if not text(value,4095) or ':' not in value or '\\' in value or '..' in value:raise ValueError('Invalid overlay path')
    return value.translate(str.maketrans('ABCDEFGHIJKLMNOPQRSTUVWXYZ','abcdefghijklmnopqrstuvwxyz'))


def _same_device(path):
    # The memory stick answers to several names; the runtime folds them the same way.
    for alias in ('fatms0:','fatms:','pfat0:','memstick:'):
        if path.startswith(alias):return 'ms0:'+path[len(alias):]
    return path


def _pack(root,archive,image):
    if set(archive)!={'path','copies','format','file','sha256'} or archive['format']!='cpk' or not sha(archive['sha256']):raise ValueError('Invalid archive fields')
    if type(archive['copies']) is not list or len(archive['copies'])>16:raise ValueError('Invalid archive copies')
    for path in (archive['path'],*archive['copies']):_path(path)
    data=source_file(root,archive['file'],RESOURCES)
    if hashlib.sha256(data).hexdigest()!=archive['sha256']:raise ValueError('Changed mod resource')
    from pspllr_archive import read_pack
    made_for,members=read_pack(data)
    if made_for!=image:raise ValueError('Archive pack is for another image')
    return data,sorted(members)


def _claims(plan,members=()):
    """members: for every archive of the plan, the names its pack changes."""
    claims=[]
    for patch in plan.get('patches',[]):
        pointer,address,offset=_address(patch)
        size=_hex(patch.get('expected'))
        if size!=_hex(patch.get('replacement')):raise ValueError('Mod replacement size mismatch')
        if patch.get('space') not in ('ram','image'):raise ValueError('Unknown PSP memory space')
        start=offset if pointer else (address+offset)&0x3fffffff
        if start+size>0x100000000:raise ValueError('Mod extent overflow')
        claims.append(('memory',address&0x3fffffff if pointer else None,start,start+size))
    for hook in plan.get('hooks',[]):
        if not token(hook):raise ValueError('Invalid trusted mod hook identity')
        claims.append(('hook',hook,0,1))
    for overlay in plan.get('overlays',[]):
        claims.append(('overlay',_same_device(_path(overlay.get('path'))),0,1))
    for archive,names in zip(plan.get('archives',[]),members,strict=True):
        path=_same_device(_path(archive['path']))
        claims+=[('archive',p,0,1) for p in (path,*(_same_device(_path(c)) for c in archive['copies']))]
        claims+=[('member',(path,name),0,1) for name in names]
    if 'dialog_language' in plan:claims.append(('dialogs',None,0,1))
    return claims


def _overlap(a,b):
    # Mods may share an archive as long as they change different members; a whole-file overlay may not.
    if a[0]=='archive' or b[0]=='archive':return {a[0],b[0]}=={'archive','overlay'} and a[1]==b[1]
    return a[:2]==b[:2] and a[2]<b[3] and b[2]<a[3]


def read_package(path,descriptor):
    value=json.loads(source_file(path.parent,path.name,16*1024*1024),object_pairs_hook=_object)
    if type(value) is not dict:raise ValueError('Mod package must be an object')
    if set(value)!={'schema','target','original_sha256','feature','plan'}:raise ValueError('Unknown package fields')
    if value.get('schema')!='pspllr.mod-package.v1' or value.get('target')!=descriptor['target'] or value.get('original_sha256')!=descriptor['input']['sha256']:
        raise ValueError('Mod package target/original-image mismatch: '+path.name)
    feature=value.get('feature',{});plan=value.get('plan',{})
    if (type(feature) is not dict or type(plan) is not dict or set(feature)!={'id','title','description','enabled_by_default','options'} or not token(feature.get('id')) or
        not text(feature.get('title'),127) or not text(feature.get('description'),511) or
        feature.get('enabled_by_default') is not False or feature.get('options')!=[] or plan.get('id')!=feature['id']):
        raise ValueError('Invalid runtime-plan feature')
    if plan.get('phase') not in ('boot','frame'):raise ValueError('Invalid plan phase')
    if set(plan)-{'id','phase','conditions','patches','hooks','overlays','archives','dialog_language'}:raise ValueError('Unknown plan fields')
    for kind in ('conditions','patches','hooks','overlays','archives'):
        if type(plan.get(kind,[])) is not list or len(plan.get(kind,[]))>4096:raise ValueError('Invalid '+kind)
    for condition in plan.get('conditions',[]):
        if type(condition) is not dict:raise ValueError('Invalid condition')
        if set(condition)-{'address','offset','pointer','expected','nonzero'}:raise ValueError('Unknown condition fields')
        _address(condition)
        if type(condition.get('nonzero',False)) is not bool:raise ValueError('Invalid condition guard')
        if not condition.get('nonzero',False):_hex(condition.get('expected'))
    if any(type(p) is not dict for p in plan.get('patches',[])+plan.get('overlays',[])+plan.get('archives',[])):raise ValueError('Invalid mod operation')
    for patch in plan.get('patches',[]):
        if set(patch)-{'space','address','offset','pointer','expected','replacement'}:raise ValueError('Unknown patch fields')
    if 'dialog_language' in plan and (type(plan['dialog_language']) is not int or not 0<=plan['dialog_language']<=11):raise ValueError('Unknown dialog language')
    if plan.get('archives') and plan['phase']!='boot':raise ValueError('An archive can only be edited from the start')
    resource_bytes=0;members=[]
    for archive in plan.get('archives',[]):
        data,names=_pack(path.parent,archive,descriptor['input']['sha256']);members.append(names);resource_bytes+=len(data)
    claims=_claims(plan,members)
    if any(_overlap(a,b) for i,a in enumerate(claims) for b in claims[i+1:]):raise ValueError('Overlapping claims within package')
    try:_hook_data(path,plan)
    except OSError:raise ValueError('Missing trusted hook data folder: '+path.stem) from None
    for overlay in plan.get('overlays',[]):
        if set(overlay)!={'path','expected_sha256','file','sha256'}:raise ValueError('Invalid overlay fields')
        if overlay.get('expected_sha256')!='absent' and not sha(overlay.get('expected_sha256')):raise ValueError('Invalid overlay guard')
        if not sha(overlay.get('sha256')):raise ValueError('Invalid overlay digest')
        data=source_file(path.parent,overlay.get('file'),256*1024*1024)
        resource_bytes+=len(data)
        if hashlib.sha256(data).hexdigest()!=overlay['sha256']:raise ValueError('Changed mod resource')
    if resource_bytes>RESOURCES:raise ValueError('Package resource limit')
    return value


def read_languages(path,descriptor):
    """The title's localization as one more feature: on by default, one choice, a pack behind each."""
    value=json.loads(source_file(path.parent,path.name,1024*1024),object_pairs_hook=_object)
    if type(value) is not dict or set(value)!={'schema','target','image','archive','languages'} or value['schema']!=PACKED:raise ValueError('Invalid localization package')
    if value['target']!=descriptor['target'] or value['image']!=descriptor['input']['sha256']:raise ValueError('Localization is for another game')
    if type(value['languages']) is not list or not 0<len(value['languages'])<=8:raise ValueError('Invalid localization languages')
    plans={};members={}
    for row in value['languages']:
        if set(row)!={'id','label','system_language','credit','sha256','members'} or not token(row['id']) or row['id'] in plans or not text(row['label'],63) or not text(row['credit'],200):raise ValueError('Invalid localization language')
        archive=dict(value['archive'],format='cpk',file=row['id']+'.pack',sha256=row['sha256']);_,names=_pack(path.parent,archive,value['image'])
        plans[row['id']]=dict(id=LANGUAGE,phase='boot',archives=[archive]);members.setdefault('all',set()).update(names)
        if row['system_language'] is not None:plans[row['id']]['dialog_language']=SYSTEM['language'][row['system_language']]
    first=value['languages'][0]['id']
    feature=dict(id=LANGUAGE,title='Language',description=_display('Play in the language chosen here. Off plays the original Japanese. '+' '.join(row['label']+': '+row['credit'] for row in value['languages']),511),
        enabled_by_default=True,options=[dict(id='language',label='Language',type='choice',default=first,choices=[dict(value=row['id'],label=row['label']) for row in value['languages']])])
    return dict(schema='pspllr.mod-package.v1',target=value['target'],original_sha256=value['image'],feature=feature,plan=plans[first],_plans=plans),[sorted(members['all'])]


def _display(value,limit):
    return ''.join(c if ord(c)>=32 and ord(c)!=127 else ' ' for c in str(value)).encode()[:limit].decode('utf-8','ignore')


class Packages(dict):
    def __init__(self):
        super().__init__();self.notices=[];self.extra_notices=0;self.conflicts={};self.unlisted={}

    def add_notice(self,path,title,error,status):
        if len(self.notices)>=64:
            self.extra_notices+=1
            return
        self.notices.append(dict(id='psp.mod-error.'+hashlib.sha256(str(path).encode()).hexdigest()[:16],
            title=_display(title,127),description=_display(str(error),511),
            enabled_by_default=False,options=[],_notice=True,_status=status))

    def forget_missing_choices(self,saved):
        """A choice a later package no longer has, such as a removed language, falls back to the default."""
        for identity,(_,value) in self.items():
            options=saved.get(identity,{}).get('options') if type(saved.get(identity,{})) is dict else None
            if type(options) is not dict:continue
            known={o['id']:[c['value'] for c in o['choices']] for o in value['feature']['options']}
            for name in [n for n,choice in options.items() if choice not in known.get(n,())]:del options[name]

    def left_out(self,saved):
        """A plan the player had on in an older version that is not offered any more. It is off now: nothing runs that the
        list does not show. The menu says so once, and forgets the choice with the next save of its state."""
        names=[]
        for identity,path in self.unlisted.items():
            if identity in self or type(saved.get(identity)) is not dict or saved[identity].get('enabled') is not True:continue
            try:name=json.loads(source_file(path.parent,path.name,16*1024*1024))['feature']['title']
            except (OSError,ValueError,TypeError,KeyError):name=identity
            names.append(_display(name,127))
        return 'Off now, because it is an example for mod authors and no longer in the list of mods: '+', '.join(names)+'.' if names else ''

    def features(self):
        result=[]
        for identity,(_,value) in self.items():
            feature=copy.deepcopy(value['feature'])
            others=self.conflicts.get(identity,[])
            names=[self[other][1]['feature']['title'] for other in others]
            feature['_conflicts']=others
            if names or identity!=LANGUAGE:feature['_status']=_display('Conflicts with '+', '.join(names),255) if names else 'Runtime plan'
            result.append(feature)
        notices=list(self.notices)
        if self.extra_notices:
            notices.append(dict(id='psp.mod-error.more',title='More mod package notices',
                description=f'{self.extra_notices} additional mod files or folders were skipped. Only the first 64 notices are listed. Fix those entries and reopen the launcher to see the remaining notices.',
                enabled_by_default=False,options=[],_notice=True,_status='Additional entries skipped'))
        return result+notices


def discover(package_root,profile,descriptor,every=False):
    """The plans a player can choose: of those the package brings, the ones its title names in player_plans; and all in the
    player's own profile. Examples and tests stay out of the list. every: a developer wants to see those as well."""
    from pspllr_mods import catalog
    result=Packages();reserved={LANGUAGE,*(f['id'] for f in catalog(descriptor['target'],descriptor)['features'])};members={}
    languages=Path(package_root)/'mods/localization/catalog.json'
    if languages.exists():
        try:value,members[LANGUAGE]=read_languages(languages,descriptor);result[LANGUAGE]=(languages,value)
        except (OSError,ValueError,TypeError,KeyError,AttributeError) as error:result.add_notice(languages,'Language not available',error,'Original language only')
    # A user's installed copy replaces a bundled example with the same id.
    # Its actual operations/resources, rather than its path, enter identity.
    bundled=Path(package_root)/'mods/plans'
    for root in (bundled,Path(profile)/'mods/plans'):
        try:
            paths=sorted(path for path in root.iterdir() if path.suffix.lower()=='.json')
        except FileNotFoundError:
            continue
        except OSError as error:
            result.add_notice(root,'Could not read mod folder',error,'Folder unreadable; mods skipped')
            continue
        for path in paths:
            if root==bundled and not every and path.stem not in descriptor['player_plans']:
                result.unlisted[path.stem]=path
                continue
            try:
                value=read_package(path,descriptor);identity=value['feature']['id']
                if identity in reserved or identity.startswith('psp.mod-error.'):raise ValueError('Package uses a built-in feature identity')
                if identity not in result and len(result)>=512:raise ValueError('Runtime mod package limit reached')
                members[identity]=[_pack(path.parent,archive,descriptor['input']['sha256'])[1] for archive in value['plan'].get('archives',[])]
                result[identity]=(path,value)
            except (OSError,ValueError,TypeError,KeyError,AttributeError,OverflowError,RecursionError) as error:
                result.add_notice(path,'Skipped: '+path.name,error,'Invalid package; skipped')
    claims={identity:_claims(value['plan'],members[identity]) for identity,(_,value) in result.items()}
    for i,left in enumerate(result):
        for right in list(result)[i+1:]:
            if any(_overlap(a,b) for a in claims[left] for b in claims[right]):
                result.conflicts.setdefault(left,[]).append(right);result.conflicts.setdefault(right,[]).append(left)
    return result

def _enabled(packages,state,identity):
    return state.get(identity,{}).get('enabled',packages[identity][1]['feature']['enabled_by_default'])


def selected(packages,state,descriptor,destination):
    plans=[]
    enabled={identity for identity in packages if _enabled(packages,state,identity)}
    for identity in enabled:
        if enabled.intersection(packages.conflicts.get(identity,[])):raise ValueError('Conflicting selected plans: '+identity)
    for identity,(path,value) in sorted(packages.items()):
        if identity not in enabled:continue
        plan=value['plan']
        if '_plans' in value:
            choice=state.get(identity,{}).get('options',{}).get('language',value['feature']['options'][0]['default'])
            if choice not in value['_plans']:raise ValueError('Unknown language: '+str(choice))
            plan=value['_plans'][choice]
        plan=copy.deepcopy(plan)
        for overlay in plan.get('overlays',[])+plan.get('archives',[]):
            relative=overlay['file'];data=source_file(path.parent,relative,256*1024*1024)
            digest=hashlib.sha256(data).hexdigest()
            if digest!=overlay['sha256']:raise ValueError('Changed mod resource')
            resource=Path(destination).parent/'resources'/digest
            resource.parent.mkdir(parents=True,exist_ok=True);resource.write_bytes(data)
            overlay['file']='resources/'+digest
        root=_hook_data(path,plan)
        # A host path for the runtime only; the plan identity leaves it out.
        if root is not None:plan['package_root']=str(root.resolve())
        plans.append(plan)
    if not plans:return None
    result=dict(schema='pspllr.mod-plan.v1',target=descriptor['target'],original_sha256=descriptor['input']['sha256'],plans=plans)
    Path(destination).write_text(json.dumps(result,sort_keys=True,indent=2,allow_nan=False)+'\n',encoding='utf-8')
    return Path(destination)

def emit_recipes(title,generation,cache,descriptor):
    if title is None:return None
    title=Path(title);metadata=tomllib.loads(title.read_text(encoding='utf-8'));relative=metadata.get('build',{}).get('mod_plans')
    offered=set(descriptor['player_plans'])
    if not relative:
        if offered:raise ValueError('The title offers plans it does not have: '+', '.join(sorted(offered)))
        return None
    raw=source_file(title.parent,relative,262144);recipes=json.loads(raw)
    if recipes.get('schema')!='pspllr.plan-recipes.v1':raise ValueError('Invalid plan recipe')
    missing=offered-{recipe['id'] for recipe in recipes['plans']}
    if missing:raise ValueError('The title offers plans it does not have: '+', '.join(sorted(missing)))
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
        if recipe['id'] not in offered:
            print('Plan not listed for players:',recipe['id']+'; name it in [launcher] player_plans, or leave it as an example',flush=True)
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
