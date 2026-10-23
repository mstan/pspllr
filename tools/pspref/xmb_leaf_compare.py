#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare independently executed original/native XMB caller boundaries.

Instruction history is not compared. This first scalar leaf has an exact
boundary: registers, caller continuation, touched RAM including neighbors,
thread/scheduler observations and modeled guest time. Fault specimens must
have equivalent entry inputs and differ in the explicitly selected output.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

from xmb_foundation import pin, write


def boundary(value: dict) -> dict:
    status=value['status']
    return {
        'registers':[(c['id'],c['registerNames'],c['uintValues']) for c in value['regs']['categories']],
        'time_and_continuation':{k:status[k] for k in ['stepping','paused','pc','ticks','us','clockHz']},
        'threads':value['threads']['threads'],
        'code':value['code_memory']['base64'],
        'memory':[(w['address'],w['size'],w['base64']) for w in value['data_windows']],
    }


def compare(args) -> dict:
    a=json.loads(args.reference.read_bytes()); b=json.loads(args.candidate.read_bytes())
    for value in [a,b]:
        if value.get('schema')!='psprecomp.xmb-leaf-observation.v1' or value.get('status')!='captured':
            raise ValueError('Only complete actual-call observations can be compared')
        if value.get('writes_or_register_overrides') is not False or not value.get('controlled_inspection_stop'):
            raise ValueError('Unexpected observation method')
    if a['module']!=b['module'] or a['target']!=b['target']:
        raise ValueError('Selected module/function identities differ')
    count=args.calls
    if count is None:
        if len(a['calls'])!=len(b['calls']):raise ValueError('Call counts differ; select an explicit prefix if intended')
        count=len(a['calls'])
    if count<1 or count>min(len(a['calls']),len(b['calls'])):raise ValueError('Invalid comparison count')
    differences=[]; inputs=[]; replaced=[]
    for index,(left,right) in enumerate(zip(a['calls'][:count],b['calls'][:count])):
        x,y=boundary(left['before']),boundary(right['before'])
        for field in x:
            if x[field]!=y[field]: inputs.append({'call':index,'field':field})
        x,y=boundary(left['after']),boundary(right['after'])
        for field in x:
            if x[field]!=y[field]: differences.append({'call':index,'field':field})
        native=any('replacement:' in line.get('name','') for line in right['entry_display']['lines'])
        original=any('replacement:' in line.get('name','') for line in left['entry_display']['lines'])
        replaced.append(native and not original)
    comparable=not inputs and all(replaced)
    if args.expect_mismatch:
        passed=comparable and bool(differences) and all(d['field']==args.expect_mismatch for d in differences)
        status='injected_mismatch_detected' if passed else 'failed'
    else:
        passed=comparable and not differences
        status='matched' if passed else 'failed'
    result={'schema':'psprecomp.xmb-leaf-comparison.v1','status':status,
            'reference':pin(args.reference),'candidate':pin(args.candidate),
            'comparator':pin(Path(__file__)),'calls_compared':count,
            'input_differences':inputs,'output_differences':differences,
            'native_replacement_observed_per_call':replaced,
            'expected_mismatch_domain':args.expect_mismatch,
            'reference_call_count':len(a['calls']),'candidate_call_count':len(b['calls']),
            'whole_system_lle_or_product_or_performance_qualified':False}
    if args.output.exists():raise ValueError('Preserve previous comparison receipts')
    write(args.output,result)
    return result


def main() -> int:
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['reference','candidate','output']:p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--calls',type=int,help='Compare an explicit prefix (e.g. one fault call)')
    p.add_argument('--expect-mismatch',choices=['registers','memory'])
    args=p.parse_args()
    try:
        r=compare(args)
        print(json.dumps({k:r[k] for k in ['status','calls_compared','input_differences','output_differences']}))
        return 0 if r['status']!='failed' else 1
    except Exception as exc:
        print(type(exc).__name__+': '+str(exc));return 2


if __name__=='__main__':raise SystemExit(main())
