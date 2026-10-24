#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare an authored guest caller in the actual adopted kernel with LLE data.

No host mutex model, guest RAM/register seeds or firmware instructions are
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

CASES=['caller.thread_id','plain.create','plain.try','plain.try_recursive',
       'plain.unlock_excess','plain.unlock','plain.unlock_unowned','plain.delete',
       'deleted.try','deleted.delete','recursive.create','recursive.lock',
       'recursive.unlock_two','recursive.unlock_three','recursive.delete']
IMPORTS={'ThreadManForUser':{0x293b45b8,0x19cff145,0x60107536},
         'Kernel_Library':{0xdc692ee3,0xbea46419,0x15b6446b}}


def inspect_elf(elf, symbols, required_imports=IMPORTS):
    data=elf.read_bytes()
    if data[:6]!=b'\x7fELF\x01\x01' or struct.unpack_from('<H',data,16)[0]!=2:
        raise ValueError('Require fixed-address ELF32 little-endian executable')
    shoff=struct.unpack_from('<I',data,32)[0]
    entsize,count=struct.unpack_from('<HH',data,46)
    sections=[struct.unpack_from('<10I',data,shoff+i*entsize) for i in range(count)]
    def read(addr,size):
        for s in sections:
            if s[1]!=8 and s[3]<=addr and addr+size<=s[3]+s[5]:
                return data[s[4]+addr-s[3]:s[4]+addr-s[3]+size]
        raise ValueError('ELF metadata outside file-backed section')
    found={}
    for line in symbols.read_text(encoding='utf-8-sig').splitlines():
        m=re.fullmatch(r'([0-9a-fA-F]{8}) [A-Za-z] (contract_report|contract_finished|module_info)',line)
        if m:found[m[2]]=int(m[1],16)
    if len(found)!=3:raise ValueError('Missing authored report/marker/module symbols')
    start,end=struct.unpack_from('<II',read(found['module_info']+44,8))
    imports=[]
    while start<end:
        name,version,flags,size,variables,functions,nids,stubs=struct.unpack('<IHHBBHII',read(start,20))
        if size<5 or variables:raise ValueError('Unexpected guest import layout')
        label=b''.join(read(name+i,1) for i in range(64)).split(b'\0')[0].decode('ascii')
        values=list(struct.unpack('<'+'I'*functions,read(nids,4*functions)))
        imports.append({'library':label,'version':version,'flags':flags,'nids':values,'stubs':stubs})
        start+=size*4
    for library,nids in required_imports.items():
        actual={n for r in imports if r['library']==library for n in r['nids']}
        if not nids<=actual:raise ValueError('Fixture import differs from LLE library/NID: '+library)
    return found,imports


def compare(reference, rows, area, name_address):
    if (reference.get('schema')!='psprecomp.lwmutex.reference.v1' or
            reference.get('status')!='complete' or reference.get('execution')!='original-firmware-interpreter'
            or [r['case'] for r in reference['calls']]!=CASES or len(reference['workareas'])!=14):
        raise ValueError('Require complete original 15-call reference')
    nids=[0x293b45b8,0x19cff145,0xdc692ee3,0xdc692ee3,0x15b6446b,
          0x15b6446b,0x15b6446b,0x60107536,0xdc692ee3,0x60107536,
          0x19cff145,0xbea46419,0x15b6446b,0x15b6446b,0x60107536]
    for i,call in enumerate(reference['calls']):
        if (int(call['nid'],16)!=nids[i] or not call.get('callee_saved_preserved') or
                not call.get('interrupt_state_preserved') or call.get('continuation')!='0x0badf00c' or
                call.get('instructions',0)<=0 or sum(call.get('pages',{}).values())!=call['instructions']):
            raise ValueError('Incomplete original instruction/ABI witness: '+CASES[i])
        if i and (reference['workareas'][i-1]['case']!=CASES[i] or
                  reference['workareas'][i-1]['after_call']!=i+1):
            raise ValueError('Original workarea observation order differs')
    differences=[]
    def check(case,field,left,right):
        if left!=right:differences.append(dict(case=case,field=field,expected=left,observed=right))
    check('report','rows',15,len(rows))
    if len(rows)!=15:return differences
    original_thread=int(reference['calls'][0]['result'],16);thread=rows[0]['result']
    check(CASES[0],'positive_thread',True,0<thread<0x80000000)
    ids={}
    original_area=int(reference['calls'][1]['args'][0],16)
    original_name=int(reference['calls'][1]['args'][1],16)
    for i,(call,row) in enumerate(zip(reference['calls'],rows)):
        name=CASES[i]
        expected_args=[area if int(v,16)==original_area else name_address if int(v,16)==original_name
                       else int(v,16) for v in call['args']]
        check(name,'arguments',expected_args+[0]*(5-len(expected_args)),row['args'])
        if i:check(name,'return',int(call['result'],16),row['result'])
        check(name,'ABI_saved_GP_K1',0,row['abi_mismatch'])
        check(name,'caller_identity',thread,row['caller'])
        check(name,'guard_words',[0xa5a5a5a5]*8,row['guards'])
        check(name,'guest_time_monotone',True,row['after_us']>=row['before_us'])
        if i:check(name,'guest_time_order',True,row['before_us']>=rows[i-1]['after_us'])
        if i:
            expected=[int(v,16) for v in reference['workareas'][i-1]['words']]
            for j,(left,right) in enumerate(zip(expected,row['workarea'])):
                if j==4 and 0<left<0x80000000:
                    check(name,'positive_mutex_uid',True,0<right<0x80000000)
                    left=ids.setdefault(left,right)
                elif j==1 and left==original_thread:left=thread
                check(name,'workarea.'+str(j),left,right)
    return differences


def run(args):
    toolroot=Path(__file__).resolve().parents[1]
    names=['xmb_build.py','xmb_foundation.py','xmb_debug_server.py','xmb_aot.py',
           'xmb_live_overlay.py','xmb_delivery_overlay.py','xmb_native_leaf.py','xmb_batch.py']
    # Freeze before potentially lengthy build validation; later edits must not
    # change the producer snapshot associated with this process's execution.
    producers={n:(toolroot/n).read_bytes() for n in names}
    producers['threadman/'+Path(__file__).name]=Path(__file__).read_bytes()
    build=validate_build(args.build_receipt,'headless')
    if build['kind']!='xmb-live' or build['injected_wrong_return'] or build['injected_wrong_store']:
        raise ValueError('Use non-injected actual native XMB build')
    if json.loads(Path(build['overlay']['path']).read_bytes())['reference']:
        raise ValueError('Use the working static native selection')
    guest=json.loads(args.guest_receipt.read_text(encoding='utf-8-sig'))
    if guest['schema']!='psprecomp.adopted-lwmutex-guest-build.v1' or guest['exit_code']:
        raise ValueError('Require successful authored guest build')
    for row in guest['sources']+guest['tools']+guest['link_inputs']+guest['lto_intermediates']:
        if row.get('retained') is not False:checked(Path(row['path']),row['sha256'])
    elf=checked(Path(guest['elf']['path']),guest['elf']['sha256'])
    symbols=checked(Path(guest['symbols']['path']),guest['symbols']['sha256'])
    addresses,imports=inspect_elf(elf,symbols)
    reference=json.loads(args.reference.read_bytes())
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
    record={'schema':'psprecomp.adopted-lwmutex-comparison.v1','status':'started','build':pin(args.build_receipt),
        'guest':pin(args.guest_receipt),'reference':pin(args.reference),
        'producers':[pin(out/'tools'/n) for n in producers],
        'command':command,'addresses':addresses,'imports':imports,'muted':True,'headless':True,
        'guest_memory_or_register_seeds':False,'game_hardware_or_owner_profile_used':False,
        'scope':'Uncontended lifecycle; no contention/callback/completion-time qualification'}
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
            raw=base64.b64decode(backend.request('memory.read',address=addresses['contract_report'],size=1704)['base64'],validate=True)
            (out/'report.bin').write_bytes(raw)
            words=struct.unpack('<426I',raw)
            if list(words[:4])!=[0x4c574d58,1,1,15]:raise ValueError('Incomplete authored report')
            rows=[]
            for i in range(15):
                w=words[6+i*28:6+(i+1)*28]
                rows.append(dict(case=CASES[i],result=w[0],abi_mismatch=w[1],workarea=list(w[2:10]),
                    guards=list(w[10:18]),caller=w[18],before_us=w[19]+(w[20]<<32),after_us=w[21]+(w[22]<<32),args=list(w[23:28])))
            record['rows']=rows;record['report']=pin(out/'report.bin')
            record['threads']=backend.request('hle.thread.list');record['modules']=backend.request('hle.module.list')
            record['differences']=compare(reference,rows,words[4],words[5])
            # Comparison fault controls are explicit report mutations, not a
            # claim that the product's actual HLE implementation was faulted.
            faults=[]
            for name,change in [('return',lambda x:x[5].__setitem__('result',0x800201cc)),
                                ('memory',lambda x:x[2]['workarea'].__setitem__(0,999)),
                                ('ABI',lambda x:x[5].__setitem__('abi_mismatch',1))]:
                mutated=copy.deepcopy(rows);change(mutated);diff=compare(reference,mutated,words[4],words[5])
                if not diff:raise ValueError('Comparison failed to detect injected report '+name)
                faults.append({'kind':name,'injection':'comparison report only','differences':diff})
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
