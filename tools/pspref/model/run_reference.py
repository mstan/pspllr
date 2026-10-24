# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the original getter after the qualified bootstrap, without model seeds."""
import argparse
import importlib.util
import json
from pathlib import Path
import shutil
import sys

sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from xmb_foundation import pin,write
from fixture import source,base_bytes,BASE_SHA,BASE_REVISION

RECIPE_SHA='f37471a76f6e880e05f200672e2ce52ac1a8698c4b00ffa0bf06b9974b13df2e'


def run(args):
    recipe_bytes=base_bytes('run_reference.py',RECIPE_SHA)
    driver_bytes=base_bytes('SysMemContractReference.java',BASE_SHA)
    out=args.output.resolve();tools=out.with_name(out.name+'-tools')
    reference=args.reference_root.resolve(strict=True)
    if out.exists() or tools.exists():raise ValueError('Preserve evidence; use fresh output')
    if any(p==reference or reference in p.parents or p in reference.parents for p in (out,tools)):
        raise ValueError('Output overlaps reference inputs')
    java=source()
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
    (tools/'base_recipe.py').write_text(recipe,encoding='utf-8',newline='\n')
    for n in ('run_reference.py','fixture.py'):shutil.copyfile(Path(__file__).with_name(n),tools/n)
    spec=importlib.util.spec_from_file_location('original_model_frozen_recipe',tools/'base_recipe.py')
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    result=module.run(argparse.Namespace(output=out,reference_root=reference,seconds=args.seconds,
                                       family='sysmem',jdk=args.jdk))
    result.update(schema='psprecomp.hardware-model.reference-build.v1',
                  original_getter_substituted=False,model_value_seeded=False,
                  configured_model=args.model,base_revision=BASE_REVISION,base_recipe=pin(tools/'base_input_recipe.py'),
                  authored_function_entry_and_return_register_setup=True,
                  reference_recipe=pin(tools/'base_recipe.py'),base_driver=pin(tools/'base_driver.java'),
                  model_sources=[pin(tools/n) for n in ('run_reference.py','fixture.py','SysMemContractReference.java')],
                  scope='Original SysMem getter at the natural VSH initializer boundary; existing qualified bootstrap dependencies retained')
    write(out/'receipt.json',result)
    print(json.dumps({k:result.get(k) for k in ('exit_code','reference_status','elapsed_seconds')}))
    return 0 if result['exit_code']==0 and result.get('reference_status')=='complete' else 2


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--reference-root',type=Path,default=Path('F:/Projects/psprecomp/jpcsp-reference/20260907-02'))
    p.add_argument('--jdk',type=Path,default=Path('C:/Program Files/Eclipse Adoptium/jdk-17.0.19.10-hotspot'))
    p.add_argument('--output',type=Path,required=True);p.add_argument('--seconds',type=int,choices=range(1,121),default=45)
    p.add_argument('--model',type=int,choices=(0,1),default=0,help='Reference hardware setting: 0=1000, 1=2000; no guest model-value writes')
    raise SystemExit(run(p.parse_args()))
