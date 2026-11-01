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

from write_compare import compare,ARG_COUNTS,file_commit_boundary
from xmb_profile_seed import process_live
import shutil


def run(args):
    toolroot=Path(__file__).resolve().parents[1]
    names=['xmb_build.py','xmb_foundation.py','xmb_debug_server.py','xmb_aot.py',
           'xmb_live_overlay.py','xmb_delivery_overlay.py','xmb_native_leaf.py','xmb_batch.py']
    # Freeze before potentially lengthy build validation; later edits must not
    # change the producer snapshot associated with this process's execution.
    producers={n:(toolroot/n).read_bytes() for n in names}
    producers['registry/'+Path(__file__).name]=Path(__file__).read_bytes()
    for name in ('pspllr_entry.py','pspllr_xmb.py','game_overlay.py'):
        producers[name]=(toolroot/name).read_bytes()
    producers['threadman/run_adopted_lwmutex.py']=(toolroot/'threadman/run_adopted_lwmutex.py').read_bytes()
    producers['registry/write_compare.py']=(toolroot/'registry/write_compare.py').read_bytes()
    build=validate_build(args.build_receipt,'headless')
    if build['kind']!='xmb-live' or build['injected_wrong_return'] or build['injected_wrong_store']:
        raise ValueError('Use non-injected actual native XMB build')
    overlay=json.loads(Path(build['overlay']['path']).read_bytes())
    owned=bool(overlay.get('runtime',{}).get('owned_entry'))
    registry_backend=overlay.get('runtime',{}).get('registry_backend','native')
    registry_library=None
    if registry_backend=='original-library':
        from pspllr_registry import LIBRARY_BYTES,LIBRARY_SHA256
        if args.registry_library is None:raise ValueError('Original Registry requires --registry-library')
        registry_library=checked(args.registry_library,LIBRARY_SHA256)
        if registry_library.stat().st_size!=LIBRARY_BYTES:raise ValueError('Registry module length differs')
    elif args.registry_library is not None:raise ValueError('Registry module input requires original-library build')

    if overlay['reference']:
        raise ValueError('Use the working static native selection')
    guest=json.loads(args.guest_receipt.read_text(encoding='utf-8-sig'))
    if guest['schema']!='psprecomp.adopted-registry-guest-build.v1' or guest['exit_code']:
        raise ValueError('Require successful authored guest build')
    checked(Path(guest['producer']['path']),guest['producer']['sha256'])
    for row in guest['sources']+guest['tools']+guest['link_inputs']+guest['lto_intermediates']:
        if row.get('retained') is not False:checked(Path(row['path']),row['sha256'])
    elf=checked(Path(guest['elf']['path']),guest['elf']['sha256'])
    symbols=checked(Path(guest['symbols']['path']),guest['symbols']['sha256'])
    reference=json.loads(args.reference.read_bytes());original=json.loads(args.reference_run.read_bytes())
    expected_imports={int(c['nid'],16) for c in reference['registry_operations']}
    if not expected_imports<=set(ARG_COUNTS):raise ValueError('Unknown reference Registry import')
    addresses,imports=inspect_elf(elf,symbols,{'sceReg':expected_imports})
    marker=re.findall(r'^([0-9a-fA-F]+)\s+[a-zA-Z]\s+contract_call_finished$',symbols.read_text(encoding='utf-8-sig'),re.M)
    if len(marker)!=1:raise ValueError('Require natural per-call observation marker')
    addresses['contract_call_finished']=int(marker[0],16)
    if original.get('reference_status')!='complete' or not original.get('backend_verified'):
        raise ValueError('Require verified original file-backend context')
    checked(Path(original['reference']['path']),original['reference']['sha256'])
    if original['reference']['sha256']!=pin(args.reference)['sha256'] or guest['reference']['sha256']!=pin(args.reference)['sha256']:
        raise ValueError('Original context/guest reference differs')
    commit_boundary=file_commit_boundary(reference)
    input_root=Path(original['flash1_input'])
    if args.from_comparison:
        prior=json.loads(args.from_comparison.read_bytes())
        if (prior['schema']!='psprecomp.adopted-registry-comparison.v1' or prior['status'] not in ('matched','mismatched') or
            prior['build']!=pin(args.build_receipt) or not prior['muted'] or not prior['headless'] or process_live(prior['native_pid'])):
            raise ValueError('Require terminal private same-build comparison')
        input_root=args.from_comparison.resolve().parent/'nand/flash1'
        for row in prior['files_after']:checked(input_root/row['relative'],row['file']['sha256'])
    if args.output.exists():raise ValueError('Use fresh output')
    out=args.output.resolve()
    protected=[elf.parent,Path(build['source_root']),Path(build['executable']['path']).parent,args.reference.resolve().parent,input_root.resolve()]
    if any(out==p or p in out.parents or out in p.parents for p in protected):raise ValueError('Output overlaps retained input')
    wheel=checked(args.websocket_wheel,WHEEL_SHA);sys.path.insert(0,str(wheel))
    import websocket
    out.mkdir(parents=True)
    for n,data in producers.items():
        p=out/'tools'/n;p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(data)
    (out/'nand/flash0').mkdir(parents=True)
    if registry_library is not None:
        target=out/'nand/flash0/kd/registry.prx';target.parent.mkdir(parents=True)
        shutil.copyfile(registry_library,target);checked(target,LIBRARY_SHA256)

    files_before=[]
    for relative in ('registry/system.ireg','registry/system.dreg'):
        source=input_root/relative;source_pin=pin(source)
        target=out/'nand/flash1'/relative;target.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(source,target);checked(target,source_pin['sha256'])
        saved=out/'inputs/flash1'/relative;saved.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(target,saved)
        files_before.append({'relative':relative,'source':source_pin,'file':pin(saved)})
    env=os.environ.copy()
    for key,name in [('TEMP','tmp'),('TMP','tmp'),('APPDATA','appdata'),('LOCALAPPDATA','localappdata'),('HOME','home'),('USERPROFILE','home')]:
        (out/name).mkdir(exist_ok=True);env[key]=str(out/name)
    config=out/'fixture.ini'
    config.write_text('[CPU]\nFunctionReplacements=False\n[Graphics]\nVertexDecJit=False\n'
        '[Sound]\nEnable=True\nGameVolume=0\n[SystemParam]\nPSPModel=0\nPSPFirmwareVersion=661\n',encoding='utf-8')
    with socket.socket() as probe:probe.bind(('127.0.0.1',0));port=probe.getsockname()[1]
    command=[build['executable']['path'],'--cpu=interpreter','--graphics=software','--debugger='+str(port),
             '--appendconfig='+str(config),'--memstick='+str(out/'memstick'),'--nand='+str(out/'nand'),
             '--timeout-wall=30','--timeout-emulated=300',str(elf)]
    if owned:
        from pspllr_entry import session_command
        command=session_command(build['executable']['path'],out,
            boot_target='image',image=str(elf),config=str(config),nand=str(out/'nand'),
            memstick=str(out/'memstick'),graphics=overlay['native_frame_backend'],
            debugger_port=port,wall_seconds=30,guest_seconds=300)
        if 'registry_backend' in overlay.get('runtime',{}):
            session=Path(command[-1]);data=json.loads(session.read_bytes())
            data['registry_backend']=registry_backend;write(session,data)
    record={'schema':'psprecomp.adopted-registry-comparison.v1','status':'started','build':pin(args.build_receipt),
        'guest':pin(args.guest_receipt),'reference':pin(args.reference),'reference_run':pin(args.reference_run),'files_before':files_before,
        'from_comparison':pin(args.from_comparison) if args.from_comparison else None,
        'producers':[pin(out/'tools'/n) for n in producers],
        'command':command,'addresses':addresses,'imports':imports,'muted':True,'headless':True,
        'guest_memory_or_register_seeds':False,'game_hardware_or_owner_profile_used':False,
        'guest_payload_fault':guest.get('guest_payload_fault',False),
        'original_file_commit_after_call':commit_boundary,
        'scope':'Actual adopted Registry integer write/flush/read/file reload, caller windows and ABI; elapsed time/concurrency unqualified'}
    core=None;backend=None;events=Ring(64);started=time.perf_counter()
    try:
        with (out/'stdout').open('wb') as stdout,(out/'stderr').open('wb') as stderr:
            core=subprocess.Popen(command,cwd=out,env=env,stdout=stdout,stderr=stderr,creationflags=subprocess.CREATE_NO_WINDOW)
            affinity=ctypes.windll.kernel32.SetProcessAffinityMask;affinity.argtypes=[ctypes.c_void_p,ctypes.c_size_t]
            if not affinity(int(core._handle),15):raise ctypes.WinError()
            record['native_pid']=core.pid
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
                        record['cpu_policy'].get('owner')!='PSPLLR' or
                        record['cpu_policy'].get('cpuPolicy')!='aot-with-residual'):
                    raise ValueError('Owned Registry caller entered wrong domain/policy')
                if 'registry_backend' in overlay.get('runtime',{}) and entry.get('registryBackend')!=registry_backend:
                    raise ValueError('Registry report differs from fixed build selection')
                record['entry_at_guest_start']=entry

            proof_pc=None
            if registry_library is not None:
                modules=backend.request('hle.module.list')
                candidates=[m for m in modules['modules'] if m['name']=='sceRegistry_Service' and m['isActive']]
                if len(candidates)!=1:raise ValueError('Require one actual original Registry module')
                module=candidates[0];expected={int(e['nid'],16):int(e['address'],16)-0x08000000 for e in reference['original_exports']}
                bindings=[];bases=set()
                for imp in imports:
                    if imp['library']!='sceReg':continue
                    data=base64.b64decode(backend.request('memory.read',address=imp['stubs'],size=len(imp['nids'])*8)['base64'],validate=True)
                    for i,nid in enumerate(imp['nids']):
                        word,delay=struct.unpack_from('<II',data,i*8);stub=imp['stubs']+i*8
                        if word>>26!=2 or delay!=0:raise ValueError('Registry import still uses native/unknown dispatch')
                        target=((stub+4)&0xf0000000)|((word&0x03ffffff)<<2)
                        physical=target&0x1fffffff;start=module['address']&0x1fffffff
                        if not start<=physical<start+module['size']:raise ValueError('Registry import target outside original module')
                        if nid not in expected:raise ValueError('Registry import has no original export witness')
                        bases.add(physical-expected[nid]);bindings.append(dict(nid=nid,stub=stub,target=target))
                        if nid==0x92e41280:proof_pc=target+4
                if len(bases)!=1 or proof_pc is None:raise ValueError('Original Registry binding/base is inconsistent')
                record['original_registry_module']=module;record['original_registry_bindings']=bindings
                backend.request('cpu.breakpoint.add',address=proof_pc)
                backend.request('native.xmb.services.configure',enabled=True)
            record['initial_profile']=backend.request('native.xmb.profile.read')
            if record['initial_profile']['enabled']:raise ValueError('Do not profile instructions in this contract run')
            backend.request('cpu.breakpoint.add',address=addresses['contract_finished'])
            backend.request('cpu.breakpoint.add',address=addresses['contract_call_finished'])
            record['phase_files']=[]
            backend.ws.send(json.dumps({'event':'cpu.resume'}))
            deadline=time.perf_counter()+15
            while True:
                status=backend.request('cpu.status')
                if proof_pc is not None and status['stepping'] and status['pc']==proof_pc:
                    record['original_registry_body_execution']=status
                    record['original_registry_start_services']=backend.request('native.xmb.services.read',after=0,count=256)
                    record['original_registry_body_registers']=backend.request('cpu.getAllRegs')
                    record['original_registry_data']=backend.request('memory.read',address=next(iter(bases))+0x7000,size=128)
                    backend.request('cpu.breakpoint.remove',address=proof_pc);proof_pc=None
                    backend.ws.send(json.dumps({'event':'cpu.resume'}));continue

                if status['stepping'] and status['pc']==addresses['contract_finished']:break
                if status['stepping'] and status['pc']==addresses['contract_call_finished']:
                    head=base64.b64decode(backend.request('memory.read',address=addresses['contract_report'],size=32)['base64'],validate=True)
                    count=struct.unpack_from('<I',head,12)[0]
                    if count!=len(record['phase_files'])+1:raise ValueError('Repeated/missing caller completion boundary')
                    files=[]
                    for relative in ('registry/system.ireg','registry/system.dreg'):
                        saved=out/'phases'/str(count)/relative;saved.parent.mkdir(parents=True,exist_ok=True)
                        shutil.copyfile(out/'nand/flash1'/relative,saved);files.append({'relative':relative,'file':pin(saved)})
                    record['phase_files'].append({'after_call':count,'files':files})
                    backend.ws.send(json.dumps({'event':'cpu.resume'}));deadline=time.perf_counter()+15
                if core.poll() is not None or time.perf_counter()>deadline:raise ValueError('Guest completion marker not reached')
                time.sleep(.01)
            record['completion_status']=status
            if registry_library is not None:
                # after=0 intentionally returns a bounded recent tail. The
                # separate first-export snapshot records startup dependencies.
                record['original_registry_services_tail']=backend.request('native.xmb.services.read',after=0,count=256)
                backend.request('native.xmb.services.configure',enabled=False)
            if registry_library is not None and not record.get('original_registry_body_execution'):raise ValueError('Original Registry export body was not observed executing')
            raw=base64.b64decode(backend.request('memory.read',address=addresses['contract_report'],size=10064)['base64'],validate=True)
            (out/'report.bin').write_bytes(raw);header=list(struct.unpack_from('<8I',raw))
            record['header']=header;record['report']=pin(out/'report.bin')
            if header[:3]!=[0x52474558,1,1] or header[5]!=10064 or header[4] or header[3] not in (9,14):
                raise ValueError('Authored Registry caller rejected/incomplete: '+str(header))
            rows=[]
            for i in range(header[3]):
                at=64+i*712;w=struct.unpack_from('<14I',raw,at)
                rows.append(dict(nid=w[0],result=w[1],abi=w[2],caller=w[3],before_us=w[4]+(w[5]<<32),
                    after_us=w[6]+(w[7]<<32),args=list(w[8:13]),offset=w[13],
                    before=raw[at+56:at+384].hex(),after=raw[at+384:at+712].hex()))
            guards=list(struct.unpack_from('<8I',raw,32))+list(struct.unpack_from('<8I',raw,10032))
            record.update(rows=rows,guards=guards)
            record['threads']=backend.request('hle.thread.list');record['modules']=backend.request('hle.module.list')
            if args.state_roundtrip:
                # The authored SDK caller is not a VSH session. Exercise the
                # existing supported save/load path at its finished idle loop,
                # never bypass the core's deliberate VSH mount-safety refusal.
                state=out/'current-build.ppst'
                backend.ws.send(json.dumps({'event':'cpu.resume'}))
                record['current_build_state_roundtrip']={
                    'scope':'Completed SDK caller idle loop; current build, no persistent-file rollback',
                    'save':backend.request('game.state.save',path=str(state),wait=True),
                    'file':pin(state),
                    'load':backend.request('game.state.load',path=str(state),wait=True)}
                restored=base64.b64decode(backend.request('memory.read',address=addresses['contract_report'],size=10064)['base64'],validate=True)
                if restored!=raw:raise ValueError('Current-build load changed completed caller observations')
                record['current_build_state_roundtrip']['caller_report_unchanged']=True
            record['differences']=compare(reference,rows,header[6],guards)
            record['files_after']=[]
            before={r['path'].replace('\\','/'):r['sha256'] for r in original['flash1_files']}
            after={r['path'].replace('\\','/'):r['sha256'] for r in original['flash1_after']}
            expected_count=len(reference['registry_operations'])
            if len(record['phase_files'])!=expected_count:raise ValueError('Missing per-call file observations')
            for phase in record['phase_files']:
                # The original witnesses contain exactly one DREG block write,
                # inside FlushCategory. Other exercised calls do not write it.
                flushed=commit_boundary is not None and phase['after_call']>=commit_boundary
                expected=after if flushed else before
                for row in phase['files']:
                    got=row['file']['sha256'];relative=row['relative']
                    if got!=expected[relative]:record['differences'].append(dict(case=relative,field='file_after_call_'+str(phase['after_call']),expected=expected[relative],observed=got))
            for row in files_before:
                relative=row['relative'];observed=pin(out/'nand/flash1'/relative)
                record['files_after'].append({'relative':relative,'file':observed})
                for phase,expected,got in [('starting_file',before[relative],row['file']['sha256']),('saved_file',after[relative],observed['sha256'])]:
                    if expected!=got:record['differences'].append(dict(case=relative,field=phase,expected=expected,observed=got))
            record['fault_controls']=[]
            if not record['differences']:
                for kind in ('return','memory','ABI'):
                    mutated=copy.deepcopy(rows)
                    if kind=='return':mutated[0]['result']^=1
                    elif kind=='ABI':mutated[2]['abi']^=1
                    else:mutated[2]['after']='01'+mutated[2]['after'][2:]
                    diff=compare(reference,mutated,header[6],guards)
                    if not diff:raise ValueError('Missed injected report '+kind)
                    record['fault_controls'].append({'kind':kind,'injection':'report only, not faulty HLE build','differences':diff})
            record['status']='matched' if not record['differences'] else 'mismatched'
    except Exception as exc:record.update(status='failed',error=repr(exc))
    finally:
        if backend:backend.close()
        if core:
            if record['status']=='failed' and core.poll() is None:
                # A required-module failure can close the debugger before the
                # host returns its own error. Preserve that natural exit rather
                # than immediately replacing it with harness termination.
                try:core.wait(timeout=3)
                except subprocess.TimeoutExpired:pass
            if core.poll() is None:core.terminate()
            core.wait(timeout=10);record['process_cpu']=cpu_times(core);record['exit_code']=core.returncode
            if owned and (out/'entry-report.json').exists():
                # Natural caller completion is observed above. The harness then
                # terminates its own idle fixture; this is no completed host exit.
                record['entry_report']=pin(out/'entry-report.json')
                record['entry_at_harness_stop']=json.loads((out/'entry-report.json').read_bytes())
        record['events']=events.read();record['wall_seconds']=time.perf_counter()-started
        record['raw_outputs']=[pin(out/n) for n in ('stdout','stderr') if (out/n).exists()]
        write(out/'receipt.json',record)
    print(json.dumps({'status':record['status'],'error':record.get('error'),'differences':[{'case':d['case'],'field':d['field']} for d in record.get('differences',[])],'receipt':str(out/'receipt.json')}))
    return 0 if record['status']=='matched' else 2


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['build-receipt','guest-receipt','reference','reference-run','websocket-wheel','output']:p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--registry-library',type=Path,help='Exact owned Registry ELF for an original-library build')
    p.add_argument('--from-comparison',type=Path)
    p.add_argument('--state-roundtrip',action='store_true',help='Check current-build SDK-caller save/load after natural completion; VSH save/load is not enabled')
    raise SystemExit(run(p.parse_args()))
