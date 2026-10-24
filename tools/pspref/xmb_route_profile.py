# SPDX-License-Identifier: MIT
"""Structured interpreter route profiles; counts are not measured guest speed."""
import bisect
import base64
import hashlib
import json
from pathlib import Path
import shutil

from xmb_foundation import SHOTS,pin,write


def observe_profile(record,request,stopped,args):
    record.update(schema='psprecomp.xmb-route-profile.v1',snapshots=[],profiles=[],route=args.route,
                  counters_enabled=not args.profile_control,guest_state_writes=False,
                  host_times_are_inclusive_elapsed_not_exclusive_cpu=True)
    for name in ['xmb_route_profile.py','xmb_build.py','xmb_delivery_overlay.py']:
        dest=args.output/name;shutil.copyfile(Path(__file__).with_name(name),dest)
    record['profile_producers']=[pin(args.output/name) for name in ['xmb_route_profile.py','xmb_build.py','xmb_delivery_overlay.py']]
    initial=request('cpu.status')
    if not initial['stepping']:raise ValueError('Expected paused initial CPU observation')
    record['initial_status']=initial
    if getattr(args,'capture_modules',False):record['module_captures']=[]
    if not args.profile_control:request('native.xmb.profile.start')
    else:
        control=request('native.xmb.profile.read')
        if control['enabled'] or control['instructions']:raise ValueError('Control counters were already enabled')
    if not args.profile_control:
        try:request('native.xmb.profile.start')
        except RuntimeError as exc:
            if 'already started' not in str(exc):raise
            record['second_start_rejected']=True
        else:raise ValueError('A second start could reset active scope accounting')
    for us in [6000000,10000000,14000000,18000000,22000000,23000000]:
        request('cpu.runUntilTime',us=us);status=stopped()
        if status['us']<us:raise ValueError('Early route observation')
        record['snapshots'].append({'status':status,'registers':request('cpu.getAllRegs'),
            'threads':request('hle.thread.list'),'modules':request('hle.module.list')})
        if getattr(args,'aot_state',False):
            record['snapshots'][-1]['cpu_state']=request('native.xmb.cpu.state')
        if getattr(args,'capture_ram',False) and us in (6000000,10000000):
            raw=base64.b64decode(request('memory.read',address=0x08000000,size=0x2000000)['base64'],validate=True)
            if len(raw)!=0x2000000:raise ValueError('Incomplete main-RAM capture')
            path=args.output/('ram-'+str(us)+'.bin');path.write_bytes(raw)
            record.setdefault('ram_captures',[]).append({'us':status['us'],'file':pin(path)})
            if us==6000000:record['ram_capture']=pin(path)
        if getattr(args,'capture_modules',False):
            captured={(m['module']['address'],m['module']['name']) for m in record['module_captures']}
            for module in record['snapshots'][-1]['modules']['modules']:
                if (module['address'],module['name']) in captured:continue
                if (not 0<module['size']<=0x800000 or sum(m['file']['bytes'] for m in record['module_captures'])+module['size']>0x1000000):
                    raise ValueError('Reached module capture exceeded its 16 MiB bound')
                raw=base64.b64decode(request('memory.read',address=module['address'],size=module['size'])['base64'],validate=True)
                if len(raw)!=module['size']:raise ValueError('Incomplete reached module capture')
                path=args.output/('module-'+format(module['address'],'08x')+'.bin');path.write_bytes(raw)
                record['module_captures'].append({'module':module,'observation_us':status['us'],'file':pin(path)})
        profile=request('native.xmb.profile.read');profile['observationUs']=status['us']
        validate_profile(profile,not args.profile_control)
        record['profiles'].append(profile)
        if us==23000000:record['functions']=request('hle.func.list')['functions']
    record['images']=[pin(args.output/name) for name in SHOTS.values() if (args.output/name).is_file()]
    if len(record['images'])!=5:raise ValueError('Incomplete scheduled route screenshots')
    record['observed_through_us']=record['snapshots'][-1]['status']['us']
    record['whole_system_or_performance_or_product_qualified']=False
    if not args.profile_control:
        record['ranking']=rank(record['profiles'][-1],record['functions'],record['snapshots'][-1]['modules']['modules'])
        late=delta(record['profiles'][-1],record['profiles'][2])
        record['post14s_ranking']=rank(late,record['functions'],record['snapshots'][-1]['modules']['modules'])
        samples=[]
        for f in record['post14s_ranking']['functions'][:12]:
            size=min(f['size'],8192)
            memory=request('memory.read',address=f['address'],size=size)
            data=base64.b64decode(memory['base64'])
            samples.append({'function':f,'captured_bytes':size,'complete':size==f['size'],
                            'sha256':hashlib.sha256(data).hexdigest(),'memory':memory})
        record['hot_function_samples']=samples
        write(args.output/'ranking.json',{'total':record['ranking'],'post14s':record['post14s_ranking']})


def validate_profile(p,enabled):
    if p['enabled']!=enabled:raise ValueError('Profiler selection differs')
    if (p['saturated'] or p['droppedEdges'] or p['droppedServices'] or p['visitedPcs']!=p['exportedPcs']):
        raise ValueError('Profile capacity exceeded; do not claim complete exported coverage')
    if len(p['pcs'])!=p['visitedPcs'] or len({r[0] for r in p['pcs']})!=len(p['pcs']):
        raise ValueError('PC rows are incomplete or duplicated')
    if (len(p['opcodes'])!=64 or any(not isinstance(n,int) or n<0 for n in p['opcodes']) or
            any(not isinstance(pc,int) or not 0x08000000<=pc<0x0a000000 or pc&3 or
                not isinstance(n,int) or not 0<n<=0xffffffff for pc,n in p['pcs'])):
        raise ValueError('Invalid PC/opcode counter representation')
    if sum(r[1] for r in p['pcs'])+p['outsideRam']!=p['instructions'] or sum(p['opcodes'])!=p['instructions']:
        raise ValueError('Instruction counters do not reconcile')
    if enabled and p['instructions']<=0:raise ValueError('No executed instructions recorded')
    if not enabled and (p['instructions'] or p['pcs'] or p['services']):raise ValueError('Control profile is not empty')


def delta(after,before):
    old=dict(before['pcs']);rows=[]
    if not set(old).issubset(dict(after['pcs'])) or after['instructions']<before['instructions']:
        raise ValueError('Profile coverage or total count regressed')
    for pc,n in after['pcs']:
        count=n-old.get(pc,0)
        if count<0:raise ValueError('Nonmonotonic instruction profile')
        if count:rows.append([pc,count])
    return {'pcs':rows,'instructions':after['instructions']-before['instructions'],
            'outsideRam':after['outsideRam']-before['outsideRam']}


def rank(profile,functions,modules):
    # Prefer the smallest actual symbol for an aliased start. Keep unmapped
    # work explicit instead of assigning padding or unknown code to a neighbor.
    by_address={}
    for f in functions:
        if f['size']<=0:continue
        current=by_address.get(f['address'])
        if current is None or f['size']<current['size']:by_address[f['address']]=f
    starts=sorted(by_address);counts={};unmapped=profile['outsideRam'];module_counts={}
    for pc,n in profile['pcs']:
        module=next((m['name'] for m in modules if m['address']<=pc<m['address']+m['size']),'unmapped')
        module_counts[module]=module_counts.get(module,0)+n
        i=bisect.bisect_right(starts,pc)-1
        f=by_address[starts[i]] if i>=0 else None
        if f is None or pc>=f['address']+f['size']:
            unmapped+=n;continue
        key=f['address']
        if key not in counts:counts[key]={'address':key,'name':f.get('name',''),'size':f['size'],
                                        'module':module,'instructions':0,'entry_hits':0}
        counts[key]['instructions']+=n
        if pc==key:counts[key]['entry_hits']+=n
    ordered=sorted(counts.values(),key=lambda x:(-x['instructions'],x['address']))
    if sum(f['instructions'] for f in ordered)+unmapped!=profile['instructions']:
        raise ValueError('Function attribution does not reconcile')
    for f in ordered:f['instruction_share']=f['instructions']/profile['instructions'] if profile['instructions'] else 0
    return {'instructions':profile['instructions'],'unattributed_instructions':unmapped,
            'module_instructions':module_counts,'functions':ordered,
            'cost_definition':'exclusive dynamically executed guest instruction counts, not host function timing'}
