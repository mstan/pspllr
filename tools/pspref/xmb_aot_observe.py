# SPDX-License-Identifier: GPL-3.0-only
"""Actual reached caller witnesses for bounded native CPU compilation."""
import json
from pathlib import Path
import shutil

from xmb_aot import selection
from xmb_foundation import checked,pin


def observe_aot(record,request,stopped,args):
    overlay=json.loads(args.aot_selection.read_bytes())
    if overlay['schema']!='psprecomp.xmb-aot-overlay.v1':raise ValueError('Require a selected AOT overlay')
    for key in ['profile','discovery']:checked(Path(overlay[key]['path']),overlay[key]['sha256'])
    module,functions=selection(Path(overlay['profile']['path']),Path(overlay['discovery']['path']),overlay['function_limit'],overlay['excluded'],overlay.get('scope','navigation'),Path(overlay['module_capture']['path']) if overlay.get('module_capture') else None,overlay.get('reached_blocks',False))
    functions=[f for f in functions if f.get('origin')!='reached_pc_block']
    if args.aot_only is not None:functions=[f for f in functions if f['address']==args.aot_only]
    if not functions:raise ValueError('Selected target absent')
    active={f['address']:f for f in functions}
    record.update(schema='psprecomp.xmb-aot-call-observation.v1',selection=pin(args.aot_selection),
        targets=functions,module=module,guest_state_writes=False,expected_calls=len(functions))
    for n in ['xmb_aot.py','xmb_aot_observe.py']:
        shutil.copyfile(Path(__file__).with_name(n),args.output/n)
    record['aot_producers']=[pin(args.output/n) for n in ['xmb_aot.py','xmb_aot_observe.py']]
    for addr in active:request('cpu.breakpoint.add',address=addr)
    def snapshot(status,target):
        return {'status':status,'regs':request('cpu.getAllRegs'),'threads':request('hle.thread.list'),
            'code_memory':request('memory.read',address=target['address'],size=target['size'])}
    while active:
        request('cpu.runUntilTime',us=23000000);entry=stopped()
        if entry['us']>=23000000:break
        target=active.get(entry['pc'])
        if target is None:raise ValueError('Stopped outside actual selected caller entries')
        expected_module=target.get('module_info',module)
        actual=next(m for m in request('hle.module.list')['modules'] if m['name']==expected_module['name'])
        if actual!=expected_module:raise ValueError('Loaded module differs from compilation selection')
        for addr in active:request('cpu.breakpoint.remove',address=addr)
        before=snapshot(entry,target)
        category=before['regs']['categories'][0]
        ra=category['uintValues'][category['registerNames'].index('ra')]
        start=request('native.xmb.witness.start')
        before['fpu_control']={k:start[k] for k in ['fcr31','fpcond']}
        request('cpu.runUntil',address=ra);returned=stopped()
        if returned['pc']!=ra:raise ValueError('Actual caller did not return')
        witness=request('native.xmb.witness.finish')
        if witness['outsideMemory'] or witness['droppedWindows']:raise ValueError('Incomplete caller memory witness')
        after=snapshot(returned,target);windows=witness['writeWindows']
        after['fpu_control']={k:witness[k] for k in ['fcr31','fpcond']}
        if windows!=sorted(set(windows)) or any(a&15 for a in windows):raise ValueError('Invalid write-window witness')
        # Coalesce adjacent actual writes to avoid a debugger round trip per word.
        spans=[]
        for a in windows:
            if spans and a==spans[-1][0]+spans[-1][1]:spans[-1][1]+=16
            else:spans.append([a,16])
        after['data_windows']=[dict(address=a,size=s,**request('memory.read',address=a,size=s)) for a,s in spans]
        record['calls'].append({'target_address':target['address'],'before':before,'after':after,'witness':witness})
        del active[target['address']]
        for addr in active:request('cpu.breakpoint.add',address=addr)
    for addr in active:request('cpu.breakpoint.remove',address=addr)
    record['selection_complete']=not active
    if active:raise ValueError('Some selected reached routines were not observed')
    record['product_or_hle_or_performance_qualified']=False
