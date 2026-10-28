# SPDX-License-Identifier: GPL-3.0-only
"""Compare the actual shared HLSL job to the runnable original software function."""
import argparse
import array
import copy
import re
from pathlib import Path

import ge_triangles as tri
import gpu_texture_color as color
import gpu_through_rect as rect


COMPUTE = r'''
[[vk::binding(0,0)]] StructuredBuffer<uint4> inputs : register(t0,space0);
[[vk::binding(0,1)]] RWStructuredBuffer<uint4> outputs : register(u0,space1);
uint4 unpack_rgba(uint v) {return uint4(v&255u,(v>>8u)&255u,(v>>16u)&255u,v>>24u);}
[numthreads(64,1,1)] void main(uint3 tid : SV_DispatchThreadID) {
    uint count,stride;inputs.GetDimensions(count,stride);
    if(tid.x>=count)return;
    uint4 v=inputs[tid.x];uint f=v.w;
    outputs[tid.x]=texture_color_bytes(unpack_rgba(v.x),unpack_rgba(v.y),f&7u,
        (f&8u)!=0,(f&16u)!=0,unpack_rgba(v.z).rgb);
}
'''


def run(output: Path) -> dict:
    output=tri.fresh(output)
    if tri.digest(tri.BASE)!=tri.BASE_SHA256:
        raise ValueError('Pinned GPU base changed')
    gc,spans,_=tri.tools();base=tri.load(tri.BASE)
    helper=gc.import_build_tools();env=gc.make_environment(output/'toolchain')
    env,cl,linker=helper.vs_environment(output/'toolchain',env)
    reference=tri.module('original_texture_color_reference',Path(__file__).parents[1]/'pspref/ge/texture_color_reference.py')
    source=reference.derive(output)
    ref_exe=output/'texture-reference.exe'
    ref_build=gc.run_logged([str(cl),'/nologo','/O2','/EHsc','/std:c++17',str(source),
        '/Fo'+str(output/'reference.obj'),'/Fe'+str(ref_exe)],cwd=output,env=env,output=output,label='reference-build')
    inputs=output/'inputs.bin';expected=output/'expected.bin'
    ref_run=gc.run_logged([str(ref_exe),str(inputs),str(expected)],cwd=output,env=env,output=output,label='reference-run')
    assert inputs.stat().st_size==expected.stat().st_size==33554432
    shaders={}
    shader=base['through_rect_selection']['derived_sources']['ge_shader']
    if tri.digest(Path(shader['path']))!=shader['sha256']:
        raise ValueError('Pinned original shader changed')
    original_shader=Path(shader['path']).read_text()
    a=original_shader.index('        float k = (flags & F_DOUBLE)')
    b=original_shader.index('        c = float4(rgb, a);',a)+len('        c = float4(rgb, a);')
    legacy='''
#define F_RGBA 2u
#define F_DOUBLE 4u
float4 legacy_color(float4 c,float4 t,uint fn,bool alpha,bool twice,float3 env) {
    uint flags=(alpha?F_RGBA:0u)|(twice?F_DOUBLE:0u);
    uint4 u_mode=uint4(0,fn,0,0);float4 u_env=float4(env,0);
'''+original_shader[a:b]+'''
    return c;
}
uint4 texture_color_bytes(uint4 c,uint4 t,uint fn,bool alpha,bool twice,uint3 env) {
    return (uint4)round(legacy_color(float4(c)/255.0,float4(t)/255.0,fn,alpha,twice,float3(env)/255.0)*255.0);
}
'''
    for name,body in [('native',color.HLSL),('legacy',legacy)]:
        path=output/(name+'.hlsl');path.write_text(body+COMPUTE,encoding='utf-8',newline='\n')
        binary=output/(name+'.spv')
        if rect.digest(rect.VULKAN_DXC_DEFAULT)!=rect.VULKAN_DXC_SHA256:raise ValueError('Shader compiler changed')
        compile_log=rect.compile_shader(rect.VULKAN_DXC_DEFAULT,path,'main','cs_6_0',True,binary,env,output,'shader-'+name)
        shaders[name]=dict(source=tri.pin(path),binary=tri.pin(binary),compile=compile_log)
    game_receipt=Path(base['source']).parent/'gpu-game-build-20261027-02/receipt.json'
    game=tri.load(game_receipt)
    build_dir=Path(base['source'])/'build/cmake_full'
    driver=output/'gpu_texture_color_batch.c'
    driver.write_bytes(Path(__file__).with_name('gpu_texture_color_batch.c').read_bytes())
    obj=gc.compile_object(helper,Path(base['toolchain']['compile_tlog']['path']),Path(base['source'])/'runtime/rt_main.c',
                          driver,output,'texture-gpu-main',cl,env,build_dir)
    linked=copy.deepcopy(game['linked_inputs'])
    main=next(x for x in linked if Path(x['path']).name.casefold()=='rt_main.obj')
    old=main['path'];main.update(path=obj['object'],sha256=obj['object_sha256'],role='bounded-compute-main')
    lines=Path(game['response']['path']).read_text().splitlines()
    positions=[i for i,x in enumerate(lines) if i and str((build_dir/x.strip().strip('"')).resolve()).casefold()==old.casefold()]
    assert len(positions)==1;lines[positions[0]]='"'+obj['object']+'"'
    exe=output/'texture-gpu.exe'
    for option,ext in [('OUT','exe'),('PDB','pdb'),('IMPLIB','lib')]:
        lines[0],n=re.subn(rf'(?i)/{option}:"[^"\n]+"',lambda _:f'/{option}:"{output/("texture-gpu."+ext)}"',lines[0],count=1)
        assert n==1
    rsp=output/'link.rsp';rsp.write_text('\n'.join(lines)+'\n',encoding='utf-8',newline='\n')
    assert {str(p).casefold() for p in spans.parse_response_inputs(rsp.read_text(),build_dir)}=={x['path'].casefold() for x in linked}
    for x in linked:assert tri.digest(Path(x['path']))==x['sha256']
    link=gc.run_logged([str(linker),'/MACHINE:X64','@'+str(rsp)],cwd=build_dir,env=env,output=output,label='link')
    correct=array.array('I');correct.frombytes(expected.read_bytes())
    runs=[]
    for name in ['native','legacy']:
        actual=output/(name+'.bin')
        result=gc.run_logged([str(exe),shaders[name]['binary']['path'],str(inputs),str(actual)],cwd=output,env=env,output=output,label='gpu-'+name)
        observed=array.array('I');observed.frombytes(actual.read_bytes())
        assert len(observed)==len(correct)
        differences=0;first=[]
        for i,(a,b) in enumerate(zip(correct,observed)):
            if a!=b:
                differences+=1
                if len(first)<8:first.append(dict(case=i//4,channel=i%4,expected=a,actual=b))
        runs.append(dict(implementation=name,output=tri.pin(actual),channel_differences=differences,
                         first_differences=first,process=result))
    assert runs[0]['channel_differences']==0 and runs[1]['channel_differences']>0
    producers={}
    for name,path in [('reference',Path(reference.__file__)),('native',Path(color.__file__)),
                      ('checker',Path(__file__))]:
        frozen=output/('frozen-'+path.name)
        frozen.write_bytes(path.read_bytes())
        producers[name]=tri.pin(frozen)
    return dict(schema='psprecomp.gpu-texture-color-contract.v1',status='native_matches_original_legacy_rejected',
        cases=2097152,scope='All8functions/4alpha-double flags and all65536primary-red/texture-red pairs; bijective other channels and selected environment values. Byte-domain operation only, excluding conversion/interpolation/sampling/fog/blend/wholeGE.',
        reference_source=tri.pin(reference.SOURCE),reference_commit=reference.COMMIT,
        reference_derivation=producers['reference'],reference_program=tri.pin(source),reference_executable=tri.pin(ref_exe),
        reference_build=ref_build,reference_run=ref_run,inputs=tri.pin(inputs),expected=tri.pin(expected),
        native_helper_sha256=rect.hash_bytes(color.HLSL.encode()),native_helper_source=producers['native'],
        shaders=shaders,driver=tri.pin(driver),compiled=obj,linked_inputs=linked,link=link,executable=tri.pin(exe),runs=runs,
        game_or_psp_hardware_or_window_used=False,performance_qualified=False,producer=producers['checker'])


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--output',type=Path,required=True)
    a=p.parse_args();d=run(a.output);tri.write(a.output.resolve()/'receipt.json',d)
    print(d['status'],d['cases'])
