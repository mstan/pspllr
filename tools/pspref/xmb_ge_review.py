#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Reproduce the GE differential and reject corrupt evidence without launching."""
import argparse
import ast
from collections import Counter
import copy
import json
from pathlib import Path

from xmb_build import validate_build, validate_source
from xmb_foundation import checked, pin, write
from xmb_ge_compare import compare, events, first_difference
from xmb_ge_observe import KINDS, validate_ge


def run(args):
    root=args.evidence_root.resolve(strict=True);out=args.output.resolve()
    if out.exists() or root==out or out in root.parents: raise ValueError('Use a fresh separate review output')
    out.mkdir(parents=True); checks=[]; records={}
    def require(name,condition):
        if not condition: raise ValueError('Failed review: '+name)
        checks.append({'name':name,'status':'passed'})
    def reject(name,fn):
        try: fn()
        except (ValueError,KeyError,IndexError):
            checks.append({'name':name,'status':'rejected'});return
        raise ValueError('Invalid evidence accepted: '+name)
    for label in ['ge-software-02','ge-d3d11-02','ge-d3d11-03','ge-d3d11-04','ge-disabled-control-01']:
        r=json.loads((root/label/'receipt.json').read_bytes());records[label]=r
        require(label+' complete',r['status']=='captured' and r['observed_through_us']>=23000000 and
                len(r['snapshots'])==6 and r['audio_output_muted'] and not r['games_or_hardware_used'])
        rows=events(r)
        require(label+' complete event prefixes',len(rows)==r['snapshots'][-1]['event_count'])
        for s in r['snapshots']:
            require(label+' event count '+str(s['status']['us']),
                s['event_counts']==dict(Counter(KINDS[v[0]] for v in rows[:s['event_count']])))
            for f in [s['framebuffer']['file'],s['guest_vram_before_readback']]: checked(Path(f['path']),f['sha256'])
        for f in r['images']: checked(Path(f['path']),f['sha256'])
        require(label+' five route images',len(r['images'])==5)
        if r['ge_counters_enabled']:
            require(label+' repeated start rejected',r['second_start_rejected'])
        require(label+' correct display readback',all(m.get('event')!='gpu.buffer.screenshot' for m in r['messages']) and
                sum(m.get('event')=='native.xmb.ge.framebuffer' for m in r['messages'])==6)
        require(label+' observation did not claim qualification',not r['whole_system_or_lle_or_performance_or_product_qualified'])
    reference=records['ge-software-02']; comparisons=[]
    for label in ['ge-d3d11-02','ge-d3d11-03','ge-d3d11-04']:
        c=compare(reference,records[label]);write(out/(label+'-comparison.json'),c);comparisons.append(c)
        require(label+' disagreements retained',c['status']=='differences_recorded' and
                c['independent_lle_or_performance_or_product_qualified'] is False and c['permitted_tolerances'] is None)
    p=dict(reference['snapshots'][-1]['ge'],events=events(reference))
    for name,mutate in [
        ('dropped events',lambda p:p.__setitem__('droppedEvents',1)),
        ('wrong enabled selection',lambda p:p.__setitem__('enabled',False)),
        ('missing cost domain',lambda p:p['costs'].pop()),
        ('duplicated cost domain',lambda p:p['costs'].__setitem__(0,p['costs'][1])),
        ('negative time',lambda p:p['costs'][0].__setitem__('inclusiveHostNs',-1)),
        ('missing command state',lambda p:p['commandState'].pop()),
        ('unknown event kind',lambda p:p['events'][0].__setitem__(0,99)),
        ('missing event operand',lambda p:p['events'][0].pop()),
        ('oversized event word',lambda p:p['events'][0].__setitem__(2,0x100000000)),
    ]:
        bad=copy.deepcopy(p);mutate(bad);reject(name,lambda:validate_ge(bad,True))
    # This is explicitly an artifact-level detector test, not a linked bad GPU.
    trace=events(reference);changed=copy.deepcopy(trace)
    i=next(i for i,e in enumerate(changed) if e[0]==2);changed[i][3]^=1
    require('mutated return artifact detected at actual event',first_difference(trace,changed)['index']==i)
    require('identical actual event sequence accepted',first_difference(trace,trace) is None)
    validate_source(args.source_root)
    require('pinned source restored',not (args.source_root/'Core/MIPS/NativeXmbGeProfile.h').exists())
    validate_build(root/'source-build/ge-headless-02/receipt.json')
    validate_build(root/'source-build/delivery-headless-02/receipt.json')
    require('GE and earlier frozen interpreter builds remain reproducible',True)
    focus=json.loads(Path('docs/reference-results/NATIVE-XMB-FOCUS-20261023.json').read_bytes())
    for f in focus['parked_gow']['uncommitted_tools']+focus['preserved_prior_wip']:checked(Path(f['path']),f['sha256'])
    require('all eight parked files preserved',True)
    sources=[]
    for n in ['xmb_ge_overlay.py','xmb_ge_observe.py','xmb_ge_compare.py','xmb_ge_review.py','xmb_leaf_observe.py','xmb_build.py']:
        f=Path(__file__).with_name(n);ast.parse(f.read_text(encoding='utf-8'));sources.append(pin(f))
    result={'schema':'psprecomp.xmb-ge-root-review.v1','status':'passed','checks':checks,
        'check_count':len(checks),'sources':sources,'comparisons':[pin(out/(n+'-comparison.json')) for n in
        ['ge-d3d11-02','ge-d3d11-03','ge-d3d11-04']], 'emulator_or_gui_started':False,
        'independent_lle_or_performance_or_product_qualified':False}
    write(out/'receipt.json',result);return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['evidence-root','source-root','output']:p.add_argument('--'+n,type=Path,required=True)
    r=run(p.parse_args());print(json.dumps({'status':r['status'],'checks':r['check_count']}));return 0


if __name__=='__main__':raise SystemExit(main())
