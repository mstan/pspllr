#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compare actual original/AOT callers, memory transcripts and final writes."""
import argparse
import json
from pathlib import Path
import re

from xmb_foundation import checked,pin,write


def boundary(s):
    return {'registers':[(c['id'],c['registerNames'],c['uintValues']) for c in s['regs']['categories']],
        'threads':s['threads']['threads'], 'code':s['code_memory']['base64'], 'fpu_control':s['fpu_control'],
        'time':{k:s['status'][k] for k in ['stepping','paused','pc','ticks','us','clockHz']}}


def validate_witness(w):
    for k in ['memoryEvents','outsideMemory','droppedWindows','nativeInstructions']:
        if not isinstance(w[k],int) or w[k]<0:raise ValueError('Invalid witness counter')
    if w['outsideMemory'] or w['droppedWindows']:raise ValueError('Truncated memory witness')
    if any(not isinstance(w[k],int) or not 0<=w[k]<=0xffffffff for k in ['fcr31','fpcond']):
        raise ValueError('Invalid FPU control observation')
    if not isinstance(w['sha256'],str) or not re.fullmatch('[0-9a-f]{64}',w['sha256']):raise ValueError('Invalid memory transcript digest')
    windows=w['writeWindows']
    if len(windows)>8192 or windows!=sorted(set(windows)) or any(
            not isinstance(a,int) or not 0<=a<=0xffffffff or a&15 or
            not 0x08000000<=(a&0x3fffffff)<=0x09fffff0 for a in windows):
        raise ValueError('Invalid memory write-window coverage')


def build_mode(record):
    b=record['build'];build=json.loads(checked(Path(b['path']),b['sha256']).read_bytes())
    if build.get('kind')!='xmb-aot' or build.get('exit_code')!=0 or build.get('frontend')!='headless':
        raise ValueError('Wrong CPU observation build')
    o=build['overlay'];overlay=json.loads(checked(Path(o['path']),o['sha256']).read_bytes())
    if overlay['schema']!='psprecomp.xmb-aot-overlay.v1':raise ValueError('Wrong CPU implementation selection')
    return overlay


def compare(a,b,expected=None):
    for r in [a,b]:
        if (r.get('schema')!='psprecomp.xmb-aot-call-observation.v1' or r.get('status')!='captured' or
                not r['selection_complete'] or r['guest_state_writes']):raise ValueError('Require complete actual caller witnesses')
    reference,candidate=build_mode(a),build_mode(b)
    if not reference['reference'] or reference['fault_pc'] is not None or candidate['reference']:
        raise ValueError('Require original interpreter and build-selected AOT counterparts')
    fault='registers' if candidate['injected_wrong_return'] else 'memory' if candidate['injected_wrong_store'] else None
    if fault!=expected:raise ValueError('Linked fault mode differs from comparison request')
    if a['module']!=b['module'] or a['targets']!=b['targets']:raise ValueError('Different selected original routines')
    if len(a['calls'])!=len(b['calls']) or len(a['calls'])!=a['expected_calls']:raise ValueError('Incomplete callers')
    # Call discovery order may differ; compare the same actual function once each.
    left={c['target_address']:c for c in a['calls']};right={c['target_address']:c for c in b['calls']}
    if len(left)!=len(a['calls']) or set(left)!=set(right):raise ValueError('Duplicated/missing actual caller')
    inputs=[];outputs=[];native=[]
    for addr,x in left.items():
        y=right[addr]
        for field,value in boundary(x['before']).items():
            if value!=boundary(y['before'])[field]:inputs.append({'address':addr,'domain':field})
        for field,value in boundary(x['after']).items():
            if value!=boundary(y['after'])[field]:outputs.append({'address':addr,'domain':field})
        for r in [x,y]:validate_witness(r['witness'])
        if x['witness']['nativeInstructions'] or y['witness']['nativeInstructions']<=0:raise ValueError('Original/AOT execution not demonstrated')
        native.append({'address':addr,'native_instructions':y['witness']['nativeInstructions']})
        for field in ['sha256','memoryEvents','writeWindows']:
            if x['witness'][field]!=y['witness'][field]:outputs.append({'address':addr,'domain':'memory_transcript','field':field})
        mem=lambda r:[(m['address'],m['size'],m['base64']) for m in r['after']['data_windows']]
        if mem(x)!=mem(y):outputs.append({'address':addr,'domain':'memory'})
    if expected:
        good=not inputs and outputs and all(d['domain']==expected for d in outputs)
        status='linked_mismatch_detected' if good else 'failed'
    else:status='matched' if not inputs and not outputs else 'failed'
    return {'schema':'psprecomp.xmb-aot-caller-comparison.v1','status':status,'calls':len(left),
        'input_differences':inputs,'output_differences':outputs,'native_execution':native,
        'expected_mismatch':expected,'product_or_hle_or_performance_qualified':False}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['reference','candidate','output']:p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--expect-mismatch',choices=['registers','memory'])
    args=p.parse_args()
    if args.output.exists():raise ValueError('Preserve comparisons')
    a=json.loads(args.reference.read_bytes());b=json.loads(args.candidate.read_bytes())
    result=compare(a,b,args.expect_mismatch)
    result.update(reference=pin(args.reference),candidate=pin(args.candidate),comparator=pin(Path(__file__)))
    write(args.output,result)
    print(json.dumps({k:result[k] for k in ['status','calls','input_differences','output_differences']}))
    return 0 if result['status']!='failed' else 1


if __name__=='__main__':raise SystemExit(main())
