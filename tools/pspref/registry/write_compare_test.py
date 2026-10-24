# SPDX-License-Identifier: MIT
"""Adversarial checks using retained original and actual-adopted observations."""
import argparse
import copy
import json
from pathlib import Path
import sys

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from xmb_foundation import pin,write
from write_compare import compare,file_commit_boundary


def run(args):
    reference=json.loads(args.reference.read_bytes())
    adopted=json.loads(args.comparison.read_bytes())
    if adopted.get('status')!='matched':raise ValueError('Require real matched adopted observations')
    if adopted['reference']!=pin(args.reference):raise ValueError('Reference identity differs')
    if args.output.exists():raise ValueError('Use fresh output')
    frame=adopted['header'][6];rows=adopted['rows'];guards=adopted['guards']
    if compare(reference,rows,frame,guards):raise ValueError('Baseline observations differ')
    boundary=file_commit_boundary(reference)
    if boundary!=7:raise ValueError('Require the exercised original writer')
    checks=[]
    for label,mutate in [
        ('return',lambda r:r[0].__setitem__('result',r[0]['result']^1)),
        ('ABI',lambda r:r[2].__setitem__('abi',1)),
        ('caller ownership',lambda r:r[3].__setitem__('caller',r[3]['caller']+1)),
        ('argument',lambda r:r[4]['args'].__setitem__(3,2)),
        ('guarded memory',lambda r:r[2].__setitem__('after','01'+r[2]['after'][2:])),
        ('window address',lambda r:r[2].__setitem__('offset',r[2]['offset']+4)),
        ('guest time ordering',lambda r:r[2].__setitem__('after_us',r[2]['before_us']-1)),
    ]:
        changed=copy.deepcopy(rows);mutate(changed)
        diff=compare(reference,changed,frame,guards)
        if not diff:raise ValueError('Missed report mutation: '+label)
        checks.append(dict(case=label,rejected=True,fields=[d['field'] for d in diff]))
    for label,mutate,operation in [
        ('original ABI witness',lambda r:r['registry_operations'][2]['witness'].__setitem__('callee_saved_preserved',False),compare),
        ('original opcode witness',lambda r:r['original_export_traces'][0]['instructions'][0].__setitem__('memory_word','0xffffffff'),compare),
        ('missing original write',lambda r:r.__setitem__('provider_calls',[c for c in r['provider_calls'] if c.get('method')!='sceIoWrite']),file_commit_boundary),
        ('wrong original write phase',lambda r:next(c for c in r['provider_calls'] if c.get('method')=='sceIoWrite').__setitem__('original_export',r['registry_operations'][4]['case']),file_commit_boundary),
        ('short original write',lambda r:next(c for c in r['provider_calls'] if c.get('method')=='sceIoWrite' and c.get('phase')=='return_before_postSyscall').__setitem__('result','0x000001ff'),file_commit_boundary),
    ]:
        changed=copy.deepcopy(reference);mutate(changed)
        try:
            if operation is compare:operation(changed,rows,frame,guards)
            else:operation(changed)
        except ValueError as exc:checks.append(dict(case=label,rejected=True,reason=str(exc)))
        else:raise ValueError('Missed reference mutation: '+label)
    args.output.mkdir(parents=True)
    (args.output/'write_compare_test.py').write_bytes(Path(__file__).read_bytes())
    (args.output/'write_compare.py').write_bytes(Path(__file__).with_name('write_compare.py').read_bytes())
    record=dict(schema='psprecomp.registry-write-comparison-controls.v1',status='passed',
                reference=pin(args.reference),comparison=pin(args.comparison),checks=checks,
                sources=[pin(args.output/n) for n in ('write_compare_test.py','write_compare.py')],
                fault_scope='Report/reference mutations only; actual guest-payload and lost-persistence runs are separate')
    write(args.output/'receipt.json',record)
    print(json.dumps({'status':record['status'],'rejections':len(checks)}))


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('reference','comparison','output'):p.add_argument('--'+name,type=Path,required=True)
    run(p.parse_args())
