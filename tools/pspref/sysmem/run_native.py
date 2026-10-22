#!/usr/bin/env python3
"""Replay a bounded firmware fixture through the actual native GoW Kernel."""
from __future__ import annotations

import argparse
import importlib.util
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess

from run_reference import digest, write


def linux(path: Path) -> str:
    path = path.resolve()
    return '/mnt/' + path.drive[0].lower() + '/' + path.as_posix()[3:]


def fixture(reference: dict) -> str:
    if reference.get('status') != 'complete' or reference.get('execution') != 'original-firmware-interpreter':
        raise ValueError('A complete original-firmware fixture is required')
    by_name = {call['case']: call for call in reference['calls']}
    start = int(by_name['low.one.head']['result'], 16)
    total = int(by_name['before.total']['result'], 16)
    if total != int(by_name['before.largest']['result'], 16):
        raise ValueError('This fixture requires the observed single free extent')
    end = start + total
    if not 0x08804000 <= start < end <= 0x0A000000 or (start | end) & 255:
        raise ValueError('Reference free extent outside native user partition')
    name = int(by_name['low.one.allocate']['args'][1], 16)
    rows = [f'reserve 08804000 {start - 0x08804000:x}',
            f'reserve {end:x} {0x0A000000 - end:x}', f'name {name:x}']
    checks = reference.get('memory_checks', [])
    for index, call in enumerate(reference['calls'], 1):
        rows.append(' '.join(['call', call['case'], call['nid'], call['result'],
                              f'{len(call["args"]):x}', *call['args']]))
        for check in checks:
            if check['after_call'] == index:
                rows.append(f'memory {index} {check["address"]} {check["expected"]} {int(check["write"])}')
    return '\n'.join(rows) + '\n'


def run(args: argparse.Namespace) -> dict:
    output = args.output.resolve()
    if output.drive.upper() == 'C:':
        raise ValueError('All build/run scratch must be outside C:')
    output.mkdir(parents=True, exist_ok=False)
    for relative in ('tmp', 'home', 'cache', 'objects'):
        (output / relative).mkdir()
    env = os.environ.copy()
    env['TEMP'] = env['TMP'] = str(output / 'tmp')
    env['PYTHONPYCACHEPREFIX'] = str(output / 'cache/python')
    linux_env = ['TMPDIR=' + linux(output / 'tmp'), 'TMP=' + linux(output / 'tmp'),
                 'TEMP=' + linux(output / 'tmp'), 'HOME=' + linux(output / 'home'),
                 'XDG_CACHE_HOME=' + linux(output / 'cache'), 'CCACHE_DISABLE=1',
                 'SDL_AUDIODRIVER=dummy', 'MESA_SHADER_CACHE_DISABLE=true']

    def wsl(command: list[str], name: str) -> subprocess.CompletedProcess:
        full = [r'C:\Windows\System32\wsl.exe', '--cd', linux(output), '--exec', '/usr/bin/env',
                *linux_env, *command]
        result = subprocess.run(full, env=env, capture_output=True, timeout=180)
        (output / (name + '.stdout')).write_bytes(result.stdout)
        (output / (name + '.stderr')).write_bytes(result.stderr)
        if result.returncode:
            raise RuntimeError(f'{name} failed ({result.returncode}); see {output / (name + ".stderr")}')
        return result

    repo = Path(__file__).resolve().parents[3]
    spec = importlib.util.spec_from_file_location('native_player_builder', repo / 'tools/native_player/build_player.py')
    builder = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(builder)
    manifest = builder.require_manifest(args.candidate)
    inputs = builder.validate_link_inputs(args.link_inputs, args.candidate, manifest)
    family = None
    if args.family_build:
        if args.correct_allocator:
            raise ValueError('Family closure already includes its allocator implementation')
        family = json.loads(args.family_build.read_bytes())
        if family['schema'] != 'native-kernel-family-build.v1' or Path(family['candidate']).resolve() != args.candidate.resolve():
            raise ValueError('Kernel family candidate/schema mismatch')
        for item in family['sources'] + family['objects']:
            if digest(Path(item['path'])) != item['sha256']:
                raise ValueError('Kernel family artifact changed')
    objects = []
    records = []
    for entry in inputs['artifacts']:
        if family and entry['role'] not in ('archive:core', 'archive:at3'):
            continue
        original = args.candidate / entry['path']
        if original.stat().st_size != entry['size'] or digest(original) != entry['sha256']:
            raise ValueError(f'Frozen artifact changed: {entry["role"]}')
        target = output / 'objects' / original.name
        shutil.copyfile(original, target)
        if digest(target) != entry['sha256']:
            raise ValueError('Staged artifact changed')
        objects.append(target)
        records.append({'role': entry['role'], 'sha256': entry['sha256'], 'path': str(target)})
    if family:
        objects = [Path(item['path']) for item in family['objects']] + objects
    source = Path(__file__).with_name('native_dispatcher.cpp')
    snapshot = output / source.name
    shutil.copyfile(source, snapshot)
    reference = json.loads(args.reference.read_bytes())
    write(output / 'fixture.txt', fixture(reference))
    overlay = args.candidate / 'overlay/PSPRecomp'
    host_include = Path(family['header']).parent if family else overlay / 'profiles/web/host'
    cflags = shlex.split(wsl(['/usr/bin/pkg-config', '--cflags', 'sdl2'], 'pkg-cflags').stdout.decode())
    libraries = shlex.split(wsl(['/usr/bin/pkg-config', '--libs', 'sdl2'], 'pkg-libs').stdout.decode())
    compile_command = ['/usr/bin/c++', '-O2', '-std=c++20', '-Wall', '-Wextra',
                       '-I' + linux(overlay / 'include'), '-I' + linux(host_include),
                       *cflags, '-c', linux(snapshot), '-o', linux(output / 'native_dispatcher.o')]
    wsl(compile_command, 'compile')
    correction = None
    if args.correct_allocator:
        spec = importlib.util.spec_from_file_location('allocator_patch', repo / 'tools/native_kernel/allocator_patch.py')
        patch = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(patch)
        original = overlay / 'profiles/web/host/kernel.cpp'
        derived = output / 'kernel.cpp'
        write(derived, patch.corrected_source(original.read_text(encoding='utf-8')))
        corrected_object = output / 'kernel.cpp.o'
        kernel_command = ['/usr/bin/c++', '-O3', '-DNDEBUG', '-std=c++20', '-Wall', '-Wextra',
                          '-I' + linux(overlay / 'include'), '-I' + linux(overlay / 'profiles/web/host'),
                          '-I' + linux(overlay / 'profiles/web/third_party/at3_standalone'),
                          *cflags, '-c', linux(derived), '-o', linux(corrected_object)]
        wsl(kernel_command, 'compile-kernel')
        objects = [corrected_object if path.name == 'kernel.cpp.o' else path for path in objects]
        correction = {'original_sha256': digest(original), 'source_sha256': digest(derived),
                      'object_sha256': digest(corrected_object), 'compile_command': kernel_command,
                      'patch_sha256': digest(repo / 'tools/native_kernel/allocator_patch.py')}
    link_command = ['/usr/bin/c++', '-pthread', '-o', linux(output / 'native-dispatcher'),
                    linux(output / 'native_dispatcher.o'), *map(linux, objects), '-lEGL', '-lGLESv2', *libraries]
    wsl(link_command, 'link')
    command = [linux(output / 'native-dispatcher'), linux(output / 'fixture.txt'), linux(output / 'native.json')]
    wsl(command, 'execute')
    injected_command = [linux(output / 'native-dispatcher'), linux(output / 'fixture.txt'),
                        linux(output / 'injected-native.json'), '--inject-invalid-head']
    wsl(injected_command, 'execute-injected')
    receipt = {'schema': 'psprecomp.sysmem.native-build.v1', 'source_sha256': digest(snapshot),
               'reference_sha256': digest(args.reference), 'fixture_sha256': digest(output / 'fixture.txt'),
               'native_sha256': digest(output / 'native.json'), 'link_inputs': inputs,
               'staged_artifacts': records, 'compile_command': compile_command, 'link_command': link_command,
               'execute_command': command, 'linux_environment': linux_env,
               'correction': correction, 'injected_execute_command': injected_command,
               'injected_sha256': digest(output / 'injected-native.json'),
               'binary_sha256': digest(output / 'native-dispatcher')}
    if family:
        receipt['family_build'] = {'path': str(args.family_build), 'sha256': digest(args.family_build)}
    write(output / 'receipt.json', json.dumps(receipt, indent=2) + '\n')
    return receipt


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--candidate', type=Path, required=True)
    parser.add_argument('--link-inputs', type=Path, required=True)
    parser.add_argument('--reference', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--correct-allocator', action='store_true')
    parser.add_argument('--family-build', type=Path)
    args = parser.parse_args()
    receipt = run(args)
    print(json.dumps({'native_sha256': receipt['native_sha256'], 'output': str(args.output)}))


if __name__ == '__main__':
    main()
