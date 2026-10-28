# SPDX-License-Identifier: GPL-3.0-only
"""Native byte-domain texture-color job, shared by fragment and compute callers."""
import json
from pathlib import Path
import gpu_through_rect as rect

# Original formula attribution: docs/licenses/GPU-TEXTURE-COLOR-NOTICE.md.
CONTRACT = Path('G:/Temp/Codex/psprecomp/ge-triangles-20261023/texture-color-root-20261027-02/receipt.json')
CONTRACT_SHA256 = 'c204a62376ee18f9aa3e8147f9a57df0d12cc782298ec158b521f0aacba07c93'

HLSL = '''
// Caller supplies integer primary/texture bytes and packed environment channels.
// Values above 255 survive until the later secondary-color/test/clamp operation.
uint4 texture_color_bytes(uint4 c, uint4 t, uint fn, bool rgba, bool twice, uint3 e) {
    uint3 rgb;
    uint a = c.a;
    uint k = twice ? 2u : 1u;
    uint shift = twice ? 7u : 8u;
    switch (fn) {
    case 0:
        rgb = ((c.rgb + 1u) * t.rgb * k) >> 8u;
        if (rgba) a = ((c.a + 1u) * t.a) >> 8u;
        break;
    case 1:
        rgb = rgba ? (((c.rgb + 1u) * (255u - t.a) + (t.rgb + 1u) * t.a) >> shift) : t.rgb * k;
        break;
    case 2:
        rgb = ((255u - t.rgb) * c.rgb + t.rgb * e + 255u) >> shift;
        if (rgba) a = ((c.a + 1u) * t.a) >> 8u;
        break;
    case 3:
        rgb = t.rgb * k;
        if (rgba) a = t.a;
        break;
    default:
        rgb = (c.rgb + t.rgb) * k;
        if (rgba) a = ((c.a + 1u) * t.a) >> 8u;
        break;
    }
    return uint4(rgb, a);
}
'''


def qualified_contract() -> dict:
    if rect.digest(CONTRACT)!=CONTRACT_SHA256:
        raise ValueError('Qualified texture-color comparison changed')
    r=json.loads(CONTRACT.read_bytes())
    if (r['status']!='native_matches_original_legacy_rejected' or r['cases']!=2097152 or
            r['native_helper_sha256']!=rect.hash_bytes(HLSL.encode()) or
            r['runs'][0]['channel_differences']!=0 or r['runs'][1]['channel_differences']<=0):
        raise ValueError('Texture-color body no longer matches its executed reference cases')
    for item in [r['inputs'],r['expected'],r['runs'][0]['output'],r['runs'][1]['output']]:
        if rect.digest(Path(item['path']))!=item['sha256']:
            raise ValueError('Texture-color raw comparison artifact changed')
    if r['expected']['sha256']!=r['runs'][0]['output']['sha256']:
        raise ValueError('Native color output differs from its reference')
    return dict(path=str(CONTRACT),sha256=CONTRACT_SHA256,cases=r['cases'])


def derive(source: str) -> str:
    anchor = 'float4 fs_main(VSOut i) : SV_Target {'
    begin = '        float k = (flags & F_DOUBLE)'
    end = '        c = float4(rgb, a);'
    if source.count(anchor)!=1 or source.count(begin)!=1 or source.count(end)!=1:
        raise ValueError('Expected the original unique texture-color operation')
    source=source.replace(anchor,HLSL+'\n'+anchor,1)
    start=source.index(begin);finish=source.index(end,start)+len(end)
    return source[:start]+'''        c = float4(texture_color_bytes(
            (uint4)floor(saturate(c) * 255.0),
            (uint4)floor(saturate(t) * 255.0), u_mode.y,
            (flags & F_RGBA) != 0, (flags & F_DOUBLE) != 0,
            (uint3)round(saturate(u_env.rgb) * 255.0))) / 255.0;'''+source[finish:]


def install(base: dict, output: Path, env: dict) -> dict:
    contract=qualified_contract()
    item=base['through_rect_selection']['derived_sources']['ge_shader']
    source=Path(item['path'])
    if rect.digest(source)!=item['sha256']:
        raise ValueError('Original shader changed')
    path=output/'ge_texture_color.hlsl'
    path.write_text(derive(source.read_text()),encoding='utf-8',newline='\n')
    header_path=output/'gpu_shaders.h'
    header=header_path.read_text();commands=[]
    # One already-pinned compiler supplies both formats. The old Windows SDK
    # executable no longer matches its recorded hash; do not silently repin it.
    for flavor,dxc,expected,spirv in [
        ('spirv',rect.VULKAN_DXC_DEFAULT,rect.VULKAN_DXC_SHA256,True),
        ('dxil',rect.VULKAN_DXC_DEFAULT,rect.VULKAN_DXC_SHA256,False)]:
        if rect.digest(dxc)!=expected:raise ValueError('Pinned shader compiler changed')
        binary=output/('ge_fs.'+flavor+'.bin')
        commands.append(rect.compile_shader(dxc,path,'fs_main','ps_6_0',spirv,binary,env,output,'texture-color-'+flavor))
        header=rect.replace_shader_array(header,'ge_fs_'+flavor,binary.read_bytes())
    header_path.write_text(header,encoding='utf-8',newline='\n')
    return dict(profile='psp-byte-texture-color-v1',source=str(path),source_sha256=rect.digest(path),
        helper_sha256=rect.hash_bytes(HLSL.encode()),producer_sha256=rect.digest(Path(__file__)),commands=commands,
        qualified_contract=contract,
        scope='integer texture-color output only; input interpolation/sampling/conversion and later color stages separate')
