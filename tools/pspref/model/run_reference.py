# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the original getter after the qualified bootstrap, without model seeds."""
import argparse
import importlib.util
import json
from pathlib import Path
import shutil
import sys

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from xmb_foundation import checked,pin,write
from fixture import source,base_bytes,BASE_SHA,BASE_REVISION

RECIPE_SHA='f37471a76f6e880e05f200672e2ce52ac1a8698c4b00ffa0bf06b9974b13df2e'
REBOOT_SOURCE_SHA='f2a437b5e993ce82154c6b584e4206e503461f11eb8e144aacb63d3aa95fbc82'
CONSUMER_SHA='f325cee62aff5a6da033e267b7383d0c83239aec6d0560788001051035c6aac9'


def run(args):
    recipe_bytes=base_bytes('run_reference.py',RECIPE_SHA)
    driver_bytes=base_bytes('SysMemContractReference.java',BASE_SHA)
    out=args.output.resolve();tools=out.with_name(out.name+'-tools')
    reference=args.reference_root.resolve(strict=True)
    if out.exists() or tools.exists():raise ValueError('Preserve evidence; use fresh output')
    if any(p==reference or reference in p.parents or p in reference.parents for p in (out,tools)):
        raise ValueError('Output overlaps reference inputs')
    if args.memory_free_bytes and not args.memory_cases:raise ValueError('Public free extent requires memory cases')
    span=0x01800000 if args.model==0 else 0x03000000
    if args.memory_free_bytes and (not 8192<=args.memory_free_bytes<=span or args.memory_free_bytes%256):
        raise ValueError('Invalid declared public free extent')
    java=source(args.boundary,args.partition_info,args.memory_cases,args.memory_free_bytes)
    tools.mkdir(parents=True)
    (tools/'SysMemContractReference.java').write_text(java,encoding='utf-8',newline='\n')
    (tools/'base_input_recipe.py').write_bytes(recipe_bytes)
    (tools/'base_driver.java').write_bytes(driver_bytes)
    recipe=recipe_bytes.decode('utf-8')
    # Keep the qualified recipe's pinned inputs/observer, with an explicit
    # hardware selection and the owner's current C: storage policy.
    for before,after in (
        ("    if output.drive.upper() == 'C:':\n        raise ValueError('Reference output and all caches must reside outside C:')\n",''),
        ("'emu.model=0\\nemu.compiler=1",f"'emu.model={args.model}\\nemu.compiler=1"),
    ):
        if recipe.count(before)!=1:raise ValueError('Frozen model recipe anchor differs')
        recipe=recipe.replace(before,after)
    model_inputs=[]
    if args.entry_stage=='loadexec':
        manifest=reference/'inputs-01/input-manifest.json'
        suffix=f'_{args.model+1:02d}g'
        for row in json.loads(manifest.read_bytes())['files']:
            relative=Path(row['destination'])
            if relative.parts[0]!='flash0-wrapped' or suffix not in relative.name:continue
            if relative.is_absolute() or '..' in relative.parts:raise ValueError('Unsafe model input')
            raw=checked(reference/'inputs-01'/relative,row['sha256'])
            model_inputs.append(dict(relative=relative.relative_to('flash0-wrapped').as_posix(),source=pin(raw)))
        if not any(r['relative']==f'kd/loadexec{suffix}.prx' for r in model_inputs):raise ValueError('Owned model loadexec input missing')
        (tools/'model-paths.txt').write_text(''.join(r['relative']+'\n' for r in model_inputs),encoding='utf-8',newline='\n')
        shutil.copyfile(Path(__file__).with_name('StageModelInputs.java'),tools/'StageModelInputs.java')
        consumer=checked(reference/'cmd8-root-verification/JpcspCmd8ConsumerValidate.java',CONSUMER_SHA)
        shutil.copyfile(consumer,tools/'JpcspCmd8ConsumerValidate.java')
        # Select the reference's existing model-specific loader, not a new
        # kernel implementation or a seeded original model cache.
        before="    patches = {\n"
        observer='jpcsp.trace.SysMemContractReference.bootstrapStage'
        reboot_patches=[
            ('    private int getBestBootMethod() {',
             '    private int getBestBootMethod() {\n        if (Boolean.getBoolean("psprecomp.contract.loadexec")) return BOOT_LOADEXEC_PRX;'),
            ('int bootMethod = getBestBootMethod();',
             'int bootMethod = getBestBootMethod();\n        '+observer+'("selected", Model.getGeneration() - 1, MemoryMap.SIZE_RAM);'),
            ('TPointer kl4eDecompress = getKl4eDecompress(kl4eBaseAddress);',
             observer+'("kl4e-enter", 0, 0);\n        TPointer kl4eDecompress = getKl4eDecompress(kl4eBaseAddress);\n        '+observer+'("kl4e-ready", kl4eDecompress == null ? 0 : kl4eDecompress.getAddress(), 0);'),
            ('TPointer kl3eDecompress = getKl3eDecompress(kl3eBaseAddress, kl4eDecompress, tempBuffer, tempBufferSize);',
             'TPointer kl3eDecompress = getKl3eDecompress(kl3eBaseAddress, kl4eDecompress, tempBuffer, tempBufferSize);\n        '+observer+'("kl3e-ready", kl3eDecompress == null ? 0 : kl3eDecompress.getAddress(), 0);'),
            ('loadexecBuffer = prxEngine.DecryptAndUncompressPRX(loadexecBuffer, loadexecBuffer.length, true, null, kl4eDecompress, tempBuffer, tempBufferSize);',
             'loadexecBuffer = prxEngine.DecryptAndUncompressPRX(loadexecBuffer, loadexecBuffer.length, true, null, kl4eDecompress, tempBuffer, tempBufferSize);\n        '+observer+'("loadexec-ready", loadexecBuffer == null ? -1 : loadexecBuffer.length, 0);'),
            ('rebootBuffer = prxEngine.DecryptAndUncompressPRX(rebootBuffer, rebootLength, false, null);',
             'rebootBuffer = prxEngine.DecryptAndUncompressPRX(rebootBuffer, rebootLength, false, null);\n        '+observer+'("reboot-ready", rebootBuffer == null ? -1 : rebootBuffer.length, 0);'),
            ('interpreter.run(kl3eDecompress.getAddress());',
             'interpreter.run(kl3eDecompress.getAddress());\n            '+observer+'("reboot-expanded", processor.cpu._v0, 0);'),
            ('sceLoadCoreBootInfo.write(sceLoadCoreBootInfoAddr);',
             'sceLoadCoreBootInfo.write(sceLoadCoreBootInfoAddr);\n        '+observer+'("reboot-arguments", sceLoadCoreBootInfo.model, sceLoadCoreBootInfo.memSize);'),
            ('    \t// This will set the Log4j MDC values for the root thread',
             '        '+observer+'("loader-return", result ? 1 : 0, bootMethod);\n        if (!result) System.exit(4);\n    \t// This will set the Log4j MDC values for the root thread'),
        ]
        after=("    BASE_SOURCES['src/jpcsp/HLE/modules/reboot.java'] = "+repr(REBOOT_SOURCE_SHA)+"\n"
               "    patches = {\n        'jpcsp/HLE/modules/reboot.java': "+repr(reboot_patches)+",\n")
        if recipe.count(before)!=1:raise ValueError('Boot-stage selector anchor differs')
        recipe=recipe.replace(before,after)
        before="'-Dpsprecomp.trace.file=' + str(output / 'boot-boundaries.jsonl'),"
        if recipe.count(before)!=1:raise ValueError('Boot-stage property anchor differs')
        recipe=recipe.replace(before,"'-Dpsprecomp.contract.loadexec=true', "+before)
        before='    sources.append(driver)\n'
        if recipe.count(before)!=1:raise ValueError('Model staging compiler anchor differs')
        recipe=recipe.replace(before,before+"    sources += [Path(__file__).with_name('StageModelInputs.java'), Path(__file__).with_name('JpcspCmd8ConsumerValidate.java')]\n")
        before="    shutil.copytree(inputs / 'hardware-660me-flash1-02/flash1', work / 'flash1')"
        after='''    stage_command = [str(args.jdk / 'bin/java.exe'), '-cp', str(classes) + ';' + cp,
                     'StageModelInputs', str(inputs / 'flash0-wrapped'), str(work / 'flash0'),
                     str(Path(__file__).with_name('model-paths.txt')), str(output / 'model-input-stage.json')]
    stage = subprocess.run(stage_command, env=env, capture_output=True, timeout=30)
    (output / 'model-stage.stdout').write_bytes(stage.stdout)
    (output / 'model-stage.stderr').write_bytes(stage.stderr)
    if stage.returncode: raise RuntimeError('Model input compatibility staging failed; retained stderr')
    stage_report = json.loads((output / 'model-input-stage.json').read_bytes())
    stage_expected = '''+repr({r['relative']:r['source']['sha256'] for r in model_inputs})+'''
    if len(stage_report['files']) != len(stage_expected) or {r['path']:r['raw_sha256'] for r in stage_report['files']} != stage_expected:
        raise RuntimeError('Model input changed between selection and compatibility staging')
'''+before
        if recipe.count(before)!=1:raise ValueError('Model input staging anchor differs')
        recipe=recipe.replace(before,after)
    (tools/'base_recipe.py').write_text(recipe,encoding='utf-8',newline='\n')
    model_source_names=['run_reference.py','fixture.py','SysMemContractReference.java']
    if args.memory_cases:model_source_names.append('memory_fixture.py')
    for n in model_source_names:
        if n!='SysMemContractReference.java':shutil.copyfile(Path(__file__).with_name(n),tools/n)
    spec=importlib.util.spec_from_file_location('original_model_frozen_recipe',tools/'base_recipe.py')
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    try:
        result=module.run(argparse.Namespace(output=out,reference_root=reference,seconds=args.seconds,
                                           family='sysmem',jdk=args.jdk))
    except Exception as exc:
        result=dict(exit_code=-1,reference_status='setup_failed',error=repr(exc))
    result.update(schema='psprecomp.hardware-model.reference-build.v1',
                  original_getter_substituted=False,model_value_seeded=False,
                  cached_model_value_written_by_harness=False,
                  authored_boot_parameters=args.entry_stage=='loadexec',
                  configured_model=args.model,base_revision=BASE_REVISION,base_recipe=pin(tools/'base_input_recipe.py'),
                  entry_stage=args.entry_stage,boot_parameter_producer='existing model-specific loadexec/reboot loader' if args.entry_stage=='loadexec' else 'existing IPL bootstrap',
                  requested_boundary=args.boundary,model_inputs=model_inputs,
                  original_partition_observations=args.partition_info or args.memory_cases,
                  original_memory_edge_cases=args.memory_cases,
                  public_memory_free_bytes=args.memory_free_bytes or None,
                  tested_memory_exports_substituted=False,
                  authored_function_entry_and_return_register_setup=True,
                  reference_recipe=pin(tools/'base_recipe.py'),base_driver=pin(tools/'base_driver.java'),
                  model_sources=[pin(tools/n) for n in model_source_names],
                  scope=('Original SysMem getter before '+('VSH' if args.boundary=='vsh' else 'first InterruptMan')
                         +' initializer; existing qualified bootstrap dependencies retained'))
    observations=out/'reference.json.bootstrap.json'
    if observations.is_file():result['bootstrap_observations']=pin(observations)
    if args.entry_stage=='loadexec':
        result['model_staging_sources']=[pin(tools/n) for n in ('StageModelInputs.java','JpcspCmd8ConsumerValidate.java','model-paths.txt')]
        if (out/'model-input-stage.json').is_file():result['model_input_stage']=pin(out/'model-input-stage.json')
    result['observer_classes']=[pin(p) for p in sorted((out/'classes').rglob('*.class'))]
    write(out/'receipt.json',result)
    print(json.dumps({k:result.get(k) for k in ('exit_code','reference_status','elapsed_seconds')}))
    return 0 if result['exit_code']==0 and result.get('reference_status')=='complete' else 2


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--reference-root',type=Path,default=Path('F:/Projects/psprecomp/jpcsp-reference/20260907-02'))
    p.add_argument('--jdk',type=Path,default=Path('C:/Program Files/Eclipse Adoptium/jdk-17.0.19.10-hotspot'))
    p.add_argument('--output',type=Path,required=True);p.add_argument('--seconds',type=int,choices=range(1,121),default=45)
    p.add_argument('--model',type=int,choices=(0,1),default=0,help='Reference hardware setting: 0=1000, 1=2000; no guest model-value writes')
    p.add_argument('--entry-stage',choices=('ipl','loadexec'),default='ipl',help='Choose the existing model-specific loadexec/reboot loader or preserved IPL baseline')
    p.add_argument('--boundary',choices=('vsh','sysmem-ready'),default='vsh',help='Observe initialized SysMem before InterruptMan or preserve the VSH boundary')
    p.add_argument('--partition-info',action='store_true',help='Also observe original kernel partition geometry with protected caller buffers; not an HLE match')
    p.add_argument('--memory-cases',action='store_true',help='Exercise original partition-2 edge allocation, payloads and lifetime; includes partition observations')
    p.add_argument('--memory-free-bytes',type=lambda s:int(s,0),default=0,help='Establish this free extent through original public low allocation calls, never private heap seeds')
    raise SystemExit(run(p.parse_args()))
