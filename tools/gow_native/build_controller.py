#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a private host-input transport without changing the frozen game build."""
from __future__ import annotations
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

from sysmem_contract import (compile_command_from_tlog, digest, direct_link_inputs,
                             read_tlog, require_prepared_donor, run_process,
                             vs_environment, write_json)


def once(text, old, new):
    if text.count(old) != 1:
        raise ValueError('Host input source anchor changed: ' + old[:60])
    return text.replace(old, new)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--adaptation-receipt', type=Path, required=True)
    parser.add_argument('--profile-build', type=Path, required=True)
    parser.add_argument('--coroutine-contract', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    source, output = args.source.resolve(), args.output.resolve()
    if output.drive.upper() not in {'F:', 'G:'}:
        parser.error('Use F:/G: output')
    output.mkdir(parents=True, exist_ok=False)
    env = os.environ.copy()
    for key, child in [('TEMP', 'tmp'), ('TMP', 'tmp'), ('APPDATA', 'appdata'),
                       ('LOCALAPPDATA', 'localappdata'), ('HOME', 'home')]:
        directory = output / child
        directory.mkdir(exist_ok=True)
        env[key] = str(directory)
    for key in ('CL', '_CL_', 'LINK', '_LINK_'):
        env.pop(key, None)
    identity = require_prepared_donor(source, shutil.which('git'), args.adaptation_receipt.resolve())
    profile = json.loads(args.profile_build.read_bytes())
    if (profile['schema'] != 'psprecomp.gow.profile-build.v1' or profile['game_id'] != 'UCUS98653'
            or profile['prepared_identity'] != identity
            or profile['changed_generated_files'] != ['code_059.c', 'module_info.c']
            or set(profile['objects']) != {'code_059.c', 'module_info.c'}):
        raise ValueError('Corrected selected-game profile required')
    for name, expected in profile['objects'].items():
        if digest(args.profile_build.parent / (Path(name).stem + '.obj')) != expected:
            raise ValueError('Selected game-profile object changed')
    contract = json.loads(args.coroutine_contract.read_bytes())
    if (contract['schema'] != 'psprecomp.gow-coroutine.native-contract.v1'
            or contract['status'] != 'completed' or contract['pin'] != identity['head']
            or not contract['positive']['matched'] or not contract['different_sp_positive']['matched']
            or not contract['negative_register']['rejected'] or not contract['negative_frame']['rejected']):
        raise ValueError('Matched source-frame coroutine correction required')
    candidates = [item for item in contract['build']['compiled_objects']
                  if Path(item['object']).name == 'rt_coro_source_frame.obj']
    if len(candidates) != 1:
        raise ValueError('Expected one compared coroutine object')
    coroutine = candidates[0]
    for key in ('source', 'object'):
        if digest(Path(coroutine[key])) != coroutine[key + '_sha256']:
            raise ValueError('Compared coroutine component changed')
    original_coro = (source / 'runtime/rt_coro.c').read_text(encoding='utf-8')
    expected_coro = once(original_coro, '    save_frame(c, frame);\n',
        '    save_frame(c, frame);\n    c->r[8] = frame;  /* match the original switch\'s caller-frame $t0 */\n')
    if Path(coroutine['source']).read_text(encoding='utf-8') != expected_coro:
        raise ValueError('Coroutine correction differs from the compared source-frame assignment')
    host = source / 'runtime/rt_host.c'
    original = subprocess.run([shutil.which('git'), '-C', str(source), 'show', 'HEAD:runtime/rt_host.c'],
                              check=True, capture_output=True).stdout
    if host.read_bytes() != original:
        raise ValueError('Pinned host source changed')
    derived = once(original.decode(), '#include "rt_kernel.h"',
                   '#include "rt_kernel.h"\n#include "controller_channel.h"')
    derived = once(derived, '        have_live = live_input(&live_b, &live_x, &live_y);',
                   '        have_live = live_input(&live_b, &live_x, &live_y);\n'
                   '        have_live |= psp_pad_sample(&live_b, &live_x, &live_y);')
    # Both SDL and portable host implementations must reject a declared channel
    # which cannot be opened; neither silently falls back to neutral input.
    anchor = '    if (g_o.record_input && !rec_open(g_o.record_input)) return 0;'
    if derived.count(anchor) != 2:
        raise ValueError('Expected SDL and portable host init branches')
    derived = derived.replace(anchor, anchor + '\n    if (!psp_pad_open(g_o.window)) return 0;')
    derived = once(derived, 'void rt_host_shutdown(void) {\n    rt_host_record_close();',
                   'void rt_host_shutdown(void) {\n    psp_pad_close();\n    rt_host_record_close();')
    derived = once(derived, 'void rt_host_shutdown(void) { rt_host_record_close(); }',
                   'void rt_host_shutdown(void) { psp_pad_close(); rt_host_record_close(); }')
    (output / 'rt_host.c').write_text(derived, encoding='utf-8', newline='\n')
    shutil.copyfile(Path(__file__).with_name('controller_channel.h'), output / 'controller_channel.h')
    initialized, cl, linker = vs_environment(output, env)
    build = source / 'build/cmake_full'
    tlogs = build / 'gow_rt.dir/Release/gow_rt.tlog'
    command, _ = compile_command_from_tlog(tlogs / 'CL.command.1.tlog', host,
        output / 'rt_host.c', output, stem='rt_host')
    command[0] = str(cl)
    run_process(command, cwd=build, env=initialized, output=output, label='host')
    lines = read_tlog(tlogs / 'link.command.1.tlog')
    flags, objects = lines[1], lines[2:]
    for option, extension in [('OUT', 'exe'), ('PDB', 'pdb'), ('IMPLIB', 'lib')]:
        flags, count = re.subn('(?i)/' + option + r':"[^"]+"',
            lambda _: f'/{option}:"{output / ("gow-controller." + extension)}"', flags, count=1)
        if count != 1:
            raise ValueError('Missing link option: ' + option)
    baseline = {str(p): digest(p) for p in direct_link_inputs(tlogs / 'link.command.1.tlog', build)}
    replacements = {'rt_host': output / 'rt_host.obj', 'rt_coro': Path(coroutine['object']),
                    **{Path(n).stem: args.profile_build.parent / (Path(n).stem + '.obj') for n in profile['objects']}}
    for stem, path in replacements.items():
        matches = [i for i, value in enumerate(objects)
                   if value.replace('/', '\\').lower().endswith('gow_rt.dir\\release\\' + stem + '.obj')]
        if len(matches) != 1:
            raise ValueError('Expected one baseline object for ' + stem)
        objects[matches[0]] = '"' + str(path.resolve()) + '"'
    response = output / 'link-controller.rsp'
    response.write_text('\n'.join([flags, *objects]) + '\n', encoding='utf-8', newline='\n')
    link = [str(linker), '/MACHINE:X64', '@' + str(response)]
    run_process(link, cwd=build, env=initialized, output=output, label='link')
    if any(digest(Path(name)) != value for name, value in baseline.items()):
        raise ValueError('Frozen link inputs changed')
    receipt = {'schema': 'psprecomp.gow.controller-build.v1', 'pin': identity['head'],
        'profile_build': str(args.profile_build.resolve()), 'profile_build_sha256': digest(args.profile_build),
        'adaptation_receipt_sha256': digest(args.adaptation_receipt), 'game_id': 'UCUS98653',
        'coroutine_contract_sha256': digest(args.coroutine_contract),
        'coroutine_contract': str(args.coroutine_contract.resolve()),
        'controller_protocol': 'pad-state-ack-v2',
        'owned_image_sha256': profile['owned_image_sha256'], 'baseline_inputs': baseline,
        'source_original_sha256': hashlib.sha256(original).hexdigest(),
        'source_derived_sha256': digest(output / 'rt_host.c'),
        'controller_header_sha256': digest(output / 'controller_channel.h'),
        'replacement_objects': {n: {'path': str(p.resolve()), 'sha256': digest(p)} for n, p in replacements.items()},
        'compile_command': command, 'link_command': link,
        'link_response_sha256': digest(response),
        'executable': str(output / 'gow-controller.exe'), 'executable_sha256': digest(output / 'gow-controller.exe'),
        'scope': 'host-only normal controller state at existing latch; actual game reads recorded by original --record-input; no guest memory/time/success edits'}
    write_json(output / 'receipt.json', receipt)
    print(json.dumps({'executable': receipt['executable'], 'sha256': receipt['executable_sha256']}))


if __name__ == '__main__':
    main()
