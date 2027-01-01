# SPDX-License-Identifier: MIT
"""Versioned PSP consumer admission; game metadata remains game-owned."""
import copy
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import stat
import sys
import tomllib

SCHEMA = 'pspllr.title.v1'
XMB = dict(schema=SCHEMA, target='xmb', title='PSP XMB', disc_id='PSP VSH',
           disc_version='6.61', region='6.61', save_namespace='xmb', boot_target='vsh',
           input=dict(format='prx', byte_size=397158,
                      sha256='dd283103f78db14a8bd08c8aa03ecc01807850baed54fb77b3c38ba7ffff712f'),
           diagnostic_recording=False, frame_interpolation=False, widescreen_feature='', stick_camera_feature='', mod_features=[], player_plans=[], feature_defaults={},
           hook_producer=None, cover=None, system={})
# Console settings a title can declare as first-run defaults, by their PSP values.
SYSTEM = dict(language=dict(ja=0, en=1, fr=2, es=3, de=4, it=5, nl=6, pt=7, ru=8, ko=9),
              confirm_button=dict(circle=0, cross=1))

# The options of a title's stick camera, by the values the runtime knows: percent of the title's own step.
STICK_CAMERA = dict(speed={50, 75, 100, 150, 200}, horizontal={'normal', 'inverted'}, vertical={'normal', 'inverted'})

def engine_features():
    """The engine's own switches by identity. Recording is left out: it is for finding faults and stays the player's own step."""
    rows=json.loads((Path(__file__).resolve().parent/'mods/catalog.json').read_text(encoding='utf-8'))['features']
    return {row['id']:row for row in rows if row['id']!='psp.diagnostics.recording'}

def token(value):
    return type(value) is str and re.fullmatch(r'[a-z0-9][a-z0-9_.-]{0,63}',value) is not None

def text(value, limit=255):
    return type(value) is str and 0<len(value.encode('utf-8'))<=limit and not any(ord(c)<32 or ord(c)==127 for c in value)

def sha(value):
    return type(value) is str and re.fullmatch('[0-9a-f]{64}',value) is not None

def validate(value):
    if type(value) is not dict or set(value)!=set(XMB) or value.get('schema')!=SCHEMA:
        raise ValueError('Unsupported PSP title descriptor')
    if not token(value['target']) or value['save_namespace']!=value['target']:
        raise ValueError('Invalid PSP title/profile namespace')
    for key in ('title','disc_id','disc_version','region'):
        if not text(value[key],255 if key=='title' else 15):raise ValueError('Invalid title '+key)
    image=value['input']
    if type(image) is not dict or set(image)!={'format','byte_size','sha256'} or image['format'] not in ('iso','prx') or type(image['byte_size']) is not int or not 0<image['byte_size']<=2*1024**3 or not sha(image['sha256']):
        raise ValueError('Invalid exact title image admission')
    if value['boot_target'] not in ('image','vsh') or (value['boot_target']=='vsh')!=(value['target']=='xmb') or (image['format']=='prx')!=(value['target']=='xmb'):
        raise ValueError('Invalid title boot contract')
    if type(value['diagnostic_recording']) is not bool or type(value['frame_interpolation']) is not bool or type(value['mod_features']) is not list or len(value['mod_features'])>4:
        raise ValueError('Invalid title capabilities')
    plans=value['player_plans']
    if type(plans) is not list or len(plans)>64 or any(not token(x) or x.startswith('psp.') for x in plans) or len(set(plans))!=len(plans):
        raise ValueError('Invalid title player plans')
    seen=set()
    for feature in value['mod_features']:
        if type(feature) is not dict or set(feature)!={'id','title','description','enabled_by_default','options'} or not token(feature['id']) or feature['id'].startswith('psp.') or feature['id'] in seen or not text(feature['title']) or not text(feature['description'],2048) or type(feature['enabled_by_default']) is not bool or type(feature['options']) is not list or len(feature['options'])>4:
            raise ValueError('Invalid title feature')
        seen.add(feature['id']);options=set()
        for option in feature['options']:
            if set(option)-{'id','label','type','default','choices'} or not token(option.get('id')) or option['id'] in options or option.get('type') not in ('integer','choice') or type(option.get('choices')) is not list or not 0<len(option['choices'])<=8:
                raise ValueError('Invalid title option')
            options.add(option['id']);choices=[]
            for choice in option['choices']:
                if set(choice)!={'value','label'} or not text(choice['label']) or type(choice['value']) is not (int if option['type']=='integer' else str) or (type(choice['value']) is str and not text(choice['value'])) or choice['value'] in choices:
                    raise ValueError('Invalid title choice')
                choices.append(choice['value'])
            if option.get('default') not in choices or type(option['default']) is not type(choices[0]):raise ValueError('Invalid title default')
    defaults=value['feature_defaults']
    if type(defaults) is not dict:raise ValueError('Invalid title feature defaults')
    offered=engine_features() if defaults else {}
    if not value['frame_interpolation']:offered.pop('psp.presentation.frame-interpolation',None)
    for identity,row in defaults.items():
        if identity not in offered or type(row) is not dict or not {'enabled'}<=set(row)<={'enabled','options'} or type(row['enabled']) is not bool or type(row.get('options',{})) is not dict:
            raise ValueError('Invalid title default for '+str(identity))
        options={o['id']:[c['value'] for c in o['choices']] for o in offered[identity]['options']}
        for name,item in row.get('options',{}).items():
            if name not in options or type(item) is not type(options[name][0]) or item not in options[name]:raise ValueError('Invalid title default for '+identity)
    if value['widescreen_feature'] and value['widescreen_feature'] not in seen:raise ValueError('Unavailable title widescreen feature')
    if value['stick_camera_feature']:
        if value['stick_camera_feature'] not in seen:raise ValueError('Unavailable title stick camera feature')
        options={o['id']:{c['value'] for c in o['choices']} for f in value['mod_features'] if f['id']==value['stick_camera_feature'] for o in f['options']}
        if set(options)!=set(STICK_CAMERA) or any(values-STICK_CAMERA[name] for name,values in options.items()):raise ValueError('Invalid title stick camera options')
    for kind in ('hook_producer','cover'):
        row=value[kind]
        if row is None:continue
        keys={'path','sha256'} if kind=='hook_producer' else {'path','sha256','notice_path','notice_sha256'}
        if type(row) is not dict or set(row)!=keys:raise ValueError('Invalid title source identity')
        for key,item in row.items():
            if key.endswith('sha256'):
                if not sha(item):raise ValueError('Invalid title source digest')
            elif type(item) is not str or not item or '\\' in item or ':' in item or PurePosixPath(item).is_absolute() or any(x in ('','.','..') for x in item.split('/')):raise ValueError('Unsafe title source path')
    system=value['system']
    if type(system) is not dict or any(key not in SYSTEM or type(item) is not str or item not in SYSTEM[key] for key,item in system.items()):
        raise ValueError('Invalid title system defaults')
    if value['target']=='xmb' and value!=XMB:raise ValueError('Changed engine XMB descriptor')
    return copy.deepcopy(value)

def source_file(root,relative,maximum):
    if type(relative) is not str or not relative or '\\' in relative or ':' in relative or any(x in ('','.','..') for x in relative.split('/')) or PurePosixPath(relative).is_absolute():raise ValueError('Unsafe title asset path')
    path=root/relative
    for part in (path,*path.parents):
        info=part.lstat()
        if stat.S_ISLNK(info.st_mode) or getattr(info,'st_file_attributes',0)&0x400:raise ValueError('Linked title source')
    if not path.is_file() or path.stat().st_size>maximum:raise ValueError('Invalid title source size')
    return path.read_bytes()

def read_game(path):
    # Build tools read the game declaration here. A shipped launcher only
    # has its validated title.json and must work without developer submodules.
    platform = Path(__file__).resolve().parents[2] / 'external/recomp-platform-core'
    if not (platform / 'recomp_project.py').is_file():
        return tomllib.loads(Path(path).read_text(encoding='utf-8-sig'))
    if str(platform) not in sys.path:
        sys.path.insert(0, str(platform))
    from recomp_project import read_manifest
    return read_manifest(path, format='toml')


def load(path=None,target=None):
    if target is None and path is None:target='xmb'
    if path is None:
        if target!='xmb':raise ValueError('Select the game-owned title descriptor')
        return validate(XMB)
    path=Path(path).absolute();root=path.parent
    # Validate raw paths before resolving aliases.
    raw=source_file(root,path.name,262144)
    if path.suffix.lower()=='.toml':
        game=tomllib.loads(raw.decode('utf-8'));meta=game['launcher']
        if meta['schema']!=SCHEMA or game['game']['platform']!='psp':raise ValueError('Unsupported game launcher manifest')
        features=json.loads(source_file(root,meta['mod_catalog'],65536))
        if features.get('schema')!='pspllr.mod-catalog.v1' or set(features)!={'schema','features'}:raise ValueError('Invalid title catalog')
        value=dict(schema=SCHEMA,target=meta['target'],title=game['game']['title'],disc_id=game['game']['disc_id'],disc_version=game['game']['disc_version'],region=meta['region'],save_namespace=meta['save_namespace'],boot_target=meta['boot_target'],input={k:game['input'][k] for k in ('format','byte_size','sha256')},diagnostic_recording=meta['diagnostic_recording'],frame_interpolation=meta.get('frame_interpolation',False),widescreen_feature=meta.get('widescreen_feature',''),stick_camera_feature=meta.get('stick_camera_feature',''),mod_features=features['features'],player_plans=meta.get('player_plans',[]),feature_defaults=meta.get('defaults',{}),hook_producer=None,cover=None,system=meta.get('system',{}))
        producer=meta.get('hook_producer')
        if producer:value['hook_producer']=dict(path=producer,sha256=hashlib.sha256(source_file(root,producer,262144)).hexdigest())
        if meta.get('cover'):
            image=source_file(root,meta['cover'],4*1024**2);notice=source_file(root,meta['cover_notice'],65536)
            if not image.startswith(b'\xff\xd8') or not image.endswith(b'\xff\xd9'):raise ValueError('Invalid title JPEG')
            value['cover']=dict(path=meta['cover'],sha256=hashlib.sha256(image).hexdigest(),notice_path=meta['cover_notice'],notice_sha256=hashlib.sha256(notice).hexdigest())
    else:value=json.loads(raw)
    value=validate(value)
    if target is not None and value['target']!=target:raise ValueError('Title descriptor target mismatch')
    return value

def admit_image(path,descriptor):
    """Read the plain original file, rejecting aliases and changes during the read. pspllr_image.py makes a compressed one plain."""
    value=validate(descriptor);path=Path(path).absolute()
    for part in (path,*path.parents):
        info=part.lstat()
        if stat.S_ISLNK(info.st_mode) or getattr(info,'st_file_attributes',0)&0x400:raise ValueError('Linked game image')
    expected=value['input']
    wrong=f"This is another release or a bad dump. Needed: {value['disc_id']} {value['disc_version']}, "
    with path.open('rb') as stream:
        before=os.fstat(stream.fileno())
        if not stat.S_ISREG(before.st_mode) or before.st_size!=expected['byte_size']:raise ValueError(wrong+f"{expected['byte_size']:,} bytes; this file has {before.st_size:,}")
        digest=hashlib.file_digest(stream,'sha256').hexdigest();after=os.fstat(stream.fileno())
    now=path.stat()
    if (before.st_dev,before.st_ino,before.st_size,before.st_mtime_ns)!=(after.st_dev,after.st_ino,after.st_size,after.st_mtime_ns) or (after.st_dev,after.st_ino,after.st_size,after.st_mtime_ns)!=(now.st_dev,now.st_ino,now.st_size,now.st_mtime_ns):raise ValueError('The game image changed while it was read')
    if digest!=expected['sha256']:raise ValueError(wrong+f"SHA-256 {expected['sha256'][:16]}...; this file has {digest[:16]}...")
    return path.resolve(strict=True)
