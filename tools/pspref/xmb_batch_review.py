#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Recheck the retained batch campaign, injected builds and rejection cases.

Runs no emulator, firmware or GUI. Original observations and derived native
sources stay private. The output is a fresh structured review receipt.
"""
import argparse
import ast
import base64
import copy
import json
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import xmb_batch
from xmb_batch_compare import compare
from xmb_build import validate_source
from xmb_foundation import pin,write
from xmb_leaf_observe import run as observe


def preflight(args):
    import subprocess
    from xmb_foundation import run as navigate
    root=args.evidence_root.resolve(strict=True);out=args.output.resolve()
    if out.exists():raise ValueError('Use a fresh preflight review output')
    out.mkdir(parents=True)
    build_path=root/'source-build/batch-store-fault-01/receipt.json'
    overlay_path=root/'source-build/batch-store-overlay-01/receipt.json'
    checks=[];child_count=0;original_popen=subprocess.Popen
    def monitor(command,*a,**kw):
        nonlocal child_count
        if 'ppsspp' in Path(command[0]).name.lower():
            child_count+=1;raise AssertionError('No emulator or GUI launch permitted')
        return original_popen(command,*a,**kw)
    fixture=json.loads((root/'native-batch-route-01/launch.json').read_bytes())
    # The actual installed fault overlay is validated, without mocking sources.
    options=SimpleNamespace(installation=root/'source-build/batch-store-fault-01/installation',
        source_root=args.source_root,build_receipt=build_path,cpu='interpreter',route='navigate',
        output=out/'forbidden-route',input_manifest=Path(fixture['input_manifest']['path']),
        flash1_root=Path('unused-before-rejection'),wall_limit=90,priority='normal')
    with patch('subprocess.Popen',side_effect=monitor):
        try:navigate(options)
        except ValueError as exc:
            if 'Navigation requires' not in str(exc):raise
            checks.append({'name':'actual installed store fault rejected by navigation mode','status':'rejected'})
        else:raise ValueError('Fault build accepted for navigation')
    if child_count or options.output.exists():raise ValueError('Rejected build created a child or profile')
    overlay=json.loads(overlay_path.read_bytes())
    for name,field,value in [('hidden injection','injected_wrong_store',False),('false coverage','function_count',999)]:
        bad=dict(overlay);bad[field]=value;path=out/(name.replace(' ','-')+'.json');write(path,bad)
        try:xmb_batch.validate_overlay(args.source_root,path)
        except ValueError as exc:checks.append({'name':name,'status':'rejected','reason':str(exc)})
        else:raise ValueError('Accepted invalid overlay: '+name)
    result={'schema':'psprecomp.xmb-batch-preflight-review.v1','status':'passed','checks':checks,
            'check_count':len(checks),'emulator_or_gui_children':child_count,
            'source_validation_mocked':False,'reviewer':pin(Path(__file__))}
    write(out/'receipt.json',result);return result


def run(args):
    root=args.evidence_root.resolve(strict=True); out=args.output.resolve()
    if out.exists(): raise ValueError('Use a fresh review output')
    out.mkdir(parents=True)
    checks=[]
    def require(name,condition):
        if not condition: raise ValueError('Review failed: '+name)
        checks.append({'name':name,'status':'passed'})
    def reject(name,fn):
        try: fn()
        except (ValueError,KeyError,IndexError):
            checks.append({'name':name,'status':'rejected'}); return
        raise ValueError('Review accepted invalid input: '+name)
    original=root/'batch-reference-startup-01/receipt.json'
    record=json.loads(original.read_bytes())
    targets=xmb_batch.selected(record)
    require('32 actual original functions',len(targets)==32)
    require('156 original instructions',sum(len(t['words']) for t in targets)==156)
    for label,left,right,control,calls,domain in [
        ('control','batch-reference-startup-01','batch-reference-startup-02',True,None,None),
        ('native-01','batch-reference-startup-01','batch-native-startup-01',False,None,None),
        ('native-02','batch-reference-startup-02','batch-native-startup-02',False,None,None),
        ('return-fault','batch-reference-startup-01','batch-return-fault-call-01',False,1,'registers'),
        ('store-fault','batch-reference-startup-01','batch-store-fault-call-01',False,1,'memory'),
    ]:
        result=compare(SimpleNamespace(reference=root/left/'receipt.json',candidate=root/right/'receipt.json',
                       output=out/(label+'.json'),control=control,calls=calls,expect_mismatch=domain))
        require(label+' actual boundary comparison',result['status']!='failed')
    for label in ['batch-overlay-02','batch-return-overlay-01','batch-store-overlay-01']:
        folder=root/'source-build'/label; receipt=json.loads((folder/'receipt.json').read_bytes())
        expected=xmb_batch.render(args.source_root,original,receipt['fault_index'],receipt.get('fault_kind','return'))
        for name,data in expected.items():
            require(label+'/'+name,(folder/name).read_bytes()==data)
    for name,mutate in [
        ('missing call',lambda r:r['calls'].pop()),
        ('duplicate function',lambda r:r['targets'].__setitem__(1,copy.deepcopy(r['targets'][0]))),
        ('unsupported provider',lambda r:r['targets'][0]['module'].__setitem__('name','unsupported')),
        ('moved function',lambda r:r['targets'][0].__setitem__('offset',-4)),
        ('changed original code',lambda r:r['calls'][0]['before']['code_memory'].__setitem__('base64',base64.b64encode(bytes(16)).decode())),
        ('wrong actual return',lambda r:r['calls'][0]['after']['status'].__setitem__('pc',0)),
        ('changed model cycles',lambda r:r['calls'][0]['after']['status'].__setitem__('ticks',0)),
        ('mutated reference input method',lambda r:r.__setitem__('writes_or_register_overrides',True)),
        ('already replaced reference',lambda r:r['calls'][0]['entry_display']['lines'][0].__setitem__('name','replacement:invalid')),
    ]:
        bad=copy.deepcopy(record); mutate(bad); reject(name,lambda:xmb_batch.selected(bad))
    for name,words in [
        ('branch',[0x10000000,0x03e00008,0]),('syscall',[0xc,0x03e00008,0]),
        ('cop0',[0x40026000,0x03e00008,0]),('RA write',[0x241f0000,0x03e00008,0]),
        ('too long',[0]*127+[0x03e00008,0]),
    ]: reject(name,lambda:xmb_batch.operations(words))
    lw=[0x8c820000,0x03e00008,0]
    for name,address in [('K1 data',0xbfc00340),('misaligned data',0x08000001),('RAM end overrun',0x09ffffff)]:
        regs=[0]*32;regs[4]=address
        reject(name,lambda:xmb_batch.memory_windows(lw,regs,lambda a,s:bytes(s)))
    # A desktop build must be rejected before source validation or Popen.
    desktop=root/'source-build/desktop-batch-01/receipt.json'
    with patch('xmb_leaf_observe.subprocess.Popen',side_effect=AssertionError('No child creation allowed')) as spawn:
        reject('desktop forbidden in background observer',lambda:observe(SimpleNamespace(build_receipt=desktop)))
        require('zero background children from desktop rejection',spawn.call_count==0)
    # Detect changed entry inputs and hidden native execution independently.
    native=json.loads((root/'batch-native-startup-01/receipt.json').read_bytes())
    bad=copy.deepcopy(native);bad['calls'][0]['before']['status']['ticks']+=1
    write(out/'bad-entry.json',bad)
    result=compare(SimpleNamespace(reference=original,candidate=out/'bad-entry.json',output=out/'bad-entry-result.json',
                   control=False,calls=None,expect_mismatch=None))
    require('changed entry input cannot pass',result['status']=='failed' and bool(result['input_differences']))
    bad=copy.deepcopy(native);bad['calls'][0]['entry_display']['lines'][0]['name']='original'
    write(out/'missing-native.json',bad)
    result=compare(SimpleNamespace(reference=original,candidate=out/'missing-native.json',output=out/'missing-native-result.json',
                   control=False,calls=None,expect_mismatch=None))
    require('unobserved replacement cannot pass',result['status']=='failed')
    build_files=['pristine-03','batch-native-02','batch-return-fault-01','batch-store-fault-01']
    exes=[]
    for name in build_files:
        build=json.loads((root/'source-build'/name/'receipt.json').read_bytes())
        actual=pin(Path(build['executable']['path']))
        require(name+' executable hash',actual['sha256']==build['executable']['sha256'])
        exes.append(actual['sha256'])
    require('four distinct reference/native/fault binaries',len(set(exes))==4)
    validate_source(args.source_root)
    require('pinned sources restored and dependencies clean',True)
    require('private batch header removed',not (args.source_root/xmb_batch.HEADER).exists())
    focus=json.loads(Path('docs/reference-results/NATIVE-XMB-FOCUS-20261023.json').read_bytes())
    for row in focus['parked_gow']['uncommitted_tools']+focus['preserved_prior_wip']:
        require('preserved '+Path(row['path']).name,pin(Path(row['path']))['sha256']==row['sha256'])
    tools=Path(__file__).parent
    source_pins=[]
    for name in ['xmb_batch.py','xmb_batch_compare.py','xmb_batch_observe.py','xmb_batch_review.py',
                 'xmb_build.py','xmb_desktop.py','xmb_foundation.py','xmb_leaf_observe.py']:
        ast.parse((tools/name).read_text(encoding='utf-8')); source_pins.append(pin(tools/name))
    receipt={'schema':'psprecomp.xmb-batch-root-review.v1','status':'passed','checks':checks,
             'check_count':len(checks),'sources':source_pins,'original':pin(original),
             'emulator_or_gui_or_hardware_launched':False}
    write(out/'receipt.json',receipt);return receipt


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['evidence-root','source-root','output']:p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--preflight-fault',action='store_true',help='Review actual installed store-fault rejection before restoring it')
    args=p.parse_args()
    try:
        r=preflight(args) if args.preflight_fault else run(args)
        print(json.dumps({'status':r['status'],'checks':r['check_count']}));return 0
    except Exception as exc:
        print(type(exc).__name__+': '+str(exc));return 2


if __name__=='__main__':raise SystemExit(main())
