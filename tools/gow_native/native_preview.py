#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Prepare a GPU-selected native GoW preview; launching is a separate action."""
import argparse
import copy
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time

ROOT=Path('G:/Temp/Codex/psprecomp/gow-exact-candidate-20261022')
GAME=ROOT/'coroutine-native-root-review-02/receipt.json'
PIN='ef886b037bf936921835f563e03008dea87dfa3e'
SOURCE=ROOT/'upstream'
BASE=ROOT/'gpu-game-build-byte-color-20261027-03/receipt.json'
DISC_SHA='60792a8752fa595ec5ab4726be062d1e8ad0456c9914d2b8b249ef726af3026f'
GIT=Path('C:/Program Files/Git/mingw64/bin/git.exe')


def digest(path):
    result=hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda:stream.read(1024*1024),b''):result.update(chunk)
    return result.hexdigest()


def write_json(path,value):
    path.write_text(json.dumps(value,indent=2)+'\n',encoding='utf-8',newline='\n')


def pin(path):return dict(path=str(path.resolve()),sha256=digest(path))


def once(text,old,new):
    if text.count(old)!=1:raise ValueError('Native preview source anchor changed: '+old[:60])
    return text.replace(old,new,1)


def build(output):
    from build_controller import selected_gpu
    from gpu_source_span import parse_response_inputs
    from sysmem_contract import (PINNED_RT_MAIN_SHA256, PREPARED_SOURCE_HASHES,
        compile_command_from_tlog, run_process, vs_environment)
    output=output.resolve();output.relative_to(ROOT)
    if output==ROOT or output.exists():raise ValueError('Use a fresh private build child')
    source_id=subprocess.check_output([str(GIT),'-C',str(SOURCE),'rev-parse','HEAD']).decode().strip()
    if source_id!=PIN:raise ValueError('Exact-game source revision changed')
    for relative,expected in PREPARED_SOURCE_HASHES.items():
        if digest(SOURCE/relative)!=expected['derived_sha256']:raise ValueError('Prepared source changed: '+relative)
    raw=json.loads(BASE.read_bytes())
    base=selected_gpu(BASE,raw['owned_image_sha256'],GAME)
    original=(SOURCE/'runtime/rt_main.c').read_bytes()
    if hashlib.sha256(original).hexdigest()!=PINNED_RT_MAIN_SHA256:
        raise ValueError('Pinned main changed')
    host_original=subprocess.check_output([str(GIT),'-C',str(SOURCE),'show','HEAD:runtime/rt_host.c'])
    if (SOURCE/'runtime/rt_host.c').read_bytes()!=host_original:raise ValueError('Pinned host changed')
    subprocess.run([str(GIT),'-C',str(SOURCE),'diff','--exit-code','HEAD','--',
        'runtime/psp_rt.h','runtime/rt_internal.h','runtime/rt_kernel.h','runtime/rt_host.h','runtime/rt_gpu.h'],check=True)
    output.mkdir(parents=True)
    shutil.copyfile(__file__,output/'native_preview.py')
    main=once(original.decode(),'*renderer = "soft"','*renderer = "gpu"')
    main=once(main,'    for (int i = 1; i < argc; i++) {',
        '    rt_gpu_opt.vsync = 1; /* Normal owner presentation; guest time is unchanged. */\n'
        '    for (int i = 1; i < argc; i++) {')
    main=once(main,'    if (extract) {',
        '    if (strcmp(renderer, "gpu")) return 2; /* Build-selected implementation. */\n    if (extract) {')
    host=once(host_original.decode(),'SDL_CreateWindow("God of War (PSP native port)",',
        'SDL_CreateWindow("God of War: Chains of Olympus",')
    host=once(host,
        '        snprintf(title, sizeof(title), "God of War (PSP native port)  |  %.1f fps  |  frame %llu", fps, (unsigned long long)frame);',
        '        snprintf(title, sizeof(title), "%s", "God of War: Chains of Olympus");')
    paths={'rt_main':output/'rt_main.c','rt_host':output/'rt_host.c'}
    for name,text in [('rt_main',main),('rt_host',host)]:paths[name].write_text(text,encoding='utf-8',newline='\n')
    for row in base['headers']:
        source=Path(row['path'])
        if digest(source)!=row['sha256']:raise ValueError('Renderer header changed')
        shutil.copyfile(source,output/source.name)
    env=os.environ.copy()
    for key in ('CL','_CL_','LINK','_LINK_'):env.pop(key,None)
    env,compiler,linker=vs_environment(output,env)
    for key in ('TEMP','TMP','APPDATA','LOCALAPPDATA'):
        path=output/key.lower();path.mkdir(exist_ok=True);env[key]=str(path)
    cwd=SOURCE/'build/cmake_full';tlog=cwd/'gow_rt.dir/Release/gow_rt.tlog/CL.command.1.tlog'
    replacements={};commands=[]
    for stem,path in paths.items():
        command,_=compile_command_from_tlog(tlog,SOURCE/'runtime'/f'{stem}.c',path,output,stem=stem)
        command[0]=str(compiler);run_process(command,cwd=cwd,env=env,output=output,label='compile-'+stem)
        commands.append(command)
        old=next(row for row in base['linked_inputs'] if Path(row['path']).name==stem+'.obj')
        replacements[old['path']]=output/(stem+'.obj')
    lines=Path(base['response']['path']).read_text().splitlines()
    for old,new in replacements.items():
        indices=[i for i,line in enumerate(lines) if i and (cwd/line.strip().strip('"')).resolve()==Path(old).resolve()]
        if len(indices)!=1:raise ValueError('Native preview link anchor changed')
        lines[indices[0]]='"'+str(new)+'"'
    response='\n'.join(lines)+'\n'
    for option,ext in [('OUT','exe'),('PDB','pdb'),('IMPLIB','lib')]:
        response,n=re.subn(r'(?i)/'+option+r':"[^"\n]+"',lambda _:'/'+option+':"'+str(output/('gow-native.'+ext))+'"',response,count=1)
        if n!=1:raise ValueError('Native preview linker output changed')
    rsp=output/'link.rsp';rsp.write_text(response,encoding='utf-8',newline='\n')
    linked=copy.deepcopy(base['linked_inputs'])
    for row in linked:
        if row['path'] in replacements:row.update(pin(replacements[row['path']]))
        if digest(Path(row['path']))!=row['sha256']:raise ValueError('Native preview input changed')
    if {str(p).casefold() for p in parse_response_inputs(response,cwd)}!={row['path'].casefold() for row in linked}:
        raise ValueError('Unexpected preview link closure')
    run_process([str(linker),'/MACHINE:X64','@'+str(rsp)],cwd=cwd,env=env,output=output,label='link')
    for row in linked:
        if digest(Path(row['path']))!=row['sha256']:raise ValueError('Preview input changed while linking')
    result=dict(base,executable=str(output/'gow-native.exe'),executable_sha256=digest(output/'gow-native.exe'),
        linked_inputs=linked,response=pin(rsp),producer=pin(output/'native_preview.py'),unchanged_direct_inputs=128,
        native_preview=dict(base=pin(BASE),sources=[pin(p) for p in paths.values()],compile_commands=commands,
            renderer='gpu',vsync_default=True,normal_guest_pacing='unchanged original window idle hook',
            clean_window_title=True,game_or_window_launched=False),
        scope='Experimental native GPU preview; reached contracts/gameplay/presentation/audio remain unqualified')
    result.pop('link',None);write_json(output/'receipt.json',result)
    return dict(status='built',receipt=str(output/'receipt.json'))


def prepare(build_path,image,disc,output):
    build_path=build_path.resolve(strict=True);data=json.loads(build_path.read_bytes())
    image_identity=pin(image);disc_identity=pin(disc)
    if data.get('native_preview',{}).get('renderer')!='gpu' or image_identity['sha256']!=data['owned_image_sha256'] or disc_identity['sha256']!=DISC_SHA:
        raise ValueError('Use the explicit native GPU build and matching owned US inputs')
    for row in data['linked_inputs']+[data['response']]+data['native_preview']['sources']:
        if digest(Path(row['path']))!=row['sha256']:raise ValueError('Native preview build input changed')
    if digest(Path(data['executable']))!=data['executable_sha256']:raise ValueError('Native executable changed')
    output=output.resolve();output.relative_to(ROOT)
    protected=[SOURCE,Path(data['executable']).parent,image.resolve(),disc.resolve()]
    if output==ROOT or output.exists() or any(output==p or p in output.parents or output in p.parents for p in protected):
        raise ValueError('Use a fresh separate private profile')
    output.mkdir(parents=True);(output/'ms0').mkdir()
    shutil.copyfile(__file__,output/'launcher.py')
    record=dict(schema='psprecomp.gow.native-preview-profile.v1',build=pin(build_path),
        executable=dict(path=data['executable'],sha256=data['executable_sha256']),image=image_identity,disc=disc_identity,
        launcher=pin(output/'launcher.py'),profile_root=str(output),windowed=True,normal_audio=True,application_launched=False)
    write_json(output/'prepared.json',record)
    (output/'OWNER-CHECKS.md').write_text('''# God of War native GPU preview

All checks remain unverified. This is an early development candidate.
Use an SDL-compatible controller: left stick moves; A/B/X/Y map to PSP Cross/
Circle/Square/Triangle; shoulders/triggers map to L/R; Back is SELECT Pause;
Start is PowerUp. Keyboard: I/J/K/L analog movement, Z/X/A/S face buttons,
Q/W shoulders, V SELECT Pause, Enter Start, arrows D-pad.

Check title/New Game/difficulty, Attica movement and attacks, enemy defeat,
natural progression, pause/return and death/checkpoint return. Record failures
and audio/rendering problems here. Do not count movie/menu time as active play.
Native save/reload, two five-minute routes and full HLE/LLE remain unqualified.
Close the normal window to exit. This profile's ms0 persists across launches;
no owner saves have been imported. No cheats, fast-forward or movie skip are set.
''',encoding='utf-8',newline='\n')
    return dict(status='prepared',profile=str(output),application_launched=False)


def launch(profile,check_only=False):
    profile=profile.resolve(strict=True);profile.relative_to(ROOT)
    if profile==ROOT:raise ValueError('Use the prepared child profile')
    data=json.loads((profile/'prepared.json').read_bytes())
    if data.get('schema')!='psprecomp.gow.native-preview-profile.v1' or Path(data['profile_root'])!=profile:
        raise ValueError('Invalid private preview profile')
    for name in ('build','executable','image','disc','launcher'):
        row=data[name]
        if digest(Path(row['path']))!=row['sha256']:raise ValueError('Prepared preview changed: '+name)
    if check_only:return dict(status='ready',application_launched=False,windowed=True,normal_audio=True)
    env=os.environ.copy()
    for key in list(env):
        if key.upper().startswith(('RT_','PSPRECOMP_','PSPWEB_')) or key.upper() in ('SDL_AUDIODRIVER','SDL_VIDEODRIVER','SDL_AUDIO_DRIVER','SDL_VIDEO_DRIVER','GOW_SKIP_MOVIES','PSP_SKIP_MOVIES'):
            env.pop(key,None)
    for key,name in [('TEMP','tmp'),('TMP','tmp'),('APPDATA','appdata'),('LOCALAPPDATA','localappdata')]:
        (profile/name).mkdir(exist_ok=True);env[key]=str(profile/name)
    env['RT_GE_THREADS']='2'
    session=profile/'runs'/(time.strftime('%Y%m%dT%H%M%S')+'-'+str(time.time_ns()));session.mkdir(parents=True)
    command=[data['executable']['path'],'--image',data['image']['path'],'--disc',data['disc']['path'],
        '--boot','--window','--scale','2','--gpu-driver','vulkan','--ms0',str(profile/'ms0'),
        '--record-input',str(session/'actual-input.txt'),'--perf-csv',str(session/'perf.csv')]
    record=dict(schema='psprecomp.gow.native-preview-launch.v1',command=command,prepared=pin(profile/'prepared.json'),
        windowed=True,normal_audio=True,renderer='gpu',status='running',no_cheats_or_content_bypass=True)
    with (session/'stdout').open('wb') as out,(session/'stderr').open('wb') as err:
        started=time.monotonic()
        child=subprocess.Popen(command,cwd=profile,env=env,stdout=out,stderr=err,creationflags=subprocess.CREATE_NO_WINDOW)
        record['pid']=child.pid;write_json(session/'launch.json',record)
        record.update(exit_code=child.wait(),status='closed' if child.returncode==0 else 'failed')
        stamps=[wintypes.FILETIME() for _ in range(4)]
        get_times=ctypes.windll.kernel32.GetProcessTimes
        get_times.argtypes=[wintypes.HANDLE]+[ctypes.POINTER(wintypes.FILETIME)]*4
        if get_times(int(child._handle),*[ctypes.byref(value) for value in stamps]):
            ticks=[(value.dwHighDateTime<<32)|value.dwLowDateTime for value in stamps]
            elapsed=(ticks[1]-ticks[0])/1e7;cpu=(ticks[2]+ticks[3])/1e7
            record.update(process_cpu_seconds=cpu,process_lifetime_seconds=elapsed,
                average_machine_cpu_percent=100*cpu/max(elapsed,1e-6)/(os.cpu_count() or 1),
                cpu_measurement_scope='All owned-process threads over whole run, including menus; average, not peak')
        record['wall_seconds']=time.monotonic()-started
    write_json(session/'receipt.json',record)
    return record


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action',choices=['build','prepare','check','launch'])
    for name in ('output','build-receipt','image','disc','profile'):parser.add_argument('--'+name,type=Path)
    args=parser.parse_args()
    required={'build':['output'],'prepare':['build_receipt','image','disc','output'],'check':['profile'],'launch':['profile']}
    for name in required[args.action]:
        if getattr(args,name) is None:parser.error('Missing --'+name.replace('_','-'))
    if args.action=='build':result=build(args.output)
    elif args.action=='prepare':result=prepare(args.build_receipt,args.image,args.disc,args.output)
    else:result=launch(args.profile,args.action=='check')
    print(json.dumps(result))
