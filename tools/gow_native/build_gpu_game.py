#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Link the reviewed game domain with the bounded GPU candidate, without test entries."""
from __future__ import annotations

import argparse
import copy
import json
from pathlib import Path
import re

import ge_triangles as triangles

GAME = Path(r'G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022\coroutine-native-root-review-02\receipt.json')
GAME_SHA256 = '65c4b4cbe76d70a4d6709639a02359546253e1036524bc1d247e25cab7bddf63'
ROOT = GAME.parents[1]
PIN = 'ef886b037bf936921835f563e03008dea87dfa3e'


def renderer_sources(base: dict, selected: dict, output: Path) -> tuple[Path, Path]:
    """Separate test observation hooks from the real donor GPU implementation.

    The packet fixture's small-corpus validator stays unchanged in that build.
    The game uses the donor's original gpu_setup call, rather than the test
    adapter's validator/lookup. Missing device/texture paths still fail closed.
    This restores general donor operation; it does not qualify new GE states.
    """
    for key, name in [('vertex_header','rt_gpu.h'), ('shader_header','gpu_shaders.h')]:
        item=base['through_rect_selection']['derived_sources'][key]
        if triangles.digest(Path(item['path'])) != item['sha256']:
            raise ValueError('Pinned renderer ABI/shader header changed')
        (output/name).write_bytes(Path(item['path']).read_bytes())
    gpu=Path(base['compiled_objects']['rt_gpu_through_rect']['source']).read_text()
    edits=[
        ('#include "psp_rt.h"', '#include "psp_rt.h"\n#include "rt_internal.h"'),
        ('extern void rt_gpu_contract_note_failure(unsigned);\n',''),
        ('extern void rt_gpu_contract_note_draw(int, int);\n',''),
        ('extern void rt_gpu_contract_note_exact_rect(void);\n',''),
        ('rt_gpu_contract_note_failure(2u);', 'rt_abort(RT_ABORT_HLE, 0, 2u, "native GPU device unavailable");'),
        ('rt_gpu_contract_note_failure(3u);', 'rt_abort(RT_ABORT_HLE, 0, 3u, "native GPU texture unavailable");'),
        ('    rt_gpu_contract_note_draw(d->textured, d->tex_target);\n',''),
        ('    int exact_rect_used = 0;\n',''),
        ('                exact_rect_used = 1;\n',''),
        ('    if (exact_rect_used) rt_gpu_contract_note_exact_rect();\n',''),
    ]
    for old,new in edits:
        if gpu.count(old) != 1:raise ValueError('Lost pinned GPU test-observer anchor: '+old)
        gpu=gpu.replace(old,new,1)
    soft=Path(selected['renderer_compiled']['source']).read_text()
    old='extern int rt_gpu_contract_validate_state(int, int, int, int, int, int, int, int, int, int, int);\n'
    if soft.count(old)!=1:raise ValueError('Lost packet validator declaration')
    soft=soft.replace(old,'',1)
    guarded=('    if (g_gpu) {\n'
        '        if (!rt_gpu_contract_validate_state(R.logic, R.blend, R.fog, R.stest, R.ctest, R.tex,\n'
        '                R.tfmt, R.swz, R.proj, R.dbl, R.mipf)) { g_ngv = 0; g_pm = 1; }\n'
        '        else { gpu_setup(&gd); g_ngv = 0; g_pm = 1; }\n'
        '    }')
    original='    if (g_gpu) { gpu_setup(&gd); g_ngv = 0; g_pm = 1; }'
    if soft.count(guarded)!=1:raise ValueError('Lost packet-only state-validation anchor')
    donor=Path(base['source'])/'runtime/rt_gesoft.c'
    if donor.read_text().count(original)!=1:raise ValueError('Donor gpu_setup flow changed')
    soft=soft.replace(guarded,original,1)
    paths=(output/'rt_gpu_game.c',output/'rt_gesoft_game.c')
    for p,s in zip(paths,(gpu,soft)):
        if 'rt_gpu_contract_' in s:raise ValueError('Test observer leaked into real renderer')
        p.write_text(s,encoding='utf-8',newline='\n')
    return paths


def build(packet: Path, reference: Path, output: Path, texture_color: str = 'psp8') -> dict:
    if texture_color not in {'float','psp8'}:
        raise ValueError('Unknown build-selected texture-color implementation')
    selected, _, gc, _ = triangles.validate_pair(packet, reference)
    if selected['backend'] != 'gpu' or selected['origin'] != 'center8':
        raise ValueError('Select the explicit center8 GPU candidate')
    if triangles.digest(GAME) != GAME_SHA256:
        raise ValueError('Reviewed coroutine/game reference changed')
    original = triangles.load(GAME)
    game = original['build']['variants']['corrected_whole_game']
    if (original['pin'] != PIN or not original['positive']['matched'] or
            not original['different_sp_positive']['matched']):
        raise ValueError('The normal/deeper coroutine contract must match')
    for item in game['linked_inputs']:
        if triangles.digest(Path(item['path'])) != item['sha256']:
            raise ValueError('Frozen game input changed: '+item['path'])
    response = Path(game['link_response'])
    if triangles.digest(response) != game['link_response_sha256']:
        raise ValueError('Frozen whole-game response changed')
    output = output.resolve()
    output.relative_to(ROOT.resolve())
    if output == ROOT.resolve() or not output.name.startswith('gpu-game-build-'):
        raise ValueError('Use a fresh gpu-game-build-* directory in the private game root')
    base = triangles.load(triangles.BASE)
    output.mkdir(parents=True, exist_ok=False)
    helper = gc.import_build_tools()
    env = gc.make_environment(output/'toolchain')
    env, compiler, linker = helper.vs_environment(output/'toolchain', env)
    gpu_source, soft_source = renderer_sources(base, selected, output)
    color_shader = None
    if texture_color == 'psp8':
        import gpu_texture_color
        color_shader = gpu_texture_color.install(base, output, env)
    build_dir = Path(original['build']['build_directory'])
    tlog = Path(base['toolchain']['compile_tlog']['path'])
    gpu=gc.compile_object(helper,tlog,Path(base['source'])/'runtime/rt_gpu.c',
                          gpu_source,output,'rt_gpu_game',compiler,env,build_dir)
    soft=gc.compile_object(helper,tlog,Path(base['source'])/'runtime/rt_gesoft.c',
                           soft_source,output,'rt_gesoft_game',compiler,env,build_dir)
    replacements = {}
    for name, obj in [('rt_gpu.obj', gpu), ('rt_gesoft.obj', soft)]:
        old = [x for x in game['linked_inputs'] if Path(x['path']).name.casefold() == name]
        if len(old) != 1 or triangles.digest(Path(obj['object'])) != obj['object_sha256']:
            raise ValueError('Missing or changed selected renderer object')
        replacements[old[0]['path'].casefold()] = obj
    # The original CPU, entry point, coroutine fix, game bindings and all
    # memory/allocator/UID/scheduler objects remain the real whole-game inputs.
    linked = copy.deepcopy(game['linked_inputs'])
    for row in linked:
        obj = replacements.get(row['path'].casefold())
        if obj:
            row.update(path=obj['object'], sha256=obj['object_sha256'], role='bounded-renderer-candidate')
    _, spans, _ = triangles.tools()
    lines = response.read_text().splitlines()
    for old, obj in replacements.items():
        matches = [i for i, line in enumerate(lines) if i and
                   str((build_dir/line.strip().strip('"')).resolve()).casefold() == old]
        if len(matches) != 1:
            raise ValueError('Selected renderer not unique in whole-game response')
        lines[matches[0]] = '"'+obj['object']+'"'
    for option, extension in [('OUT','exe'), ('PDB','pdb'), ('IMPLIB','lib')]:
        value = f'/{option}:"{output/("gow-gpu-game."+extension)}"'
        lines[0], count = re.subn(rf'(?i)/{option}:"[^"\n]+"', lambda _:value, lines[0], count=1)
        if count != 1:
            raise ValueError('Missing pinned linker output option')
    text = '\n'.join(lines)+'\n'
    actual = spans.parse_response_inputs(text, build_dir)
    if (len(actual) != len(linked) or
            {str(p).casefold() for p in actual} != {x['path'].casefold() for x in linked}):
        raise ValueError('Unexpected whole-game input closure')
    if any('ge_contract' in x['path'].casefold() or 'ge_triangle_contract' in x['path'].casefold() for x in linked):
        raise ValueError('A packet test adapter must never enter the whole-game binary')
    rsp = output/'link.rsp'
    rsp.write_text(text, encoding='utf-8', newline='\n')
    log = gc.run_logged([str(linker), '/MACHINE:X64', '@'+str(rsp)], cwd=build_dir,
                        env=env, output=output, label='link-game')
    for item in linked:
        if triangles.digest(Path(item['path'])) != item['sha256']:
            raise ValueError('Selected input changed while linking')
    exe = output/'gow-gpu-game.exe'
    return dict(schema='psprecomp.gow.profile-build.v1', pin=PIN,
        executable=str(exe), executable_sha256=triangles.digest(exe),
        owned_image_sha256=original['owned_image_sha256'],
        producer=triangles.pin(Path(__file__)), original_game=triangles.pin(GAME),
        packet_candidate=triangles.pin(packet), original_reference=triangles.pin(reference),
        renderer_objects=[gpu,soft],
        texture_color_shader=color_shader,
        headers=[triangles.pin(output/'rt_gpu.h'),triangles.pin(output/'gpu_shaders.h')],
        linked_inputs=linked, unchanged_direct_inputs=len(linked)-2,
        response=triangles.pin(rsp), link=log, packet_test_entries_linked=False,
        renderer_candidate=dict(kind='gow-vulkan-through-contract-candidate', driver='vulkan',
            texture_color=texture_color,
            qualification='bounded packet/coverage only; game,3D,callback,performance scope open'),
        scope='Real game CPU/domain and corrected coroutine; two renderer objects replaced. Build only, no execution or promotion.')


if __name__ == '__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--packet-build', type=Path, required=True)
    p.add_argument('--reference', type=Path, required=True)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--texture-color', choices=['float','psp8'], default='psp8',
                   help='byte-matched job by default; float retains the old arithmetic for diagnostics')
    a=p.parse_args()
    result=build(a.packet_build, a.reference, a.output, a.texture_color)
    triangles.write(a.output.resolve()/'receipt.json',result)
    print(json.dumps(dict(executable=result['executable'], sha256=result['executable_sha256'],
                         unchanged_direct_inputs=result['unchanged_direct_inputs'], game_started=False)))
