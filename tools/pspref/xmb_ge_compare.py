#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare actual GE observations; report differences without inventing tolerances.

This is a backend differential, not an independent LLE service qualification.
"""
import argparse
import json
from pathlib import Path

from xmb_foundation import checked, pin, write
from xmb_ge_observe import KINDS, validate_ge


def events(record):
    p = record['event_trace']
    value = json.loads(checked(Path(p['path']),p['sha256']).read_bytes())
    if value['schema'] != 'psprecomp.xmb-ge-events.v1' or value['kinds'] != {str(k):v for k,v in KINDS.items()}:
        raise ValueError('Wrong event trace identity')
    rows = value['events']
    for snapshot in record['snapshots']:
        if not 0 <= snapshot['event_count'] <= len(rows): raise ValueError('Invalid event prefix')
        validate_ge(dict(snapshot['ge'],events=rows[:snapshot['event_count']]),record['ge_counters_enabled'])
    return rows


def first_difference(left,right):
    for i,(a,b) in enumerate(zip(left,right)):
        if a != b: return {'index':i,'reference':a,'candidate':b}
    if len(left) != len(right): return {'index':min(len(left),len(right)), 'reference_length':len(left),'candidate_length':len(right)}
    return None


def pixels(left,right):
    from PIL import Image, ImageChops
    for row in [left,right]: checked(Path(row['file']['path']),row['file']['sha256'])
    with Image.open(left['file']['path']) as a, Image.open(right['file']['path']) as b:
        if a.size != b.size: return {'equal':False,'reference_size':list(a.size),'candidate_size':list(b.size)}
        a,b = a.convert('RGBA'),b.convert('RGBA')
        diff = ImageChops.difference(a,b)
        extrema = [list(x) for x in diff.getextrema()]
        histogram = diff.histogram()
        count = a.width*a.height
        absolute = sum(value*histogram[channel*256+value] for channel in range(4) for value in range(256))
        unequal = sum(any(v) for v in diff.get_flattened_data())
        return {'equal':unequal==0,'size':list(a.size),'different_pixels':unequal,
                'different_pixel_fraction':unequal/count, 'channel_extrema':extrema,
                'mean_absolute_rgba_error':absolute/(count*4)}


def compare(a,b):
    for r in [a,b]:
        if (r.get('schema')!='psprecomp.xmb-ge-observation.v1' or r.get('status')!='captured' or
                not r.get('ge_counters_enabled') or r.get('guest_state_writes') is not False):
            raise ValueError('Require complete enabled actual GE observations')
    if a['foundation'] != b['foundation'] or a['build'] != b['build'] or a['route'] != b['route']:
        raise ValueError('Reference inputs, executable or route differ')
    left,right = events(a),events(b)
    values = lambda rows:[r[:1]+r[2:] for r in rows]
    timing = first_difference(left,right)
    effects = first_difference(values(left),values(right))
    snapshots=[]
    if len(a['snapshots']) != len(b['snapshots']): raise ValueError('Checkpoint counts differ')
    for x,y in zip(a['snapshots'],b['snapshots']):
        # Tickets/transport metadata are not part of the caller boundary.
        regs = lambda s:[(c['id'],c['registerNames'],c['uintValues']) for c in s['registers']['categories']]
        time_fields=['pc','ticks','us','clockHz','stepping','paused']
        snapshots.append({'reference_us':x['status']['us'],'candidate_us':y['status']['us'],
            'registers_equal':regs(x)==regs(y), 'threads_equal':x['threads']['threads']==y['threads']['threads'],
            'time_and_pc_equal':{k:x['status'][k] for k in time_fields}=={k:y['status'][k] for k in time_fields},
            'command_state_equal':x['ge']['commandState']==y['ge']['commandState'],
            'lists_equal':x['ge']['lists']==y['ge']['lists'],'queue_equal':x['ge']['queue']==y['ge']['queue'],
            'raw_vram_equal':x['guest_vram_before_readback']['sha256']==y['guest_vram_before_readback']['sha256'],
            'framebuffer':pixels(x['framebuffer'],y['framebuffer'])})
    exact = timing is None and all(all(s[k] for k in ['registers_equal','threads_equal','time_and_pc_equal',
        'command_state_equal','lists_equal','queue_equal','raw_vram_equal']) and s['framebuffer']['equal'] for s in snapshots)
    return {'schema':'psprecomp.xmb-ge-comparison.v1','status':'exact_match' if exact else 'differences_recorded',
        'reference_graphics':a['graphics'],'candidate_graphics':b['graphics'],
        'reference_events':len(left),'candidate_events':len(right),
        'first_event_value_difference':effects,'first_event_timing_difference':timing,'snapshots':snapshots,
        'permitted_tolerances':None,'independent_lle_or_performance_or_product_qualified':False}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for n in ['reference','candidate','output']:p.add_argument('--'+n,type=Path,required=True)
    args=p.parse_args()
    if args.output.exists(): raise ValueError('Preserve earlier comparison')
    a=json.loads(args.reference.read_bytes());b=json.loads(args.candidate.read_bytes())
    result=compare(a,b)
    result.update(reference=pin(args.reference),candidate=pin(args.candidate),comparator=pin(Path(__file__)))
    write(args.output,result)
    print(json.dumps({k:result[k] for k in ['status','reference_events','candidate_events','first_event_value_difference']}))
    return 0 if result['status']=='exact_match' else 1


if __name__=='__main__':raise SystemExit(main())
