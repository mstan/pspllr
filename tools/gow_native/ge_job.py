#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Capture one actual game GE job without altering its guest inputs or state."""
import argparse
import copy
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

from sysmem_contract import compile_command_from_tlog, digest, run_process, vs_environment, write_json
from gpu_source_span import parse_response_inputs
from build_gpu_game import GAME_SHA256

ROOT = Path(r'G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022')
SOURCE = ROOT / 'upstream'
BASE = ROOT / 'gpu-game-build-byte-color-20261027-03/receipt.json'
PIN = 'ef886b037bf936921835f563e03008dea87dfa3e'

def pin(path):
    return {'path': str(path.resolve()), 'sha256': digest(path)}

def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError('Lost capture anchor: ' + old[:70])
    return text.replace(old, new, 1)

def build(output, ordinal, replay=False):
    output = output.resolve()
    output.relative_to(ROOT)
    if output == ROOT or not 1 <= ordinal <= 60000:
        raise ValueError('Use a fresh private output and a bounded ordinal')
    base = json.loads(BASE.read_bytes())
    if base['pin'] != PIN or base['original_game']['sha256'] != GAME_SHA256 or len(base['linked_inputs']) != 132:
        raise ValueError('Expected the retained real game domain')
    for item in base['linked_inputs'] + [base['response']]:
        if digest(Path(item['path'])) != item['sha256']:
            raise ValueError('Retained game input changed')
    original = subprocess.run([r'C:\Program Files\Git\mingw64\bin\git.exe', '-C', str(SOURCE),
        'show', PIN + ':runtime/rt_ge.c'], check=True, capture_output=True).stdout
    if (SOURCE / 'runtime/rt_ge.c').read_bytes() != original:
        raise ValueError('Pinned GE interpreter changed')
    output.mkdir(parents=True, exist_ok=False)
    env = os.environ.copy()
    for key in ['TEMP', 'TMP', 'APPDATA', 'LOCALAPPDATA']:
        path = output / key.lower(); path.mkdir(); env[key] = str(path)
    for key in ['CL', '_CL_', 'LINK', '_LINK_']:
        env.pop(key, None)
    env, compiler, linker = vs_environment(output, env)
    header = 'ge_job_replay.h' if replay else 'ge_job_capture.h'
    shutil.copyfile(Path(__file__).with_name(header), output / header)
    if replay:
        derived = original.decode() + '\n#include "ge_job_replay.h"\n'
        main_source = SOURCE / 'runtime/rt_main.c'
        main = subprocess.run([r'C:\Program Files\Git\mingw64\bin\git.exe', '-C', str(SOURCE),
            'show', PIN + ':runtime/rt_main.c'], check=True, capture_output=True).stdout
        if main_source.read_bytes() != main:
            raise ValueError('Pinned game main changed')
        main = once(main.decode(), 'int main(int argc, char **argv) {',
            'int psp_ge_job_replay(const char *capture);\nint main(int argc, char **argv) {\n'
            '    if (argc == 3 && !strcmp(argv[1], "--ge-job-replay")) return psp_ge_job_replay(argv[2]);')
        (output / 'rt_main.c').write_text(main, encoding='utf-8', newline='\n')
    else:
        derived = once(original.decode(), 'int ge_setup_dirty = 1;',
            'int ge_setup_dirty = 1;\n#define GE_JOB_CAPTURE_ORDINAL ' + str(ordinal) + '\n#include "ge_job_capture.h"')
        derived = once(derived, '        ge_stats.cmds[cmd]++;',
            '        psp_job_command(pc, op);\n        ge_stats.cmds[cmd]++;')
        derived = once(derived, '    uint64_t t0 = rt_frames_host_us();\n    run_list(list, stall);',
            '    psp_job_before(list, stall);\n    uint64_t t0 = rt_frames_host_us();\n    run_list(list, stall);')
        derived = once(derived, '    rt_perf_us[RT_PERF_GE] += rt_frames_host_us() - t0;',
            '    rt_perf_us[RT_PERF_GE] += rt_frames_host_us() - t0;\n    psp_job_after();')
    (output / 'rt_ge.c').write_text(derived, encoding='utf-8', newline='\n')
    soft_info = next(x for x in base['renderer_objects'] if Path(x['source']).name == 'rt_gesoft_game.c')
    soft_path = Path(soft_info['source'])
    if digest(soft_path) != soft_info['source_sha256']:
        raise ValueError('Renderer source changed')
    soft = soft_path.read_text()
    soft += '\nunsigned psp_ge_job_vertex_state(float out[5]) {\n'
    soft += '    memcpy(out, g_last_uv, 2 * sizeof(float));\n    memcpy(out + 2, g_last_nrm, 3 * sizeof(float));\n'
    soft += '    return (g_soft ? 1u : 0u) | (g_gpu ? 2u : 0u);\n}\n'
    if replay:
        soft += '\nvoid psp_ge_job_restore_vertex(const float in[5]) {\n'
        soft += '    memcpy(g_last_uv, in, 2 * sizeof(float));\n'
        soft += '    memcpy(g_last_nrm, in + 2, 3 * sizeof(float));\n}\n'
    (output / 'rt_gesoft_game.c').write_text(soft, encoding='utf-8', newline='\n')
    for name in ['rt_gpu.h', 'gpu_shaders.h']:
        shutil.copyfile(soft_path.parent / name, output / name)
    build_dir = SOURCE / 'build/cmake_full'
    tlog = build_dir / 'gow_rt.dir/Release/gow_rt.tlog/CL.command.1.tlog'
    replacements = {}
    compile_commands = []
    sources = [('rt_ge', 'rt_ge.c'), ('rt_gesoft', 'rt_gesoft_game.c')]
    if replay:
        sources.append(('rt_main', 'rt_main.c'))
    for stem, name in sources:
        command, flags = compile_command_from_tlog(tlog, SOURCE / ('runtime/' + stem + '.c'),
            output / name, output, stem=Path(name).stem)
        command[0] = str(compiler)
        run_process(command, cwd=build_dir, env=env, output=output, label=stem)
        compile_commands.append(command)
        obj = output / (Path(name).stem + '.obj')
        old_name = 'rt_gesoft_game.obj' if stem == 'rt_gesoft' else stem + '.obj'
        old = next(x for x in base['linked_inputs'] if Path(x['path']).name == old_name)
        replacements[old['path'].casefold()] = {'path': str(obj), 'sha256': digest(obj)}
    lines = Path(base['response']['path']).read_text().splitlines()
    for old, new in replacements.items():
        matches = [i for i, line in enumerate(lines) if i and
            str((build_dir / line.strip().strip('"')).resolve()).casefold() == old]
        if len(matches) != 1:
            raise ValueError('Expected one replaced object')
        lines[matches[0]] = '"' + new['path'] + '"'
    response = '\n'.join(lines) + '\n'
    for option, ext in [('OUT', 'exe'), ('PDB', 'pdb'), ('IMPLIB', 'lib')]:
        response, count = re.subn(r'(?i)/' + option + r':"[^"\n]+"',
            lambda _: '/' + option + ':"' + str(output / ('gow-ge-job.' + ext)) + '"', response, count=1)
        if count != 1:
            raise ValueError('Link output anchor changed')
    rsp = output / 'link.rsp'; rsp.write_text(response, encoding='utf-8', newline='\n')
    run_process([str(linker), '/MACHINE:X64', '@' + str(rsp)], cwd=build_dir,
                env=env, output=output, label='link')
    linked = copy.deepcopy(base['linked_inputs'])
    for row in linked:
        if row['path'].casefold() in replacements:
            row.update(replacements[row['path'].casefold()])
    actual = parse_response_inputs(response, build_dir)
    if {str(p).casefold() for p in actual} != {x['path'].casefold() for x in linked}:
        raise ValueError('Game input closure changed')
    for row in linked:
        if digest(Path(row['path'])) != row['sha256']:
            raise ValueError('Game input changed during compilation/linking')
    receipt = dict(base, executable=str(output / 'gow-ge-job.exe'),
        executable_sha256=digest(output / 'gow-ge-job.exe'), linked_inputs=linked,
        producer=pin(Path(__file__)),
        response=pin(rsp), ge_job_capture={'ordinal': ordinal, 'required_renderer': 'soft',
        'base': pin(BASE), 'original_ge_sha256': hashlib.sha256(original).hexdigest(),
        'compile_commands': compile_commands,
        'sources': [pin(output / n) for n in ['rt_ge.c', 'rt_gesoft_game.c', header]],
        'retained_base_inputs': 130, 'scope': 'Observed job/state/memory only; no ownership, timing or product promotion'})
    receipt.pop('link', None)
    receipt.pop('unchanged_direct_inputs', None)
    receipt['capture_link_command'] = [str(linker), '/MACHINE:X64', '@' + str(rsp)]
    receipt['renderer_objects'] = [dict(x, source=str(output / 'rt_gesoft_game.c'),
        source_sha256=digest(output / 'rt_gesoft_game.c'), object=str(output / 'rt_gesoft_game.obj'),
        object_sha256=digest(output / 'rt_gesoft_game.obj'))
        if Path(x['source']).name == 'rt_gesoft_game.c' else x for x in base['renderer_objects']]
    receipt['scope'] = 'Actual game CPU/domain retained; build-selected synchronous software-GE job observer.'
    if replay:
        receipt['schema'] = 'psprecomp.gow.ge-job-replay-build.v1'
        receipt['ge_job_replay'] = receipt.pop('ge_job_capture')
        receipt['ge_job_replay']['sources'] = [pin(output / n) for n in ['rt_ge.c', 'rt_gesoft_game.c', 'rt_main.c', header]]
        receipt['ge_job_replay']['retained_base_inputs'] = 129
        receipt.pop('unchanged_direct_inputs', None)
        receipt['scope'] = 'Completed software GE job replay only; no guest CPU/dispatcher/product execution claim'
    write_json(output / 'receipt.json', receipt)
    print(json.dumps({'executable': receipt['executable'], 'ordinal': ordinal}))

if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--ordinal', type=int, default=4505)
    p.add_argument('--replay', action='store_true', help='Build the separate offline job replayer, never a product game receipt')
    a = p.parse_args(); build(a.output, a.ordinal, a.replay)
