#!/usr/bin/env python3
"""Run the separately built, private Jpcsp reference and preserve its evidence.

Requires the qualified reference workspace described in docs/JPCSP_ORACLE.md.
Jpcsp, firmware and instrumentation remain external to PSPRecomp targets.
"""
from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import time


def digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def close_owned_window(pid: int) -> bool:
    user32 = ctypes.windll.user32
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
    windows: list[int] = []
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def inspect(hwnd: int, _: int) -> bool:
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(hwnd):
            title = ctypes.create_unicode_buffer(512)
            user32.GetWindowTextW(hwnd, title, 512)
            if title.value.startswith('Jpcsp'):
                windows.append(hwnd)
        return True

    user32.EnumWindows(callback_type(inspect), 0)
    for hwnd in windows:
        user32.PostMessageW(hwnd, 0x0010, 0, 0)  # WM_CLOSE, only this child process.
    return bool(windows)


def run_once(base: Path, name: str, seconds: int, java: Path) -> dict:
    source = base / 'source-trace'
    inputs = base / 'inputs-01'
    build = json.loads((base / 'trace-build-manifest.json').read_text(encoding='utf-8'))
    jar = source / 'bin/jpcsp.jar'
    assert digest(jar) == build['jar_sha256'], 'Reference JAR identity changed'
    profile = json.loads((inputs / 'jpcsp-personalized-profile.json').read_text(encoding='utf-8'))
    run = base / name
    run.mkdir(exist_ok=False)
    for entry in profile['files']:
        rel = Path(entry['path'])
        assert not rel.is_absolute() and '..' not in rel.parts
        src = inputs / 'flash0-jpcsp-personalized' / rel
        assert digest(src) == entry['sha256'], f'Changed input: {rel}'
        dst = run / 'flash0' / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)
    shutil.copytree(inputs / 'hardware-660me-flash1-02/flash1', run / 'flash1')
    for directory in ('flash2', 'flash3', 'ms0', 'tmp', 'frames'):
        (run / directory).mkdir()
    for src, dst in ((inputs / 'nand.ipl.bin', run / 'nand.ipl.bin'),
                     (source / 'Compiler.xml', run / 'Compiler.xml')):
        shutil.copyfile(src, dst)
    (run / 'Settings.properties').write_text(
        'emu.model=0\nemu.compiler=1\nemu.language=en_US\nemu.mutesound=1\n'
        'gui.openLogwindow=0\ngui.saveWindowPos=0\n', encoding='utf-8')
    (run / 'LogSettings.xml').write_text('''<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE log4j:configuration SYSTEM "log4j.dtd">
<log4j:configuration xmlns:log4j="http://jakarta.apache.org/log4j/">
<appender name="File" class="org.apache.log4j.FileAppender"><param name="File" value="boot.log"/><param name="Append" value="false"/><layout class="org.apache.log4j.PatternLayout"><param name="ConversionPattern" value="%r %p %c %X{LLE-thread} - %m%n"/></layout></appender>
<logger name="hle.reboot"><level value="debug"/></logger>
<logger name="compiler"><level value="info"/></logger>
<root><level value="info"/><appender-ref ref="File"/></root>
</log4j:configuration>
''', encoding='utf-8')
    cp = ';'.join(str(source / p) for p in ('bin/jpcsp.jar', 'lib/*', 'lib/lwjgl-3.2.3/*'))
    native = ';'.join(str(source / p) for p in ('lib/windows-amd64', 'lib/jinput-2.0.9-natives-all'))
    cmd = [str(java), '-Xmx2048m', '-Xss2m',
           '--add-exports=java.desktop/sun.awt.image=ALL-UNNAMED',
           '-Djava.library.path=' + native, '-Dorg.lwjgl.system.allocator=system',
           '-Dpsprecomp.trace.file=' + str(run / 'trace.jsonl'),
           '-Dpsprecomp.trace.frameDir=' + str(run / 'frames'),
           '-Dpsprecomp.trace.maxFrames=3', '-Dpsprecomp.trace.firstFrameMs=30000',
           '-Dpsprecomp.trace.frameIntervalMs=15000',
           '-Dpsprecomp.trace.ramDump=' + str(run / 'fault-ram.bin'),
           '-cp', cp, 'jpcsp.MainGUI']
    for device in ('flash0', 'flash1', 'flash2', 'ms0'):
        cmd += ['--' + device, str(run / device)]
    cmd += ['--logsettings', str(run / 'LogSettings.xml'), '--reboot', '--run']
    report = {'schema': 'psprecomp.jpcsp.reference-run.v1', 'command': cmd,
              'reference_build': build, 'input_profile_sha256': digest(inputs / 'jpcsp-personalized-profile.json'),
              'nand_ipl_sha256': digest(run / 'nand.ipl.bin'),
              'flash1_files': [{'path': str(p.relative_to(run / 'flash1')), 'sha256': digest(p)}
                               for p in sorted((run / 'flash1').rglob('*')) if p.is_file()],
              'settings_sha256': digest(run / 'Settings.properties'),
              'compiler_rules_sha256': digest(run / 'Compiler.xml'),
              'flash1_provenance': 'private PSP-1000 6.60 ME configuration used explicitly with OFW 6.61',
              'requested_seconds': seconds, 'recognizable_xmb': 'requires visual review',
              'reference_only': True}
    start = time.monotonic()
    with (run / 'stdout.log').open('wb') as stdout, (run / 'stderr.log').open('wb') as stderr:
        child = subprocess.Popen(cmd, cwd=run, stdout=stdout, stderr=stderr)
        report['pid'] = child.pid
        (run / 'launch.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
        print(json.dumps({'started': name, 'pid': child.pid}), flush=True)
        while child.poll() is None and time.monotonic() - start < seconds:
            time.sleep(1)
        if child.poll() is None:
            report['close_requested'] = close_owned_window(child.pid)
            try:
                child.wait(timeout=20)
            except subprocess.TimeoutExpired:
                report['close_timed_out'] = True
        report['exit_code'] = child.poll()
    report['elapsed_seconds'] = round(time.monotonic() - start, 2)
    report['artifacts'] = [{'path': str(p.relative_to(run)), 'sha256': digest(p), 'bytes': p.stat().st_size}
                           for p in sorted(run.rglob('*')) if p.is_file() and
                           (p.parent.name == 'frames' or p.name in ('trace.jsonl', 'boot.log', 'fault-ram.bin'))]
    (run / 'report.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({'finished': name, 'exit_code': report['exit_code'],
                      'frames': len(list((run / 'frames').glob('*.png')))}), flush=True)
    if report['exit_code'] != 0:
        raise RuntimeError('Reference did not exit cleanly; see preserved report before starting another run')
    if not list((run / 'frames').glob('*.png')):
        raise RuntimeError('No framebuffer captured; see preserved report')
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference-root', type=Path, required=True)
    parser.add_argument('--prefix', required=True, help='New output directory prefix; existing runs are never overwritten')
    parser.add_argument('--runs', type=int, default=1)
    parser.add_argument('--seconds', type=int, default=75)
    parser.add_argument('--java', type=Path, default=Path('C:/Program Files/Eclipse Adoptium/jdk-17.0.19.10-hotspot/bin/java.exe'))
    args = parser.parse_args()
    if not re.fullmatch(r'[A-Za-z0-9_-]+', args.prefix) or args.runs < 1 or args.seconds < 1:
        parser.error('Use a simple directory prefix and positive run count/duration')
    for index in range(1, args.runs + 1):
        run_once(args.reference_root.resolve(), f'{args.prefix}-{index:02}', args.seconds, args.java)


if __name__ == '__main__':
    main()
