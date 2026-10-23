#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare actual original/native batch calls; reject changed entry inputs."""
import argparse
import json
from pathlib import Path

from xmb_foundation import pin,write
from xmb_leaf_compare import boundary


def compare(args):
    a=json.loads(args.reference.read_bytes()); b=json.loads(args.candidate.read_bytes())
    for r in (a,b):
        if (r.get('schema')!='psprecomp.xmb-batch-observation.v1' or r.get('status')!='captured'
                or r.get('writes_or_register_overrides') is not False or not r.get('controlled_inspection_stop')):
            raise ValueError('Expected complete read-only actual-call batch observations')
    count=args.calls
    if count is None:
        if a['targets']!=b['targets'] or len(a['calls'])!=len(b['calls']):
            raise ValueError('Batch identities or call counts differ')
        count=len(a['calls'])
    if count<1 or count>min(len(a['calls']),len(b['calls'])) or a['targets'][:count]!=b['targets'][:count]:
        raise ValueError('Invalid comparison prefix or target order')
    inputs=[]; outputs=[]; replaced=[]
    for i,(left,right) in enumerate(zip(a['calls'][:count],b['calls'][:count])):
        for field,x in boundary(left['before']).items():
            if x!=boundary(right['before'])[field]: inputs.append({'call':i,'field':field})
        for field,x in boundary(left['after']).items():
            if x!=boundary(right['after'])[field]: outputs.append({'call':i,'field':field})
        orig=any('replacement:' in l.get('name','') for l in left['entry_display']['lines'])
        native=any('replacement:' in l.get('name','') for l in right['entry_display']['lines'])
        replaced.append(not orig and (not native if args.control else native))
    comparable=not inputs and all(replaced)
    if args.expect_mismatch:
        passed=comparable and bool(outputs) and all(d['field']==args.expect_mismatch for d in outputs)
        status='injected_mismatch_detected' if passed else 'failed'
    else:
        status='matched' if comparable and not outputs else 'failed'
    result={'schema':'psprecomp.xmb-batch-comparison.v1','status':status,
            'reference':pin(args.reference),'candidate':pin(args.candidate),'comparator':pin(Path(__file__)),
            'calls_compared':count,'input_differences':inputs,'output_differences':outputs,
            'required_execution_mode_observed':replaced,'interpreted_control':args.control,
            'expected_mismatch_domain':args.expect_mismatch,
            'whole_system_lle_or_product_or_performance_qualified':False}
    if args.output.exists(): raise ValueError('Preserve previous comparison receipts')
    write(args.output,result); return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['reference','candidate','output']: p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--calls',type=int)
    p.add_argument('--control',action='store_true',help='Both captures must execute original instructions')
    p.add_argument('--expect-mismatch',choices=['registers','memory'])
    args=p.parse_args()
    try:
        if args.control and args.expect_mismatch: raise ValueError('Select native injection or original control')
        r=compare(args); print(json.dumps({k:r[k] for k in ['status','calls_compared','input_differences','output_differences']}))
        return 0 if r['status']!='failed' else 1
    except Exception as exc:
        print(type(exc).__name__+': '+str(exc)); return 2


if __name__=='__main__': raise SystemExit(main())
