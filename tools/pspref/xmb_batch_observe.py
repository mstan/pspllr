# SPDX-License-Identifier: MIT
"""Route-wide observations using only the supported read-only debugger API."""
import base64
from pathlib import Path
import shutil
import struct

from xmb_batch import MODULES, memory_windows, operations
from xmb_foundation import pin


def observe_batch(record,request,stopped,args,selected):
    record.update(schema='psprecomp.xmb-batch-observation.v1',targets=[],
                  inventory=[],skipped_calls=[],batch_limit=args.max_functions)
    producers=[]
    for name in ['xmb_batch_observe.py','xmb_batch.py','xmb_native_leaf.py','xmb_foundation.py','xmb_build.py']:
        source=Path(__file__).with_name(name); target=args.output/name
        shutil.copyfile(source,target); producers.append(pin(target))
    record['batch_producers']=producers
    if selected:
        if selected.get('schema')!='psprecomp.xmb-batch-observation.v1' or selected.get('status')!='captured':
            raise ValueError('Expected a complete original batch selection')
        candidates=selected['targets']
    else:
        request('cpu.runUntilTime',us=6000000)
        start=stopped()
        if start['us']<6000000: raise ValueError('Unexpected early discovery stop')
        modules=[m for m in request('hle.module.list')['modules'] if m['name'] in MODULES]
        if not modules: raise ValueError('Expected loaded owned PAF/common-util modules')
        functions=request('hle.func.list')['functions']
        candidates=[]
        for mod in modules:
            data=base64.b64decode(request('memory.read',address=mod['address'],size=mod['size'])['base64'])
            scanned=eligible=0
            for f in functions:
                offset=f['address']-mod['address']
                if not 0<=offset<mod['size']: continue
                scanned+=1
                if not 8<=f['size']<=512 or f['size']%4 or offset+f['size']>mod['size']: continue
                words=list(struct.unpack('<'+'I'*(f['size']//4),data[offset:offset+f['size']]))
                returns=[i for i,w in enumerate(words[:-1]) if w==0x03e00008]
                if not returns: continue
                words=words[:returns[0]+2]
                try: operations(words)
                except ValueError: continue
                eligible+=1
                candidates.append({'address':f['address'],'offset':offset,'words':words,
                                   'module':mod,'symbol_size':f['size']})
            record['inventory'].append({'module':mod,'functions_scanned':scanned,'compiler_eligible':eligible})
    # Deterministic address map, bounded by the known modules and symbol tables.
    active={t['address']:t for t in candidates}
    if len(active)!=len(candidates) or len(active)>4096: raise ValueError('Unexpected candidate count or alias')
    record['candidates']=candidates
    for addr in active: request('cpu.breakpoint.add',address=addr)
    def snapshot(status,target,windows):
        return {'status':status,'regs':request('cpu.getAllRegs'),'threads':request('hle.thread.list'),
                'code_memory':request('memory.read',address=target['address'],size=4*len(target['words'])),
                'data_windows':[dict(address=a,size=16,**request('memory.read',address=a,size=16)) for a in windows]}
    limit=args.stop_after or (len(candidates) if selected else args.max_functions)
    while active and len(record['calls'])<limit:
        request('cpu.runUntilTime',us=23000000)
        entry=stopped()
        if entry['us']>=23000000: break
        target=active.pop(entry['pc'],None)
        if target is None: raise ValueError('Stopped outside batch targets')
        modules=request('hle.module.list')['modules']
        if target['module'] not in modules: raise ValueError('Observed module identity changed')
        request('cpu.breakpoint.remove',address=entry['pc'])
        regs=request('cpu.getAllRegs')['categories'][0]
        read=lambda a,s:base64.b64decode(request('memory.read',address=a,size=s)['base64'])
        try: windows=memory_windows(target['words'],regs['uintValues'],read)
        except ValueError as exc:
            if selected: raise
            record['skipped_calls'].append({'address':entry['pc'],'reason':str(exc)})
            continue
        before=snapshot(entry,target,windows)
        display=request('memory.disasm',address=target['address'],count=1)
        ra=regs['uintValues'][regs['registerNames'].index('ra')]
        # No branches or calls inside a supported leaf: other entry breakpoints
        # cannot intercept this original return. Real scheduling is preserved.
        request('cpu.runUntil',address=ra)
        returned=stopped()
        if returned['pc']!=ra: raise ValueError('Actual call did not return to its observed caller')
        record['targets'].append(target)
        record['calls'].append({'before':before,'after':snapshot(returned,target,windows),'entry_display':display})
    for addr in active: request('cpu.breakpoint.remove',address=addr)
    record['selection_complete']=not selected or len(record['calls'])==limit
    record['route_observed_through_us']=request('cpu.status')['us']
    if len(record['calls'])<(1 if args.stop_after else 2) or not record['selection_complete']:
        raise ValueError('Incomplete selected batch capture')
