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
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

from xmb_build import REVISION, validate_source
from xmb_foundation import MANIFEST_SHA256, checked, cpu_times, pin, write


def run(args):
    if os.name != 'nt':
        raise ValueError('This qualified build recipe requires Windows')
    build = json.loads(args.build_receipt.read_bytes())
    if (build.get('schema') != 'psprecomp.xmb-source-build.v1' or build.get('exit_code') != 0
            or build.get('frontend') != 'desktop' or build.get('revision') != REVISION
            or build.get('injected_wrong_return') or build.get('injected_wrong_store')):
        raise ValueError('Expected a successful non-injected pinned desktop build')
    root = Path(build['source_root']).resolve(strict=True)
    overlay = checked(Path(build['overlay']['path']), build['overlay']['sha256']) if build.get('overlay') else None
    actual = validate_source(root, overlay, 'desktop')
    if actual['kind'] != build['kind']:
        raise ValueError('Current source selection differs from desktop build')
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
[CPU]
FunctionReplacements=False
[Graphics]
GraphicsBackend=2
SoftwareRenderer=True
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
    command = [str(exe),'--vsh','--windowed','--cpu=interpreter','--config='+str(config),
               '--controlconfig='+str(out/'controls.ini'),'--memstick='+str(out/'memstick'),
               '--nand='+str(out/'nand')]
    record = {'schema':'psprecomp.xmb-desktop.v1','build':pin(args.build_receipt),
              'foundation':pin(args.foundation_receipt),'launcher':pin(out/'launcher.py'),
              'command':command,'configuration_before':pin(config),'muted':args.mute,
              'cpu':'interpreter','software_ge':True,'windowed':True,'host_affinity':'0xF',
              'input_method':'real keyboard/controller; no emulated button script',
              'owned_inputs':[{'source':pin(p),'relative':str(r)} for p,r,_ in copies],
              'games_or_hardware_used':False,'status':'launched'}
    write(out/'launch.json',record)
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


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ['build-receipt','foundation-receipt','output']:
        p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--mute',action='store_true')
    p.add_argument('--wall-limit',type=int,choices=range(30,301),help='Bound automated validation; omitted for owner use')
    args=p.parse_args()
    try:
        result=run(args)
        print(json.dumps({k:result[k] for k in ['status','wall_seconds','process_cpu']}))
        return 0 if result['status']=='closed' else 1
    except Exception as exc:
        print(type(exc).__name__+': '+str(exc)); return 2


if __name__=='__main__': raise SystemExit(main())
