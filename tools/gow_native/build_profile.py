#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Select the owned UCUS98653 generator profile and preserve the previous build.

The upstream generator selects runtime functions by the ELF basename. Copy the
hash-verified input to its identified name before generation. Compile only the
changed original generator outputs and reuse the frozen baseline objects.
"""
from __future__ import annotations
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from sysmem_contract import (compile_command_from_tlog, digest, direct_link_inputs,
                             read_tlog, require_prepared_donor, run_process,
                             vs_environment, write_json)

ELF_SHA256 = '7498bed2471b920040108077a0141c7dd3126c0d1c98c3b529e3d274ea89d9a2'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--adaptation-receipt', type=Path, required=True)
    parser.add_argument('--elf', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    output, source = args.output.resolve(), args.source.resolve()
    if output.drive.upper() not in {'F:', 'G:'}:
        parser.error('Use F:/G: output')
    output.mkdir(parents=True, exist_ok=False)
    env = os.environ.copy()
    for key, directory in [('TEMP', 'tmp'), ('TMP', 'tmp'), ('APPDATA', 'appdata'),
                           ('LOCALAPPDATA', 'localappdata'), ('HOME', 'home')]:
        path = output / directory
        path.mkdir(exist_ok=True)
        env[key] = str(path)
    for key in ('CL', '_CL_', 'LINK', '_LINK_'):
        env.pop(key, None)
    git = shutil.which('git')
    identity = require_prepared_donor(source, git, args.adaptation_receipt.resolve())
    if digest(args.elf) != ELF_SHA256:
        raise ValueError('Owned UCUS98653 ELF identity changed')
    generator = {}
    for relative in ('recomp/recomp.py', 'recomp/emitc.py', 'recomp/allegrex.py',
                     'recomp/pspelf.py', 'recomp/runtime_funcs.json',
                     're/out/recomp/UCUS98653_EBOOT.BIN.recomp.json'):
        original = subprocess.run([git, '-C', str(source), 'show', 'HEAD:' + relative],
                                  check=True, capture_output=True).stdout
        if (source / relative).read_bytes() != original:
            raise ValueError('Pinned generator input changed: ' + relative)
        generator[relative] = hashlib.sha256(original).hexdigest()
    inputs = output / 'inputs'
    inputs.mkdir()
    owned = inputs / 'UCUS98653_EBOOT.BIN'
    shutil.copyfile(args.elf, owned)
    if digest(owned) != ELF_SHA256:
        raise ValueError('Owned input copy changed')
    baseline = source / 'build/gen/UCUS98653_full'
    generated = output / 'gen'
    # The actual pinned filename comes from the sole TSV input in this known
    # directory; record its hash without dropping required upstream attribution.
    candidates = list((source / 're/out').glob('psp_nids_*.tsv'))
    if len(candidates) != 1:
        raise ValueError('Expected the one pinned NID table')
    nids = candidates[0]
    relative = nids.relative_to(source).as_posix()
    original_nids = subprocess.run([git, '-C', str(source), 'show', 'HEAD:' + relative],
                                  check=True, capture_output=True).stdout
    if nids.read_bytes() != original_nids:
        raise ValueError('Pinned NID table changed')
    generation_command = [sys.executable, '-I', str(source / 'recomp/recomp.py'), '--elf', str(owned),
               '--ghidra', str(source / 're/out/recomp/UCUS98653_EBOOT.BIN.recomp.json'),
               '--nids', str(nids), '--out', str(generated), '--difftest', '0', '--boot', '0', '--all']
    run_process(generation_command, cwd=source, env=env, output=output, label='generate')
    metadata = json.loads((generated / 'module.json').read_bytes())
    if metadata['game_id'] != 'UCUS98653' or (generated / 'image.bin').read_bytes() != (baseline / 'image.bin').read_bytes():
        raise ValueError('Generated game/profile identity or owned image differs')
    if 'rt_co_switch(c, 0x08B36148u, 0x08B36150u)' not in (generated / 'code_059.c').read_text():
        raise ValueError('Generated CoO coroutine runtime binding missing')
    changed = sorted(path.name for path in generated.iterdir() if path.suffix in ('.c', '.h')
                     and path.read_bytes() != (baseline / path.name).read_bytes())
    if changed != ['code_059.c', 'module_info.c']:
        raise ValueError('Unexpected generated-code changes: ' + repr(changed))
    initialized, cl, linker = vs_environment(output, env)
    build = source / 'build/cmake_full'
    tlogs = build / 'gow_rt.dir/Release/gow_rt.tlog'
    commands = []
    for name in changed:
        command, flags = compile_command_from_tlog(tlogs / 'CL.command.1.tlog', baseline / name,
            generated / name, output, stem=Path(name).stem)
        command[0] = str(cl)
        run_process(command, cwd=build, env=initialized, output=output, label=Path(name).stem)
        commands.append(command)
    lines = read_tlog(tlogs / 'link.command.1.tlog')
    link_flags = lines[1]
    for option, extension in [('OUT', 'exe'), ('PDB', 'pdb'), ('IMPLIB', 'lib')]:
        link_flags, count = re.subn('(?i)/' + option + r':"[^"]+"',
            lambda _: f'/{option}:"{output / ("gow-profile." + extension)}"', link_flags, count=1)
        if count != 1:
            raise ValueError('Link option missing: ' + option)
    objects = lines[2:]
    inputs = direct_link_inputs(tlogs / 'link.command.1.tlog', build)
    before = {str(path): digest(path) for path in inputs}
    for name in changed:
        matches = [index for index, value in enumerate(objects)
                   if value.replace('/', '\\').lower().endswith('gow_rt.dir\\release\\' + Path(name).stem + '.obj')]
        if len(matches) != 1:
            raise ValueError('Expected exactly one baseline object for ' + name)
        objects[matches[0]] = '"' + str(output / (Path(name).stem + '.obj')) + '"'
    response = output / 'link-profile.rsp'
    response.write_text('\n'.join([link_flags, *objects]) + '\n', encoding='utf-8', newline='\n')
    command = [str(linker), '/MACHINE:X64', '@' + str(response)]
    run_process(command, cwd=build, env=initialized, output=output, label='link')
    if before != {str(path): digest(path) for path in inputs}:
        raise ValueError('Baseline link inputs changed')
    receipt = {'schema': 'psprecomp.gow.profile-build.v1', 'pin': identity['head'],
        'prepared_identity': identity, 'owned_elf_sha256': ELF_SHA256,
        'owned_image_sha256': digest(generated / 'image.bin'), 'generator_sources': generator,
        'nid_table_sha256': digest(nids), 'game_id': metadata['game_id'],
        'generation_command': generation_command, 'changed_generated_files': changed,
        'sources': {name: digest(generated / name) for name in changed},
        'baseline_direct_inputs': before, 'compile_commands': commands, 'link_command': command,
        'objects': {name: digest(output / (Path(name).stem + '.obj')) for name in changed},
        'executable': str(output / 'gow-profile.exe'), 'executable_sha256': digest(output / 'gow-profile.exe'),
        'scope': 'correct explicit owned-game profile and original donor coroutine binding; game/contract/performance qualification pending'}
    write_json(output / 'receipt.json', receipt)
    print(json.dumps({'executable_sha256': receipt['executable_sha256'], 'changed': changed}))


if __name__ == '__main__':
    main()
