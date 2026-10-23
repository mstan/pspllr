#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run an isolated, muted upstream XMB foundation; never launch a game.

Uses the authenticated upstream artifact or a receipted pristine source build.
No emulator or firmware is distributed here. The result is donor bring-up
evidence, not native PSPRecomp completion or a qualified whole-system contract.
"""
from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time

REVISION = '31e94fcf68e55d4794e436236dfcde10c817c0fb'
WORKFLOW_RUN = 39973288740
ARTIFACT_ID = 12511535336
EXE_SHA256 = 'c16c74cfb4e5bb7215bf6fdac5944cfb89ede5226d8924cd77126c084eccb386'
MANIFEST_SHA256 = '3ee2aea655c5ddfb46657d76816e7f7bfba3c58300d46b2c9d65ae15a7428086'
SOURCE_PINS = {
    'headless/Headless.cpp': '7e4ed8a3a96f8e18c5b6306878f5df5c4272b69363b64985f69c7bc47b13cc98',
    'Core/CmdLine.cpp': 'ef381be83621033ce5947bebd1f5d2d8df1d2620d9e6946bae82dc954306aff2',
    'Core/HLE/sceKernelModule.cpp': '49a5c051a048991d88d38b04e3c2ae099173a9e1e3fbd3c5ff5cfce978ff778b',
    'Core/HLE/sceChkreg.cpp': '0963c2731b200277f78db424434ccf378ade6f1bb41941e39f91692a7ed775fe',
    'Core/HLE/sceVshBridge.cpp': 'a99fa397d564eb0f9c0abf6a9be4f2affaa962909e1ddc953fe4519be3c83a9f',
    'Core/MIPS/MIPS.cpp': '45aa35e6cd8f44d417c2044160349568759057b5edaaa2b1edf94c0aa4c89bf6',
    'LICENSE.TXT': 'ff265754cbb2e0d3b674f90a79ef5bbaa1f7f1075aec9f5e241524520e5049fa',
}
SHOTS = {6:'game-before.png',10:'utility.png',14:'game-return.png',
         18:'video-category.png',22:'game-after.png'}
PRESSES = '8:0x4000:0.15,12:0x2000:0.15,16:0x80:0.15,20:0x20:0.15'
CONFIG = '''[CPU]
FunctionReplacements=False
[Graphics]
VertexDecJit=False
[Sound]
Enable=True
GameVolume=0
[SystemParam]
PSPModel=0
PSPFirmwareVersion=661
'''


def digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream,'sha256').hexdigest()


def pin(path: Path) -> dict:
    return {'path':str(path.resolve(strict=True)),'sha256':digest(path),
            'bytes':path.stat().st_size}


def write(path: Path, obj: object) -> None:
    path.write_text(json.dumps(obj,indent=2)+'\n',encoding='utf-8',newline='\n')


def checked(path: Path, expected: str) -> Path:
    path=path.resolve(strict=True)
    if digest(path)!=expected:
        raise ValueError('Pinned input changed: '+str(path))
    return path


def cpu_times(child: subprocess.Popen) -> dict:
    class FileTime(ctypes.Structure):
        _fields_=[('low',ctypes.c_uint32),('high',ctypes.c_uint32)]
    values=[FileTime() for _ in range(4)]
    get=ctypes.windll.kernel32.GetProcessTimes
    get.argtypes=[ctypes.c_void_p]+[ctypes.POINTER(FileTime)]*4
    if not get(int(child._handle),*[ctypes.byref(v) for v in values]):
        raise ctypes.WinError()
    seconds=lambda v:((v.high<<32)|v.low)/1e7
    return {'kernel_seconds':seconds(values[2]),'user_seconds':seconds(values[3])}


def run(args) -> dict:
    if os.name!='nt':
        raise ValueError('This frozen artifact is Windows x64; other hosts need a separately qualified build')
    build_receipt = getattr(args, 'build_receipt', None)
    expected_sources = dict(SOURCE_PINS)
    origin = {'kind':'official-artifact','workflow_run':WORKFLOW_RUN,'artifact_id':ARTIFACT_ID}
    if build_receipt is None:
        exe=checked(args.installation/'PPSSPPHeadless.exe',EXE_SHA256)
    else:
        from xmb_build import validate_source
        build=json.loads(build_receipt.read_bytes())
        if (build.get('schema')!='psprecomp.xmb-source-build.v1' or
                build.get('kind') not in ('pristine-interpreter','native-leaf','native-batch') or build.get('exit_code')!=0 or
                build.get('revision')!=REVISION):
            raise ValueError('Expected a successful pinned source-build receipt')
        if build.get('frontend','headless')!='headless':
            raise ValueError('Automated routes accept only a headless build; no desktop launch')
        if Path(build['source_root']).resolve()!=args.source_root.resolve(strict=True):
            raise ValueError('Source build and selected source roots differ')
        exe=checked(args.installation/'PPSSPPHeadless.exe',build['executable']['sha256'])
        if exe!=Path(build['executable']['path']).resolve(strict=True):
            raise ValueError('Source build executable path differs')
        overlay_path = Path(build['overlay']['path']) if build.get('overlay') else None
        if overlay_path:
            checked(overlay_path, build['overlay']['sha256'])
        actual=validate_source(args.source_root.resolve(strict=True),overlay_path)
        if actual['kind']!=build['kind'] or actual['injected_wrong_return']!=build['injected_wrong_return']:
            raise ValueError('Build kind or injection differs from validated sources')
        if actual['injected_wrong_store']!=build.get('injected_wrong_store',False):
            raise ValueError('Store injection differs from validated sources')
        if build['kind'] in ('native-leaf','native-batch'):
            if args.cpu!='interpreter' or build['injected_wrong_return'] or build.get('injected_wrong_store',False):
                raise ValueError('Navigation requires the non-injected interpreter/native-leaf build')
            expected_sources={str(Path(r['path']).relative_to(args.source_root.resolve(strict=True))).replace('\\','/'):r['sha256']
                              for r in actual['selected_source_pins']}
        origin={'kind':build['kind'],'receipt':pin(build_receipt)}
    sources=[pin(checked(args.source_root/n,h)) for n,h in expected_sources.items()]
    manifest_path=checked(args.input_manifest,MANIFEST_SHA256)
    manifest=json.loads(manifest_path.read_bytes())
    # Resolve and validate every source before creating the fresh profile.
    copies=[]
    seen=set()
    for row in manifest['files']:
        rel=Path(row['destination'])
        if not rel.parts or rel.parts[0]!='flash0-decrypted':
            continue
        source=(manifest_path.parent/rel).resolve(strict=True)
        source.relative_to(manifest_path.parent/'flash0-decrypted')
        target=Path('nand/flash0').joinpath(*rel.parts[1:])
        if target in seen:
            raise ValueError('Duplicate staged firmware path')
        seen.add(target)
        copies.append((checked(source,row['sha256']),target,row['sha256']))
    if len(copies)!=407:
        raise ValueError('Expected all 407 owned decrypted flash0 files')
    for name in ['system.dreg','system.ireg']:
        source=(args.flash1_root/'registry'/name).resolve(strict=True)
        copies.append((source,Path('nand/flash1/registry')/name,digest(source)))
    out=args.output.resolve()
    if out.exists():
        raise FileExistsError('Use a fresh profile; preserve previous evidence')
    for protected in [manifest_path.parent,args.flash1_root.resolve(strict=True),
                      args.source_root.resolve(strict=True),args.installation.resolve(strict=True)]:
        if out==protected or protected in out.parents:
            raise ValueError('Profile must be outside the input/source/installation directories')
    for source,_,_ in copies:
        if source==out or out in source.parents:
            raise ValueError('Profile must be separate from owned inputs')
    out.mkdir(parents=True,exist_ok=False)
    shutil.copyfile(Path(__file__),out/'runner.py')
    files=[]
    for source,relative,expected in copies:
        target=out/relative;target.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(source,target)
        checked(target,expected)
        files.append({'source':pin(source),'relative':str(relative),'staged_sha256_before':expected})
    config=out/'fixture.ini';config.write_text(CONFIG,encoding='utf-8',newline='\n')
    env=os.environ.copy()
    redirects={'TEMP':'tmp','TMP':'tmp','APPDATA':'appdata','LOCALAPPDATA':'localappdata',
               'HOME':'home','USERPROFILE':'home','XDG_CACHE_HOME':'cache'}
    for key,name in redirects.items():
        (out/name).mkdir(exist_ok=True);env[key]=str(out/name)
    env['SDL_AUDIODRIVER']='dummy'
    wall_limit=getattr(args,'wall_limit',45)
    priority=getattr(args,'priority','below-normal')
    command=[str(exe),'--vsh','--cpu='+args.cpu,'--graphics=software',
             '--nand='+str(out/'nand'),'--memstick='+str(out/'memstick'),
             '--appendconfig='+str(config),'--timeout-wall='+str(wall_limit),'--timeout-emulated=24',
             '--frame-stats','--screenshot-save=final.png',
             '--screenshot-at='+','.join(f'{t}:{n}' for t,n in SHOTS.items())]
    if args.route=='navigate':
        command.append('--press='+PRESSES)
    receipt={'schema':'psprecomp.xmb-foundation-run.v1','revision':REVISION,
             'build_origin':origin,
             'official_workflow_run':WORKFLOW_RUN if build_receipt is None else None,
             'official_artifact_id':ARTIFACT_ID if build_receipt is None else None,
             'executable':pin(exe),'selected_source_pins':sources,'input_manifest':pin(manifest_path),
             'staged_files':files,'config':pin(config),'runner':pin(out/'runner.py'),
             'command':command,'requested_cpu':args.cpu,'route':args.route,
             'presses':PRESSES if args.route=='navigate' else None,
             'environment':{key:env[key] for key in redirects},'affinity_mask':'0xF',
             'host_priority':priority,'wall_budget_seconds':wall_limit,
             'audio_output_muted':True,'games_or_hardware_used':False,
             'native_product_or_contract_or_performance_qualified':False}
    write(out/'launch.json',receipt)
    started=time.monotonic()
    with (out/'stdout').open('wb') as so,(out/'stderr').open('wb') as se:
        with subprocess.Popen(command,cwd=out,env=env,stdout=so,stderr=se,
                 creationflags=subprocess.CREATE_NO_WINDOW|(subprocess.NORMAL_PRIORITY_CLASS if priority=='normal' else subprocess.BELOW_NORMAL_PRIORITY_CLASS)) as child:
            affinity=ctypes.windll.kernel32.SetProcessAffinityMask
            affinity.argtypes=[ctypes.c_void_p,ctypes.c_size_t]
            if not affinity(int(child._handle),15):
                child.kill();child.wait();raise ctypes.WinError()
            forced=False
            try:code=child.wait(timeout=wall_limit+10)
            except subprocess.TimeoutExpired:
                forced=True;child.kill();code=child.wait()
            cpu=cpu_times(child)
    wall=time.monotonic()-started
    output=(out/'stdout').read_text(errors='replace')
    errors=(out/'stderr').read_text(errors='replace')
    stats=re.search(r'Frame stats: (\d+) flips in (\d+) emulated seconds, wall ([\d.]+)s',output+errors)
    images=[pin(out/n) for n in [*SHOTS.values(),'final.png'] if (out/n).exists()]
    for row in files:
        row['staged_sha256_after']=digest(out/row['relative'])
        if digest(Path(row['source']['path']))!=row['source']['sha256']:
            raise ValueError('Owned input changed during the run')
    complete=(code==0 and not forced and len(images)==6 and stats is not None and int(stats[2])>=23)
    receipt.update(exit_code=code,outer_forced_stop=forced,wall_seconds=wall,process_cpu=cpu,
                   whole_host_average_cpu_percent=100*sum(cpu.values())/wall/(os.cpu_count() or 1),
                   frame_counter=stats.group(0) if stats else None,images=images,
                   observations_complete=complete,visual_and_input_review_required=True,
                   stdout=pin(out/'stdout'),stderr=pin(out/'stderr'))
    write(out/'receipt.json',receipt)
    return receipt


def main() -> int:
    p=argparse.ArgumentParser(description=__doc__)
    for name in ['installation','source-root','input-manifest','flash1-root','output']:
        p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--cpu',choices=['interpreter','jit'],default='interpreter')
    p.add_argument('--route',choices=['navigate','idle'],default='navigate')
    p.add_argument('--build-receipt',type=Path,
                   help='Use a successful pinned pristine/native-leaf build from xmb_build.py')
    p.add_argument('--priority',choices=['below-normal','normal'],default='below-normal')
    p.add_argument('--wall-limit',type=int,choices=[45,90,120],default=45)
    args=p.parse_args()
    try:
        r=run(args)
        print(json.dumps({k:r[k] for k in ['observations_complete','exit_code','wall_seconds',
                                          'process_cpu','whole_host_average_cpu_percent','frame_counter']}))
        return 0 if r['observations_complete'] else 1
    except Exception as e:
        print(type(e).__name__+': '+str(e))
        return 2


if __name__=='__main__':
    raise SystemExit(main())
