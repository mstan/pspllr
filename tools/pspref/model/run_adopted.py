# SPDX-License-Identifier: MIT
"""Observe the actual adopted model import from an authored kernel SDK caller."""
import argparse,base64,ctypes,json,os,socket,struct,subprocess,sys,time
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from xmb_build import validate_build
from xmb_debug_server import Ring,WebSocketBackend,WHEEL_SHA
from xmb_foundation import checked,pin,write,cpu_times
from threadman.run_adopted_lwmutex import inspect_elf


def compare_report(calls,raw):
    """Compare the authored caller's observation, including corruption guards."""
    if len(raw)!=144 or len(calls)!=2:raise ValueError('Model report extent differs')
    if struct.unpack_from('<4I',raw)!=(0x4d4f444c,1,1,2):raise ValueError('Incomplete authored model report')
    rows=[list(struct.unpack_from('<8I',raw,48+i*32)) for i in range(2)]
    guards=list(struct.unpack_from('<8I',raw,16))+list(struct.unpack_from('<8I',raw,112))
    if guards!=[0xa5a5a5a5]*16:raise ValueError('Model caller guards changed')
    differences=[]
    previous_after=0
    for i,(original,row) in enumerate(zip(calls,rows)):
        if row[0]!=0x07c586a1 or row[2] or row[3]<=0 or row[3]!=rows[0][3]:raise ValueError('Model import/ABI/caller differs')
        before=row[4]+(row[5]<<32);after=row[6]+(row[7]<<32)
        if after<before or before<previous_after:raise ValueError('Guest time regressed')
        previous_after=after
        if row[1]!=int(original['result'],16):differences.append(dict(call=i,field='return',expected=original['result'],observed=f'0x{row[1]:08x}'))
    return rows,differences


def validate_bootstrap(original,root,model):
    """Check the retained legal-input producer, not only its declared model."""
    if model not in (0,1) or original.get('configured_model')!=model or original.get('entry_stage')!='loadexec':
        raise ValueError('Require the declared Fat/Slim loadexec reference profile')
    sources=original.get('model_staging_sources',[]);inputs=original.get('model_inputs',[])
    if len(sources)!=3 or not inputs:raise ValueError('Missing model input staging provenance')
    for p in sources:checked(Path(p['path']),p['sha256'])
    for row in inputs:checked(Path(row['source']['path']),row['source']['sha256'])
    boot=original['bootstrap_observations'];staged=original['model_input_stage']
    bootstrap=json.loads(checked(Path(boot['path']),boot['sha256']).read_bytes())
    stage=json.loads(checked(Path(staged['path']),staged['sha256']).read_bytes())
    sequence=['selected','kl4e-enter','kl4e-ready','kl3e-ready','loadexec-ready','reboot-ready',
              'reboot-expanded','reboot-arguments','loader-return']
    if bootstrap.get('schema')!='psprecomp.hardware-model.bootstrap.v1' or [r['stage'] for r in bootstrap['stages']]!=sequence:
        raise ValueError('Original boot observation sequence differs')
    rows={r['stage']:r for r in bootstrap['stages']}
    selected=f'0x{model:08x}';ram='0x02000000' if model==0 else '0x04000000'
    for name,first,second in [('selected',selected,ram),('reboot-arguments',selected,ram),
                              ('loader-return','0x00000001','0x00000002')]:
        if rows[name]!={'stage':name,'first':first,'second':second}:raise ValueError('Original model reboot inputs/loader result differ')
    expected={r['relative']:r['source']['sha256'] for r in inputs}
    suffix=f'_{model+1:02d}g'
    required={f'kd/loadexec{suffix}.prx'}
    # 1000 uses the common pspbtcnf.bin from the preserved base profile.
    if model==1:required.add('kd/pspbtcnf_02g.bin')
    if len(expected)!=len(inputs) or not required<=set(expected):
        raise ValueError('Missing or duplicate model inputs')
    if (stage.get('schema')!='psprecomp.model-input-stage.v1' or len(stage['files'])!=len(expected) or
        {r['path']:r['raw_sha256'] for r in stage['files']}!=expected):
        raise ValueError('Model input compatibility file set differs')
    input_rows={r['relative']:r for r in inputs}
    for row in stage['files']:
        relative=Path(row['path'])
        if relative.is_absolute() or '..' in relative.parts:raise ValueError('Unsafe model input path')
        wrapper=Path(input_rows[row['path']]['source']['path']).read_bytes()[:4]==b'~PSP'
        if row['wrapper'] is not wrapper or (wrapper and not (row['actual_cmd8_roundtrip'] and row['mutation_rejected'])):
            raise ValueError('Model input compatibility consumer checks differ')
        checked(root/'run/flash0'/relative,row['staged_sha256'])


def validate_slim_bootstrap(original,root):
    return validate_bootstrap(original,root,1)


def run(args):
    reference=json.loads(args.reference.read_bytes());calls=reference.get('calls',[])
    original=json.loads(args.reference_run.read_bytes())
    if (original.get('schema')!='psprecomp.hardware-model.reference-build.v1' or original.get('reference_status')!='complete' or
        original.get('exit_code')!=0 or original.get('reference_sha256')!=pin(args.reference)['sha256'] or
        original.get('original_getter_substituted') is not False or original.get('model_value_seeded') is not False):
        raise ValueError('Require pinned original getter provenance without model-value seeds')
    for p in original['model_sources']+[original['reference_recipe'],original['base_driver']]:checked(Path(p['path']),p['sha256'])
    if (reference.get('schema')!='psprecomp.hardware-model.reference.v1' or reference.get('status')!='complete' or
        len(calls)!=2 or reference.get('bootstrap_model')!=args.model):raise ValueError('Require complete reference for the selected model')
    if original.get('entry_stage')=='loadexec':
        validate_bootstrap(original,args.reference_run.resolve().parent,args.model)
    elif args.model==1:raise ValueError('Slim requires the qualified loadexec profile')
    for c in calls:
        if (c['nid']!='0x07c586a1' or not c['callee_saved_preserved'] or not c['interrupt_state_preserved'] or
            c['continuation']!='0x0badf00c' or c['instructions']!=3 or len(c['trace'])!=3 or
            any(t['opcode']!=t['memory_word'] for t in c['trace'])):
            raise ValueError('Original getter/ABI/instruction witness differs')
        if [int(t['opcode'],16)>>26 for t in c['trace']]!=[15,0,35]:raise ValueError('Unexpected getter scope')
        if c['trace'][2]['load']['value']!=c['result']:raise ValueError('Original read/return differs')
    build=validate_build(args.build_receipt,'headless')
    if build['kind']!='xmb-live' or build['injected_wrong_return'] or build['injected_wrong_store']:
        raise ValueError('Require actual non-fault adopted XMB build')
    guest=json.loads(args.guest_receipt.read_text(encoding='utf-8-sig'))
    memory_cases=args.memory_cases
    if memory_cases and (original.get('original_memory_edge_cases') is not True or original.get('requested_boundary')!='sysmem-ready'):
        raise ValueError('Require the declared initialized original memory-edge profile')
    kind='memory' if memory_cases else 'model'
    if guest['schema']!='psprecomp.adopted-'+kind+'-guest-build.v1' or guest['exit_code']:raise ValueError('Require built authored SDK caller')
    for p in guest['sources']+guest['tools']+guest['link_inputs']+guest['lto_intermediates']:
        if p.get('retained') is not False:checked(Path(p['path']),p['sha256'])
    elf=checked(Path(guest['elf']['path']),guest['elf']['sha256']);symbols=checked(Path(guest['symbols']['path']),guest['symbols']['sha256'])
    wanted={0x07c586a1}
    if memory_cases:wanted|={0x237dbd4f,0xb6d61d02,0x9d9a5ba1,0x9697cd32,0xe6581468}
    addresses,imports=inspect_elf(elf,symbols,{'SysMemForKernel':wanted})
    out=args.output.resolve()
    if out.exists():raise ValueError('Use fresh output')
    protected=[elf.parent,args.reference.resolve().parent,Path(build['source_root']),Path(build['executable']['path']).parent]
    if any(out==p or p in out.parents or out in p.parents for p in protected):raise ValueError('Output overlaps inputs')
    wheel=checked(args.websocket_wheel,WHEEL_SHA);sys.path.insert(0,str(wheel));import websocket
    out.mkdir(parents=True);(out/'tools').mkdir()
    source_paths=[Path(__file__),*[Path(__file__).resolve().parents[1]/n for n in ('xmb_build.py','xmb_foundation.py','xmb_debug_server.py','xmb_live_overlay.py','xmb_aot.py','xmb_delivery_overlay.py','xmb_native_leaf.py','xmb_batch.py')]]
    if memory_cases:source_paths.append(Path(__file__).with_name('memory_contract.py'))
    for p in source_paths:(out/'tools'/p.name).write_bytes(p.read_bytes())
    env=os.environ.copy()
    for key,name in [('TEMP','tmp'),('TMP','tmp'),('APPDATA','appdata'),('LOCALAPPDATA','localappdata'),('HOME','home'),('USERPROFILE','home')]:
        (out/name).mkdir(exist_ok=True);env[key]=str(out/name)
    config=out/'fixture.ini'
    config.write_text(f'[CPU]\nFunctionReplacements=False\n[Sound]\nEnable=True\nGameVolume=0\n[SystemParam]\nPSPModel={args.model}\nPSPFirmwareVersion=661\n',encoding='utf-8',newline='\n')
    with socket.socket() as probe:probe.bind(('127.0.0.1',0));port=probe.getsockname()[1]
    command=[build['executable']['path'],'--cpu=interpreter','--graphics=software','--debugger='+str(port),'--appendconfig='+str(config),
             '--memstick='+str(out/'memstick'),'--nand='+str(out/'nand'),'--timeout-wall=30','--timeout-emulated=300',str(elf)]
    r=dict(schema='psprecomp.adopted-model-comparison.v1',status='started',build=pin(args.build_receipt),guest=pin(args.guest_receipt),
           reference=pin(args.reference),reference_run=pin(args.reference_run),configured_model=args.model,command=command,imports=imports,addresses=addresses,muted=True,headless=True,
           guest_memory_or_register_seeds=False,producers=[pin(out/'tools'/p.name) for p in source_paths])
    r['memory_edge_cases']=memory_cases
    if memory_cases:
        from memory_contract import NIDS
        r.update(schema='psprecomp.adopted-memory-edge-comparison.v1',
                 nid_aliases={f'0x{k:08x}':f'0x{v:08x}' for k,v in NIDS.items()},
                 normalization=['Opaque positive UID bijection; distinct lifetimes remain distinct',
                                'Authored caller name pointer relocation',
                                ('Exact free-space returns after legal public setup' if 'memory_start_free' in reference
                                 else 'Legacy discovery only: free-budget deltas from different initialized starting budgets')],
                 limitations=['Kernel callers only; user permission/context not qualified',
                              'Exact elapsed guest time, contention, callbacks and other partitions not qualified',
                              'Not full memory-model or final Slim VSH qualification'])
    core=None;backend=None;events=Ring(64);started=time.perf_counter()
    try:
        with (out/'stdout').open('wb') as stdout,(out/'stderr').open('wb') as stderr:
            core=subprocess.Popen(command,cwd=out,env=env,stdout=stdout,stderr=stderr,creationflags=subprocess.CREATE_NO_WINDOW)
            affinity=ctypes.windll.kernel32.SetProcessAffinityMask;affinity.argtypes=[ctypes.c_void_p,ctypes.c_size_t]
            if not affinity(int(core._handle),15):raise ctypes.WinError()
            r['native_pid']=core.pid;backend=WebSocketBackend(port,core.pid,elf,websocket,events)
            deadline=time.perf_counter()+15
            while True:
                if core.poll() is not None:raise ValueError('SDK caller ended before attachment')
                try:initial=backend.request('cpu.status');break
                except (OSError,TimeoutError):
                    if time.perf_counter()>deadline:raise
                    time.sleep(.05)
            if not initial['stepping']:raise ValueError('Expected unchanged initial boot stop')
            r['identity']=backend.identity;r['profile']=backend.request('native.xmb.profile.read')
            if r['profile']['enabled']:raise ValueError('Disable instruction profiling')
            # Kernel SDK calls may execute through KSEG aliases of the fixed
            # ELF virtual addresses. Observe each alias without changing PC.
            markers=[(addresses['contract_finished']&0x1fffffff)|segment for segment in (0,0x80000000,0xa0000000)]
            r['completion_aliases']=markers;r['initial_threads']=backend.request('hle.thread.list')
            r['initial_modules']=backend.request('hle.module.list')
            for marker in markers:backend.request('cpu.breakpoint.add',address=marker)
            backend.ws.send(json.dumps({'event':'cpu.resume'}));deadline=time.perf_counter()+15
            while True:
                status=backend.request('cpu.status')
                if status['stepping'] and status['pc'] in markers:break
                if core.poll() is not None or time.perf_counter()>deadline:raise ValueError('Natural model caller completion not reached')
                time.sleep(.01)
            r['completion_status']=status
            info=base64.b64decode(backend.request('memory.read',address=addresses['module_info'],size=4)['base64'],validate=True)
            r['module_attributes']=struct.unpack('<I',info)[0]&0xffff
            if not r['module_attributes']&0x1000:raise ValueError('Require authored kernel-module caller')
            if memory_cases:
                from memory_contract import REPORT_BYTES,compare as compare_memory
            report_bytes=REPORT_BYTES if memory_cases else 144
            raw=base64.b64decode(backend.request('memory.read',address=addresses['contract_report'],size=report_bytes)['base64'],validate=True)
            (out/'report.bin').write_bytes(raw)
            rows,differences=compare_memory(reference,raw,args.model) if memory_cases else compare_report(calls,raw)
            r.update(rows=rows,report=pin(out/'report.bin'),differences=differences)
            r['threads']=backend.request('hle.thread.list');r['modules']=backend.request('hle.module.list')
            r['status']='matched' if not r['differences'] else 'mismatched'
    except Exception as exc:r.update(status='failed',error=repr(exc))
    finally:
        if backend:backend.close()
        if core:
            if core.poll() is None:core.terminate()
            core.wait(timeout=10);r.update(exit_code=core.returncode,process_cpu=cpu_times(core))
        r['configuration']=pin(config)
        r['process_output']=[pin(out/n) for n in ('stdout','stderr') if (out/n).is_file()]
        r.update(events=events.read(),wall_seconds=time.perf_counter()-started)
        write(out/'receipt.json',r)
    print(json.dumps({k:r.get(k) for k in ('status','error','differences')}))
    return 0 if r['status']=='matched' else 2


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('build-receipt','guest-receipt','reference','reference-run','websocket-wheel','output'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--model',type=int,choices=(0,1),default=0)
    p.add_argument('--memory-cases',action='store_true',help='Compare bounded original partition-2 edge/lifetime observations')
    raise SystemExit(run(p.parse_args()))
