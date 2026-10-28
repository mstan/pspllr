#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Launch only owned XMB in a fresh windowed profile; no game inputs accepted.

Owner launches have normal audio. Automated validation must pass --mute.
Firmware, registry, executable, settings and process costs remain in a private
receipt directory. Closing the window ends the launcher normally.
"""
from __future__ import annotations

import argparse
import ctypes
from datetime import datetime,timezone
import json
import os
from pathlib import Path
import shutil
import subprocess
import time
import uuid

from xmb_build import REVISION, validate_build, git
from xmb_foundation import MANIFEST_SHA256, checked, cpu_times, pin, write


def run(args):
    if os.name != 'nt':
        raise ValueError('This qualified build recipe requires Windows')
    build = json.loads(args.build_receipt.read_bytes())
    if (build.get('schema') != 'psprecomp.xmb-source-build.v1' or build.get('exit_code') != 0
            or build.get('frontend') != 'desktop' or build.get('revision') != REVISION
            or build.get('injected_wrong_return') or build.get('injected_wrong_store')):
        raise ValueError('Expected a successful non-injected pinned desktop build')
    build=validate_build(args.build_receipt,'desktop')
    overlay=json.loads(Path(build['overlay']['path']).read_bytes()) if build.get('overlay') else {}
    graphics=overlay.get('native_frame_backend','software')
    if graphics not in ('software','d3d11'):raise ValueError('Unknown prepared frame implementation')
    native=build['kind'] in ('xmb-aot','xmb-live') and not overlay.get('reference',True)
    root = Path(build['source_root']).resolve(strict=True)
    exe = checked(Path(build['executable']['path']), build['executable']['sha256'])
    foundation = json.loads(args.foundation_receipt.read_bytes())
    if foundation.get('schema') != 'psprecomp.xmb-foundation-run.v1' or not foundation.get('observations_complete'):
        raise ValueError('Expected a complete owned-input foundation receipt')
    manifest = checked(Path(foundation['input_manifest']['path']), MANIFEST_SHA256)
    copies = []
    for row in foundation['staged_files']:
        rel = Path(row['relative'])
        if rel.is_absolute() or '..' in rel.parts or rel.parts[:2] not in (('nand','flash0'),('nand','flash1')):
            raise ValueError('Invalid owned input destination')
        copies.append((checked(Path(row['source']['path']),row['source']['sha256']),rel,row['source']['sha256']))
    if len(copies) != 409 or len({str(r) for _,r,_ in copies}) != 409:
        raise ValueError('Expected all 409 owned firmware and registry inputs')
    out = args.output.resolve()
    protected = [root,exe.parent,manifest.parent,args.foundation_receipt.resolve().parent,
                 *[p.parent for p,_,_ in copies]]
    if out.exists() or any(out == p or p in out.parents or out in p.parents for p in protected):
        raise ValueError('Use a fresh profile separate from owned inputs and builds')
    out.mkdir(parents=True)
    shutil.copyfile(__file__,out/'launcher.py')
    for source,rel,sha in copies:
        dest = out/rel; dest.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(source,dest); checked(dest,sha)
    volume = 0 if args.mute else 100
    config = out/'xmb.ini'
    config.write_text(f'''[General]
FirstRun=False
CheckForNewVersion=False
EnableLogging=False
DiscordPresence=False
WindowWidth=960
WindowHeight=544
WindowSizeState=0
ShowMenuBar=False
PauseMenuExitsEmulator=True
[CPU]
FunctionReplacements=False
[Graphics]
GraphicsBackend=2
SoftwareRenderer={str(graphics=='software')}
VertexDecJit=False
FullScreen=False
FrameSkip=0
AutoFrameSkip=False
VerticalSync=True
[Sound]
Enable=True
GameVolume={volume}
[SystemParam]
PSPModel=0
PSPFirmwareVersion=661
''',encoding='utf-8',newline='\n')
    env = os.environ.copy()
    for key,name in [('TEMP','tmp'),('TMP','tmp'),('APPDATA','appdata'),
                     ('LOCALAPPDATA','localappdata'),('HOME','home'),('USERPROFILE','home')]:
        (out/name).mkdir(exist_ok=True); env[key] = str(out/name)
    command = [str(exe),'--vsh','--windowed','--pause-menu-exit','--cpu=interpreter','--config='+str(config),
               '--controlconfig='+str(out/'controls.ini'),'--memstick='+str(out/'memstick'),
               '--nand='+str(out/'nand')]
    record = {'schema':'psprecomp.xmb-desktop.v1','build':pin(args.build_receipt),
              'foundation':pin(args.foundation_receipt),'launcher':pin(out/'launcher.py'),
              'command':command,'configuration_before':pin(config),'muted':args.mute,
              'cpu':'static_native_with_interpreted_residual' if native else 'interpreter',
              'software_ge':graphics=='software','graphics_backend':graphics,
              'frame_service':overlay.get('frame_service'),'windowed':True,'host_affinity':'0xF',
              'input_method':'real keyboard/controller; no emulated button script',
              'owned_inputs':[{'source':pin(p),'relative':str(r)} for p,r,_ in copies],
              'games_or_hardware_used':False,'status':'prepared' if args.prepare_only else 'launched'}
    write(out/'launch.json',record)
    if args.prepare_only:
        record['schema']='psprecomp.xmb-prepared-desktop.v1'
        record['profile_root']=str(out)
        if build.get('frozen_sources'):
            # Full recipe regeneration just passed above. Bind its immutable
            # result so a normal launch rehashes artifacts rather than running
            # the static compiler again before opening the menu.
            record['build_validation']={'schema':'psprecomp.prevalidated-frozen-build.v1',
                'receipt_sha256':record['build']['sha256'],
                'source_count':len(build['frozen_sources'])}
        tools=out/'tools';tools.mkdir()
        names=['xmb_desktop.py','xmb_build.py','xmb_foundation.py','xmb_delivery_overlay.py','xmb_native_leaf.py','xmb_batch.py']
        if build['kind'] in ('xmb-aot','xmb-live'):names.append('xmb_aot.py')
        if build['kind']=='xmb-live':names.extend(['xmb_live_overlay.py','xmb_frame_service.py'])
        for name in names:shutil.copyfile(Path(__file__).with_name(name),tools/name)
        record['launcher_producers']=[pin(tools/name) for name in names]
        write(out/'prepared.json',record)
        return record
    affinity = ctypes.windll.kernel32.SetProcessAffinityMask
    affinity.argtypes = [ctypes.c_void_p,ctypes.c_size_t]
    started = time.monotonic()
    with (out/'stdout').open('wb') as so, (out/'stderr').open('wb') as se:
        with subprocess.Popen(command,cwd=out,env=env,stdout=so,stderr=se) as child:
            record['pid'] = child.pid
            if not affinity(int(child._handle),15):
                child.kill(); child.wait(); raise ctypes.WinError()
            write(out/'launch.json',record)
            try:
                code = child.wait(timeout=args.wall_limit)
                record['status'] = 'closed' if code == 0 else 'failed'
            except subprocess.TimeoutExpired:
                child.terminate(); code = child.wait(timeout=20)
                record['status'] = 'wall_limit'
            record.update(exit_code=code,wall_seconds=time.monotonic()-started,process_cpu=cpu_times(child))
    for p,rel,sha in copies:
        checked(p,sha)
    record.update(configuration_after=pin(config),stdout=pin(out/'stdout'),stderr=pin(out/'stderr'))
    write(out/'receipt.json',record)
    return record


def prepared_build(prepared, build_path):
    proof=prepared.get('build_validation')
    if proof is None:return validate_build(build_path,'desktop')
    if (proof.get('schema')!='psprecomp.prevalidated-frozen-build.v1' or
        proof.get('receipt_sha256')!=prepared['build']['sha256']):
        raise ValueError('Prepared build validation identity differs')
    checked(build_path,proof['receipt_sha256'])
    build=json.loads(build_path.read_bytes())
    if (build.get('schema')!='psprecomp.xmb-source-build.v1' or build.get('exit_code')!=0 or
        build.get('frontend')!='desktop' or build.get('revision')!=REVISION or
        not build.get('frozen_sources') or len(build['frozen_sources'])!=proof['source_count']):
        raise ValueError('Prepared frozen build differs')
    if git(Path(build['source_root']),'rev-parse','HEAD')!=REVISION:
        raise ValueError('Prepared source history changed')
    for row in build['frozen_sources']:
        source=build_path.parent/'sources'/row['relative']
        if source.resolve()!=Path(row['file']['path']).resolve():raise ValueError('Prepared source path differs')
        checked(source,row['file']['sha256'])
    for name in ('builder','overlay','executable'):
        row=build.get(name)
        if row:checked(Path(row['path']),row['sha256'])
    return build


def launch_prepared(args):
    """Reuse the owner's private profile; never restage or reset its Registry."""
    out=args.prepared_profile.resolve(strict=True)
    prepared=json.loads((out/'prepared.json').read_bytes())
    if prepared.get('schema')!='psprecomp.xmb-prepared-desktop.v1' or Path(prepared['profile_root']).resolve()!=out:
        raise ValueError('Invalid prepared XMB profile')
    build_path=checked(Path(prepared['build']['path']),prepared['build']['sha256'])
    build=prepared_build(prepared,build_path)
    if build.get('injected_wrong_return') or build.get('injected_wrong_store'):
        raise ValueError('A fault build cannot be owner-facing')
    exe=checked(Path(build['executable']['path']),build['executable']['sha256'])
    foundation_path=checked(Path(prepared['foundation']['path']),prepared['foundation']['sha256'])
    baseline=json.loads(foundation_path.read_bytes())['staged_files']
    if (len(prepared['owned_inputs'])!=409 or
        {r['relative']:r['source']['sha256'] for r in prepared['owned_inputs']}!=
        {r['relative']:r['source']['sha256'] for r in baseline}):
        raise ValueError('Prepared input coverage differs from the owned baseline')
    for row in prepared['launcher_producers']:checked(Path(row['path']),row['sha256'])
    for row in prepared['owned_inputs']:
        rel=Path(row['relative'])
        if '..' in rel.parts or rel.is_absolute() or rel.parts[:2] not in (('nand','flash0'),('nand','flash1')):
            raise ValueError('Invalid prepared owned-input path')
        # Flash1 Registry is intentionally persistent and may change in XMB.
        if rel.parts[:2]==('nand','flash0'):checked(out/rel,row['source']['sha256'])
    if args.check_prepared:
        return {'status':'ready','prepared':pin(out/'prepared.json'),'executable':pin(exe),
                'windowed':True,'application_launched':False,'desktop_qa_pending':True}
    launch=out/'runs'/(datetime.now(timezone.utc).strftime('%Y%m%dT%H%M%SZ')+'-'+uuid.uuid4().hex[:8])
    launch.mkdir(parents=True)
    env=os.environ.copy()
    for key,name in [('TEMP','tmp'),('TMP','tmp'),('APPDATA','appdata'),('LOCALAPPDATA','localappdata'),('HOME','home'),('USERPROFILE','home')]:
        (out/name).mkdir(exist_ok=True);env[key]=str(out/name)
    command=[str(exe),'--vsh','--windowed','--pause-menu-exit','--cpu=interpreter','--config='+str(out/'xmb.ini'),
             '--controlconfig='+str(out/'controls.ini'),'--memstick='+str(out/'memstick'),'--nand='+str(out/'nand')]
    if args.mute:
        mute=launch/'mute.ini';mute.write_text('[Sound]\nGameVolume=0\n',encoding='utf-8')
        command.append('--appendconfig='+str(mute))
    record={'schema':'psprecomp.xmb-prepared-launch.v1','prepared':pin(out/'prepared.json'),
            'build':pin(build_path),'command':command,'muted_override':args.mute,'windowed':True,
            'games_or_hardware_used':False,'status':'launched'}
    write(launch/'launch.json',record)
    started=time.monotonic();affinity=ctypes.windll.kernel32.SetProcessAffinityMask
    affinity.argtypes=[ctypes.c_void_p,ctypes.c_size_t]
    with (launch/'stdout').open('wb') as so,(launch/'stderr').open('wb') as se:
        with subprocess.Popen(command,cwd=out,env=env,stdout=so,stderr=se) as child:
            if not affinity(int(child._handle),15):child.kill();child.wait();raise ctypes.WinError()
            try:
                code=child.wait(timeout=args.wall_limit);record['status']='closed' if code==0 else 'failed'
            except subprocess.TimeoutExpired:
                child.terminate();code=child.wait(timeout=20);record['status']='wall_limit'
            record.update(exit_code=code,wall_seconds=time.monotonic()-started,process_cpu=cpu_times(child))
    record.update(stdout=pin(launch/'stdout'),stderr=pin(launch/'stderr'))
    write(launch/'receipt.json',record);return record


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ['build-receipt','foundation-receipt','output']:
        p.add_argument('--'+name,type=Path)
    p.add_argument('--prepare-only',action='store_true',help='Stage a persistent owner profile without starting an app')
    p.add_argument('--prepared-profile',type=Path,help='Launch an existing prepared profile without resetting its settings')
    p.add_argument('--check-prepared',action='store_true',help='Validate a prepared profile without starting an app')
    p.add_argument('--mute',action='store_true')
    p.add_argument('--wall-limit',type=int,choices=range(30,301),help='Bound automated validation; omitted for owner use')
    args=p.parse_args()
    try:
        if args.prepared_profile:
            if args.prepare_only or args.build_receipt or args.foundation_receipt or args.output:
                raise ValueError('Select an existing prepared profile or a fresh preparation')
            result=launch_prepared(args)
        else:
            if args.check_prepared:raise ValueError('--check-prepared requires --prepared-profile')
            if not all([args.build_receipt,args.foundation_receipt,args.output]):
                raise ValueError('Fresh preparation requires build, foundation and output paths')
            result=run(args)
        print(json.dumps({k:result.get(k) for k in ['status','wall_seconds','process_cpu']}))
        return 0 if result['status'] in ('closed','prepared','ready') else 1
    except Exception as exc:
        print(type(exc).__name__+': '+str(exc)); return 2


if __name__=='__main__': raise SystemExit(main())
