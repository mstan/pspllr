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


REFERENCE_REVISION = 'cd20cf312b358b4260f26f6754f9c62926c70ba6'
OVERLAY_SOURCE_SHA256 = {
    'jpcsp/Processor.java': 'ea9982f17681ed6f95173a76a8769c1a0ff784d7417dbd2d34d2b7a46823184e',
    'jpcsp/Allegrex/compiler/InterpretExecutable.java': 'f8b15fe7d1b7459f325ebc59e9a1818037ffcd7874da2c22d0b5e1d6e6535085',
    'jpcsp/Allegrex/compiler/nativeCode/CachedInterpreter.java': '4f30bdcaa8cfea6dbab05290500072c7a3004dbe0f40bfc0f2e43498d6c18b8e',
    'jpcsp/Allegrex/compiler/Compiler.java': '8fee5af36bdba2a24014b06c09523b957573bb98d0aed148b37f9bedc9592614',
    'jpcsp/MainGUI.java': '99581864b3460c7b5d78370c64b176cf4dc26c004901bf653f4866f2b63bc0de',
    'jpcsp/Allegrex/compiler/CodeInstruction.java': '4c923ab1af78191dd5354ba1f9d1beb413e57311c58881f7e030a069c2338384',
    'jpcsp/HLE/modules/ThreadManForUser.java': 'e2106abd57d904f07391494e28d8ea405966e12eb34911a129d08fd0f6594e4c',
    'jpcsp/Emulator.java': '2cb9778f86c65533979177273e79c5d34fc9340ec8f320fe95b2f648d7936f4a',
    'jpcsp/graphics/RE/RenderingEngineFactory.java': '2d6323bfde4171d184875589ccce9c387181195a4fc7a5ddd6f04e9220fecd8d',
    'jpcsp/graphics/VideoEngine.java': '72c9d7efa006b2c5bbc1e90b8a4a7d0d7a88d81afe40bc445f1f77ad18f75417',
    'jpcsp/HLE/modules/sceDisplay.java': '3dba345311c9d78d9699b10fd8c086e4767a81c8e316a0f721b961846fdb4a08',
    'jpcsp/Allegrex/compiler/CompilerContext.java': '3356dca6ac9ef254e866d86c2aa71e3d28c55d6477fb8752e7b14782d50cee94',
}


REGISTRY_SHA256 = 'ac77f98393154b248e93f713b52d2bdfec4900f88856c72336bdf5a0257e74ff'
DEFAULT_EXPORT_TRACE_LIMIT = 400000
VSH_CREATED_WORKER_TRACE_LIMIT = 1000000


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


def file_identities(root: Path) -> list[dict]:
    return [{'path': str(path.relative_to(root)), 'sha256': digest(path)}
            for path in sorted(root.rglob('*')) if path.is_file()]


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
    if manifest['source_revision'] != REFERENCE_REVISION:
        raise ValueError('Pinned reference source revision changed')
    for relative, expected in OVERLAY_SOURCE_SHA256.items():
        if digest(source / 'src' / relative) != expected:
            raise ValueError(f'Pinned overlay input source changed: {relative}')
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
        'jpcsp/Allegrex/compiler/InterpretExecutable.java': [
            ('\t\t\tfor (int i = 0; i < insns.length; i++) {\n'
             '\t\t\t\tinsns[i].interpret(RuntimeContext.processor, opcodes[i]);\n'
             '\t\t\t}',
             '\t\t\tfor (int i = 0; i < insns.length; i++) {\n'
             '\t\t\t\tint pc = codeBlock.getStartAddress() + (i << 2);\n'
             '\t\t\t\tif (!jpcsp.trace.RegistrySubsystemReference.beforeInterpretedInstruction(pc, opcodes[i], insns[i].getClass().getName(), "InterpretExecutable.simple")) {\n'
             '\t\t\t\t\tinsns[i].interpret(RuntimeContext.processor, opcodes[i]);\n'
             '\t\t\t\t}\n'
             '\t\t\t}')],
        'jpcsp/Allegrex/compiler/nativeCode/CachedInterpreter.java': [
            ('static public void call(int numberInstructions, int codeBlockContextSize) {\n\t\t// First time being called?',
             'static public void call(int numberInstructions, int codeBlockContextSize) {\n'
             '        final int fixtureExecutionStart = getPc();\n\t\t// First time being called?'),
            ('    \tfor (int i = 0; i < numberInstructions; i++) {\n'
             '    \t\tinstructions[i].interpret(processor, opcodes[i]);\n'
             '    \t}',
             '    \tfor (int i = 0; i < numberInstructions; i++) {\n'
             '    \t\tint pc = fixtureExecutionStart + (i << 2);\n'
             '    \t\tif (!jpcsp.trace.RegistrySubsystemReference.beforeInterpretedInstruction(pc, opcodes[i], instructions[i].getClass().getName(), "CachedInterpreter")) {\n'
             '    \t\t\tinstructions[i].interpret(processor, opcodes[i]);\n'
             '    \t\t}\n'
             '    \t}')],
        'jpcsp/Allegrex/compiler/Compiler.java': [
            ('        RuntimeException exception = null;',
             '        RuntimeException exception = null;\n'
             '        String fixtureCompilationFailure = null;'),
            ('error = e;\n\n\t                context = retryCompilation(context, instanceIndex, retries, e);',
             'error = e;\n'
             '\t                fixtureCompilationFailure = e.getClass().getName() + ": " + e.toString() + " stack=" + java.util.Arrays.toString(e.getStackTrace());\n\n'
             '\t                context = retryCompilation(context, instanceIndex, retries, e);'),
            ('\t            } catch (NullPointerException e) {\n\t            \tlog.error(String.format("Catched exception \'%s\' while compiling 0x%08X (0x%08X-0x%08X)", e.toString(), address, context.getCodeBlock().getLowestAddress(), context.getCodeBlock().getHighestAddress()));',
             '\t            } catch (NullPointerException e) {\n'
             '\t            \tfixtureCompilationFailure = e.getClass().getName() + ": " + e.toString() + " stack=" + java.util.Arrays.toString(e.getStackTrace());\n'
             '\t            \tlog.error(String.format("Catched exception \'%s\' while compiling 0x%08X (0x%08X-0x%08X)", e.toString(), address, context.getCodeBlock().getLowestAddress(), context.getCodeBlock().getHighestAddress()));'),
            ('\t            } catch (VerifyError e) {\n\t            \tlog.error(String.format("Catched exception \'%s\' while compiling 0x%08X (0x%08X-0x%08X)", e.toString(), address, context.getCodeBlock().getLowestAddress(), context.getCodeBlock().getHighestAddress()));',
             '\t            } catch (VerifyError e) {\n'
             '\t            \tfixtureCompilationFailure = e.getClass().getName() + ": " + e.toString() + " stack=" + java.util.Arrays.toString(e.getStackTrace());\n'
             '\t            \tlog.error(String.format("Catched exception \'%s\' while compiling 0x%08X (0x%08X-0x%08X)", e.toString(), address, context.getCodeBlock().getLowestAddress(), context.getCodeBlock().getHighestAddress()));'),
            ('exception = e;\n\n\t                context = retryCompilation(context, instanceIndex, retries, e);',
             'exception = e;\n'
             '\t                fixtureCompilationFailure = e.getClass().getName() + ": " + e.toString() + " stack=" + java.util.Arrays.toString(e.getStackTrace());\n\n'
             '\t                context = retryCompilation(context, instanceIndex, retries, e);'),
            ('        if (executable == null) {\n        \tif (log.isDebugEnabled() && context != null) {',
             '        if (executable == null) {\n'
             '            jpcsp.trace.RegistrySubsystemReference.compilerFallback(address, lastContext, interpretedAddresses.contains(address), fixtureCompilationFailure);\n'
             '        \tif (log.isDebugEnabled() && context != null) {')],
        'jpcsp/MainGUI.java': [
            ('maingui.setVisible(true);', 'maingui.setVisible(false);'),
            ('maingui.processArgs(fargs);',
             'maingui.processArgs(fargs);\n'
             '                jpcsp.trace.RegistrySubsystemReference.afterLoad();')],
        'jpcsp/Allegrex/compiler/CodeInstruction.java': [
            ('       context.startInstruction(this);',
             '       context.loadImm(getAddress());\n'
             '       context.loadImm(getOpcode());\n'
             '       mv.visitLdcInsn(getClass().getName());\n'
             '       mv.visitMethodInsn(Opcodes.INVOKESTATIC, "jpcsp/trace/RegistrySubsystemReference", "compiledInstruction", "(IILjava/lang/String;)V", false);\n'
             '       context.startInstruction(this);')],
        'jpcsp/HLE/modules/ThreadManForUser.java': [
            ('            currentThread.saveContext();',
             '            currentThread.saveContext();\n'
             '            jpcsp.trace.RegistrySubsystemReference.threadContextSaved(currentThread);'),
            ('            newThread.restoreContext();',
             '            newThread.restoreContext();\n'
             '            jpcsp.trace.RegistrySubsystemReference.threadContextRestored(newThread);')],
        'jpcsp/Emulator.java': [
            ('        clock.resume();\n\n        try {',
             '        clock.resume();\n'
             '        jpcsp.trace.RegistrySubsystemReference.clockResumed();\n\n'
             '        try {')],
        'jpcsp/graphics/RE/RenderingEngineFactory.java': [
            ('\tprivate static IRenderingEngine createRenderingEngine(boolean forDisplay) {',
             '\tprivate static IRenderingEngine createRenderingEngine(boolean forDisplay) {\n'
             '\t\tjpcsp.trace.RegistrySubsystemReference.rejectGraphicsInitialization("RenderingEngineFactory.createRenderingEngine");'),
            ('\tpublic static IRenderingEngine createInitialRenderingEngine() {',
             '\tpublic static IRenderingEngine createInitialRenderingEngine() {\n'
             '\t\tjpcsp.trace.RegistrySubsystemReference.rejectGraphicsInitialization("RenderingEngineFactory.createInitialRenderingEngine");')],
        'jpcsp/graphics/VideoEngine.java': [
            ('    public void start() {',
             '    public void start() {\n'
             '        jpcsp.trace.RegistrySubsystemReference.rejectGraphicsInitialization("VideoEngine.start");')],
        'jpcsp/HLE/modules/sceDisplay.java': [
            ('\t\tpublic void paint(Graphics g) {\n\t\t\trender();\n\t\t}',
             '\t\tpublic void paint(Graphics g) {\n'
             '            if (jpcsp.trace.RegistrySubsystemReference.suppressDisplayForCpuFixture()) {\n'
             '                jpcsp.trace.RegistrySubsystemReference.recordDisplayPaintSuppressed();\n'
             '                return;\n'
             '            }\n'
             '\t\t\trender();\n\t\t}'),
            ('    public void step(boolean immediately) {',
             '    public void step(boolean immediately) {\n'
             '        if (jpcsp.trace.RegistrySubsystemReference.suppressDisplayForCpuFixture()) {\n'
             '            jpcsp.trace.RegistrySubsystemReference.recordDisplayStepSuppressed();\n'
             '            return;\n'
             '        }')],
        'jpcsp/Allegrex/compiler/CompilerContext.java': [
            ('        mv.visitMethodInsn(Opcodes.INVOKEVIRTUAL, Type.getInternalName(func.getHLEModuleMethod().getDeclaringClass()), func.getFunctionName(), methodDescriptor.toString(), false);\n\n'
             '        storeReturnValue(func, returnType);',
             '        loadImm(func.getNid());\n'
             '        loadCpu();\n'
             '        mv.visitMethodInsn(Opcodes.INVOKESTATIC, "jpcsp/trace/RegistrySubsystemReference", "providerEnter", "(ILjpcsp/Allegrex/CpuState;)V", false);\n'
             '        mv.visitMethodInsn(Opcodes.INVOKEVIRTUAL, Type.getInternalName(func.getHLEModuleMethod().getDeclaringClass()), func.getFunctionName(), methodDescriptor.toString(), false);\n\n'
             '        storeReturnValue(func, returnType);\n'
             '        loadImm(func.getNid());\n'
             '        loadCpu();\n'
             '        loadRegister(_v0);\n'
             '        mv.visitMethodInsn(Opcodes.INVOKESTATIC, "jpcsp/trace/RegistrySubsystemReference", "providerReturn", "(ILjpcsp/Allegrex/CpuState;I)V", false);')]
    }
    patches['jpcsp/Allegrex/compiler/CompilerContext.java'] += [
        ('public void optimizeSequence(List<CodeInstruction> codeInstructions) {\n\t\t// Optimization only possible for memoryInt',
         'public void optimizeSequence(List<CodeInstruction> codeInstructions) {\n'
         '\t\tif (jpcsp.trace.RegistrySubsystemReference.isTraceBoundGuestCode(getCodeBlock().getLowestAddress(), getCodeBlock().getHighestAddress())) return;\n'
         '\t\t// Optimization only possible for memoryInt'),
        ('int syscallAddr = nidMapper.getAddressBySyscall(code);',
         'int syscallAddr = nidMapper.getAddressBySyscall(code);\n'
         '\t\tif (jpcsp.trace.RegistrySubsystemReference.useDeclaredHleProvider(getCodeInstruction().getAddress(), code, syscallAddr)) syscallAddr = 0;'),
        ('mv.visitLabel(afterSyscallLabel);',
         '        loadImm(func.getNid());\n'
         '        loadCpu();\n'
         '        loadRegister(_v0);\n'
         '        mv.visitMethodInsn(Opcodes.INVOKESTATIC, "jpcsp/trace/RegistrySubsystemReference", "providerReturn", "(ILjpcsp/Allegrex/CpuState;I)V", false);\n'
         '        mv.visitLabel(afterSyscallLabel);\n'
         '        loadImm(getCodeInstruction().getAddress());\n'
         '        loadImm(func.getNid());\n'
         '        loadCpu();\n'
         '        loadRegister(_v0);\n'
         '        mv.visitMethodInsn(Opcodes.INVOKESTATIC, "jpcsp/trace/RegistrySubsystemReference", "recordDeclaredSyscallOutcome", "(IILjpcsp/Allegrex/CpuState;I)V", false);'),
        ('invokeStaticMethod(runtimeContextInternalName, "postSyscallFast", "()V");',
         'invokeStaticMethod(runtimeContextInternalName, "postSyscallFast", "()V");\n'
         '            loadImm(func.getNid());\n'
         '            loadCpu();\n'
         '            mv.visitMethodInsn(Opcodes.INVOKESTATIC, "jpcsp/trace/RegistrySubsystemReference", "afterSyscallResume", "(ILjpcsp/Allegrex/CpuState;)V", false);'),
        ('invokeStaticMethod(runtimeContextInternalName, "postSyscall", "()V");',
         'invokeStaticMethod(runtimeContextInternalName, "postSyscall", "()V");\n'
         '            loadImm(func.getNid());\n'
         '            loadCpu();\n'
         '            mv.visitMethodInsn(Opcodes.INVOKESTATIC, "jpcsp/trace/RegistrySubsystemReference", "afterSyscallResume", "(ILjpcsp/Allegrex/CpuState;)V", false);'),
        ('private void logSyscallStart(HLEModuleFunction func) {\n',
         'private void logSyscallStart(HLEModuleFunction func) {\n'
         '        if (jpcsp.trace.RegistrySubsystemReference.skipDeclaredImportLogging(getCodeInstruction().getAddress(), func.getNid())) return;\n'),
        ('private void logSyscallEnd(HLEModuleFunction func, boolean isErrorCode) {\n',
         'private void logSyscallEnd(HLEModuleFunction func, boolean isErrorCode) {\n'
         '        if (jpcsp.trace.RegistrySubsystemReference.skipDeclaredImportLogging(getCodeInstruction().getAddress(), func.getNid())) return;\n')]
    if set(patches) != set(OVERLAY_SOURCE_SHA256):
        raise ValueError('Every overlay target must have a reviewed source hash')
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
    fixture_source = fixture.source()
    helper_mutation = None
    if args.inject_helper_word_mismatch:
        # Mutate only the authored helper after its ordinary write/readback.
        # Keep helperWords and the expected hash intact so the instruction
        # witness must reject before the corrupted first word can execute.
        fixture_source = replace_once(
            fixture_source,
            '        RuntimeContext.removeCodeBlocks(helperAddress, code.length * 4);',
            '        Memory.getInstance().write32(helperAddress, Memory.getInstance().read32(helperAddress) ^ 1);\n'
            '        RuntimeContext.removeCodeBlocks(helperAddress, code.length * 4);')
        helper_mutation = {'target': 'authored helper first instruction', 'xor_mask': '0x00000001',
                           'phase': 'after normal helper write/readback, before JIT execution',
                           'expected_words_unchanged': True, 'firmware_unchanged': True}
    classes, cp, overlay_provenance = build(source, output, fixture_source, common, args.jdk, env)
    smoke = serializer_smoke(args.jdk, source, classes, cp, output, task_tmp, env)
    if args.smoke_only:
        return {'schema': 'psprecomp.registry.subsystem-build.v1', 'serializer_smoke': smoke,
                'build_source_sha256': digest(output / 'src/jpcsp/trace/RegistrySubsystemReference.java'),
                'base_jar_sha256': digest(source / 'bin/jpcsp.jar'), 'output': str(output)}

    work = output / 'work'
    work.mkdir()
    # The pinned compiler reads native-code sequence replacements only from
    # Compiler.xml in its working directory. Keep this instruction witness on
    # ordinary Allegrex compilation, without whole-block native substitutions.
    compiler_config = work / 'Compiler.xml'
    if compiler_config.exists():
        raise ValueError('Native-code sequence configuration must be absent')
    flash1 = work / 'flash1'
    flash1_before = file_identities(flash1_input)
    shutil.copytree(flash1_input, flash1)
    if file_identities(flash1) != flash1_before:
        raise ValueError('Private flash1 copy differs from its owned source')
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
    trace_limit = (VSH_CREATED_WORKER_TRACE_LIMIT if args.caller_profile == 'vsh-created-worker'
                   else DEFAULT_EXPORT_TRACE_LIMIT)
    command += ['-Dpsprecomp.registry.output=' + str(report_path),
                '-Dpsprecomp.registry.sha256=' + REGISTRY_SHA256,
                '-Dpsprecomp.registry.mode=' + args.mode,
                '-Dpsprecomp.registry.case=' + args.case]
    if args.caller_profile != 'vsh':
        command += ['-Dpsprecomp.registry.caller_profile=' + args.caller_profile,
                    '-Dpsprecomp.registry.trace_limit=' + str(trace_limit)]
    command += ['jpcsp.MainGUI', '--flash0', str(work / 'flash0'), '--flash1', str(flash1),
                '--flash2', str(work / 'flash2'), '--ms0', str(work / 'ms0'),
                '--logsettings', str(log_settings), '--settingsFileName', str(settings),
                '--loadfile', str(staged_prx)]
    receipt = {'schema': 'psprecomp.registry.subsystem-reference-build.v1', 'command': command,
               'base_jar_sha256': digest(source / 'bin/jpcsp.jar'),
               'source_revision': manifest['source_revision'],
               'registry_prx_sha256': digest(staged_prx),
               'flash1_input': str(flash1_input),
               'flash1_files': flash1_before,
               'settings_sha256': digest(settings), 'log_settings_sha256': digest(log_settings),
               'environment': {key: env[key] for key in ('TEMP', 'TMP', 'LOCALAPPDATA', 'APPDATA', 'USERPROFILE')},
               'timeout_seconds': args.seconds, 'serializer_smoke': smoke,
               'mode': args.mode, 'case': args.case, 'caller_profile': args.caller_profile,
               'requested_thread_attr': '0x00104000' if args.caller_profile == 'vsh-created-worker' else '0xc0000000',
               'original_export_trace_character_limit': trace_limit,
               'overlays': overlay_provenance, 'firmware_reboot': False,
               'authored_helper_mutation': helper_mutation,
               'emulator_run_loop': args.mode == 'scheduled',
               'renderer_initialization_forbidden': args.mode == 'scheduled',
               'native_code_sequences': {
                   'configuration': str(compiler_config), 'absent_before_run': True,
                   'pinned_compiler_selection': 'NativeCodeManager(null) when work/Compiler.xml is absent',
                   'whole_block_native_substitutions': False}}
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
    receipt['flash1_after'] = file_identities(flash1)
    receipt['owned_flash1_unchanged'] = file_identities(flash1_input) == flash1_before
    if not receipt['owned_flash1_unchanged']:
        write(output / 'receipt.json', json.dumps(receipt, indent=2) + '\n')
        raise ValueError('Owned flash1 source changed during the private run')
    receipt['native_code_sequences']['absent_after_run'] = not compiler_config.exists()
    if compiler_config.exists():
        write(output / 'receipt.json', json.dumps(receipt, indent=2) + '\n')
        raise ValueError('Native-code sequence configuration appeared during the run')
    if report_path.exists():
        result = json.loads(report_path.read_bytes())
        receipt['reference_sha256'] = digest(report_path)
        receipt['reference_status'] = result.get('status')
        receipt['reference_error'] = result.get('error')
        receipt['registry_operation'] = next((item for item in result.get('registry_calls', [])
                                             if item.get('case') == 'registry_operation_summary'), None)
        receipt['registry_operations'] = result.get('registry_operations', [])
        if args.inject_helper_word_mismatch:
            witness = next((item for item in result.get('registry_calls', [])
                            if item.get('case') == 'first_hash_bound_helper_instruction'), {})
            receipt['expected_negative_matched'] = (
                exit_code == 2 and result.get('status') == 'error'
                and str(result.get('error', '')).startswith(
                    'fixture MIPS helper differs from its hash-bound instruction at ')
                and witness.get('expected_word') == '0x27bdfe80'
                and witness.get('compiled_opcode') == '0x27bdfe81'
                and witness.get('memory_word_at_guard') == '0x27bdfe81'
                and result.get('scheduled_guest_instructions') == 1
                and result.get('provider_calls') == []
                and result.get('original_export_traces') == [])
        elif args.mode == 'handoff-safe-negative':
            handoffs = [item for item in result.get('registry_calls', [])
                        if item.get('case') == 'bridge_scheduler_handoff']
            skipped_restores = [item for item in result.get('registry_calls', [])
                                if item.get('case') == 'export_snapshot_restore_skipped'
                                and item.get('label') == 'original.sceRegOpenRegistry.empty_root_mode2']
            operation = receipt['registry_operation'] or {}
            receipt['expected_negative_matched'] = (
                exit_code == 2 and result.get('status') == 'error'
                and 'switched execution context at sceIoOpen' in str(result.get('error', ''))
                and len(handoffs) == 1 and handoffs[0].get('method') == 'sceIoOpen'
                and handoffs[0].get('cpu_object_switched') is True
                and handoffs[0].get('thread_switched') is True
                and len(skipped_restores) == 1
                and skipped_restores[0].get('caller_thread_uid') == handoffs[0].get('caller_thread_uid')
                and skipped_restores[0].get('current_thread_uid') == handoffs[0].get('current_thread_uid')
                and skipped_restores[0].get('caller_cpu_identity') == handoffs[0].get('caller_cpu_identity')
                and skipped_restores[0].get('current_cpu_identity') == handoffs[0].get('current_cpu_identity')
                and not any(item.get('case') == 'bridge_resume.sceIoOpen'
                            for item in result.get('registry_calls', []))
                and operation.get('module_start_result') == '0x00000000'
                and all(operation.get(key) is None for key in (
                    'open_result', 'handle', 'close_result', 'registered_import_cleanup_result'))
                and operation.get('buffers_restored') is False
                and operation.get('buffer_restore_skipped_reason') is not None
                and operation.get('cleanup_skipped_reason') is not None
                and not any(item.get('method') == 'sceKernelDeleteMutex'
                            for item in result.get('provider_calls', [])))
    write(output / 'receipt.json', json.dumps(receipt, indent=2) + '\n')
    return receipt


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference-root', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--seconds', type=int, default=120)
    parser.add_argument('--mode', choices=('scheduled', 'handoff-safe-negative'), default='scheduled',
                        help='run the bounded RuntimeThread fixture or preserve the explicit safe handoff negative')
    parser.add_argument('--case', choices=('empty-root', 'handle-lifetime'), default='empty-root',
                        help='select the original empty-root call or bounded handle-lifetime sequence')
    parser.add_argument('--caller-profile', choices=('vsh', 'vsh-created-worker'), default='vsh',
                        help='use the existing PSP VSH thread request or the recorded VSH worker attr request')
    parser.add_argument('--smoke-only', action='store_true',
                        help='compile the private observer and run only the JSON serializer smoke')
    parser.add_argument('--inject-helper-word-mismatch', action='store_true',
                        help='negative: corrupt only the authored helper and require its instruction fence to reject')
    parser.add_argument('--jdk', type=Path,
                        default=Path('C:/Program Files/Eclipse Adoptium/jdk-17.0.19.10-hotspot'))
    args = parser.parse_args()
    if args.seconds < 1:
        parser.error('Duration must be positive')
    if args.caller_profile != 'vsh' and args.mode != 'scheduled':
        parser.error('The alternate caller profile applies only to the scheduled original Registry fixture')
    if args.caller_profile == 'vsh-created-worker' and args.case != 'handle-lifetime':
        parser.error('The worker caller profile is bounded to the guarded handle-lifetime operation sequence')
    if args.inject_helper_word_mismatch and (args.mode != 'scheduled' or args.smoke_only):
        parser.error('The helper mismatch negative requires scheduled execution')
    if args.mode == 'handoff-safe-negative' and args.case != 'empty-root':
        parser.error('The handoff-safe negative is defined only for the empty-root case')
    if args.inject_helper_word_mismatch and args.case != 'empty-root':
        parser.error('The helper mismatch negative is defined only for the empty-root case')
    receipt = run(args)
    print(json.dumps(receipt, sort_keys=True))
    if not args.smoke_only:
        if args.inject_helper_word_mismatch:
            if not receipt.get('expected_negative_matched'):
                raise SystemExit(2)
        elif args.mode == 'scheduled' and (receipt.get('exit_code') != 0 or receipt.get('reference_status') != 'complete'):
            raise SystemExit(2)
        if args.mode == 'handoff-safe-negative' and not receipt.get('expected_negative_matched'):
            raise SystemExit(2)


if __name__ == '__main__':
    main()
