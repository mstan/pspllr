#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build an isolated observer overlay and execute original SysMem exports.

Requires the private, qualified reference described in docs/JPCSP_ORACLE.md.
No reference sources, firmware or binaries enter PSPRecomp runtime targets.
"""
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


JAR_SHA256 = '7df37ee1276cb07171960a0450f295137e566182c34926f93c978749e2121270'
BASE_SOURCES = {
    'src/jpcsp/Processor.java': 'ea9982f17681ed6f95173a76a8769c1a0ff784d7417dbd2d34d2b7a46823184e',
    'src/jpcsp/MainGUI.java': '99581864b3460c7b5d78370c64b176cf4dc26c004901bf653f4866f2b63bc0de',
}


def digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def write(path: Path, value: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(value, encoding='utf-8', newline='\n')


def replace_once(text: str, old: str, new: str) -> str:
    if text.count(old) != 1:
        raise ValueError(f'Expected exactly one source anchor: {old!r}')
    return text.replace(old, new)


def run(args: argparse.Namespace) -> dict:
    output = args.output.resolve()
    if output.drive.upper() == 'C:':
        raise ValueError('Reference output and all caches must reside outside C:')
    output.mkdir(parents=True, exist_ok=False)
    source = args.reference_root.resolve() / 'source-trace'
    inputs = args.reference_root.resolve() / 'inputs-01'
    jar = source / 'bin/jpcsp.jar'
    if digest(jar) != JAR_SHA256:
        raise ValueError('Qualified reference JAR identity changed')
    manifest = json.loads((source.parent / 'trace-build-manifest.json').read_bytes())
    for entry in manifest['modified_sources']:
        if digest(source / entry['path']) != entry['sha256']:
            raise ValueError(f'Qualified source changed: {entry["path"]}')
    for relative, expected in BASE_SOURCES.items():
        if digest(source / relative) != expected:
            raise ValueError(f'Base observer source changed: {relative}')
    env = os.environ.copy()
    for key, relative in {'TEMP': 'tmp', 'TMP': 'tmp', 'LOCALAPPDATA': 'localappdata',
                          'APPDATA': 'appdata', 'USERPROFILE': 'home'}.items():
        target = output / relative
        target.mkdir(exist_ok=True)
        env[key] = str(target)
    env['__GL_SHADER_DISK_CACHE'] = '0'
    env['MESA_SHADER_CACHE_DISABLE'] = 'true'
    env['PYTHONPYCACHEPREFIX'] = str(output / 'python-cache')
    classes = output / 'classes'
    classes.mkdir()
    observer = 'SysMemContractReference'
    if args.family == 'lwmutex':
        observer = 'ThreadManContractReference'
    elif args.family == 'sysmem-profile':
        observer = 'ProfileMemoryContractReference'
    elif args.family == 'inspect-provider':
        observer = 'ProviderExportReference'
    elif args.family == 'vsh-profile':
        observer = 'VshProfileContractReference'
    patches = {
        'jpcsp/Processor.java': [
            ('opcode = cpu.fetchOpcode();',
             'opcode = cpu.fetchOpcode();\n        jpcsp.trace.SysMemContractReference.instruction(this, cpu.pc - 4, opcode);'),
            ('delaySlotOpcode = cpu.nextOpcode();',
             'delaySlotOpcode = cpu.nextOpcode();\n        jpcsp.trace.SysMemContractReference.instruction(this, cpu.pc - 4, delaySlotOpcode);')],
        'jpcsp/Allegrex/compiler/RuntimeContext.java': [
            ('PspRecompBootTrace.firmwareEntry(address, Modules.LoadCoreForKernelModule.getTraceModuleEntryName(address));',
             'PspRecompBootTrace.firmwareEntry(address, Modules.LoadCoreForKernelModule.getTraceModuleEntryName(address));\n'
             '            jpcsp.trace.SysMemContractReference.boundary(address, Modules.LoadCoreForKernelModule.getTraceModuleEntryName(address));')],
        'jpcsp/MainGUI.java': [('maingui.setVisible(true);', 'maingui.setVisible(false);')],
    }
    sources = []
    provenance = []
    for relative, replacements in patches.items():
        original = source / 'src' / relative
        text = original.read_text(encoding='utf-8')
        for old, new in replacements:
            new = new.replace('SysMemContractReference', observer)
            text = replace_once(text, old, new)
        patched = output / 'src' / relative
        write(patched, text)
        sources.append(patched)
        provenance.append({'path': relative, 'original_sha256': digest(original),
                           'overlay_sha256': digest(patched)})
    driver = Path(__file__).with_name('SysMemContractReference.java')
    if args.family != 'sysmem':
        fixture = (Path(__file__).resolve().parents[1] / 'threadman/fixture.py'
                   if args.family == 'lwmutex' else Path(__file__).with_name(
                       'inspect_provider.py' if args.family == 'inspect-provider' else
                       'vsh_profile_fixture.py' if args.family == 'vsh-profile' else 'profile_fixture.py'))
        # The generator modules are local, isolated developer tooling.
        import sys
        sys.path.insert(0, str(Path(__file__).parent))
        spec = importlib.util.spec_from_file_location('lwmutex_fixture', fixture)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        driver = output / ('src/jpcsp/trace/' + observer + '.java')
        write(driver, module.source())
    sources.append(driver)
    cp = ';'.join(str(source / path) for path in ('bin/jpcsp.jar', 'lib/*', 'lib/lwjgl-3.2.3/*'))
    command = [str(args.jdk / 'bin/javac.exe'), '-encoding', 'UTF-8', '-source', '8', '-target', '8',
               '-cp', cp, '-d', str(classes), *map(str, sources)]
    build = subprocess.run(command, env=env, capture_output=True, timeout=120)
    (output / 'build.stdout').write_bytes(build.stdout)
    (output / 'build.stderr').write_bytes(build.stderr)
    if build.returncode:
        raise RuntimeError(f'Observer compilation failed: {output / "build.stderr"}')

    work = output / 'run'
    work.mkdir()
    profile_path = inputs / 'jpcsp-personalized-profile.json'
    profile = json.loads(profile_path.read_bytes())
    for entry in profile['files']:
        relative = Path(entry['path'])
        if relative.is_absolute() or '..' in relative.parts:
            raise ValueError('Unsafe firmware manifest path')
        original = inputs / 'flash0-jpcsp-personalized' / relative
        if digest(original) != entry['sha256']:
            raise ValueError(f'Changed owned firmware: {relative}')
        target = work / 'flash0' / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(original, target)
    shutil.copytree(inputs / 'hardware-660me-flash1-02/flash1', work / 'flash1')
    for directory in ('flash2', 'flash3', 'ms0', 'tmp'):
        (work / directory).mkdir()
    for original, name in ((inputs / 'nand.ipl.bin', 'nand.ipl.bin'),
                           (source / 'Compiler.xml', 'Compiler.xml')):
        shutil.copyfile(original, work / name)
    write(work / 'Settings.properties',
          'emu.model=0\nemu.compiler=1\nemu.language=en_US\nemu.mutesound=1\n'
          'gui.openLogwindow=0\ngui.saveWindowPos=0\n')
    write(work / 'LogSettings.xml', '<?xml version="1.0"?>\n'
          '<!DOCTYPE log4j:configuration SYSTEM "log4j.dtd">\n'
          '<log4j:configuration xmlns:log4j="http://jakarta.apache.org/log4j/">'
          '<root><level value="off"/></root></log4j:configuration>\n')
    native = ';'.join(str(source / path) for path in ('lib/windows-amd64', 'lib/jinput-2.0.9-natives-all'))
    report_path = output / 'reference.json'
    command = [str(args.jdk / 'bin/java.exe'), '-Xmx2048m', '-Xss2m',
               '--add-exports=java.desktop/sun.awt.image=ALL-UNNAMED',
               '-Djava.library.path=' + native, '-Dorg.lwjgl.system.allocator=system',
               '-Djava.io.tmpdir=' + env['TEMP'], '-Djna.tmpdir=' + env['TEMP'],
               '-Duser.home=' + env['USERPROFILE'],
               '-Dorg.lwjgl.system.SharedLibraryExtractPath=' + str(output / 'native-cache'),
               '-Dpsprecomp.trace.file=' + str(output / 'boot-boundaries.jsonl'),
               '-Dpsprecomp.contract.output=' + str(report_path),
               '-cp', str(classes) + ';' + cp, 'jpcsp.MainGUI']
    for device in ('flash0', 'flash1', 'flash2', 'ms0'):
        command += ['--' + device, str(work / device)]
    command += ['--logsettings', str(work / 'LogSettings.xml'), '--reboot', '--run']
    receipt = {'schema': 'psprecomp.sysmem.reference-build.v1', 'command': command,
               'base_jar_sha256': digest(jar), 'source_revision': manifest['source_revision'],
               'driver_sha256': digest(driver), 'overlays': provenance,
               'input_profile_sha256': digest(profile_path),
               'flash1_inputs': [{'path': str(path.relative_to(work / 'flash1')), 'sha256': digest(path)}
                                 for path in sorted((work / 'flash1').rglob('*')) if path.is_file()],
               'settings_sha256': digest(work / 'Settings.properties'),
               'compiler_rules_sha256': digest(work / 'Compiler.xml'),
               'nand_ipl_sha256': digest(work / 'nand.ipl.bin'),
               'environment': {key: env[key] for key in ('TEMP', 'TMP', 'LOCALAPPDATA', 'APPDATA', 'USERPROFILE')},
               'timeout_seconds': args.seconds, 'hidden': True, 'muted': True}
    write(output / 'launch.json', json.dumps(receipt, indent=2) + '\n')
    start = time.monotonic()
    with (output / 'process.stdout').open('wb') as stdout, (output / 'process.stderr').open('wb') as stderr:
        child = subprocess.Popen(command, cwd=work, env=env, stdout=stdout, stderr=stderr,
                                 creationflags=subprocess.CREATE_NO_WINDOW)
        print(json.dumps({'started_pid': child.pid, 'output': str(output)}), flush=True)
        try:
            exit_code = child.wait(timeout=args.seconds)
        except subprocess.TimeoutExpired:
            child.terminate()
            exit_code = child.wait(timeout=20)
            receipt['timed_out'] = True
    receipt['exit_code'] = exit_code
    receipt['elapsed_seconds'] = round(time.monotonic() - start, 3)
    receipt['class_files'] = [{'path': str(path.relative_to(classes)), 'sha256': digest(path)}
                              for path in sorted(classes.rglob('*.class'))]
    if report_path.exists():
        receipt['reference_sha256'] = digest(report_path)
        receipt['reference_status'] = json.loads(report_path.read_bytes())['status']
    write(output / 'receipt.json', json.dumps(receipt, indent=2) + '\n')
    return receipt


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference-root', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--seconds', type=int, default=120)
    parser.add_argument('--family', choices=('sysmem', 'sysmem-profile', 'lwmutex', 'inspect-provider', 'vsh-profile'), default='sysmem')
    parser.add_argument('--jdk', type=Path, default=Path('C:/Program Files/Eclipse Adoptium/jdk-17.0.19.10-hotspot'))
    args = parser.parse_args()
    if args.seconds < 1:
        parser.error('Duration must be positive')
    receipt = run(args)
    print(json.dumps({key: receipt.get(key) for key in ('exit_code', 'elapsed_seconds', 'reference_status')}))
    if receipt['exit_code'] != 0 or receipt.get('reference_status') != 'complete':
        raise SystemExit(2)


if __name__ == '__main__':
    main()
