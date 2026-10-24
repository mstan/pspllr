#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Observe actual XMB leaf calls through supported debugger requests.

Fresh owned-input copies, one emulator/memory/kernel domain, no register or
memory overrides. Discovery stops at 12s then breaks on small common-util
memory leaves. A selected-target run observes calls from normal startup/input.
Raw words, memory, translations and captures remain private outputs.
"""
from __future__ import annotations

import argparse
import base64
import ctypes
import json
import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys
import time

from xmb_build import validate_build
from xmb_foundation import CONFIG, MANIFEST_SHA256, PRESSES, checked, cpu_times, digest, pin, write

WHEEL_SHA = 'af248a825037ef591efbf6ed20cc5faa03d3b47b9e5a2230a529eeee1c1fc3ef'


def run(args) -> dict:
    build = json.loads(args.build_receipt.read_bytes())
    if build.get('schema') != 'psprecomp.xmb-source-build.v1' or build.get('exit_code') != 0:
        raise ValueError('Expected a completed pinned source build')
    if build.get('frontend','headless') != 'headless':
        raise ValueError('Observation accepts only the headless executable; no desktop launch')
    build=validate_build(args.build_receipt,'headless')
    root = Path(build['source_root']).resolve(strict=True)
    exe = checked(Path(build['executable']['path']), build['executable']['sha256'])
    foundation = json.loads(args.foundation_receipt.read_bytes())
    if foundation.get('schema') != 'psprecomp.xmb-foundation-run.v1' or not foundation['observations_complete']:
        raise ValueError('Expected the retained qualified foundation profile receipt')
    manifest = checked(Path(foundation['input_manifest']['path']), MANIFEST_SHA256)
    copies = []
    for row in foundation['staged_files']:
        relative = Path(row['relative'])
        if '..' in relative.parts or relative.is_absolute() or relative.parts[:2] not in (('nand','flash0'),('nand','flash1')):
            raise ValueError('Invalid staged input path')
        source = checked(Path(row['source']['path']), row['source']['sha256'])
        copies.append((source,relative,row['source']['sha256']))
    if len(copies) != 409 or len({str(r) for _,r,_ in copies}) != 409:
        raise ValueError('Expected the 409 owned firmware/registry inputs')
    out = args.output.resolve()
    protected = [manifest.parent,root,exe.parent,args.foundation_receipt.parent.resolve(),
                 *[s.parent for s,_,_ in copies]]
    if out.exists() or any(out == p or p in out.parents or out in p.parents for p in protected):
        raise ValueError('Use a fresh output separate from inputs/source/previous evidence')
    wheel = checked(args.websocket_wheel,WHEEL_SHA)
    sys.path.insert(0,str(wheel))
    import websocket
    selected = json.loads(args.target_receipt.read_bytes()) if args.target_receipt else None
    if args.candidate_index is not None:
        if selected is None:
            raise ValueError('--candidate-index requires a previous discovery receipt')
        selected = dict(selected,target=selected['candidates'][args.candidate_index])
    elif selected and selected.get('status') != 'captured':
        raise ValueError('Expected a successful discovery receipt; an unobserved candidate requires --candidate-index')
    if getattr(args,'batch',False):
        if args.candidate_index is not None or (selected and selected.get('schema')!='psprecomp.xmb-batch-observation.v1'):
            raise ValueError('Batch selection requires a complete batch observation, without a leaf candidate index')
        if args.stop_after is not None and selected is None:
            raise ValueError('A fault prefix requires an existing batch selection')
    elif getattr(args,'stop_after',None) is not None:
        raise ValueError('--stop-after requires --batch')
    if getattr(args,'profile',False) and (selected or getattr(args,'batch',False) or build['kind'] not in ('xmb-delivery','xmb-aot','xmb-live')):
        raise ValueError('Route profiling requires the delivery interpreter build without a leaf/batch selection')
    aot_calls=getattr(args,'aot_calls',False)
    if aot_calls and (build['kind']!='xmb-aot' or not args.aot_selection or selected or getattr(args,'batch',False) or getattr(args,'profile',False) or getattr(args,'ge_profile',False)):
        raise ValueError('AOT callers require their selected build and standalone observation mode')
    if not aot_calls and (getattr(args,'aot_selection',None) or getattr(args,'aot_only',None) is not None):
        raise ValueError('AOT caller selection requires --aot-calls')
    if getattr(args,'profile',False) and (build['injected_wrong_return'] or build.get('injected_wrong_store',False)):
        raise ValueError('Fault builds require an explicit caller witness, not a menu profile')
    if getattr(args,'profile_control',False) and not getattr(args,'profile',False):
        raise ValueError('--profile-control requires --profile')
    if getattr(args,'service_history',False):
        overlay=json.loads(Path(build['overlay']['path']).read_bytes())
        if not overlay.get('service_history'):raise ValueError('Service recording needs its explicit build capability')
    excluded=getattr(args,'service_exclude_nid',[])
    if excluded and not getattr(args,'service_history',False):raise ValueError('Exclusions require service recording')
    if len(excluded)>32 or len(set(excluded))!=len(excluded) or any(not 0<=n<=0xffffffff for n in excluded):
        raise ValueError('Use at most 32 distinct unsigned NIDs')
    if getattr(args,'aot_state',False):
        if not getattr(args,'profile',False) or build['kind'] not in ('xmb-aot','xmb-live'):raise ValueError('CPU state requires AOT route profiling')
        overlay=json.loads(Path(build['overlay']['path']).read_bytes())
        if overlay.get('scope')!='whole':raise ValueError('CPU state requires the whole-route observer build')
    if getattr(args,'capture_modules',False) and not getattr(args,'profile',False):
        raise ValueError('Module capture requires a complete route profile')
    if getattr(args,'capture_ram',False) and not getattr(args,'profile',False):
        raise ValueError('RAM capture requires a complete route profile')
    rtc_reference=getattr(args,'rtc_reference',None)
    if (getattr(args,'metadata_from',None) or getattr(args,'metadata_input',None)) and not getattr(args,'aot_state',False):
        raise ValueError('Paired file metadata requires complete CPU state observations')
    rtc_input=None
    if rtc_reference:
        r=json.loads(rtc_reference.read_bytes())
        if r.get('status')!='captured' or r.get('schema')!='psprecomp.xmb-route-profile.v1' or not r.get('rtc_input'):
            raise ValueError('RTC comparison input requires an observed original route')
        rtc_input=r['rtc_input']['effective']['value']
        if type(rtc_input) is not int or not 0<=rtc_input<=0x7fffffff:raise ValueError('Invalid observed RTC input')
        if not getattr(args,'aot_state',False):raise ValueError('RTC pairing requires CPU state observations')
    ge = getattr(args,'ge_profile',False)
    graphics = getattr(args,'graphics','software')
    if ge and (selected or getattr(args,'batch',False) or getattr(args,'profile',False) or build['kind']!='xmb-ge'):
        raise ValueError('GE observation requires its dedicated build without another observation mode')
    if not ge and (graphics!='software' or getattr(args,'ge_control',False)):
        raise ValueError('Accelerated graphics/control requires --ge-profile')
    verify_counts=getattr(args,'verify_profile_counts',False)
    if verify_counts and (getattr(args,'profile',False) or getattr(args,'batch',False) or selected is None or build['kind']!='xmb-delivery'):
        raise ValueError('Counter verification requires a selected original leaf on the delivery interpreter')
    out.mkdir(parents=True)
    shutil.copyfile(Path(__file__),out/'observer.py')
    for source,relative,expected in copies:
        target = out / relative
        target.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(source,target); checked(target,expected)
    config_text=CONFIG.replace('[Graphics]\n','[Graphics]\nInternalResolution=1\nMultiSampleLevel=0\nAnisotropyLevel=0\n') if ge else CONFIG
    config = out / 'fixture.ini'; config.write_text(config_text,encoding='utf-8',newline='\n')
    from xmb_input_metadata import prepare as prepare_metadata
    metadata=prepare_metadata(out,copies,pin(args.foundation_receipt),getattr(args,'metadata_from',None),getattr(args,'metadata_input',None))
    env = os.environ.copy()
    for key,name in [('TEMP','tmp'),('TMP','tmp'),('APPDATA','appdata'),('LOCALAPPDATA','localappdata'),('HOME','home'),('USERPROFILE','home')]:
        (out/name).mkdir(exist_ok=True); env[key]=str(out/name)
    if ge:
        (out/'cache').mkdir(exist_ok=True)
        env.update(SDL_AUDIODRIVER='dummy',XDG_CACHE_HOME=str(out/'cache'))
    with socket.socket() as server:
        server.bind(('127.0.0.1',0)); port=server.getsockname()[1]
    command=[str(exe),'--vsh','--cpu=interpreter','--graphics='+graphics,
             '--nand='+str(out/'nand'),'--memstick='+str(out/'memstick'),
             '--appendconfig='+str(config),'--debugger='+str(port),
             '--timeout-wall=100','--timeout-emulated=24','--press='+PRESSES]
    if getattr(args,'profile',False) or ge:
        from xmb_foundation import SHOTS
        if args.route=='idle':command.remove('--press='+PRESSES)
        command.append('--screenshot-at='+','.join(f'{t}:{n}' for t,n in SHOTS.items()))
    record={'schema':'psprecomp.xmb-leaf-observation.v1','build':pin(args.build_receipt),
            'foundation':pin(args.foundation_receipt),'observer':pin(out/'observer.py'),
            'wheel':pin(wheel),'command':command,'messages':[], 'calls':[],
            'writes_or_register_overrides':False,'audio_output_muted':True,
            'controlled_inspection_stop':True,'games_or_hardware_used':False}
    if metadata:
        record['filesystem_input_metadata']=metadata
        helper=Path(__file__).with_name('xmb_input_metadata.py');shutil.copyfile(helper,out/'xmb_input_metadata.py')
        record['filesystem_metadata_producer']=pin(out/'xmb_input_metadata.py')
    if args.target_receipt:
        record['selected_from']=pin(args.target_receipt)
        record['unconfirmed_candidate_index']=args.candidate_index
    with (out/'stdout').open('wb') as so,(out/'stderr').open('wb') as se:
        started=time.monotonic()
        child=subprocess.Popen(command,cwd=out,env=env,stdout=so,stderr=se,
                               creationflags=subprocess.CREATE_NO_WINDOW|(subprocess.NORMAL_PRIORITY_CLASS if getattr(args,'profile',False) or ge else subprocess.BELOW_NORMAL_PRIORITY_CLASS))
        affinity=ctypes.windll.kernel32.SetProcessAffinityMask
        affinity.argtypes=[ctypes.c_void_p,ctypes.c_size_t]
        ws=None
        try:
            if not affinity(int(child._handle),15): raise ctypes.WinError()
            deadline=time.monotonic()+10
            while time.monotonic()<deadline:
                try:
                    ws=websocket.create_connection('ws://127.0.0.1:'+str(port)+'/debugger',
                        subprotocols=['debugger.ppsspp.org'],timeout=2);break
                except OSError:
                    if child.poll() is not None: raise RuntimeError('Child exited before debugger connection')
                    time.sleep(.1)
            if ws is None: raise TimeoutError('Debugger connection')
            ticket=0
            def receive():
                value=json.loads(ws.recv())
                if value.get('event')=='native.xmb.ge.read':
                    record['messages'].append({k:v for k,v in value.items() if k not in ('events','commandState')})
                elif value.get('event','').startswith(('memory.read','gpu.buffer.','native.xmb.ge.framebuffer')) and ge:
                    record['messages'].append({k:v for k,v in value.items() if k not in ('base64','uri')})
                elif getattr(args,'capture_ram',False) and value.get('event')=='memory.read' and len(value.get('base64',''))>0x2000000:
                    record['messages'].append({k:v for k,v in value.items() if k!='base64'})
                else:
                    record['messages'].append({k:v for k,v in value.items() if k not in ('pcs','indirectEdges','services')} if value.get('event')=='native.xmb.profile.read' else value)
                return value
            def request(event,**values):
                nonlocal ticket
                ticket+=1; ws.send(json.dumps(dict(event=event,ticket=ticket,**values)))
                deadline=time.monotonic()+15
                while time.monotonic()<deadline:
                    value=receive()
                    if value.get('ticket')==ticket:
                        if value['event']=='error': raise RuntimeError(str(value))
                        return value
                raise TimeoutError(event)
            def stopped():
                deadline=time.monotonic()+55
                while time.monotonic()<deadline:
                    try: value=receive()
                    except websocket.WebSocketTimeoutException: continue
                    if value.get('event')=='error': raise RuntimeError(str(value))
                    if value.get('event')=='cpu.stepping':
                        status=request('cpu.status')
                        if not status['stepping']: raise ValueError('Stale stop event')
                        return status
                raise TimeoutError('CPU stop')
            record['version']=request('version',name='PSPRecomp leaf observation',version='1')
            if getattr(args,'service_history',False):
                record['service_configuration']=request('native.xmb.services.configure',enabled=True,
                    exclude=','.join(f'{n:08x}' for n in excluded))
            request('client.config.set',acknowledgeDeferred=True)
            if getattr(args,'aot_state',False):
                initial=request('cpu.status')
                overlay=json.loads(Path(build['overlay']['path']).read_bytes())
                baseline=json.loads(Path(overlay['profile']['path']).read_bytes())['initial_status']
                if not initial['stepping'] or any(initial[k]!=baseline[k] for k in ['pc','ticks','us','clockHz']):
                    raise ValueError('RTC input requires the unchanged first paused firmware entry')
                counters=request('native.xmb.profile.read')
                if counters['instructions'] or counters['nativeInstructions']:raise ValueError('RTC input cannot change after CPU execution')
                before=request('replay.time.get')
                if rtc_input is not None:request('replay.time.set',value=rtc_input)
                effective=request('replay.time.get')
                if rtc_input is not None and effective['value']!=rtc_input:raise ValueError('RTC provider did not retain paired input')
                record['rtc_input']={'before':before,'effective':effective,'reference':pin(rtc_reference) if rtc_reference else None,
                    'selection_boundary':initial,'kind':'external wall-clock input via existing replay API; no RAM/register/scheduler overrides'}
            if verify_counts:request('native.xmb.profile.start')
            if aot_calls:
                from xmb_aot_observe import observe_aot
                observe_aot(record,request,stopped,args)
            elif ge:
                from xmb_ge_observe import observe_ge
                observe_ge(record,request,stopped,args)
            elif getattr(args,'profile',False):
                from xmb_route_profile import observe_profile
                observe_profile(record,request,stopped,args)
            elif getattr(args,'batch',False):
                from xmb_batch_observe import observe_batch
                observe_batch(record,request,stopped,args,selected)
            else:
                if selected:
                    module,target=selected['module'],selected['target']
                    candidates=[target]
                else:
                    request('cpu.runUntilTime',us=12000000)
                    status=stopped()
                    if status['us']<12000000: raise ValueError('Early time observation')
                    module=next(m for m in request('hle.module.list')['modules'] if m['name']==args.module)
                    functions=request('hle.func.list')['functions']
                    memory=base64.b64decode(request('memory.read',address=module['address'],size=module['size'])['base64'])
                    candidates=[]
                    from xmb_native_leaf import translation
                    for f in functions:
                        if not module['address']<=f['address']<module['address']+module['size'] or not 8<=f['size']<=32:continue
                        offset=f['address']-module['address']
                        words=list(struct.unpack('<'+'I'*(f['size']//4),memory[offset:offset+f['size']]))
                        returns=[i for i,w in enumerate(words[:-1]) if w==0x03e00008]
                        if not returns:continue
                        words=words[:returns[0]+2]
                        if not any(w>>26 in (35,43) for w in words):continue
                        try: translation(words,False)
                        except ValueError:continue
                        candidates.append(dict(f,offset=offset,words=words))
                    record['candidates']=candidates
                    if not candidates: raise ValueError('No supported common-util scalar leaf candidates')
                record['module']=module
                for f in candidates:request('cpu.breakpoint.add',address=f['address'])
                request('cpu.resume')
                entry=stopped()
                target=next(f for f in candidates if f['address']==entry['pc'])
                record['target']=target
                for f in candidates:request('cpu.breakpoint.remove',address=f['address'])
                request('cpu.breakpoint.add',address=target['address'])
                for index in range(args.calls if selected else 1):
                    if index:
                        request('cpu.resume');entry=stopped()
                    if entry['pc']!=target['address']: raise ValueError('Stopped outside selected leaf')
                    def snapshot(status, windows):
                        return {'status':status,'regs':request('cpu.getAllRegs'),
                                'threads':request('hle.thread.list'),
                                'code_memory':request('memory.read',address=target['address'],size=4*len(target['words'])),
                                'data_windows':[dict(address=a,size=16,**request('memory.read',address=a,size=16)) for a in windows]}
                    # Plan ordinary-RAM observation windows from the actual entry
                    # registers and original words. This never writes emulated RAM.
                    regs=request('cpu.getAllRegs')['categories'][0]['uintValues'][:32]
                    windows=set(); pending={}
                    for word in target['words']:
                        op,rs,rt,rd=word>>26,(word>>21)&31,(word>>16)&31,(word>>11)&31
                        imm=word&65535; simm=imm if imm<32768 else imm-65536
                        if word==0 or word==0x03e00008:continue
                        if op==15:regs[rt]=imm<<16
                        elif op==9:regs[rt]=(regs[rs]+simm)&0xffffffff
                        elif op==0 and (word&63) in (33,37):
                            regs[rd]=((regs[rs]+regs[rt]) if (word&63)==33 else regs[rs]|regs[rt])&0xffffffff
                        elif op in (35,43):
                            address=(regs[rs]+simm)&0xffffffff
                            if address<0x08000000 or address>0x09fffffc or address&3:raise ValueError('Observation outside supported ordinary RAM')
                            windows.add(address&~15)
                            if op==43:pending[address]=regs[rt]
                            else:regs[rt]=pending[address] if address in pending else request('memory.read_u32',address=address)['uintValue']
                        else:raise ValueError('Unsupported observation instruction')
                        regs[0]=0
                    windows=sorted(windows)
                    before=snapshot(entry,windows)
                    gpr=before['regs']['categories'][0]
                    ra=gpr['uintValues'][gpr['registerNames'].index('ra')]
                    display=request('memory.disasm',address=target['address'],count=1)
                    if verify_counts:counts_before=request('native.xmb.profile.read')
                    request('cpu.runUntil',address=ra)
                    returned=stopped()
                    if returned['pc']!=ra: raise ValueError('Did not return to the actual caller')
                    record['calls'].append({'before':before,'after':snapshot(returned,windows),'entry_display':display})
                    if verify_counts:
                        counts_after=request('native.xmb.profile.read')
                        left=dict(counts_before['pcs']);right=dict(counts_after['pcs'])
                        observed={pc:n-left.get(pc,0) for pc,n in right.items() if n!=left.get(pc,0)}
                        expected={target['address']+4*i:1 for i in range(len(target['words']))}
                        if observed!=expected or counts_after['instructions']-counts_before['instructions']!=len(target['words']):
                            raise ValueError('Counters differ from the actual original leaf instruction sequence')
                        record['calls'][-1]['profile_counter_witness']={'pcs':sorted(observed.items()),'instructions':len(target['words'])}
            if getattr(args,'service_history',False):
                record['service_tail']=request('native.xmb.services.read',count=256,after=0)
                if not record['service_tail']['enabled'] or not record['service_tail']['rows']:
                    raise ValueError('No actual host dispatch history captured')
            record['status']='captured'
        except Exception as exc:
            record.update(status='failed',error=repr(exc))
        finally:
            if ws is not None:ws.close()
            if child.poll() is None:child.terminate()
            try:
                record['exit_code']=child.wait(timeout=20)
            except subprocess.TimeoutExpired:
                record.update(status='failed',error='Owned child did not finish termination within 20s',child_pid=child.pid)
                record['exit_code']=None
            record.update(wall_seconds=time.monotonic()-started,process_cpu=cpu_times(child))
    for source,_,expected in copies:checked(source,expected)
    record.update(stdout=pin(out/'stdout'),stderr=pin(out/'stderr'))
    write(out/'receipt.json',record)
    return record


def main() -> int:
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['foundation-receipt','build-receipt','websocket-wheel','output']:
        p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--target-receipt',type=Path)
    p.add_argument('--batch',action='store_true',help='Capture a route-wide batch instead of one leaf')
    p.add_argument('--profile',action='store_true',help='Collect a full XMB route with host-only execution counters')
    p.add_argument('--profile-control',action='store_true',help='Run the same observation with counters disabled')
    p.add_argument('--service-history',action='store_true',help='Record bounded host dispatch boundaries during this correctness capture')
    p.add_argument('--service-exclude-nid',type=lambda s:int(s,0),action='append',default=[])
    p.add_argument('--ge-profile',action='store_true',help='Observe GE costs, ordering and resource snapshots')
    p.add_argument('--ge-control',action='store_true',help='Keep GE observation counters disabled')
    p.add_argument('--graphics',choices=['software','d3d11'],default='software')
    p.add_argument('--aot-calls',action='store_true',help='Observe actual original/AOT callers with memory witnesses')
    p.add_argument('--aot-selection',type=Path)
    p.add_argument('--aot-only',type=lambda x:int(x,0),help='Observe one selected function for a fault comparison')
    p.add_argument('--aot-state',action='store_true',help='Read complete CPU controls and RAM page hashes at route boundaries')
    p.add_argument('--capture-modules',action='store_true',help='Capture each reached module once for a later static batch')
    p.add_argument('--capture-ram',action='store_true',help='Retain bounded RAM snapshots at startup and utility checkpoints')
    p.add_argument('--rtc-reference',type=Path,help='Use a recorded original route wall-clock input before firmware starts')
    metadata=p.add_mutually_exclusive_group()
    metadata.add_argument('--metadata-from',type=Path,help='Record private input timestamps from an existing route fixture')
    metadata.add_argument('--metadata-input',type=Path,help='Reuse a frozen private filesystem metadata input')
    p.add_argument('--route',choices=['navigate','idle'],default='navigate')
    p.add_argument('--verify-profile-counts',action='store_true',help='Check real original leaf counts against its known instruction sequence')
    p.add_argument('--max-functions',type=int,choices=range(2,65),default=32)
    p.add_argument('--stop-after',type=int,choices=range(1,65),help='Explicit fault-observation prefix')
    p.add_argument('--candidate-index',type=int,
                   help='Try a previously enumerated, unobserved candidate from startup')
    p.add_argument('--calls',type=int,choices=range(1,9),default=4)
    p.add_argument('--module',choices=['sceVshCommonUtil_Module','scePaf_Module'],default='scePaf_Module')
    args=p.parse_args()
    try:
        r=run(args)
        print(json.dumps({'status':r['status'],'calls':len(r['calls']),'batch_functions':len(r.get('targets',[])),
                          'target':{k:v for k,v in r.get('target',{}).items() if k!='words'},'error':r.get('error')}))
        return 0 if r['status']=='captured' else 1
    except Exception as exc:
        print(type(exc).__name__+': '+str(exc));return 2


if __name__=='__main__':raise SystemExit(main())
