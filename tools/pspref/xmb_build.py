#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the frozen Windows foundation, without launching firmware.

Requires an exact Git checkout and the selected pinned dependencies documented
in XMB_FOUNDATION_RESULTS.md. Build products stay in that private checkout;
the executable and assets are retained in a fresh output directory.
"""
from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

from xmb_foundation import REVISION, SOURCE_PINS, checked, pin, write

GIT = Path('C:/Program Files/Git/mingw64/bin/git.exe')
MSBUILD = Path('C:/Program Files/Microsoft Visual Studio/2022/Community/MSBuild/Current/Bin/MSBuild.exe')
SUBMODULES = {
    'ext/OpenXR-SDK': 'be392bf6949adeeabad5082aa79d12aacbda781f',
    'ext/SPIRV-Cross': 'f11ba9f0b21ba8fc15153d50a2a1ae31ab1cf8f7',
    'ext/aemu_postoffice': 'ef5ad120f8f2692b6151ede4de2d5263ebbc27d6',
    'ext/armips': '62adab4ef30da765f5cf22a451eb08a59c54dc8b',
    'ext/cpu_features': 'fd4ffc1632db7b4e763bd28ffa6fc9d761cf3587',
    'ext/freetype': '063ed27f481f0bcd3962fd468e1546739d7d285a',
    'ext/glslang': '50e0708ec3a5c16020c4f845c654b80b8edb80bd',
    'ext/libchdr': '8bba7745d758627258b315997a860039244cedaf',
    'ext/lua': '7648485f14e8e5ee45e8e39b1eb4d3206dbd405a',
    'ext/miniupnp': '27d13ca9beeb5541f5fbf11959dced03dac39972',
    'ext/nanosvg': '478dbb8f7ed11c3d9b20b3986a8ee2283f483ef7',
    'ext/rapidjson': '73063f5002612c6bf64fe24f851cd5cc0d83eef9',
    'ext/rcheevos': '1433173220a7eaede6a9ed7a18e94117be1821e0',
    'ext/zstd': 'f8745da6ff1ad1e7bab384bd1f9d742439278e99',
    'ffmpeg': 'b87f7c6d522d1edba77cfc4fac96ce48a236f806',
    'ext/armips/ext/filesystem': '3f1c185ab414e764c694b8171d1c4d8c5c437517',
}


def git(root: Path, *args: str) -> str:
    return subprocess.check_output([str(GIT), '-C', str(root), *args],
                                   encoding='utf-8', stderr=subprocess.PIPE).strip()


def validate_source(root: Path, overlay_path: Path | None = None, frontend: str = 'headless') -> dict:
    if git(root, 'rev-parse', 'HEAD') != REVISION:
        raise ValueError('Unexpected foundation revision')
    changed = {}
    overlay = None
    if overlay_path is not None:
        if json.loads(overlay_path.read_bytes()).get('schema') == 'psprecomp.xmb-native-batch-overlay.v1':
            from xmb_batch import FILES, render, validate_overlay
            overlay = validate_overlay(root, overlay_path)
            files = render(root, Path(overlay['observation']['path']), overlay['fault_index'],overlay.get('fault_kind','return'))
        else:
            from xmb_native_leaf import FILES, render, validate_overlay
            overlay = validate_overlay(root, overlay_path)
            files = render(root, Path(overlay['discovery']['path']),
                           overlay['injected_wrong_return'],overlay['injected_wrong_store'])
        changed = {n: hashlib.sha256(data).hexdigest() for n,data in files.items()}
        names = set(git(root, 'diff', '--no-ext-diff', '--name-only', 'HEAD').splitlines())
        if names != set(FILES):
            raise ValueError('Unexpected source changes outside the native leaf overlay')
    for relative, expected in SOURCE_PINS.items():
        expected = changed.get(relative, expected)
        checked(root / relative, expected)
    # Compare contents, including the index and gitlinks. On Windows a clean
    # LF rematerialization can leave status' stat cache reporting a modification.
    if overlay is None:
        git(root, 'diff', '--no-ext-diff', '--exit-code', 'HEAD')
    dependencies = []
    dependencies_needed = dict(SUBMODULES)
    if frontend == 'desktop':
        dependencies_needed['ext/discord-rpc'] = '963aa9f3e5ce81a4682c6ca3d136cddda614db33'
    for relative, expected in dependencies_needed.items():
        dep = root / relative
        if git(dep, 'rev-parse', 'HEAD') != expected:
            raise ValueError('Unexpected dependency: ' + relative)
        git(dep, 'diff', '--no-ext-diff', '--exit-code', 'HEAD')
        dependencies.append({'path': relative, 'revision': expected})
    kind = ('native-batch' if overlay['schema']=='psprecomp.xmb-native-batch-overlay.v1' else 'native-leaf') if overlay else 'pristine-interpreter'
    return {'revision': REVISION, 'dependencies': dependencies,
            'kind': kind,
            'overlay': pin(overlay_path) if overlay else None,
            'injected_wrong_return': overlay['injected_wrong_return'] if overlay else False,
            'injected_wrong_store': overlay['injected_wrong_store'] if overlay else False,
            'extra_sources': [pin(root / n) for n in changed],
            'selected_source_pins': [pin(root / n) for n in SOURCE_PINS],
            'tracked_sources_clean': overlay is None}


def run(args) -> dict:
    if os.name != 'nt':
        raise ValueError('This build recipe requires Windows/MSVC')
    root = args.source_root.resolve(strict=True)
    provenance = validate_source(root, args.overlay, getattr(args, 'frontend', 'headless'))
    out = args.output.resolve()
    if out.exists() or root == out or root in out.parents or out in root.parents:
        raise ValueError('Use a fresh output separate from the source checkout')
    out.mkdir(parents=True)
    shutil.copyfile(Path(__file__), out / 'builder.py')
    env = os.environ.copy()
    (out / 'tmp').mkdir()
    env.update(TEMP=str(out / 'tmp'), TMP=str(out / 'tmp'), _CL_='/MP2',
               GIT='"' + str(GIT) + '"',
               VCPKG_ROOT='C:/Program Files/Microsoft Visual Studio/2022/Community/VC/vcpkg')
    frontend = getattr(args, 'frontend', 'headless')
    target = 'PPSSPPHeadless' if frontend == 'headless' else 'PPSSPPWindows'
    command = [str(args.msbuild.resolve(strict=True)), str(root / 'Windows/PPSSPP.sln'),
               '/t:' + target, '/m:1', '/p:Configuration=Release', '/p:Platform=x64',
               '/p:PlatformToolset=v143', '/p:VCToolsVersion=14.41.34120', '/nologo',
               '/v:minimal', '/flp:logfile=' + str(out / 'build.log') + ';verbosity=normal']
    receipt = {'schema': 'psprecomp.xmb-source-build.v1',
               'source_root': str(root), **provenance, 'frontend': frontend, 'command': command,
               'builder': pin(out / 'builder.py'), 'msbuild': pin(args.msbuild),
               'host_affinity': '0xF', 'compiler_workers': 2, 'msbuild_workers': 1,
               'audio_or_firmware_launched': False}
    write(out / 'launch.json', receipt)
    affinity = ctypes.windll.kernel32.SetProcessAffinityMask
    affinity.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
    started = time.monotonic()
    with (out / 'console').open('wb') as stream:
        with subprocess.Popen(command, cwd=root, env=env, stdout=stream, stderr=stream,
                              creationflags=subprocess.CREATE_NO_WINDOW |
                              subprocess.BELOW_NORMAL_PRIORITY_CLASS) as child:
            if not affinity(int(child._handle), 15):
                child.kill(); child.wait(); raise ctypes.WinError()
            code = child.wait()
    receipt.update(exit_code=code, wall_seconds=time.monotonic() - started,
                   console=pin(out / 'console'), build_log=pin(out / 'build.log'))
    if code == 0:
        validate_source(root, args.overlay, frontend)
        install = out / 'installation'
        install.mkdir()
        exe = install / ('PPSSPPHeadless.exe' if frontend == 'headless' else 'PPSSPPWindows64.exe')
        built = root / 'Windows/x64/Release/PPSSPPHeadless.exe' if frontend == 'headless' else root / exe.name
        shutil.copyfile(built, exe)
        shutil.copytree(root / 'assets', install / 'assets')
        receipt.update(executable=pin(exe), installation=str(install))
    write(out / 'receipt.json', receipt)
    return receipt


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source-root', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--msbuild', type=Path, default=MSBUILD)
    parser.add_argument('--overlay', type=Path, help='Exact emitted native-leaf overlay receipt')
    parser.add_argument('--frontend', choices=['headless', 'desktop'], default='headless')
    args = parser.parse_args()
    try:
        receipt = run(args)
        print(json.dumps({k: receipt[k] for k in ['exit_code', 'wall_seconds']}))
        return receipt['exit_code']
    except Exception as exc:
        print(type(exc).__name__ + ': ' + str(exc))
        return 2


if __name__ == '__main__':
    raise SystemExit(main())
