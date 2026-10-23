#!/usr/bin/env python3
"""Run genuine staged providers on the separately selected native Kernel.

This bounded interpreter consumer does not claim an XMB frame or performance.
The capsule and every segment are verified before any guest code executes.
"""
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


def replace_once(text: str, old: str, new: str) -> str:
    if text.count(old) != 1:
        raise ValueError('Native interpreter source anchor changed')
    return text.replace(old, new)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--family-build', type=Path, required=True)
    parser.add_argument('--capsule', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--budget', type=int, default=10000000)
    parser.add_argument('--bridge-registration-profile', action='store_true',
                        help='build-select the bounded sceVshBridge DB7C3D5A registration HLE')
    parser.add_argument('--power-wakeup-profile', action='store_true',
                        help='build-select the bounded sceVshBridge C949966C / Power BA566CD0 HLE')
    parser.add_argument('--flash1-root', type=Path,
                        help='owned flash1 input; copy only registry/system.dreg and system.ireg to private output')
    args = parser.parse_args()
    output = args.output.resolve()
    if output.drive.upper() not in {'F:', 'G:'} or args.budget < 1:
        parser.error('Use F:/G: output and positive instruction budget')
    output.mkdir(parents=True, exist_ok=False)
    for key, child in (('TEMP', 'tmp'), ('TMP', 'tmp'), ('APPDATA', 'appdata'),
                       ('LOCALAPPDATA', 'localappdata'), ('HOME', 'home'), ('USERPROFILE', 'home'),
                       ('XDG_CACHE_HOME', 'xdg-cache'), ('XDG_CONFIG_HOME', 'xdg-config'),
                       ('XDG_DATA_HOME', 'xdg-data'), ('XDG_STATE_HOME', 'xdg-state')):
        (output / child).mkdir(exist_ok=True)
        os.environ[key] = str(output / child)
    family = json.loads(args.family_build.read_bytes())
    if family['schema'] != 'native-kernel-family-build.v1':
        raise ValueError('Unexpected Kernel closure schema')
    if 'explicit-flash-mounts-v1' not in family.get('capabilities', []):
        raise ValueError('Rebuild the selected host family with explicit flash mount support')
    repo = Path(__file__).resolve().parents[2]
    spec = importlib.util.spec_from_file_location('player_builder', repo / 'tools/native_player/build_player.py')
    builder = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(builder)
    os.environ['PSPRECOMP_WSL_SCRATCH'] = str(output / 'scratch')
    candidate = Path(family['candidate'])
    mounted_registry = []
    if args.flash1_root:
        input_root = args.flash1_root.resolve(strict=True)
        if input_root.drive.upper() not in {'F:', 'G:'}:
            raise ValueError('Owned flash1 input must reside on F:/G:')
        for name in ('system.dreg', 'system.ireg'):
            source = input_root / 'registry' / name
            if not source.is_file():
                raise ValueError('Owned registry input is missing: ' + str(source))
            target = output / 'flash1' / 'registry' / name
            target.parent.mkdir(parents=True, exist_ok=True)
            source_hash = digest(source)
            shutil.copyfile(source, target)
            if digest(target) != source_hash:
                raise ValueError('Owned registry staging changed its bytes')
            mounted_registry.append({'source': str(source), 'source_sha256': source_hash,
                                     'staged': str(target), 'staged_sha256_before': source_hash})
    overlay = candidate / 'overlay/PSPRecomp'
    for item in family['sources'] + family['objects']:
        if digest(Path(item['path'])) != item['sha256']:
            raise ValueError('Selected Kernel closure changed: ' + item['path'])
    capsule = json.loads((args.capsule / 'capsule.json').read_bytes())
    if capsule['schema'] != 'psprecomp.native-capsule.v1' or capsule['executed']:
        raise ValueError('Expected a staging-only capsule')
    for module in capsule['modules']:
        for segment in module['segments']:
            name = segment['file']
            if Path(name).name != name:
                raise ValueError('Capsule path escapes directory')
            path = args.capsule / name
            if path.stat().st_size != segment['size'] or digest(path) != segment['sha256']:
                raise ValueError('Staged image changed')
    # Bind the textual loader stream to the reviewed structured metadata.
    rows = ['psprecomp-native-capsule 1']
    for index, module in enumerate(capsule['modules']):
        rows.append(f'module {index} {module["entry"]} {module["gp"]} {json.dumps(module["name"])}')
        for segment in module['segments']:
            rows.append(f'segment {index} {segment["address"]} {segment["size"]} {segment["file_size"]} '
                        f'{segment["flags"]} {json.dumps(segment["file"])}')
    for item in capsule['host_or_unresolved_function_imports']:
        rows.append(f'import {item["address"]} {json.dumps(item["library"])} {item["nid"]}')
    expected = '\n'.join(rows) + '\n'
    if (args.capsule / 'capsule.txt').read_text(encoding='utf-8') != expected:
        raise ValueError('Capsule text differs from checked structured metadata')
    host = Path(family['header']).parent
    original_interpreter = overlay / 'src/interpreter.cpp'
    manifest = builder.require_manifest(candidate)
    original_hash = next(entry['sha256'].lower() for entry in manifest['source_closure']['files']
                         if entry['path'] == 'PSPRecomp/src/interpreter.cpp')
    if digest(original_interpreter) != original_hash:
        raise ValueError('Frozen interpreter changed')
    text = original_interpreter.read_text(encoding='utf-8')
    text = replace_once(text, 'namespace psprecomp {', 'namespace psprecomp {\n'
                        'bool native_vsh_instruction(Runtime &, std::uint32_t, std::uint32_t);')
    text = replace_once(text, 'constexpr std::uint32_t kBudget = 1u << 20u;',
                        'constexpr std::uint32_t kBudget = 4096u;')
    text = replace_once(text, '        const DecodedInstruction d = decode_allegrex(m.load32(pc));\n'
                        '        if (!d.has_delay_slot()) {',
                        '        if (!native_vsh_instruction(rt, pc, m.load32(pc))) return;\n'
                        '        const DecodedInstruction d = decode_allegrex(m.load32(pc));\n'
                        '        if (!d.has_delay_slot()) {')
    text = replace_once(text, '    auto &m = rt.memory();\n    const auto imm = static_cast<std::int32_t>(d.immediate);',
                        '    if (pc != ctx.pc && !native_vsh_instruction(rt, pc, d.word)) return false;\n'
                        '    auto &m = rt.memory();\n    const auto imm = static_cast<std::int32_t>(d.immediate);')
    snapshot = output / 'interpreter.cpp'
    snapshot.write_text(text, encoding='utf-8', newline='\n')
    main_source = Path(__file__).with_name('main.cpp')
    shutil.copyfile(main_source, output / 'main.cpp')
    shutil.copyfile(main_source.with_name('profile.hpp'), output / 'profile.hpp')
    bridge_header = main_source.with_name('bridge_registration.hpp')
    if args.bridge_registration_profile:
        shutil.copyfile(bridge_header, output / bridge_header.name)
    power_header = main_source.with_name('power_wakeup.hpp')
    if args.power_wakeup_profile:
        shutil.copyfile(power_header, output / power_header.name)
    cflags = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--cflags', 'sdl2'], capture=True).stdout)
    libraries = shlex.split(builder.run_wsl(['/usr/bin/pkg-config', '--libs', 'sdl2'], capture=True).stdout)
    flags = ['/usr/bin/c++', '-O2', '-std=c++20', '-Wall', '-Wextra',
             '-I' + builder.wsl_path(host), '-I' + builder.wsl_path(overlay / 'include'), *cflags]
    commands = []
    for name in ('main', 'interpreter'):
        command = [*flags, '-c', builder.wsl_path(output / (name + '.cpp')),
                   '-o', builder.wsl_path(output / (name + '.o'))]
        if name == 'main' and 'registry-worker-caller-candidate-v1' in family.get('capabilities', []):
            command.insert(1, '-DPSPRECOMP_REGISTRY_CONTEXT_OBSERVER=1')
        if name == 'main' and args.bridge_registration_profile:
            command.insert(1, '-DPSPRECOMP_VSH_BRIDGE_REGISTRATION_PROFILE=1')
        if name == 'main' and args.power_wakeup_profile:
            command.insert(1, '-DPSPRECOMP_VSH_POWER_WAKEUP_PROFILE=1')
        result = builder.run_wsl(command, capture=True, check=False)
        (output / (name + '.stderr')).write_text(result.stderr, encoding='utf-8', newline='\n')
        if result.returncode:
            raise RuntimeError('Native VSH compile failed: ' + name)
        commands.append(command)
    archives = []
    for entry in family['frozen_inputs']['artifacts']:
        if entry['role'] not in ('archive:core', 'archive:at3'):
            continue
        path = candidate / entry['path']
        if digest(path) != entry['sha256']:
            raise ValueError('Core archive changed')
        archives.append(path)
    link = ['/usr/bin/c++', '-pthread', '-o', builder.wsl_path(output / 'native-vsh'),
            builder.wsl_path(output / 'main.o'), builder.wsl_path(output / 'interpreter.o'),
            *[builder.wsl_path(Path(item['path'])) for item in family['objects']],
            *map(builder.wsl_path, archives), '-lEGL', '-lGLESv2', *libraries]
    builder.run_wsl(link)
    execute = [builder.wsl_path(output / 'native-vsh'), builder.wsl_path(args.capsule.resolve()),
               builder.wsl_path(output / 'run'), str(args.budget)]
    if mounted_registry:
        execute.append(builder.wsl_path(output / 'flash1'))
    result = builder.run_wsl(execute, env={'SDL_AUDIODRIVER': 'dummy'}, capture=True, check=False)
    (output / 'process.stdout').write_text(result.stdout, encoding='utf-8', newline='\n')
    (output / 'process.stderr').write_text(result.stderr, encoding='utf-8', newline='\n')
    for item in mounted_registry:
        if digest(Path(item['source'])) != item['source_sha256']:
            raise ValueError('Owned registry input changed during execution')
        item['staged_sha256_after'] = digest(Path(item['staged']))
    receipt = {'schema': 'psprecomp.native-vsh-build.v1', 'family_build_sha256': digest(args.family_build),
               'capsule_sha256': digest(args.capsule / 'capsule.json'), 'main_sha256': digest(output / 'main.cpp'),
               'profile_sha256': digest(output / 'profile.hpp'),
               'bridge_registration_profile': args.bridge_registration_profile,
               'bridge_registration_header_sha256':
                   digest(output / 'bridge_registration.hpp') if args.bridge_registration_profile else None,
               'power_wakeup_profile': args.power_wakeup_profile,
               'power_wakeup_header_sha256':
                   digest(output / 'power_wakeup.hpp') if args.power_wakeup_profile else None,
               'original_interpreter_sha256': original_hash, 'derived_interpreter_sha256': digest(snapshot),
               'compile_commands': commands, 'link_command': link, 'execute_command': execute,
               'exit_code': result.returncode, 'linux_environment': builder.wsl_environment(),
               'mounted_registry': mounted_registry,
               'binary_sha256': digest(output / 'native-vsh')}
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8', newline='\n')
    print(json.dumps({'exit_code': result.returncode, 'output': str(output)}))


if __name__ == '__main__':
    main()
