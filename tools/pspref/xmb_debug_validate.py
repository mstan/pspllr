#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the real TCP CLI against a fresh, muted static-native XMB.

This is a bounded transport/navigation capture, not an original-cadence
performance pass or an independent LLE/HLE contract qualification.
"""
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
from xmb_debug_client import Client
from xmb_debug_server import WebSocketBackend, Ring, WHEEL_SHA
from xmb_foundation import checked, pin, write, cpu_times
from xmb_profile_seed import freeze_seed


def wait_until(predicate, seconds=30):
    deadline=time.monotonic()+seconds
    while True:
        result=predicate()
        if result:return result
        if time.monotonic()>deadline:raise TimeoutError('Bounded validation observation expired')
        time.sleep(0.05)


def process_resources(child):
    class Memory(ctypes.Structure):
        _fields_=[('cb',ctypes.c_ulong),('faults',ctypes.c_ulong),
                  *[(n,ctypes.c_size_t) for n in ('peak_working_set','working_set','peak_paged','paged',
                    'peak_nonpaged','nonpaged','pagefile','peak_pagefile','private_bytes')]]
    value=Memory();value.cb=ctypes.sizeof(value)
    get=ctypes.windll.psapi.GetProcessMemoryInfo
    get.argtypes=[ctypes.c_void_p,ctypes.POINTER(Memory),ctypes.c_ulong]
    if not get(int(child._handle),ctypes.byref(value),value.cb):raise ctypes.WinError()
    handles=ctypes.c_ulong()
    get=ctypes.windll.kernel32.GetProcessHandleCount
    get.argtypes=[ctypes.c_void_p,ctypes.POINTER(ctypes.c_ulong)]
    if not get(int(child._handle),ctypes.byref(handles)):raise ctypes.WinError()
    return dict(cpu=cpu_times(child),working_set=value.working_set,private_bytes=value.private_bytes,
                handles=handles.value)


def supervise_session(args,out,record,core,server,client,ready):
    """A bounded isolated fixture; another local client may drive its menu."""
    seconds=args.session_seconds
    record.update(schema='psprecomp.xmb-debug-session.v1',session_limit_seconds=seconds,
                  resource_samples=[],status='running',controlled_session_stop=False)
    start=time.perf_counter();last_progress=start;last_us=None
    baseline=None
    record['resource_growth_limits']={'private_bytes':64*1024*1024,'handles':32,
        'baseline':'first sample at or after 60 seconds; a bounded leak alarm, not a proof of no leak'}
    write(out/'session-ready.json',dict(schema='psprecomp.xmb-debug-session-ready.v1',
        native_pid=core.pid,server_pid=server.pid,tcp_port=ready['port'],build=record['build'],
        configured_model=args.psp_model,
        profile_root=str(out),stop_request=str(out/'stop-request.json'),muted=True,
        headless=record['headless'],unattended_window=record['unattended_window']))
    driver=None
    if args.menu_actions:
        command=[sys.executable,'-X','utf8','-B',str(out/'tools/xmb_menu_driver.py'),
            '--session',str(out/'session-ready.json'),'--actions',str(out/'menu-actions.json'),
            '--output',str(out.parent/(out.name+'-menu')),'--wall-limit',str(seconds-10)]
        record['menu_command']=command
        # The supervisor continues sampling while this one client drives the
        # same isolated native core. It does not start a competing emulator.
        driver_stream=(out/'menu-console').open('wb')
        driver=subprocess.Popen(command,cwd=Path.cwd(),stdout=driver_stream,stderr=driver_stream,
                                creationflags=subprocess.CREATE_NO_WINDOW)
        record['menu_pid']=driver.pid
    try:
        _supervise_session_loop(args,out,record,core,server,client,start,last_progress,last_us,baseline,driver)
    finally:
        if driver is not None:
            if driver.poll() is None:driver.terminate()
            record['menu_exit_code']=driver.wait(timeout=15);driver_stream.close()
            record['menu_console']=pin(out/'menu-console')
            path=out.parent/(out.name+'-menu/receipt.json')
            if path.exists():record['menu_receipt']=pin(path)
    record['session_wall_seconds']=time.perf_counter()-start
    record['final_status']=client.call('status');record['threads']=client.call('threads');record['modules']=client.call('modules')
    record['live_frames']=client.call('live_frames',count=256);record['history']=client.call('history',count=256)
    record['events']=client.call('events',count=256)
    record['services']=client.call('services',count=256)
    if record['final_status']['input_lease'] is not None:raise ValueError('Session stop requested with held input')
    client.call('server.stop')
    if server.wait(timeout=15)!=0:raise ValueError('Session TCP server did not close cleanly')
    record['server_receipt']=pin(out/'server/receipt.json');record['status']='captured'


def _supervise_session_loop(args,out,record,core,server,client,start,last_progress,last_us,baseline,driver):
    seconds=args.session_seconds
    while time.perf_counter()-start<seconds:
        if core.poll() is not None:raise ValueError('Native process ended during menu session')
        if server.poll() is not None:raise ValueError('TCP server ended during menu session')
        status=client.call('status');latest=status['latest'];now=time.perf_counter()
        sample={'elapsed_seconds':now-start,'host_ns':time.perf_counter_ns(),
                'health':status,'resources':process_resources(core)}
        record['resource_samples'].append(sample)
        # At most 1,800 rows: sampled host resources, never per-instruction logs.
        write(out/'session-status.json',dict(schema=record['schema'],status='running',
            elapsed_seconds=sample['elapsed_seconds'],latest=sample))
        if status['input_fault']:raise ValueError('Input completion became uncertain during menu session')
        if latest is None or status['sample_age_ms']>5000:raise ValueError('Native debugger observation stopped')
        cpu=latest['status']
        if cpu['stepping'] or cpu['paused']:raise ValueError('Unexpected native CPU stop during menu session')
        if cpu['us']!=last_us:last_progress=now;last_us=cpu['us']
        if now-last_progress>15:raise ValueError('No guest-time progress for 15 host seconds')
        if baseline is None and now-start>=60:baseline=sample['resources']
        if baseline is not None:
            for field in ('private_bytes','handles'):
                if sample['resources'][field]-baseline[field]>record['resource_growth_limits'][field]:
                    raise ValueError('Session resource growth alarm: '+field)
        if (out/'stop-request.json').exists():
            record['stop_request']=pin(out/'stop-request.json');record['controlled_session_stop']=True;break
        if driver is not None and driver.poll() is not None:
            if driver.returncode:raise ValueError('Menu driver rejected the route; inspect its retained receipt')
            record['controlled_session_stop']=True;record['stop_reason']='bounded menu actions completed';break
        time.sleep(1)
    else:
        if driver is not None:raise TimeoutError('Menu driver exceeded supervised session wall limit')
        record['controlled_session_stop']=True;record['stop_reason']='bounded session wall limit'


def run(args):
    model=getattr(args,'psp_model',0)
    if model not in (0,1):raise ValueError('Only Fat/Slim model profiles are currently admitted')
    excluded=args.service_exclude_nid
    if excluded and not args.service_history:raise ValueError('Service exclusions require explicit recording')
    if len(excluded)>32 or len(set(excluded))!=len(excluded) or any(not 0<=n<=0xffffffff for n in excluded):
        raise ValueError('Use at most 32 distinct unsigned NIDs')
    producer_names=['xmb_debug_server.py','xmb_debug_client.py','xmb_debug_validate.py',
        'xmb_build.py','xmb_foundation.py','xmb_aot.py','xmb_live_overlay.py',
        'xmb_delivery_overlay.py','xmb_native_leaf.py','xmb_batch.py','xmb_profile_seed.py']
    producer_names.extend(('pspllr_entry.py','pspllr_xmb.py','game_overlay.py'))
    if args.menu_actions:
        if not args.session_seconds:raise ValueError('--menu-actions requires --session-seconds')
        # Verify the optional observer before creating a profile or starting a
        # core. The installed benchmark Python need not carry OCR dependencies.
        from xmb_menu_driver import Image, TESSERACT
        if (not hasattr(Image.Image,'get_flattened_data') or not TESSERACT.is_file() or
                not (TESSERACT.parent/'tessdata/eng.traineddata').is_file()):
            raise ValueError('Menu observation requires compatible Pillow and the installed English OCR tools')
        producer_names.append('xmb_menu_driver.py')
        menu_bytes=args.menu_actions.read_bytes()
    producer_bytes={name:Path(__file__).with_name(name).read_bytes() for name in producer_names}
    out=args.output.resolve()
    if out.exists():raise ValueError('Preserve prior evidence; use fresh output')
    frontend=json.loads(args.build_receipt.read_bytes()).get('frontend','headless')
    if frontend not in ('headless','windowed'):raise ValueError('Require headless or owned-window build')
    build=validate_build(args.build_receipt,frontend)
    if build['kind'] not in ('xmb-aot','xmb-live') or build['injected_wrong_return'] or build['injected_wrong_store']:
        raise ValueError('Require final non-fault native build')
    overlay=json.loads(Path(build['overlay']['path']).read_bytes())
    owned=bool(overlay.get('runtime',{}).get('owned_entry'))
    windowed=frontend=='windowed'
    if windowed and (not owned or overlay.get('runtime',{}).get('owned_window')!='pspllr-win32-session-v1'):
        raise ValueError('Window validation requires the owned PSPLLR adapter')
    if owned and args.session_seconds and args.session_seconds>780:
        raise ValueError('Owned sessions require wall limit <=900 seconds including the120-second shutdown allowance')
    if overlay['reference']:raise ValueError('This validation must exercise static native CPU execution')
    if args.service_history and not overlay.get('service_history'):
        raise ValueError('Service recording requires its explicit build capability')
    foundation=json.loads(args.foundation_receipt.read_bytes())
    if not foundation.get('observations_complete'):raise ValueError('Require captured owned-input foundation')
    copies=[]
    for row in foundation['staged_files']:
        relative=Path(row['relative'])
        if relative.is_absolute() or '..' in relative.parts or relative.parts[:2] not in (('nand','flash0'),('nand','flash1')):
            raise ValueError('Invalid owned input destination')
        copies.append((checked(Path(row['source']['path']),row['source']['sha256']),relative,row['source']['sha256']))
    if len(copies)!=409 or len({r for _,r,_ in copies})!=409:raise ValueError('Incomplete owned inputs')
    registry_backend=overlay.get('runtime',{}).get('registry_backend','native')
    registry_library=getattr(args,'registry_library',None)
    if registry_backend=='original-library':
        from pspllr_registry import LIBRARY_BYTES,LIBRARY_SHA256
        if registry_library is None:raise ValueError('Original Registry requires --registry-library')
        registry_library=checked(registry_library,LIBRARY_SHA256)
        if registry_library.stat().st_size!=LIBRARY_BYTES:raise ValueError('Registry module length differs')
        selected=Path('nand/flash0/kd/registry.prx')
        copies=[row for row in copies if row[1]!=selected]
        copies.append((registry_library,selected,LIBRARY_SHA256))
    elif registry_library is not None:raise ValueError('Registry module input requires original-library build')

    controller_backend=overlay.get('runtime',{}).get('controller_backend','native')
    controller_library=getattr(args,'controller_library',None)
    if controller_backend=='original-library':
        from pspllr_controller import LIBRARY_BYTES,LIBRARY_SHA256
        if controller_library is None:raise ValueError('Original controller requires --controller-library')
        controller_library=checked(controller_library,LIBRARY_SHA256)
        if controller_library.stat().st_size!=LIBRARY_BYTES:raise ValueError('Controller module length differs')
        selected=Path('nand/flash0/kd/ctrl.prx')
        copies=[row for row in copies if row[1]!=selected]
        copies.append((controller_library,selected,LIBRARY_SHA256))
    elif controller_library is not None:raise ValueError('Controller module input requires original-library build')

    seed=freeze_seed(args.profile_from_session,pin(args.build_receipt),pin(args.foundation_receipt)) if args.profile_from_session else None
    protected=[Path(build['source_root']),Path(build['executable']['path']).parent,args.foundation_receipt.resolve().parent,
               *[p.parent for p,_,_ in copies],*([Path(seed['root'])] if seed else [])]
    if any(out==p or p in out.parents or out in p.parents for p in protected):raise ValueError('Output overlaps retained inputs/build')
    wheel=checked(args.websocket_wheel,WHEEL_SHA);sys.path.insert(0,str(wheel))
    import websocket
    out.mkdir(parents=True)
    tools=out/'tools';tools.mkdir()
    for name,data in producer_bytes.items():(tools/name).write_bytes(data)
    if args.menu_actions:(out/'menu-actions.json').write_bytes(menu_bytes)
    for source,relative,sha in copies:
        if seed and relative.parts[:2]==('nand','flash1'):continue
        target=out/relative;target.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(source,target);checked(target,sha)
    if seed:
        for relative in seed['directories']:(out/relative).mkdir(parents=True,exist_ok=True)
        for row in seed['files']:
            source=checked(Path(row['source']['path']),row['source']['sha256'])
            target=out/row['relative'];shutil.copyfile(source,target);checked(target,row['source']['sha256'])
    env=os.environ.copy()
    if windowed:env['PSPLLR_UNATTENDED']='1'
    for key,name in [('TEMP','tmp'),('TMP','tmp'),('APPDATA','appdata'),('LOCALAPPDATA','localappdata'),('HOME','home'),('USERPROFILE','home')]:
        (out/name).mkdir(exist_ok=True);env[key]=str(out/name)
    config=out/'fixture.ini'
    config.write_text('[CPU]\nFunctionReplacements=False\n[Graphics]\nVertexDecJit=False\nInternalResolution=1\n'
        '[Sound]\nEnable=True\nGameVolume=0\n[Network]\nEnableWlan=False\n'
        f'[SystemParam]\nPSPModel={model}\nPSPFirmwareVersion=661\n',encoding='utf-8',newline='\n')
    with socket.socket() as probe:
        probe.bind(('127.0.0.1',0));upstream=probe.getsockname()[1]
    session_seconds=getattr(args,'session_seconds',None)
    core_limit=session_seconds+120 if session_seconds else 180
    server_limit=session_seconds+90 if session_seconds else 90
    command=[build['executable']['path'],'--vsh','--cpu=interpreter','--graphics=software',
        '--nand='+str(out/'nand'),'--memstick='+str(out/'memstick'),'--appendconfig='+str(config),
        '--debugger='+str(upstream),'--timeout-wall='+str(core_limit),
        '--timeout-emulated='+str(20000 if session_seconds else 300)]
    if owned:
        from pspllr_entry import session_command
        command=session_command(build['executable']['path'],out,
            boot_target='vsh',image=str(out/'nand/flash0/vsh/module/vshmain.prx'),
            config=str(config),nand=str(out/'nand'),memstick=str(out/'memstick'),
            graphics=overlay['native_frame_backend'],debugger_port=upstream,
            wall_seconds=core_limit,guest_seconds=661 if session_seconds else 300)
        if 'registry_backend' in overlay.get('runtime',{}):
            session=Path(command[-1]);data=json.loads(session.read_bytes())
            data['registry_backend']=registry_backend;write(session,data)
    record={'schema':'psprecomp.xmb-tcp-validation.v1','status':'started','build':pin(args.build_receipt),
        'foundation':pin(args.foundation_receipt),'producer':pin(tools/Path(__file__).name),'command':command,
        'muted':True,'headless':not windowed,'unattended_window':windowed,
        'games_hardware_or_owner_profile_used':False,
        'persistent_profile_seed':seed,
        'configured_model':model,
        'cpu_ram_register_overrides':False,'instruction_profile_enabled':False,
        'service_recording_requested':args.service_history,
        'registry_library_override':pin(registry_library) if registry_library else None,
        'controller_library_override':pin(controller_library) if controller_library else None,
        'python_host_clocks':{name:vars(time.get_clock_info(name)) for name in ('monotonic','perf_counter')},
        'normal_cadence_or_performance_or_lle_qualified':False,'checks':[],'images':[]}
    core=None;server=None;client=None;bootstrap=None
    opened=[];started=time.monotonic()
    try:
        coreout=(out/'core-stdout').open('wb');coreerr=(out/'core-stderr').open('wb');opened.extend([coreout,coreerr])
        core=subprocess.Popen(command,cwd=out,env=env,stdout=coreout,stderr=coreerr,creationflags=subprocess.CREATE_NO_WINDOW)
        affinity=ctypes.windll.kernel32.SetProcessAffinityMask
        affinity.argtypes=[ctypes.c_void_p,ctypes.c_size_t]
        if not affinity(int(core._handle),15):raise ctypes.WinError()
        record['native_pid']=core.pid
        vsh=out/'nand/flash0/vsh/module/vshmain.prx'
        server_command=[sys.executable,'-X','utf8','-B',str(tools/'xmb_debug_server.py'),
            '--build-receipt',str(args.build_receipt.resolve()),'--websocket-wheel',str(wheel),
            '--expected-pid',str(core.pid),'--expected-vsh',str(vsh),'--upstream-port',str(upstream),
            '--port','0','--output',str(out/'server'),'--wall-limit',str(server_limit)]
        sout=(out/'server-stdout').open('wb');serr=(out/'server-stderr').open('wb');opened.extend([sout,serr])
        server=subprocess.Popen(server_command,cwd=Path.cwd(),env=env,stdout=sout,stderr=serr,creationflags=subprocess.CREATE_NO_WINDOW)
        record['server_command']=server_command
        def ready():
            if core.poll() is not None:raise ValueError('Native core ended before gateway became ready')
            if server.poll() is not None:raise ValueError('Gateway ended before readiness')
            path=out/'server/ready.json'
            return json.loads(path.read_bytes()) if path.exists() else None
        ready_record=wait_until(ready,90)
        client=Client(ready_record['port'])
        def observed():
            h=client.call('status')
            return h if h['latest'] is not None else None
        initial=wait_until(observed,10)
        if bool(initial['latest']['status']['stepping'])==windowed:
            raise ValueError('Expected running owned window or unchanged first paused headless boot entry')
        profile=None
        if not windowed:
            profile=client.call('native_profile')
            if profile['enabled'] or profile['instructions'] or profile['nativeInstructions']:
                raise ValueError('Instruction counters were enabled before this run')
        record['initial_status']=initial;record['initial_native_profile']=profile
        record['checks'].append('Exact native PID/VSH identity verified through actual CLI gateway')
        record['instruction_profile_observation']=('Paused-only query skipped for running window; frozen disabled defaults retained'
            if windowed else 'Disabled counters verified at first paused boot through actual CLI gateway')
        wrong=WebSocketBackend(upstream,core.pid+1,vsh,websocket,Ring(8))
        try:
            wrong.request('cpu.status')
        except ValueError as exc:
            if 'PID or owned VSH path differs' not in str(exc):raise
            record['wrong_pid_rejected']=str(exc)
        else:raise ValueError('Wrong native process identity was accepted')
        finally:wrong.close()
        record['checks'].append('Actual native debugger rejects an incorrect expected PID before input control')
        # Explicitly release the initial debugger boot stop. No RAM/register seed
        # or repeated pause is used to steer the route.
        bootstrap=WebSocketBackend(upstream,core.pid,vsh,websocket,Ring(16))
        if owned:
            record['cpu_policy']=bootstrap.request('pspllr.cpu.policy')
            entry=json.loads((out/'entry-report.json').read_bytes())
            if 'registry_backend' in overlay.get('runtime',{}) and entry.get('registryBackend')!=registry_backend:
                raise ValueError('Registry report differs from fixed build selection')
            if 'controller_backend' in overlay.get('runtime',{}) and entry.get('controllerBackend')!=controller_backend:
                raise ValueError('Controller report differs from fixed build selection')
            if (entry.get('owner')!='PSPLLR' or entry.get('status')!='started' or
                    entry.get('domain')!='adopted-single-domain-v1' or
                    entry.get('bootTarget')!='vsh' or entry.get('services')!='native-adopted' or
                    record['cpu_policy'].get('owner')!='PSPLLR' or
                    record['cpu_policy'].get('cpuPolicy')!='aot-with-residual'):
                raise ValueError('Owned XMB entered wrong domain/policy')
            record['entry_at_guest_start']=entry
            if controller_backend=='original-library':
                modules=bootstrap.request('hle.module.list')['modules']
                owner=next(m for m in modules if m['name']=='sceController_Service')
                functions=bootstrap.request('hle.func.list')['functions']
                aliases=[f for f in functions if f['name'].casefold()=='zz_scevshbridge_c6395c03']
                if not 1<=len(aliases)<=8:raise ValueError('Missing/ambiguous actual XMB controller bridge import')
                target=owner['address']+0x1b20
                record['original_controller_bridge_bindings']=[]
                for alias in aliases:
                    raw=base64.b64decode(bootstrap.request('memory.read',address=alias['address'],size=8)['base64'],validate=True)
                    record['original_controller_bridge_bindings'].append(dict(import_symbol=alias,target=target,stub_hex=raw.hex(),owner=owner))
                    if len(raw)!=8 or struct.unpack('<2I',raw)!=(0x08000000|((target>>2)&0x03ffffff),0):
                        raise ValueError('XMB bridge import is not bound to the admitted original Ctrl body')
        if overlay.get('service_history'):
            record['initial_native_services']=bootstrap.request('native.xmb.services.read',count=1,after=0)
            if record['initial_native_services']['enabled'] or record['initial_native_services']['rows']:
                raise ValueError('Service recording was not disabled at fresh startup')
            record['service_invalid_filter_rejections']=[]
            for bad in ('00000000,','gggggggg','00000001,00000001',','.join(f'{i:08x}' for i in range(33))):
                try:bootstrap.request('native.xmb.services.configure',enabled=True,exclude=bad)
                except ValueError as exc:record['service_invalid_filter_rejections'].append(str(exc))
                else:raise ValueError('Invalid native service filter was admitted')
            unchanged=bootstrap.request('native.xmb.services.read',count=1,after=0)
            if unchanged['enabled'] or unchanged['filterEpoch'] or unchanged['rows']:
                raise ValueError('Rejected filters changed native recorder state')
        if args.service_history:
            record['service_configuration']=client.call('services_config',enabled=True,exclude_nids=excluded)
        if not windowed:
            bootstrap.request('cpu.status');bootstrap.ws.send(json.dumps({'event':'cpu.resume'}))
        wait_until(lambda:not bootstrap.request('cpu.status')['stepping'],5)
        bootstrap.close();bootstrap=None
        def guest_time():
            h=client.call('status')
            return h['latest']['status']['us'] if h['latest'] else 0
        wait_until(lambda:guest_time()>=8000000,60)
        if getattr(args,'verify_state_serializer',False):
            # The adopted core deliberately refuses VSH save/load because disc
            # mounts can change. Its allowed serializer verification checks
            # measure/write/verify consistency, not a load or disk rollback.
            bootstrap=WebSocketBackend(upstream,core.pid,vsh,websocket,Ring(16))
            record['current_build_serializer_check']={
                'scope':'Measure/write/verify consistency only; VSH save/load remains refused',
                'before':bootstrap.request('cpu.status'),
                'verify':bootstrap.request('game.state.verify',wait=True),
                'after':bootstrap.request('cpu.status')}
            bootstrap.close();bootstrap=None
            record['checks'].append('Actual current-build serializer verification completed before ordinary menu actions')
        record['threads']=client.call('threads');record['modules']=client.call('modules')
        if session_seconds:
            supervise_session(args,out,record,core,server,client,ready_record)
            return record
        def shot(name):
            before=time.perf_counter_ns();result=client.call('screenshot');after=time.perf_counter_ns()
            prefix='data:image/png;base64,'
            if not result.get('uri','').startswith(prefix):raise ValueError('Expected actual PNG screenshot')
            data=base64.b64decode(result['uri'][len(prefix):],validate=True)
            if not data.startswith(b'\x89PNG\r\n\x1a\n'):raise ValueError('Invalid PNG capture')
            p=out/name;p.write_bytes(data)
            native_host=result.get('hostNs')
            if native_host is not None and not before<=native_host<=after:
                raise ValueError('Native capture timestamp is outside Python perf-counter causal bracket')
            record['images'].append({'file':pin(p),'width':result['width'],'height':result['height'],'guest_us':guest_time(),
                'before_perf_counter_ns':before,'native_host_ns':native_host,'after_perf_counter_ns':after,
                'frame_seq':result.get('frameSeq'),'source':result.get('source')})
        def press(button):
            previous=client.call('live_frames',count=1)['rows'][-1]
            result=client.call('press_input',button=button,frames=4)
            if not result.get('released') or result.get('frames')!=4:
                raise ValueError('Guest-frame press was not released as requested')
            mask={'cross':0x4000,'circle':0x2000,'left':0x80,'right':0x20}[button]
            frames=[];after=previous['seq'];deadline=time.perf_counter()+3
            pressed=None;released=None
            while time.perf_counter()<deadline:
                for row in client.call('live_frames',after=after,count=64)['rows']:
                    after=row['seq'];frames.append(row)
                    if row['buttons']&mask and pressed is None:pressed=row
                    if pressed is not None and row['seq']>pressed['seq'] and not row['buttons']&mask:
                        released=row;break
                if released is not None:break
                time.sleep(.01)
            if released is None:raise ValueError('Native frame ring did not witness guest-frame input down/up')
            record.setdefault('input_pulses',[]).append({'button':button,'result':result,
                'first_pressed_frame':pressed,'first_released_frame':released,'frame_observations':frames})
            before=released['guestUs']
            wait_until(lambda:guest_time()>=before+2000000,15)
            if client.call('status')['input_lease'] is not None:raise ValueError('Input lease did not release')
        shot('game-before.png')
        for button,name in [('cross','utility.png'),('circle','game-return.png'),('left','video-category.png'),('right','game-after.png')]:
            press(button);shot(name)
        # Prove that disconnect releases a longer lease, not just the TTL path.
        with Client(ready_record['port']) as temporary:
            temporary.call('set_input',buttons=['triangle'],duration_ms=2000)
        wait_until(lambda:client.call('status')['input_lease'] is None,5)
        record['checks'].append('Real input leases cleared after press, explicit clear and client disconnect')
        record['events']=client.call('events',count=256)
        observed_input=[r['value'] for r in record['events']['rows'] if r['kind']=='backend_event' and r['value'].get('event')=='input.buttons']
        record['input_broadcast_observations']={
            'pressed':any(any(v['changed'].values()) for v in observed_input),
            'released':any(any(value is False for value in v['changed'].values()) for v in observed_input)}
        if len(record.get('input_pulses',[]))!=4:raise ValueError('Incomplete native guest-frame pulse observations')
        record['checks'].append('Actual native controller-frame records witness down/up for all four guest-frame pulses')
        record['history']=client.call('history',count=256)
        if build['kind']=='xmb-live':
            record['live_frames']=client.call('live_frames',count=256)
            rows=record['live_frames']['rows']
            if not rows or any(len(row['gpr'])!=32 for row in rows):raise ValueError('Incomplete native boundary context')
            record['checks'].append('Native frame ring returns complete GPR context and causally bracketed capture timestamps')
        times=[r['status']['us'] for r in record['history']['rows']]
        if len(times)<2 or max(times)<=min(times):raise ValueError('Retained history did not record guest progress')
        record['checks'].append('Bounded history contains live guest progress without pausing')
        record['final_status']=client.call('status')
        record['services']=client.call('services',count=256)
        if args.service_history and not record['services']['rows']:
            raise ValueError('No actual native service history was retained')
        # Deliberately lose only this owned core after the successful route.
        # The gateway must retain useful context and keep serving health.
        core.terminate();core.wait(timeout=15)
        record['injected_native_process_loss']=True
        try:client.call('threads')
        except ValueError as exc:record['expected_backend_loss_error']=str(exc)
        else:raise ValueError('Dead native backend was reported as available')
        record['after_process_loss']=client.call('ping')
        record['retained_frame_after_loss']=client.call('frame')
        record['retained_services_after_loss']=client.call('services',count=256)
        if args.service_history and not record['retained_services_after_loss']['rows']:
            raise ValueError('Native service history was lost with its process')
        if record['after_process_loss']['upstream_verified'] or record['retained_frame_after_loss']['render_boundary'] is None:
            raise ValueError('Gateway did not retain context or invalidate lost backend identity')
        record['checks'].append('Health and retained boundary context remain available after injected native process loss')
        client.call('server.stop');client.close();client=None
        if server.wait(timeout=15)!=0:raise ValueError('Gateway did not shut down cleanly')
        final=json.loads((out/'server/receipt.json').read_bytes())
        if final['final']['input_lease'] is not None:raise ValueError('Gateway shutdown left input pending')
        record['server_receipt']=pin(out/'server/receipt.json');record['status']='captured'
    except Exception as exc:
        record.update(status='failed',error=repr(exc))
        if client is not None:
            record['failure_context']={}
            for cmd in ('status','events','live_frames','services','threads','modules'):
                try:record['failure_context'][cmd]=client.call(cmd)
                except Exception as query_error:record['failure_context'][cmd]={'error':str(query_error)}
    finally:
        if bootstrap is not None:bootstrap.close()
        if client is not None:client.close()
        for child,name in [(server,'server'),(core,'native')]:
            if child is None:continue
            if child.poll() is None:
                record[name+'_terminated_by_harness']=True;child.terminate()
            try:record[name+'_exit_code']=child.wait(timeout=20)
            except subprocess.TimeoutExpired:
                record.update(status='failed',error='Owned '+name+' child did not terminate',remaining_pid=child.pid)
            record[name+'_process_cpu']=cpu_times(child)
        for stream in opened:stream.close()
        if owned and (out/'entry-report.json').exists():
            # Session supervision deliberately terminates its own fixture after
            # menu completion. Preserve the actual started entry state honestly.
            record['entry_report']=pin(out/'entry-report.json')
            record['entry_at_harness_stop']=json.loads((out/'entry-report.json').read_bytes())
        record['wall_seconds']=time.monotonic()-started
        record['raw_outputs']=[pin(out/name) for name in ['core-stdout','core-stderr','server-stdout','server-stderr'] if (out/name).exists()]
        record['sources']=[pin(tools/name) for name in producer_names]
        write(out/'receipt.json',record)
        if session_seconds:
            write(out/'session-status.json',dict(schema='psprecomp.xmb-debug-session.v1',
                status=record['status'],error=record.get('error'),receipt=pin(out/'receipt.json')))
    return record


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build-receipt','foundation-receipt','websocket-wheel','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--session-seconds',type=int,choices=range(60,1801),help='Supervise an isolated menu session; session-ready.json exposes its local TCP port')
    p.add_argument('--menu-actions',type=Path,help='Run frozen bounded menu actions and stop after they complete')
    p.add_argument('--controller-library',type=Path,help='Exact owned Ctrl ELF for the fixed original-library build')
    p.add_argument('--registry-library',type=Path,help='Exact owned Registry ELF for the fixed original-library build')
    p.add_argument('--profile-from-session',type=Path,help='Copy persistent files from a terminal isolated same-build session into this fresh profile; never reuse its live process or save state')
    p.add_argument('--verify-state-serializer',action='store_true',help='Check current-build measure/write/verify consistency before the route; VSH save/load remains refused')
    p.add_argument('--service-history',action='store_true',help='Explicitly enable bounded dispatch recording before releasing the initial boot stop')
    p.add_argument('--service-exclude-nid',type=lambda s:int(s,0),action='append',default=[],help='Explicitly omit this hot NID from detailed history; counts remain visible (repeat up to 32)')
    p.add_argument('--psp-model',type=int,choices=(0,1),default=0,help='0=1000, 1=Slim; selection alone is not model/memory qualification')
    r=run(p.parse_args());print(json.dumps({k:r.get(k) for k in ('status','error','wall_seconds')}))
    return 0 if r['status']=='captured' else 1


if __name__=='__main__':raise SystemExit(main())
