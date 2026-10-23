#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Review the direct-XMB build, structured profiles and unopened owner preview.

No emulator, desktop window, input injection or hardware is started here.
Negative artifact fixtures remain inside the fresh private review directory.
"""
import argparse
import ast
import copy
import json
from pathlib import Path
import shutil
from types import SimpleNamespace
from unittest.mock import patch

from xmb_build import validate_build,validate_source
from xmb_desktop import launch_prepared
from xmb_foundation import checked,pin,write
from xmb_route_profile import delta,rank,validate_profile


def run(args):
    root=args.evidence_root.resolve(strict=True);out=args.output.resolve()
    if out.exists():raise ValueError('Preserve previous reviews')
    out.mkdir(parents=True);checks=[]
    def require(name,value):
        if not value:raise ValueError('Failed review: '+name)
        checks.append({'name':name,'status':'passed'})
    def reject(name,fn):
        try:fn()
        except (ValueError,KeyError,IndexError,FileNotFoundError):
            checks.append({'name':name,'status':'rejected'});return
        raise ValueError('Accepted invalid input: '+name)
    profiles=[]
    for label in ['profile-navigation-02','profile-navigation-03','profile-idle-control-01','profile-disabled-control-01']:
        record=json.loads((root/label/'receipt.json').read_bytes())
        require(label+' complete',record['status']=='captured' and record['observed_through_us']>=23000000)
        require(label+' six checkpoints',len(record['profiles'])==len(record['snapshots'])==6)
        for p in record['profiles']:validate_profile(p,record['counters_enabled'])
        require(label+' counter reconciliation',True)
        for image in record['images']:checked(Path(image['path']),image['sha256'])
        require(label+' five actual screenshots',len(record['images'])==5)
        if record['counters_enabled']:
            require(label+' repeated start refused',record['second_start_rejected'])
            r=rank(record['profiles'][-1],record['functions'],record['snapshots'][-1]['modules']['modules'])
            require(label+' reproducible attribution',r==record['ranking'])
            late=delta(record['profiles'][-1],record['profiles'][2])
            require(label+' reproducible late attribution',rank(late,record['functions'],record['snapshots'][-1]['modules']['modules'])==record['post14s_ranking'])
        profiles.append(record)
    require('two routes agree on leading six hot functions',
            [f['address'] for f in profiles[0]['post14s_ranking']['functions'][:6]]==
            [f['address'] for f in profiles[1]['post14s_ranking']['functions'][:6]])
    witness=json.loads((root/'profile-counter-leaf-01/receipt.json').read_bytes())
    require('four actual original calls verify counter PCs',witness['status']=='captured' and
            len(witness['calls'])==4 and all(c['profile_counter_witness']['instructions']==8 for c in witness['calls']))
    p=profiles[0]['profiles'][-1]
    for name,mutate in [
        ('missing PC row',lambda p:p['pcs'].pop()),('duplicated PC',lambda p:p['pcs'].__setitem__(1,p['pcs'][0])),
        ('false total',lambda p:p.__setitem__('instructions',p['instructions']+1)),
        ('negative PC count',lambda p:p['pcs'][0].__setitem__(1,-1)),
        ('unaligned PC',lambda p:p['pcs'][0].__setitem__(0,p['pcs'][0][0]+1)),
        ('overflow',lambda p:p.__setitem__('saturated',1)),
        ('dropped edge',lambda p:p.__setitem__('droppedEdges',1)),
        ('dropped service',lambda p:p.__setitem__('droppedServices',1)),
        ('truncated export',lambda p:p.__setitem__('exportedPcs',1)),
        ('wrong enabled selection',lambda p:p.__setitem__('enabled',False)),
    ]:
        bad=copy.deepcopy(p);mutate(bad);reject(name,lambda:validate_profile(bad,True))
    validate_source(args.source_root)
    require('source checkout restored',not (args.source_root/'Core/MIPS/NativeXmbProfile.h').exists())
    headless=root/'source-build/delivery-headless-02/receipt.json'
    desktop=root/'source-build/delivery-desktop-01/receipt.json'
    validate_build(headless);validate_build(desktop,'desktop')
    require('both retained builds validate after source restoration',True)
    fixture=out/'build-fixture';(fixture/'installation').mkdir(parents=True)
    build=json.loads(headless.read_bytes())
    exe=fixture/'installation/PPSSPPHeadless.exe'
    # Copy this small executable; never mutate a hard link to retained evidence.
    shutil.copyfile(build['executable']['path'],exe);build['executable']=pin(exe)
    for row in build['frozen_sources']:
        dest=fixture/'sources'/row['relative'];dest.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(row['file']['path'],dest);row['file']=pin(dest)
    good=fixture/'receipt.json';write(good,build);validate_build(good)
    require('independent frozen artifact fixture',True)
    for name,mutate in [
        ('false executable hash',lambda b:b['executable'].__setitem__('sha256','0'*64)),
        ('missing frozen source',lambda b:b['frozen_sources'].pop()),
        ('false source hash',lambda b:b['frozen_sources'][0]['file'].__setitem__('sha256','0'*64)),
        ('false revision',lambda b:b.__setitem__('revision','0'*40)),
        ('hidden injection',lambda b:b.__setitem__('injected_wrong_return',True)),
        ('false frontend',lambda b:b.__setitem__('frontend','desktop')),
        ('false dependency',lambda b:b['dependencies'][0].__setitem__('revision','0'*40)),
    ]:
        bad=copy.deepcopy(build);mutate(bad);path=fixture/(name.replace(' ','-')+'.json');write(path,bad)
        reject(name,lambda:validate_build(path))
    changed=fixture/'sources'/build['frozen_sources'][0]['relative'];original=changed.read_bytes()
    changed.write_bytes(original+b'\n// altered fixture\n')
    reject('actual frozen source byte corruption',lambda:validate_build(good));changed.write_bytes(original)
    preview=root/'owner-xmb-preview'
    options=SimpleNamespace(prepared_profile=preview,check_prepared=True,mute=False,wall_limit=None)
    # Git validation helpers are allowed; all emulator/GUI child creation is denied.
    import subprocess
    original_popen=subprocess.Popen;app_children=[]
    def monitor(command,*a,**kw):
        if 'ppsspp' in Path(command[0]).name.lower():
            app_children.append(command);raise AssertionError('No visible or emulator launch allowed')
        return original_popen(command,*a,**kw)
    with patch('subprocess.Popen',side_effect=monitor):
        prepared=launch_prepared(options)
    require('prepared preview validates without launching',prepared['status']=='ready' and not app_children)
    require('prepared preview never ran',not (preview/'runs').exists())
    text=(preview/'xmb.ini').read_text(encoding='utf-8')
    require('normal audio and windowed isolated defaults','GameVolume=100' in text and 'FullScreen=False' in text and 'ShowMenuBar=False' in text)
    require('shortcut exists unopened',(preview/'PSP XMB.lnk').is_file())
    shortcut=json.loads((preview/'shortcut-provenance.json').read_bytes())
    require('shortcut readback keeps normal window and preserves Registry',
            shortcut['WindowStyle']==1 and shortcut['ApplicationLaunched'] is False and shortcut['RegistryRestaged'] is False)
    focus=json.loads(Path('docs/reference-results/NATIVE-XMB-FOCUS-20261023.json').read_bytes())
    for row in focus['parked_gow']['uncommitted_tools']+focus['preserved_prior_wip']:
        checked(Path(row['path']),row['sha256'])
    require('all eight parked files preserved',True)
    producers=[]
    for name in ['xmb_build.py','xmb_delivery_overlay.py','xmb_desktop.py','xmb_leaf_observe.py',
                 'xmb_foundation.py','xmb_route_profile.py','xmb_delivery_review.py']:
        source=Path(__file__).with_name(name);ast.parse(source.read_text(encoding='utf-8'));producers.append(pin(source))
    producers.append(pin(Path(__file__).with_name('prepare_xmb_preview.ps1')))
    result={'schema':'psprecomp.xmb-delivery-root-review.v1','status':'passed','checks':checks,'check_count':len(checks),
            'sources':producers,'emulator_or_gui_children':0,'hardware_or_subagents_used':False,
            'prepared':pin(preview/'prepared.json'),'shortcut':pin(preview/'PSP XMB.lnk')}
    write(out/'receipt.json',result);return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['evidence-root','source-root','output']:p.add_argument('--'+name,type=Path,required=True)
    args=p.parse_args()
    try:
        r=run(args);print(json.dumps({'status':r['status'],'checks':r['check_count']}));return 0
    except Exception as exc:print(type(exc).__name__+': '+str(exc));return 2


if __name__=='__main__':raise SystemExit(main())
