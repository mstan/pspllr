#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Counter-disabled, unpaced CPU/observer cost diagnostic, never desktop QA.

Same owned inputs, observed RTC/filesystem metadata, build-selected renderer and
guest-time button schedule. No screenshot readback or repeated CPU pauses.
Headless flips are not fresh frames, host presents or an original-speed pass.
"""
import argparse
import base64
import ctypes
import json
import os
from pathlib import Path
import re
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time

from xmb_build import validate_build
from xmb_debug_server import Ring, WebSocketBackend, WHEEL_SHA
from xmb_foundation import checked, pin, write, cpu_times, PRESSES
from xmb_input_metadata import prepare


def capture_frame(backend, out, index):
    """Use the existing render-boundary capture; never inspect a desktop window."""
    request=backend.request('native.xmb.live.capture')
    deadline=time.perf_counter()+2
    while True:
        result=backend.request('native.xmb.live.capture.read',captureId=request['captureId'])
        if result['done']:break
        if time.perf_counter()>deadline:raise TimeoutError('Render-boundary capture deadline')
        time.sleep(.01)
    prefix='data:image/png;base64,'
    if result.get('error') or not result.get('uri','').startswith(prefix):
        raise ValueError('Displayed-frame capture failed: '+str(result.get('error')))
    png=base64.b64decode(result.pop('uri')[len(prefix):],validate=True)
    if (len(png)>2*1024*1024 or png[:8]!=b'\x89PNG\r\n\x1a\n' or
        len(png)<24 or struct.unpack_from('>II',png,16)!=(480,272)):
        raise ValueError('Invalid bounded displayed-frame PNG')
    path=out/f'frame-{index:02d}.png';path.write_bytes(png)
    return dict(result,file=pin(path))


def run(args):
    excluded=args.service_exclude_nid
    if excluded and args.services!='on':raise ValueError('Service exclusions need explicit recording on')
    if len(excluded)>32 or len(set(excluded))!=len(excluded) or any(not 0<=n<=0xffffffff for n in excluded):
        raise ValueError('Use at most 32 distinct unsigned NIDs')
    names=['xmb_cost_probe.py','xmb_build.py','xmb_debug_server.py','xmb_foundation.py',
           'xmb_input_metadata.py','xmb_aot.py','xmb_live_overlay.py','xmb_delivery_overlay.py',
           'xmb_native_leaf.py','xmb_batch.py','xmb_content_report.py','xmb_frame_service.py',
           'pspllr_entry.py','pspllr_xmb.py']
    producers={n:Path(__file__).with_name(n).read_bytes() for n in names}
    build=validate_build(args.build_receipt,'headless')
    if build['kind'] not in ('xmb-aot','xmb-live') or build['injected_wrong_return'] or build['injected_wrong_store']:
        raise ValueError('Use non-injected original/static native build')
    if args.recording!='absent' and build['kind']!='xmb-live':raise ValueError('Recorder selection needs live overlay')
    if args.recording=='absent' and build['kind']=='xmb-live':raise ValueError('Live build must explicitly select recorder on/off')
    overlay=json.loads(Path(build['overlay']['path']).read_bytes())
    graphics=overlay.get('native_frame_backend','software')
    if graphics not in ('software','d3d11'):raise ValueError('Unsupported frozen frame backend')
    if args.content_observations and not overlay.get('headless_content_observations'):
        raise ValueError('Content observation requires its explicit frozen build capability')
    if args.captures and build['kind']!='xmb-live':raise ValueError('Captures require the live render-boundary seam')
    if args.services!='absent' and not overlay.get('service_history'):
        raise ValueError('Service recording selection needs its explicit build capability')
    if args.services=='absent' and overlay.get('service_history'):
        raise ValueError('Service-capable builds must select recording on/off')
    foundation=json.loads(args.foundation_receipt.read_bytes())
    if not foundation.get('observations_complete'):raise ValueError('Require complete owned-input foundation')
    copies=[]
    for row in foundation['staged_files']:
        rel=Path(row['relative'])
        if rel.is_absolute() or '..' in rel.parts or rel.parts[:2] not in (('nand','flash0'),('nand','flash1')):
            raise ValueError('Invalid owned input destination')
        copies.append((checked(Path(row['source']['path']),row['source']['sha256']),rel,row['source']['sha256']))
    if len(copies)!=409 or len({r for _,r,_ in copies})!=409:raise ValueError('Incomplete owned inputs')
    rtc=json.loads(args.rtc_reference.read_bytes())
    if rtc.get('status')!='captured' or not rtc.get('rtc_input'):raise ValueError('Use observed RTC input')
    epoch=rtc['rtc_input']['effective']['value']
    if type(epoch) is not int or not 0<=epoch<=0x7fffffff:raise ValueError('Invalid recorded wall-clock input')
    out=args.output.resolve()
    protected=[Path(build['source_root']),Path(build['executable']['path']).parent,
               args.foundation_receipt.resolve().parent,*[p.parent for p,_,_ in copies]]
    if out.exists() or any(out==p or p in out.parents or out in p.parents for p in protected):raise ValueError('Use fresh separate output')
    wheel=checked(args.websocket_wheel,WHEEL_SHA);sys.path.insert(0,str(wheel))
    import websocket
    out.mkdir(parents=True);(out/'tools').mkdir()
    for n,data in producers.items():(out/'tools'/n).write_bytes(data)
    for source,rel,sha in copies:
        p=out/rel;p.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(source,p);checked(p,sha)
    metadata=prepare(out,copies,pin(args.foundation_receipt),None,args.metadata_input)
    env=os.environ.copy()
    # The paired off control cannot inherit an outer diagnostic request.
    env.pop('PSPRECOMP_XMB_CONTENT_REPORT',None)
    if args.content_observations:env['PSPRECOMP_XMB_CONTENT_REPORT']=str(out/'content-observations.json')
    for key,name in [('TEMP','tmp'),('TMP','tmp'),('APPDATA','appdata'),('LOCALAPPDATA','localappdata'),('HOME','home'),('USERPROFILE','home')]:
        (out/name).mkdir(exist_ok=True);env[key]=str(out/name)
    config=out/'fixture.ini'
    config.write_text('[CPU]\nFunctionReplacements=False\n[Graphics]\nVertexDecJit=False\n'
        'InternalResolution=1\nMultiSampleLevel=0\nAnisotropyLevel=0\nFrameSkip=0\nAutoFrameSkip=False\n'
        '[Sound]\nEnable=True\nGameVolume=0\n[SystemParam]\nPSPModel=0\nPSPFirmwareVersion=661\n',encoding='utf-8')
    with socket.socket() as probe:probe.bind(('127.0.0.1',0));port=probe.getsockname()[1]
    command=[build['executable']['path'],'--vsh','--cpu=interpreter','--graphics='+graphics,
        '--debugger='+str(port),'--nand='+str(out/'nand'),'--memstick='+str(out/'memstick'),
        '--appendconfig='+str(config),'--timeout-wall=90','--timeout-emulated=24','--frame-stats','--press='+PRESSES]
    owned = bool(overlay.get('runtime', {}).get('owned_entry'))
    if owned:
        from pspllr_entry import session_command
        command=session_command(build['executable']['path'],out,
            boot_target='vsh',image=str(out/'nand/flash0/vsh/module/vshmain.prx'),
            config=str(config),nand=str(out/'nand'),memstick=str(out/'memstick'),
            graphics=graphics,debugger_port=port,wall_seconds=90,guest_seconds=24,press=PRESSES)
    record={'schema':'psprecomp.xmb-headless-cost-diagnostic.v1','status':'started','build':pin(args.build_receipt),
        'cpu_selection':'original' if overlay['reference'] else 'static_native',
        'recording':args.recording,'command':command,'foundation':pin(args.foundation_receipt),
        'service_recording':args.services,
        'content_observations_requested':args.content_observations,
        'screenshots_requested':args.captures,'screenshots':[],
        'rtc_reference':pin(args.rtc_reference),'filesystem_input_metadata':metadata,
        'producers':[pin(out/'tools'/n) for n in producers],
        'native_resolution':True,'software_renderer':graphics=='software','graphics_backend':graphics,
        'frame_service':overlay.get('frame_service'),'per_instruction_profiling_enabled':False,
        'headless_unpaced':True,'muted':True,'host_affinity':'0xF','logical_host_cpus':os.cpu_count(),
        'game_hardware_owner_profile_or_visible_window_used':False,
        'fresh_frame_desktop_cadence_latency_audio_or_lle_qualified':False,'samples':[]}
    core=None;backend=None;watcher=None;exit_observation={};events=Ring(64);started=time.perf_counter()
    try:
        with (out/'stdout').open('wb') as stdout,(out/'stderr').open('wb') as stderr:
            core=subprocess.Popen(command,cwd=out,env=env,stdout=stdout,stderr=stderr,creationflags=subprocess.CREATE_NO_WINDOW)
            affinity=ctypes.windll.kernel32.SetProcessAffinityMask;affinity.argtypes=[ctypes.c_void_p,ctypes.c_size_t]
            if not affinity(int(core._handle),15):raise ctypes.WinError()
            def watch_exit():
                try:
                    core.wait(timeout=100)
                    exit_observation.update(host_ns=time.perf_counter_ns(),process_cpu=cpu_times(core))
                except Exception as exc:exit_observation['error']=str(exc)
            watcher=threading.Thread(target=watch_exit,daemon=True);watcher.start()
            backend=WebSocketBackend(port,core.pid,out/'nand/flash0/vsh/module/vshmain.prx',websocket,events)
            deadline=time.perf_counter()+20
            while True:
                if core.poll() is not None:raise ValueError('Core ended before attachment')
                try:initial=backend.request('cpu.status');break
                except (OSError,TimeoutError):
                    if time.perf_counter()>deadline:raise
                    time.sleep(.05)
            if not initial['stepping'] or initial['clockHz']!=222000000:raise ValueError('Expected original first entry and normal guest clock')
            counters=backend.request('native.xmb.profile.read')
            if counters['enabled'] or counters['instructions'] or counters['nativeInstructions']:raise ValueError('Instruction profiling must remain disabled')
            record['initial_status']=initial;record['initial_counters']=counters
            if owned:
                record['cpu_policy']=backend.request('pspllr.cpu.policy')
                if (record['cpu_policy']['owner']!='PSPLLR' or
                        record['cpu_policy']['cpuPolicy']!='aot-with-residual'):
                    raise ValueError('Owned CPU policy not selected')
            if overlay.get('frame_service'):
                selection=backend.request('native.xmb.frame.profile')
                if (selection['backend']!=graphics or selection['software']!=(graphics=='software') or
                    selection['configuredCpuCore']!=0 or not selection['buildSelected']):
                    raise ValueError('Actual native frame implementation differs from frozen build')
                record['frame_selection']=selection
            backend.request('replay.time.set',value=epoch)
            record['rtc_effective']=backend.request('replay.time.get')
            if record['rtc_effective']['value']!=epoch:raise ValueError('Paired external RTC not retained')
            if build['kind']=='xmb-live':
                record['recorder_configuration']=backend.request('native.xmb.live.configure',enabled=args.recording=='on')
            if args.services!='absent':
                record['service_configuration']=backend.request('native.xmb.services.configure',enabled=args.services=='on',
                    exclude=','.join(f'{n:08x}' for n in excluded))
            before_cpu=cpu_times(core);before=time.perf_counter_ns()
            backend.ws.send(json.dumps({'event':'cpu.resume'}))
            record['resume_cpu']=before_cpu;record['resume_host_ns']=before
            seen_running=False
            while core.poll() is None:
                try:
                    s=backend.request('cpu.status')
                    if all(s[k]==0 for k in ('pc','ticks','us','clockHz')):
                        # The debugger clears CPU state during normal shutdown.
                        # Require the actual owned process to finish, then check
                        # its exit code and completed guest-time record below.
                        record['shutdown_observation']=s;core.wait(timeout=2);break
                    record['samples'].append({'host_ns':time.perf_counter_ns(),'status':s,'process_cpu':cpu_times(core)})
                    index=len(record['screenshots'])
                    if args.captures and index<4 and s['us']>=(10+4*index)*1000000:
                        record['screenshots'].append(dict(capture_frame(backend,out,index),request_status=s))
                    if s['stepping']:
                        if not seen_running and s['ticks']==initial['ticks'] and time.perf_counter_ns()-before<2e9:
                            time.sleep(.01);continue
                        raise ValueError('Unexpected CPU stop during unpaused route')
                    seen_running=True
                    if s['clockHz']!=222000000:raise ValueError('Guest clock changed')
                except (OSError,TimeoutError,websocket.WebSocketConnectionClosedException):
                    core.wait(timeout=2)
                    break
                if time.perf_counter()-started>95:raise TimeoutError('Diagnostic wall limit')
                try:core.wait(timeout=.5)
                except subprocess.TimeoutExpired:pass
            watcher.join(timeout=2)
            if 'error' in exit_observation or 'host_ns' not in exit_observation:raise ValueError('Process-exit timing unavailable')
            after=exit_observation['host_ns'];after_cpu=exit_observation['process_cpu']
            record['exit_observation']=exit_observation
            record['run_host_seconds']=(after-before)/1e9
            record['run_process_cpu_seconds']=sum(after_cpu.values())-sum(before_cpu.values())
            record['run_capacity_cpu_percent']=100*record['run_process_cpu_seconds']/record['run_host_seconds']/4
            record['run_whole_host_cpu_percent']=100*record['run_process_cpu_seconds']/record['run_host_seconds']/(os.cpu_count() or 1)
            text=(out/'stdout').read_text(errors='replace')+(out/'stderr').read_text(errors='replace')
            match=re.search(r'Frame stats: (\d+) flips in (\d+) emulated seconds, wall ([\d.]+)s',text)
            if core.returncode!=0 or not match or int(match[2])<23:raise ValueError('Route did not complete normally')
            if args.captures and len(record['screenshots'])!=4:raise ValueError('Incomplete four-picture route')
            record['frame_stats']=match[0];record['guest_seconds_reported']=int(match[2])
            record['flips_reported_not_fresh_frames']=int(match[1]);record['core_reported_wall_seconds']=float(match[3])
            if args.content_observations:
                from xmb_content_report import summarize
                path=out/'content-observations.json'
                record['content_observations']=pin(path)
                record['content_summary']=summarize(json.loads(path.read_bytes()),resume_ns=before,exit_ns=after)
            elif (out/'content-observations.json').exists():raise ValueError('Disabled observer produced a report')
            if owned:
                from pspllr_entry import validate_report
                report=json.loads((out/'entry-report.json').read_bytes())
                validate_report(report,core.returncode)
                if report.get('bootTarget')!='vsh':raise ValueError('Wrong owned boot target')
                record['entry_report']=pin(out/'entry-report.json')
                terminal=json.loads((out/'cpu-terminal.json').read_bytes())
                if (terminal.get('owner')!='PSPLLR' or terminal.get('cpuPolicy')!='aot-with-residual' or
                        terminal.get('aotCoverageRejected') is not False or
                        terminal.get('cpuBackendRejected') is not False):
                    raise ValueError('Owned terminal CPU policy rejected or unavailable')
                record['cpu_terminal']=terminal
            record['status']='captured'
    except Exception as exc:record.update(status='failed',error=repr(exc))
    finally:
        if backend:backend.close()
        if core:
            if core.poll() is None:core.terminate()
            core.wait(timeout=10);record['process_cpu']=cpu_times(core);record['exit_code']=core.returncode
        record['events']=events.read();record['inclusive_host_seconds']=time.perf_counter()-started
        record['raw_outputs']=[pin(out/n) for n in ('stdout','stderr') if (out/n).exists()]
        write(out/'receipt.json',record)
    print(json.dumps({k:record.get(k) for k in ['status','error','cpu_selection','recording','run_host_seconds','run_process_cpu_seconds','run_capacity_cpu_percent','frame_stats']}))
    return 0 if record['status']=='captured' else 2


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['build-receipt','foundation-receipt','rtc-reference','metadata-input','websocket-wheel','output']:p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--recording',choices=['on','off','absent'],required=True)
    p.add_argument('--services',choices=['on','off','absent'],default='absent')
    p.add_argument('--service-exclude-nid',type=lambda s:int(s,0),action='append',default=[])
    p.add_argument('--content-observations',action='store_true',help='Observe exact displayed RGB changes and main-loop wall phases; includes measured observer cost')
    p.add_argument('--captures',action='store_true',help='Capture four displayed PSP frames through the existing debug API; observation cost remains included')
    raise SystemExit(run(p.parse_args()))
