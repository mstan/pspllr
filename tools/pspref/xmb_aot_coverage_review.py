#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Independent coverage, state-conservation and rejection review."""
import argparse
import ast
import copy
import json
from pathlib import Path
import re

from xmb_aot import HEADER
from xmb_aot_coverage_compare import compare,state
from xmb_aot_inventory import run as inventory
from xmb_build import validate_source
from xmb_foundation import checked,pin,write


def run(args):
    out=args.output.resolve()
    if out.exists():raise ValueError('Use fresh review output')
    if len(args.reference)!=len(args.candidate) or len(args.reference)<2:raise ValueError('Require two fresh pairs')
    if len(set(args.reference+args.candidate))!=2*len(args.reference):raise ValueError('Duplicated observation paths')
    out.mkdir(parents=True);checks=[];pairs=[];residuals=[]
    def require(name,condition):
        if not condition:raise ValueError('Review failed: '+name)
        checks.append({'name':name,'status':'passed'})
    def reject(name,fn):
        try:fn()
        except (ValueError,KeyError,IndexError):checks.append({'name':name,'status':'rejected'});return
        raise ValueError('Invalid evidence accepted: '+name)
    for i,(left,right) in enumerate(zip(args.reference,args.candidate)):
        a=json.loads(left.read_bytes());b=json.loads(right.read_bytes());result=compare(a,b)
        require('fresh whole-RAM/CPU/time route pair '+str(i),result['status']=='matched')
        require('whole and navigation coverage >=99% pair '+str(i),result['coverage_target_met'])
        path=out/('pair-'+str(i)+'.json');write(path,dict(result,reference=pin(left),candidate=pin(right)));pairs.append(pin(path))
        r=inventory(right);path=out/('residual-'+str(i)+'.json');write(path,r);residuals.append(pin(path))
        require('native/remaining partition conserves all observed instructions '+str(i),r['status']=='accounted')
    a=json.loads(args.reference[0].read_bytes());b=json.loads(args.candidate[0].read_bytes())
    for name,mutate in [
        ('wrong RAM output',lambda r:r['snapshots'][0]['cpu_state']['ramPages'].__setitem__(0,'0'*64)),
        ('wrong HI result',lambda r:r['snapshots'][0]['cpu_state'].__setitem__('hi',r['snapshots'][0]['cpu_state']['hi']^1)),
        ('wrong FPU control',lambda r:r['snapshots'][0]['cpu_state'].__setitem__('fcr31',r['snapshots'][0]['cpu_state']['fcr31']^1)),
    ]:
        bad=copy.deepcopy(b);mutate(bad);result=compare(a,bad)
        require(name+' rejected',result['status']=='failed')
    s=b['snapshots'][0]['cpu_state']
    for name,mutate in [
        ('missing RAM page',lambda s:s['ramPages'].pop()),
        ('invalid RAM hash',lambda s:s['ramPages'].__setitem__(0,'bad')),
        ('missing CP0 control',lambda s:s['cop0Control'].pop()),
    ]:
        bad=copy.deepcopy(s);mutate(bad);reject(name,lambda:state(bad))
    impossible=copy.deepcopy(b);impossible['profiles'][-1]['nativeInstructions']=impossible['profiles'][-1]['instructions']+1
    reject('impossible native count',lambda:compare(a,impossible))
    fractional=copy.deepcopy(b);fractional['profiles'][-1]['nativeInstructions']+=0.5
    reject('fractional native count',lambda:compare(a,fractional))
    reject('two native builds cannot claim original/native pair',lambda:compare(b,b))
    build=json.loads(Path(b['build']['path']).read_bytes());header=(Path(b['build']['path']).parent/'sources'/HEADER).read_text(encoding='utf-8')
    overlay=json.loads(Path(build['overlay']['path']).read_bytes());count=overlay['summary']['compiled_instructions']
    labels=re.findall(r' L_([0-9a-f]+): \{\nconst u32 pc=(\d+)u, word=(\d+)u;',header)
    require('each native PC has one matching static label',len(labels)==count and
        len({label for label,_,_ in labels})==count and all(int(label,16)==int(pc) for label,pc,_ in labels))
    require('every native instruction is guarded, profiled, retired and charged exactly once',all(
        header.count(token)==count for token in ['if (!Before(mips,pc,word,','NativeXmbProfile::Instruction(mips,pc,word);',
        'if (NativeXmbProfile::enabled || observing) ++instructions;','if (!Advance(mips,block,result,pc,word,wasDelay']))
    require('compiled bodies contain no semantic interpreter delegation',all(token not in header for token in
        ['MIPSInterpret(', 'ExecInstruction(', 'InterpretInstruction(', 'MIPSInt::Int_', 'rt_vfpu(']))
    require('original code/delay and data guards retained',all(token in header for token in
        ['ReadUnchecked_U32(pc) != word','ReadUnchecked_U32(pc+4)!=','if (!Data(mips,','StepIRBlock(block,mips,MIPSOpcode(word),pc)']))
    require('actual native arithmetic uses shared register/memory domain',all(token in header for token in
        ['HiLo(mips,','W32(mips,','static void W32(MIPSState *m,u32 a,u32 v) { m->space->WriteUnchecked_U32(v,a); }']))
    validate_source(args.source_root);require('experimental checkout restored',not (args.source_root/HEADER).exists())
    focus=json.loads(Path('docs/reference-results/NATIVE-XMB-FOCUS-20261023.json').read_bytes())
    for f in focus['parked_gow']['uncommitted_tools']+focus['preserved_prior_wip']:checked(Path(f['path']),f['sha256'])
    require('parked eight-file WIP preserved',True)
    scalar=json.loads(args.scalar.read_bytes());require('actual-core scalar edge cases',scalar['status']=='passed' and scalar['cases']==10240)
    for field in ['source','executable','producer']:checked(Path(scalar[field]['path']),scalar[field]['sha256'])
    previous=json.loads(args.previous_review.read_bytes())
    require('linked actual return/store rejection and prior callers retained',previous['status']=='passed' and previous['check_count']>=51)
    sources=[]
    for path in [Path(__file__),*[Path(__file__).with_name(name) for name in
        ['xmb_aot.py','xmb_aot_coverage_compare.py','xmb_aot_inventory.py','xmb_aot_scalar_check.py','xmb_route_profile.py','xmb_leaf_observe.py','xmb_input_metadata.py']]]:
        ast.parse(path.read_text(encoding='utf-8'));sources.append(pin(path))
    result={'schema':'psprecomp.xmb-aot-coverage-review.v1','status':'passed','check_count':len(checks),'checks':checks,
        'comparisons':pairs,'residuals':residuals,'sources':sources,'scalar':pin(args.scalar),
        'previous_linked_fault_review':pin(args.previous_review),'gui_or_firmware_launched_by_review':False,
        'hle_or_product_or_performance_qualified':False}
    write(out/'receipt.json',result);return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for key in ['reference','candidate']:p.add_argument('--'+key,type=Path,action='append',required=True)
    for key in ['source-root','scalar','previous-review','output']:p.add_argument('--'+key,type=Path,required=True)
    result=run(p.parse_args());print(json.dumps({'status':result['status'],'checks':result['check_count']}));return 0


if __name__=='__main__':raise SystemExit(main())
