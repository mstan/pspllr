#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the pinned original Registry PRX with explicit Jpcsp HLE dependencies."""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import time


REGISTRY_SHA256 = 'ac77f98393154b248e93f713b52d2bdfec4900f88856c72336bdf5a0257e74ff'


def load_local_module(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise RuntimeError(f'Could not load local fixture module: {path}')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def write(path: Path, value: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(value, encoding='utf-8', newline='\n')


def replace_once(text: str, old: str, new: str) -> str:
    if text.count(old) != 1:
        raise ValueError(f'Expected one pinned source anchor, got {text.count(old)}: {old!r}')
    return text.replace(old, new)


def verify_reference(root: Path, common) -> tuple[Path, Path, dict]:
    source = root / 'source-trace'
    inputs = root / 'inputs-01'
    jar = source / 'bin/jpcsp.jar'
    if digest(jar) != common.JAR_SHA256:
        raise ValueError('Qualified reference JAR identity changed')
    manifest_path = source.parent / 'trace-build-manifest.json'
    manifest = json.loads(manifest_path.read_bytes())
    for entry in manifest['modified_sources']:
        if digest(source / entry['path']) != entry['sha256']:
            raise ValueError(f'Qualified reference source changed: {entry["path"]}')
    for relative, expected in common.BASE_SOURCES.items():
        if digest(source / relative) != expected:
            raise ValueError(f'Base observer source changed: {relative}')
    return source, inputs, manifest


def make_overlay(source: Path, output: Path, fixture_source: str, common) -> tuple[list[Path], list[dict]]:
    patches = {
        'jpcsp/Processor.java': [
            ('instruction.interpret(this, opcode);',
             'if (!jpcsp.trace.RegistrySubsystemReference.beforeInstruction(this, cpu.pc - 4, opcode)) {\n'
             '            instruction.interpret(this, opcode);\n'
             '        }'),
            ('delaySlotInstruction.interpret(this, delaySlotOpcode);',
             'if (!jpcsp.trace.RegistrySubsystemReference.beforeInstruction(this, cpu.pc - 4, delaySlotOpcode)) {\n'
             '            delaySlotInstruction.interpret(this, delaySlotOpcode);\n'
             '        }')],
        'jpcsp/MainGUI.java': [
            ('maingui.setVisible(true);', 'maingui.setVisible(false);'),
            ('maingui.processArgs(fargs);',
             'maingui.processArgs(fargs);\n'
             '                jpcsp.trace.RegistrySubsystemReference.afterLoad();')],
        'jpcsp/Allegrex/compiler/CompilerContext.java': [
            ('        mv.visitMethodInsn(Opcodes.INVOKEVIRTUAL, Type.getInternalName(func.getHLEModuleMethod().getDeclaringClass()), func.getFunctionName(), methodDescriptor.toString(), false);\n\n'
             '        storeReturnValue(func, returnType);',
             '        loadImm(func.getNid());\n'
             '        mv.visitMethodInsn(Opcodes.INVOKESTATIC, "jpcsp/trace/RegistrySubsystemReference", "providerEnter", "(I)V", false);\n'
             '        mv.visitMethodInsn(Opcodes.INVOKEVIRTUAL, Type.getInternalName(func.getHLEModuleMethod().getDeclaringClass()), func.getFunctionName(), methodDescriptor.toString(), false);\n\n'
             '        storeReturnValue(func, returnType);\n'
             '        loadImm(func.getNid());\n'
             '        loadRegister(_v0);\n'
             '        mv.visitMethodInsn(Opcodes.INVOKESTATIC, "jpcsp/trace/RegistrySubsystemReference", "providerReturn", "(II)V", false);')]
    }
    sources: list[Path] = []
    provenance: list[dict] = []
    for relative, replacements in patches.items():
        original = source / 'src' / relative
        text = original.read_text(encoding='utf-8')
        for old, new in replacements:
            text = replace_once(text, old, new)
        patched = output / 'src' / relative
        write(patched, text)
        sources.append(patched)
        provenance.append({'path': relative, 'original_sha256': digest(original),
                           'overlay_sha256': digest(patched)})
    driver = output / 'src/jpcsp/trace/RegistrySubsystemReference.java'
    write(driver, fixture_source)
    sources.append(driver)
    return sources, provenance


def build(source: Path, output: Path, fixture_source: str, common, jdk: Path,
          env: dict) -> tuple[Path, str, list[dict]]:
    classes = output / 'classes'
    classes.mkdir()
    sources, provenance = make_overlay(source, output, fixture_source, common)
    cp = ';'.join(str(source / item) for item in ('bin/jpcsp.jar', 'lib/*', 'lib/lwjgl-3.2.3/*'))
    command = [str(jdk / 'bin/javac.exe'), '-encoding', 'UTF-8', '-source', '8', '-target', '8',
               '-cp', cp, '-d', str(classes), *map(str, sources)]
    result = subprocess.run(command, env=env, capture_output=True, timeout=120)
    (output / 'build.stdout').write_bytes(result.stdout)
    (output / 'build.stderr').write_bytes(result.stderr)
    if result.returncode:
        raise RuntimeError(f'Isolated Registry observer compilation failed; inspect {output / "build.stderr"}')
    return classes, cp, provenance


def java_base(jdk: Path, source: Path, classes: Path, cp: str, output: Path, temp: Path) -> list[str]:
    native = ';'.join(str(source / item) for item in ('lib/windows-amd64', 'lib/jinput-2.0.9-natives-all'))
    return [str(jdk / 'bin/java.exe'),
            '-Xmx2048m', '-Xss2m', '--add-exports=java.desktop/sun.awt.image=ALL-UNNAMED',
            '-Djava.library.path=' + native, '-Dorg.lwjgl.system.allocator=system',
            '-Djava.io.tmpdir=' + str(temp), '-Djna.tmpdir=' + str(temp),
            '-Duser.home=' + str(output / 'home'),
            '-Dorg.lwjgl.system.SharedLibraryExtractPath=' + str(output / 'native-cache'),
            '-cp', str(classes) + ';' + cp]


def serializer_smoke(jdk: Path, source: Path, classes: Path, cp: str, output: Path, temp: Path, env: dict) -> dict:
    report = output / 'serializer-smoke.json'
    command = java_base(jdk, source, classes, cp, output, temp)
    command += ['-Dpsprecomp.registry.output=' + str(report),
                'jpcsp.trace.RegistrySubsystemReference', '--serializer-smoke']
    result = subprocess.run(command, cwd=output, env=env, capture_output=True, timeout=30)
    (output / 'serializer-smoke.stdout').write_bytes(result.stdout)
    (output / 'serializer-smoke.stderr').write_bytes(result.stderr)
    if result.returncode != 0 or not report.is_file():
        raise RuntimeError(f'Java serializer smoke failed; inspect {output / "serializer-smoke.stderr"}')
    data = json.loads(report.read_bytes())
    if (data.get('schema') != 'psprecomp.registry.subsystem-reference.v1'
            or data.get('status') != 'complete'
            or data.get('error') != 'smoke "quoted" value'
            or data.get('module', {}).get('name') != 'serializer "smoke"'):
        raise ValueError('Java serializer smoke decoded unexpected fixture values')
    return {'returncode': result.returncode, 'report_sha256': digest(report), 'json_roundtrip': True}


def run(args: argparse.Namespace) -> dict:
    output = args.output.resolve()
    if output.drive.upper() not in {'F:', 'G:'}:
        raise ValueError('Reference output and all caches must reside on F: or G:')
    output.mkdir(parents=True, exist_ok=False)
    task_tmp = output / 'tmp'
    task_tmp.mkdir()
    for key, relative in {'TEMP': 'tmp', 'TMP': 'tmp', 'LOCALAPPDATA': 'localappdata',
                          'APPDATA': 'appdata', 'USERPROFILE': 'home'}.items():
        target = output / relative
        target.mkdir(exist_ok=True)
        os.environ[key] = str(target)
    os.environ['PYTHONDONTWRITEBYTECODE'] = '1'
    common_path = Path(__file__).resolve().parents[1] / 'sysmem' / 'run_reference.py'
    common = load_local_module('pspref_registry_subsystem_base', common_path)
    fixture = load_local_module('pspref_registry_subsystem_fixture', Path(__file__).with_name('subsystem_fixture.py'))
    root = args.reference_root.resolve()
    source, inputs, manifest = verify_reference(root, common)
    registry_input = inputs / 'flash0-decrypted/kd/registry.prx'
    if digest(registry_input) != REGISTRY_SHA256:
        raise ValueError('Pinned decrypted Registry PRX identity changed')
    flash1_input = inputs / 'hardware-660me-flash1-02/flash1'
    if not flash1_input.is_dir():
        raise ValueError('Pinned private flash1 fixture is missing')

    env = os.environ.copy()
    env['__GL_SHADER_DISK_CACHE'] = '0'
    env['MESA_SHADER_CACHE_DISABLE'] = 'true'
    env['PYTHONPYCACHEPREFIX'] = str(output / 'python-cache')
    classes, cp, overlay_provenance = build(source, output, fixture.source(), common, args.jdk, env)
    smoke = serializer_smoke(args.jdk, source, classes, cp, output, task_tmp, env)
    if args.smoke_only:
        return {'schema': 'psprecomp.registry.subsystem-build.v1', 'serializer_smoke': smoke,
                'build_source_sha256': digest(output / 'src/jpcsp/trace/RegistrySubsystemReference.java'),
                'base_jar_sha256': digest(source / 'bin/jpcsp.jar'), 'output': str(output)}

    work = output / 'work'
    work.mkdir()
    flash1 = work / 'flash1'
    shutil.copytree(flash1_input, flash1)
    for name in ('flash0', 'flash2', 'ms0'):
        (work / name).mkdir()
    staged_prx = work / 'registry.prx'
    shutil.copyfile(registry_input, staged_prx)
    settings = work / 'Settings.properties'
    write(settings, 'emu.model=0\nemu.compiler=1\nemu.language=en_US\n'
          'emu.mutesound=1\ngui.fullscreen=0\ngui.openLogwindow=0\ngui.saveWindowPos=0\n')
    log_settings = work / 'LogSettings.xml'
    write(log_settings, '<?xml version="1.0"?>\n'
          '<!DOCTYPE log4j:configuration SYSTEM "log4j.dtd">\n'
          '<log4j:configuration xmlns:log4j="http://jakarta.apache.org/log4j/">'
          '<root><level value="off"/></root></log4j:configuration>\n')
    report_path = output / 'reference.json'
    command = java_base(args.jdk, source, classes, cp, output, task_tmp)
    command += ['-Dpsprecomp.registry.output=' + str(report_path),
                '-Dpsprecomp.registry.sha256=' + REGISTRY_SHA256,
                'jpcsp.MainGUI', '--flash0', str(work / 'flash0'), '--flash1', str(flash1),
                '--flash2', str(work / 'flash2'), '--ms0', str(work / 'ms0'),
                '--logsettings', str(log_settings), '--settingsFileName', str(settings),
                '--loadfile', str(staged_prx)]
    receipt = {'schema': 'psprecomp.registry.subsystem-reference-build.v1', 'command': command,
               'base_jar_sha256': digest(source / 'bin/jpcsp.jar'),
               'source_revision': manifest['source_revision'],
               'registry_prx_sha256': digest(staged_prx),
               'flash1_input': str(flash1_input),
               'flash1_files': [{'path': str(path.relative_to(flash1)), 'sha256': digest(path)}
                                for path in sorted(flash1.rglob('*')) if path.is_file()],
               'settings_sha256': digest(settings), 'log_settings_sha256': digest(log_settings),
               'environment': {key: env[key] for key in ('TEMP', 'TMP', 'LOCALAPPDATA', 'APPDATA', 'USERPROFILE')},
               'timeout_seconds': args.seconds, 'serializer_smoke': smoke,
               'overlays': overlay_provenance, 'firmware_reboot': False, 'emulator_run_loop': False}
    write(output / 'launch.json', json.dumps(receipt, indent=2) + '\n')
    start = time.monotonic()
    with (output / 'process.stdout').open('wb') as stdout, (output / 'process.stderr').open('wb') as stderr:
        child = subprocess.Popen(command, cwd=work, env=env, stdout=stdout, stderr=stderr,
                                 creationflags=subprocess.CREATE_NO_WINDOW)
        receipt['started_pid'] = child.pid
        try:
            exit_code = child.wait(timeout=args.seconds)
        except subprocess.TimeoutExpired:
            child.terminate()
            exit_code = child.wait(timeout=20)
            receipt['timed_out'] = True
    receipt['exit_code'] = exit_code
    receipt['elapsed_seconds'] = round(time.monotonic() - start, 3)
    if report_path.exists():
        result = json.loads(report_path.read_bytes())
        receipt['reference_sha256'] = digest(report_path)
        receipt['reference_status'] = result.get('status')
        receipt['registry_operation'] = next((item for item in result.get('registry_calls', [])
                                             if item.get('case') == 'registry_operation_summary'), None)
    write(output / 'receipt.json', json.dumps(receipt, indent=2) + '\n')
    return receipt


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference-root', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--seconds', type=int, default=120)
    parser.add_argument('--smoke-only', action='store_true',
                        help='compile the private observer and run only the JSON serializer smoke')
    parser.add_argument('--jdk', type=Path,
                        default=Path('C:/Program Files/Eclipse Adoptium/jdk-17.0.19.10-hotspot'))
    args = parser.parse_args()
    if args.seconds < 1:
        parser.error('Duration must be positive')
    receipt = run(args)
    print(json.dumps(receipt, sort_keys=True))
    if not args.smoke_only and (receipt.get('exit_code') != 0 or receipt.get('reference_status') != 'complete'):
        raise SystemExit(2)


if __name__ == '__main__':
    main()
