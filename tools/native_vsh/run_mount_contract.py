#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check actual Kernel host-device routing without a game or GPU launch."""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shlex
import shutil


def digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--family-build', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    if output.drive.upper() not in {'F:', 'G:'}:
        parser.error('Use F:/G: for every output')
    output.mkdir(parents=True, exist_ok=False)
    for key, child in [('TEMP', 'tmp'), ('TMP', 'tmp'), ('HOME', 'home'),
                       ('USERPROFILE', 'home'), ('APPDATA', 'appdata'), ('LOCALAPPDATA', 'localappdata')]:
        (output / child).mkdir(exist_ok=True)
        os.environ[key] = str(output / child)
    os.environ['PYTHONDONTWRITEBYTECODE'] = '1'
    os.environ['PSPRECOMP_WSL_SCRATCH'] = str(output / 'scratch')
    family = json.loads(args.family_build.read_bytes())
    if family['schema'] != 'native-kernel-family-build.v1':
        raise ValueError('Unexpected native Kernel closure')
    if 'explicit-flash-mounts-v1' not in family.get('capabilities', []):
        raise ValueError('Selected family does not declare explicit flash mount support')
    for item in family['sources'] + family['objects']:
        if digest(Path(item['path'])) != item['sha256']:
            raise ValueError('Native closure changed: ' + item['path'])
    builder_path = Path(__file__).resolve().parents[1] / 'native_player/build_player.py'
    spec = importlib.util.spec_from_file_location('native_mount_builder', builder_path)
    builder = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(builder)
    overlay = Path(family['candidate']) / 'overlay/PSPRecomp'
    host = Path(family['header']).parent
    cflags = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--cflags', 'sdl2'], capture=True).stdout)
    libs = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--libs', 'sdl2'], capture=True).stdout)
    snapshot = output / 'mount_contract.cpp'
    shutil.copyfile(Path(__file__).with_name('mount_contract.cpp'), snapshot)
    compile_command = ['/usr/bin/c++', '-O2', '-std=c++20', '-Wall', '-Wextra',
        '-I' + builder.wsl_path(host), '-I' + builder.wsl_path(overlay / 'include'), *cflags,
        '-c', builder.wsl_path(snapshot), '-o', builder.wsl_path(output / 'mount_contract.o')]
    result = builder.run_wsl(compile_command, capture=True, check=False)
    (output / 'compile.stderr').write_text(result.stderr, encoding='utf-8', newline='\n')
    if result.returncode:
        raise RuntimeError('Mount fixture compile failed; see preserved stderr')
    archives = []
    for item in family['frozen_inputs']['artifacts']:
        if item['role'] not in {'archive:core', 'archive:at3'}:
            continue
        source = Path(family['candidate']) / item['path']
        if digest(source) != item['sha256']:
            raise ValueError('Frozen archive changed')
        archives.append(source)
    binary = output / 'native-mount-contract'
    link = ['/usr/bin/c++', '-pthread', '-o', builder.wsl_path(binary),
        builder.wsl_path(output / 'mount_contract.o'),
        *[builder.wsl_path(Path(item['path'])) for item in family['objects']],
        *map(builder.wsl_path, archives), '-lEGL', '-lGLESv2', *libs]
    builder.run_wsl(link)
    storage = output / 'devices'
    fixtures = []
    for index, name in enumerate(('disc', 'ms0', 'flash0', 'flash1')):
        path = storage / name / 'registry/mount.bin'
        path.parent.mkdir(parents=True)
        path.write_bytes(bytes(0x10 * (index + 1) + i for i in range(4)))
        fixtures.append({'path': str(path), 'sha256': digest(path)})
    runs = []
    for mode, checks in [('configured', 46), ('unconfigured', 3)]:
        report = output / (mode + '.json')
        command = [builder.wsl_path(binary), builder.wsl_path(storage), mode, builder.wsl_path(report)]
        result = builder.run_wsl(command, cwd=output, env={'SDL_AUDIODRIVER': 'dummy'}, capture=True, check=False)
        (output / (mode + '.stdout')).write_text(result.stdout, encoding='utf-8', newline='\n')
        (output / (mode + '.stderr')).write_text(result.stderr, encoding='utf-8', newline='\n')
        data = json.loads(report.read_bytes())
        if result.returncode or not data.get('passed') or data['checks'] != checks:
            raise RuntimeError('Mount routing rejected: ' + mode)
        runs.append({'mode': mode, 'command': command, 'report_sha256': digest(report), **data})
    # Recreate the actual pre-fix flash1/disc alias in one private source/object.
    kernel_source = host / 'kernel.cpp'
    text = kernel_source.read_text(encoding='utf-8')
    branch = '''    if (device == "flash1") {
        if (flash1_root_.empty()) throw std::runtime_error("native flash1 root is not configured");
        return resolve_case(flash1_root_, rest);
    }'''
    if text.count(branch) != 1:
        raise ValueError('Expected one explicit flash1 routing branch')
    mutant_source = output / 'kernel-disc-alias.cpp'
    mutant_source.write_text(text.replace(branch,
        '    if (device == "flash1") return resolve_case(disc_root_, rest);', 1),
        encoding='utf-8', newline='\n')
    mutant_object = output / 'kernel-disc-alias.o'
    kernel_commands = [cmd for cmd in family['compile_commands']
                       if builder.wsl_path(kernel_source) in cmd]
    if len(kernel_commands) != 1:
        raise ValueError('Expected one authoritative Kernel compiler command')
    mutation_compile = list(kernel_commands[0])
    mutation_compile[mutation_compile.index(builder.wsl_path(kernel_source))] = builder.wsl_path(mutant_source)
    mutation_compile[mutation_compile.index('-o') + 1] = builder.wsl_path(mutant_object)
    result = builder.run_wsl(mutation_compile, capture=True, check=False)
    (output / 'mutation-compile.stderr').write_text(result.stderr, encoding='utf-8', newline='\n')
    if result.returncode:
        raise RuntimeError('Alias rejection binary failed to compile')
    mutant_binary = output / 'native-mount-disc-alias'
    mutant_link = list(link)
    mutant_link[mutant_link.index('-o') + 1] = builder.wsl_path(mutant_binary)
    original_object = builder.wsl_path(Path(next(item['path'] for item in family['objects']
                                               if Path(item['path']).name == 'kernel.cpp.o')))
    mutant_link[mutant_link.index(original_object)] = builder.wsl_path(mutant_object)
    builder.run_wsl(mutant_link)
    negative = []
    for mode, expected_error in [('configured', 'mount read data came from another device'),
                                 ('unconfigured', 'unconfigured flash1 silently aliased another device')]:
        report = output / ('injected-' + mode + '.json')
        command = [builder.wsl_path(mutant_binary), builder.wsl_path(storage), mode, builder.wsl_path(report)]
        result = builder.run_wsl(command, cwd=output, env={'SDL_AUDIODRIVER': 'dummy'}, capture=True, check=False)
        data = json.loads(report.read_bytes())
        if result.returncode != 2 or data.get('passed') is not False or data.get('kernel_stop') != expected_error:
            raise RuntimeError('Restored disc alias was not rejected for its actual routing error')
        negative.append({'mode': mode, 'command': command, 'report_sha256': digest(report), **data})
    if any(digest(Path(item['path'])) != item['sha256'] for item in fixtures):
        raise RuntimeError('Read-only mount fixture changed input files')
    receipt = {'schema': 'psprecomp.native-mount-build.v1', 'family_build_sha256': digest(args.family_build),
        'source_sha256': digest(snapshot), 'binary_sha256': digest(binary), 'compile_command': compile_command,
        'link_command': link, 'fixtures': fixtures, 'runs': runs, 'linux_environment': builder.wsl_environment(),
        'restored_disc_alias_rejected': negative,
        'mutation': {'source_sha256': digest(mutant_source), 'binary_sha256': digest(mutant_binary),
                     'compile_command': mutation_compile, 'link_command': mutant_link},
        'scope': 'actual native Kernel file dispatcher host-storage selection and unconfigured rejection; not original PSP IoFileMgr contract qualification',
        'game_or_gpu_launched': False}
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8', newline='\n')
    print(json.dumps({'status': 'passed', 'checks': 49, 'receipt': str(output / 'receipt.json')}))


if __name__ == '__main__':
    main()
