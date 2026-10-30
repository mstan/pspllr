#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare an authored guest caller in the actual adopted kernel with LLE data.

No host allocator model, guest RAM/register seeds or firmware instructions are
injected. A debugger breakpoint observes the guest's natural completion marker.
The bounded cases do not establish contention, callback or exact cycle behavior.
"""
import argparse
import base64
import copy
import ctypes
import json
import os
from pathlib import Path
import re
import socket
import struct
import subprocess
import sys
import time

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from xmb_build import validate_build
from xmb_debug_server import Ring, WebSocketBackend, WHEEL_SHA
from xmb_foundation import checked, pin, write, cpu_times

from threadman.run_adopted_lwmutex import inspect_elf

CASES=['before.total', 'before.largest', 'low.one.allocate', 'low.one.head', 'low.257.allocate', 'low.257.head', 'allocated.total', 'allocated.largest', 'low.one.free', 'low.257.live_head', 'freed.head', 'freed.free', 'invalid.head', 'invalid.free', 'low.257.free', 'restored.total', 'restored.largest', 'low.reused.allocate', 'low.reused.head', 'low.reused.stale_head', 'low.reused.free', 'placement.1.allocate', 'placement.1.head', 'placement.1.stale_head', 'placement.1.free', 'placement.3.allocate', 'placement.3.head', 'placement.3.stale_head', 'placement.3.free', 'placement.4.allocate', 'placement.4.head', 'placement.4.stale_head', 'placement.4.free', 'after.total', 'after.largest']
NIDS=[4179228200, 2727473415, 595443023, 2644138913, 595443023, 2644138913, 4179228200, 2727473415, 3067485442, 2644138913, 2644138913, 3067485442, 2644138913, 3067485442, 3067485442, 4179228200, 2727473415, 595443023, 2644138913, 2644138913, 3067485442, 595443023, 2644138913, 2644138913, 3067485442, 595443023, 2644138913, 2644138913, 3067485442, 595443023, 2644138913, 2644138913, 3067485442, 4179228200, 2727473415]
IMPORTS={'SysMemUserForUser':{0xf919f628,0xa291f107,0x237dbd4f,0x9d9a5ba1,0xb6d61d02}}

def compare(reference,rows,base,name_address,memory_checks,setup,guards):
    if (reference.get('schema')!='psprecomp.sysmem.reference.v1' or reference.get('status')!='complete' or
        reference.get('execution')!='original-firmware-interpreter' or [x['case'] for x in reference['calls']]!=CASES):
        raise ValueError('Require complete original 35-call SysMem reference')
    for i,c in enumerate(reference['calls']):
        if (int(c['nid'],16)!=NIDS[i] or not c.get('callee_saved_preserved') or not c.get('interrupt_state_preserved') or
            c.get('continuation')!='0x0badf00c' or c.get('instructions',0)<=0 or sum(c.get('pages',{}).values())!=c['instructions']):
            raise ValueError('Incomplete original instruction/ABI witness: '+CASES[i])
    checks=reference.get('memory_checks',[])
    if (len(checks)!=7 or [c['after_call'] for c in checks]!=[4,6,10,19,23,27,31] or
        [c['write'] for c in checks]!=[True,True,False,True,True,True,True] or
        any(c['expected']!='0x715a390c' or c['observed']!=c['expected'] or
            c['address']!=reference['calls'][c['after_call']-1]['result'] for c in checks)):
        raise ValueError('Missing or reordered original caller payload witnesses')
    differences=[]
    def check(case,field,expected,observed):
        if expected!=observed:differences.append(dict(case=case,field=field,expected=expected,observed=observed))
    check('report','rows',35,len(rows));check('report','payloads',7,len(memory_checks))
    if len(rows)!=35 or len(memory_checks)!=7:return differences
    start=int(reference['calls'][3]['result'],16);span=int(reference['calls'][0]['result'],16)
    if not 0x08800000<=start<start+span<=0x0a000000 or int(reference['calls'][1]['result'],16)!=span:
        raise ValueError('Original legal single-extent start is missing')
    check('heap','valid_range',True,0x08800000<=base<base+span<=0x0a000000)
    check('heap','page_relocation',0,(base-start)%4096)
    check('report','guards',[0xa5a5a5a5]*16,guards)
    check('setup','complete_tail',True,len(setup)>=2)
    if len(setup)<2:return differences
    caller=rows[0]['caller'];check('caller','positive',True,0<caller<0x80000000)
    for i,row in enumerate(setup+rows):
        check('observation.'+str(i),'ABI_saved_GP_K1',0,row['abi_mismatch'])
        check('observation.'+str(i),'caller',caller,row['caller'])
        check('observation.'+str(i),'time_monotone',True,row['after_us']>=row['before_us'])
        if i:check('observation.'+str(i),'time_order',True,row['before_us']>=(setup+rows)[i-1]['after_us'])
    ids={};live={}
    for i,(call,row) in enumerate(zip(reference['calls'],rows)):
        case=CASES[i];nid=NIDS[i];check(case,'nid',nid,row['nid'])
        expected_args=[int(x,16) for x in call['args']]
        if nid==0x237dbd4f:expected_args[1]=name_address
        elif nid in (0x9d9a5ba1,0xb6d61d02) and expected_args[0] in ids:expected_args[0]=ids[expected_args[0]]
        check(case,'arguments',expected_args+[0]*(5-len(expected_args)),row['args'])
        result=int(call['result'],16)
        if nid==0x237dbd4f and 0<result<0x80000000:
            check(case,'positive_uid',True,0<row['result']<0x80000000)
            check(case,'distinct_live_uid',True,row['result'] not in live.values())
            check(case,'distinct_observed_uid',True,row['result'] not in ids.values())
            ids[result]=row['result'];live[result]=row['result']
        else:
            expected=base+result-start if nid==0x9d9a5ba1 and start<=result<start+span else result
            check(case,'return',expected,row['result'])
        if nid==0xb6d61d02 and result==0:live.pop(int(call['args'][0],16),None)
    for expected,observed in zip(reference['memory_checks'],memory_checks):
        translated={k:(int(v,16) if k in ('address','expected','observed') else v) for k,v in expected.items()}
        translated['address']+=base-start
        check('payload.after.'+str(expected['after_call']),'complete_observation',translated,observed)
    # The guest prelude must finish with the same public total/max observations;
    # the primary first two calls independently check this exact start shape.
    check('setup','last_total_nid',0xf919f628,setup[-2]['nid'])
    check('setup','last_max_nid',0xa291f107,setup[-1]['nid'])
    check('setup','last_total',span,setup[-2]['result']);check('setup','last_max',span,setup[-1]['result'])
    return differences


def run(args):
    toolroot=Path(__file__).resolve().parents[1]
    names=['xmb_build.py','xmb_foundation.py','xmb_debug_server.py','xmb_aot.py',
           'xmb_live_overlay.py','xmb_delivery_overlay.py','xmb_native_leaf.py','xmb_batch.py']
    # Freeze before potentially lengthy build validation; later edits must not
    # change the producer snapshot associated with this process's execution.
    producers={n:(toolroot/n).read_bytes() for n in names}
    producers['sysmem/'+Path(__file__).name]=Path(__file__).read_bytes()
    producers['pspllr_entry.py']=(toolroot/'pspllr_entry.py').read_bytes()
    producers['pspllr_xmb.py']=(toolroot/'pspllr_xmb.py').read_bytes()
    producers['threadman/run_adopted_lwmutex.py']=(toolroot/'threadman/run_adopted_lwmutex.py').read_bytes()
    build=validate_build(args.build_receipt,'headless')
    if build['kind']!='xmb-live' or build['injected_wrong_return'] or build['injected_wrong_store']:
        raise ValueError('Use non-injected actual native XMB build')
    overlay=json.loads(Path(build['overlay']['path']).read_bytes())
    owned=bool(overlay.get('runtime',{}).get('owned_entry'))
    if overlay['reference']:
        raise ValueError('Use the working static native selection')
    guest=json.loads(args.guest_receipt.read_text(encoding='utf-8-sig'))
    if guest['schema']!='psprecomp.adopted-sysmem-guest-build.v1' or guest['exit_code']:
        raise ValueError('Require successful authored guest build')
    checked(Path(guest['producer']['path']),guest['producer']['sha256'])
    for row in guest['sources']+guest['tools']+guest['link_inputs']+guest['lto_intermediates']:
        if row.get('retained') is not False:checked(Path(row['path']),row['sha256'])
    elf=checked(Path(guest['elf']['path']),guest['elf']['sha256'])
    symbols=checked(Path(guest['symbols']['path']),guest['symbols']['sha256'])
    addresses,imports=inspect_elf(elf,symbols,IMPORTS)
    reference=json.loads(args.reference.read_bytes())
    if guest['reference']['sha256']!=pin(args.reference)['sha256']:raise ValueError('Guest shape descriptor belongs to another original reference')
    if args.output.exists():raise ValueError('Use fresh output')
    out=args.output.resolve()
    protected=[elf.parent,Path(build['source_root']),Path(build['executable']['path']).parent,args.reference.resolve().parent]
    if any(out==p or p in out.parents or out in p.parents for p in protected):raise ValueError('Output overlaps retained input')
    wheel=checked(args.websocket_wheel,WHEEL_SHA);sys.path.insert(0,str(wheel))
    import websocket
    out.mkdir(parents=True)
    for n,data in producers.items():
        p=out/'tools'/n;p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(data)
    env=os.environ.copy()
    for key,name in [('TEMP','tmp'),('TMP','tmp'),('APPDATA','appdata'),('LOCALAPPDATA','localappdata'),('HOME','home'),('USERPROFILE','home')]:
        (out/name).mkdir(exist_ok=True);env[key]=str(out/name)
    config=out/'fixture.ini'
    config.write_text('[CPU]\nFunctionReplacements=False\n[Graphics]\nVertexDecJit=False\n'
        '[Sound]\nEnable=True\nGameVolume=0\n[SystemParam]\nPSPModel=0\nPSPFirmwareVersion=661\n',encoding='utf-8')
    with socket.socket() as probe:probe.bind(('127.0.0.1',0));port=probe.getsockname()[1]
    command=[build['executable']['path'],'--cpu=interpreter','--graphics=software','--debugger='+str(port),
             '--appendconfig='+str(config),'--memstick='+str(out/'memstick'),
             '--timeout-wall=30','--timeout-emulated=300',str(elf)]
    if owned:
        from pspllr_entry import session_command
        command=session_command(build['executable']['path'],out,
            boot_target='image',image=str(elf),config=str(config),nand=str(out/'nand'),
            memstick=str(out/'memstick'),graphics=overlay['native_frame_backend'],
            debugger_port=port,wall_seconds=30,guest_seconds=300)
    record={'schema':'psprecomp.adopted-sysmem-comparison.v1','status':'started','build':pin(args.build_receipt),
        'guest':pin(args.guest_receipt),'reference':pin(args.reference),
        'producers':[pin(out/'tools'/n) for n in producers],
        'command':command,'addresses':addresses,'imports':imports,'muted':True,'headless':True,
        'guest_memory_or_register_seeds':False,'game_hardware_or_owner_profile_used':False,
        'guest_payload_fault':guest.get('guest_payload_fault',False),
        'scope':'Partition2 synchronous allocation/lifetime; exact page-relocated placement and payloads; no time/concurrency qualification'}
    core=None;backend=None;events=Ring(64);started=time.perf_counter()
    try:
        with (out/'stdout').open('wb') as stdout,(out/'stderr').open('wb') as stderr:
            core=subprocess.Popen(command,cwd=out,env=env,stdout=stdout,stderr=stderr,creationflags=subprocess.CREATE_NO_WINDOW)
            affinity=ctypes.windll.kernel32.SetProcessAffinityMask;affinity.argtypes=[ctypes.c_void_p,ctypes.c_size_t]
            if not affinity(int(core._handle),15):raise ctypes.WinError()
            backend=WebSocketBackend(port,core.pid,elf,websocket,events)
            deadline=time.perf_counter()+15
            while True:
                if core.poll() is not None:raise ValueError('Guest process ended before debugger attachment')
                try:initial=backend.request('cpu.status');break
                except (OSError,TimeoutError):
                    if time.perf_counter()>deadline:raise
                    time.sleep(.05)
            if not initial['stepping']:raise ValueError('Expected initial debugger boot stop')
            record['identity']=backend.identity;record['initial_status']=initial
            if owned:
                record['cpu_policy']=backend.request('pspllr.cpu.policy')
                entry=json.loads((out/'entry-report.json').read_bytes())
                if (entry.get('owner')!='PSPLLR' or entry.get('status')!='started' or
                        entry.get('domain')!='adopted-single-domain-v1' or
                        entry.get('bootTarget')!='image' or entry.get('services')!='native-adopted' or
                        record['cpu_policy'].get('cpuPolicy')!='aot-with-residual'):
                    raise ValueError('Owned allocator caller entered wrong domain/policy')
                record['entry_at_guest_start']=entry
            record['initial_profile']=backend.request('native.xmb.profile.read')
            if record['initial_profile']['enabled']:raise ValueError('Do not profile instructions in this contract run')
            backend.request('cpu.breakpoint.add',address=addresses['contract_finished'])
            backend.ws.send(json.dumps({'event':'cpu.resume'}))
            deadline=time.perf_counter()+15
            while True:
                status=backend.request('cpu.status')
                if status['stepping'] and status['pc']==addresses['contract_finished']:break
                if core.poll() is not None or time.perf_counter()>deadline:raise ValueError('Guest completion marker not reached')
                time.sleep(.01)
            record['completion_status']=status
            raw=base64.b64decode(backend.request('memory.read',address=addresses['contract_report'],size=8728)['base64'],validate=True)
            (out/'report.bin').write_bytes(raw);words=struct.unpack('<2182I',raw)
            record['header']=list(words[:12]);record['report']=pin(out/'report.bin')
            if list(words[:3])!=[0x534d4558,1,1] or words[7]!=8728:raise ValueError('Incomplete authored report')
            def decode(w):
                return dict(nid=w[0],result=w[1],abi_mismatch=w[2],caller=w[3],
                    before_us=w[4]+(w[5]<<32),after_us=w[6]+(w[7]<<32),args=list(w[8:13]))
            setup=[decode(words[20+i*13:20+(i+1)*13]) for i in range(min(words[4],128))]
            rows=[decode(words[1684+i*13:1684+(i+1)*13]) for i in range(min(words[3],35))]
            memory_checks=[]
            for i in range(min(words[5],7)):
                w=words[2139+i*5:2139+(i+1)*5]
                memory_checks.append(dict(after_call=w[0],address=w[1],write=bool(w[2]),expected=w[3],observed=w[4]))
            guards=list(words[12:20])+list(words[2174:2182])
            record.update(rows=rows,setup=setup,memory_checks=memory_checks,guards=guards)
            record['threads']=backend.request('hle.thread.list');record['modules']=backend.request('hle.module.list')
            if words[6]:raise ValueError('Legal guest heap preparation/caller rejected, stage '+str(words[6]))
            record['differences']=compare(reference,rows,words[8],words[11],memory_checks,setup,guards)
            faults=[]
            if not record['differences']:
                for kind in ('return','payload','ABI','placement'):
                    mutated=copy.deepcopy(rows);payload=copy.deepcopy(memory_checks)
                    if kind=='return':mutated[13]['result']=0
                    elif kind=='payload':payload[2]['observed']^=1
                    elif kind=='ABI':mutated[5]['abi_mismatch']=1
                    else:mutated[26]['result']+=256
                    diff=compare(reference,mutated,words[8],words[11],payload,setup,guards)
                    if not diff:raise ValueError('Comparison missed injected report '+kind)
                    faults.append(dict(kind=kind,injection='comparison report only; not a modified HLE build',differences=diff))
            record['fault_controls']=faults
            record['status']='matched' if not record['differences'] else 'mismatched'
    except Exception as exc:record.update(status='failed',error=repr(exc))
    finally:
        if backend:backend.close()
        if core:
            if core.poll() is None:core.terminate()
            core.wait(timeout=10);record['process_cpu']=cpu_times(core);record['exit_code']=core.returncode
        record['events']=events.read();record['wall_seconds']=time.perf_counter()-started
        record['raw_outputs']=[pin(out/n) for n in ('stdout','stderr') if (out/n).exists()]
        write(out/'receipt.json',record)
    print(json.dumps({'status':record['status'],'error':record.get('error'),'differences':record.get('differences'),'receipt':str(out/'receipt.json')}))
    return 0 if record['status']=='matched' else 2


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['build-receipt','guest-receipt','reference','websocket-wheel','output']:p.add_argument('--'+name,type=Path,required=True)
    raise SystemExit(run(p.parse_args()))
