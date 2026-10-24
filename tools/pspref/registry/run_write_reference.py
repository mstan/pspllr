# SPDX-License-Identifier: GPL-3.0-or-later
"""Run guarded original Registry integer writes/flushes and fresh file reloads.

Only private file images produced by a terminal original-reference run may be
continued. Every new run initializes a new original module/kernel context.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
from types import SimpleNamespace

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE.parent))
from xmb_foundation import pin,write
from xmb_profile_seed import process_live


def load(name,path):
    spec=importlib.util.spec_from_file_location(name,path)
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    return module


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output',type=Path,required=True)
    p.add_argument('--reference-root',type=Path,default=Path('F:/Projects/psprecomp/jpcsp-reference/20260907-02'))
    p.add_argument('--jdk',type=Path,default=Path('C:/Program Files/Eclipse Adoptium/jdk-17.0.19.10-hotspot'))
    p.add_argument('--seconds',type=int,choices=range(1,181),default=45)
    p.add_argument('--value',type=lambda s:int(s,0),default=0)
    p.add_argument('--read-only',action='store_true')
    p.add_argument('--flash1-from-reference',type=Path)
    p.add_argument('--smoke-only',action='store_true')
    p.add_argument('--inject-helper-word-mismatch',action='store_true')
    args=p.parse_args()
    if not 0<=args.value<=0xffffffff:p.error('Value must be a uint32')
    out=args.output.resolve()
    if out.exists():raise ValueError('Preserve earlier reference evidence; use fresh output')
    base=load('writer_key_recipe',HERE/'run_key_reference.py')
    sources={name:base.require_pin(name,HERE/name,sha) for name,sha in base.SOURCE_SHA256.items()}
    sdk=HERE.parents[3]/'refs/pspsdk/src/registry/pspreg.h'
    base.require_pin('SDK header',sdk,base.PSPSDK_HEADER_SHA256)
    revision=subprocess.run([r'C:\Program Files\Git\mingw64\bin\git.exe','-C',str(sdk.parents[2]),'rev-parse','HEAD'],capture_output=True,text=True,check=True).stdout.strip()
    if revision!=base.PSPSDK_REVISION:raise ValueError('SDK revision differs')
    for protected in (args.reference_root.resolve(),HERE.parent,sdk.parents[2]):
        if out==protected or protected in out.parents or out in protected.parents:
            raise ValueError('Output overlaps retained reference/tool inputs')
    # Resolve the actual input root from the verified reference manifest below;
    # do not assume an output copy can become an arbitrary external mount.
    common_path=HERE/'run_subsystem_reference.py'
    common=load('writer_subsystem_recipe',common_path)
    reference_base=SimpleNamespace(JAR_SHA256=base.JPCSP_JAR_SHA256,BASE_SOURCES=base.REFERENCE_BASE_SOURCES)
    reference_source,inputs,_=common.verify_reference(args.reference_root.resolve(),reference_base)
    baseline=inputs/'hardware-660me-flash1-02/flash1'
    expected={'registry/system.ireg':base.OWNED_SYSTEM_IREG_SHA256,'registry/system.dreg':base.OWNED_SYSTEM_DREG_SHA256}
    def owned_intact():
        return all(hashlib.sha256((baseline/name).read_bytes()).hexdigest()==sha for name,sha in expected.items())
    if not owned_intact():raise ValueError('Owned baseline identity differs')
    seed=None
    if args.flash1_from_reference:
        receipt=args.flash1_from_reference.resolve(strict=True);parent=json.loads(receipt.read_bytes())
        if (parent.get('schema')!='psprecomp.registry.write-reference.v1' or parent.get('exit_code')!=0 or
            parent.get('reference_status')!='complete' or not parent.get('owned_baseline_unchanged') or
            parent.get('flash1_backend')!='pinned-local-vfs' or not parent.get('backend_verified') or receipt.parent.parent!=out.parent or
            parent.get('timed_out') or process_live(parent['started_pid'])):
            raise ValueError('Disk continuation requires a terminal successful original writer reference')
        source=receipt.parent/'work/flash1'
        # Only the same finite file classes as the pinned private Flash1 input;
        # check bounds and reparse attributes before enumerating file hashes.
        source=source.resolve(strict=True)
        for directory in (receipt.parent,receipt.parent/'work',receipt.parent/'work/flash1',source/'registry'):
            if directory.lstat().st_file_attributes&0x400:raise ValueError('Disk continuation reparse point')
        stack=[(source,0)];files=0;size=0;directories=0
        while stack:
            directory,depth=stack.pop();directories+=1
            if depth>12 or directories>64:raise ValueError('Disk continuation directory bound')
            for item in directory.iterdir():
                if item.lstat().st_file_attributes&0x400 or item.name=='.git':raise ValueError('Unsafe disk continuation object')
                if item.is_dir():stack.append((item,depth+1))
                elif item.is_file():files+=1;size+=item.stat().st_size
                else:raise ValueError('Unsupported disk continuation object')
                if files>128 or size>16*1024*1024:raise ValueError('Disk continuation storage bound')
        identities=common.file_identities(source)
        canonical_paths={r['path'] for r in common.file_identities(baseline)}
        if identities!=parent['flash1_after'] or {r['path'] for r in identities}!=canonical_paths:
            raise ValueError('Disk continuation contents differ from original completion evidence')
        if out==source or source in out.parents or out in source.parents:raise ValueError('Output overlaps disk input')
        seed={'receipt':pin(receipt),'files':identities,'source':str(source),'guest_memory_or_save_state':False}
        text=common_path.read_text(encoding='utf-8')
        anchor="    flash1_input = inputs / 'hardware-660me-flash1-02/flash1'\n"
        if text.count(anchor)!=1:raise ValueError('Private disk-selection anchor differs')
        text=text.replace(anchor,anchor+'    flash1_input = args.flash1_seed\n')
        exec(compile(text,str(common_path),'exec'),common.__dict__)
    else:text=common_path.read_text(encoding='utf-8')
    original_loader=common.load_local_module
    selected=load('original_registry_write_fixture',HERE/'write_fixture.py')
    def selected_loader(name,path):
        if name=='pspref_registry_subsystem_base':return reference_base
        if name=='pspref_registry_subsystem_fixture':return selected
        return original_loader(name,path)
    common.load_local_module=selected_loader
    original_java=common.java_base
    def java(*a,**kw):
        return original_java(*a,**kw)+['-Dpsprecomp.registry.write_value='+f'{args.value:x}',
            '-Dpsprecomp.registry.write_read_only='+str(args.read_only).lower(),
            '-Dpsprecomp.registry.flash1_mount='+str(out/'work/flash1')]
    common.java_base=java
    namespace=argparse.Namespace(reference_root=args.reference_root,output=out,seconds=args.seconds,
        mode='scheduled',case='category-lifetime',caller_profile='vsh-created-worker',
        smoke_only=args.smoke_only,inject_helper_word_mismatch=args.inject_helper_word_mismatch,jdk=args.jdk,
        flash1_seed=Path(seed['source']) if seed else None)
    producers={n:(HERE/n).read_bytes() for n in ['run_write_reference.py','write_fixture.py','run_key_reference.py',*base.SOURCE_SHA256]}
    try:result=common.run(namespace)
    except Exception as exc:
        out.mkdir(parents=True,exist_ok=True)
        failed=out/'preparation-tools';failed.mkdir()
        for name,data in producers.items():(failed/name).write_bytes(data)
        write(out/'preparation-failure.json',{'schema':'psprecomp.registry.write-preparation-failure.v1',
            'status':'failed','error':repr(exc),'sources':[pin(failed/n) for n in producers]})
        raise
    tools=out/'writer-tools';tools.mkdir()
    for n,data in producers.items():(tools/n).write_bytes(data)
    backend_sources=[]
    for name in ['HLE/VFS/local/LocalVirtualFile.java','HLE/VFS/local/LocalVirtualFileSystem.java','HLE/modules/IoFileMgrForUser.java']:
        source=reference_source/'src/jpcsp'/name;target=tools/source.name
        target.write_bytes(source.read_bytes());backend_sources.append(pin(target))
    (tools/'selected_subsystem_recipe.py').write_text(text,encoding='utf-8',newline='\n')
    report=json.loads((out/'reference.json').read_bytes()) if (out/'reference.json').exists() else {}
    result.update(schema='psprecomp.registry.write-reference.v1',fixture='original-slideshow-integer-write-flush',
        value=args.value,read_only=args.read_only,disk_continuation=seed,
        reference_status=report.get('status'),reference_error=report.get('error'),
        reference=pin(out/'reference.json') if report else None,owned_baseline_unchanged=owned_intact(),
        writer_sources=[pin(tools/n) for n in [*producers,'selected_subsystem_recipe.py']],
        pinned_base_sources=sources,pspsdk_revision=revision,
        flash1_backend='pinned-local-vfs',backend_sources=backend_sources,
        backend_limits='Existing pinned local VFS handles 0x5001/0x5802; host file persistence, not physical flash power-loss or timing qualification')
    file_entries=[x for x in report.get('registry_calls',[]) if x.get('case')=='writer_file_backend_entry']
    result['backend_verified']=bool(file_entries) and all(
        x.get('same_io_module') and x.get('configured_vfs')=='jpcsp.HLE.VFS.local.LocalVirtualFileSystem' and
        (x['method']!='sceIoIoctl' or x.get('file_backend')=='jpcsp.HLE.VFS.local.LocalVirtualFile') for x in file_entries)
    write(out/'receipt.json',result)
    negative=(args.inject_helper_word_mismatch and report.get('status')=='error' and
        str(report.get('error')).startswith('fixture MIPS helper differs from its hash-bound instruction at ') and
        report.get('scheduled_guest_instructions')==1 and report.get('provider_calls')==[] and report.get('original_export_traces')==[])
    passed=result.get('exit_code')==0 and (args.smoke_only or (report.get('status')=='complete' and result['backend_verified']))
    if not result['owned_baseline_unchanged']:raise ValueError('Owned Registry baseline was modified')
    print(json.dumps({'status':result['reference_status'],'error':result['reference_error'],'operations':len(report.get('registry_operations',[])),'negative':negative,'receipt':str(out/'receipt.json')}))
    return 0 if passed or negative else 2


if __name__=='__main__':raise SystemExit(main())
