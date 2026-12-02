# SPDX-License-Identifier: MIT
"""Stage a relocatable Python host and Linux shared-library dependency closure.

The builder supplies its installed CPython and distro libraries; nothing is
downloaded at player startup. The host supplies glibc and graphics drivers.
"""
from pathlib import Path
import json
import os
import re
import shutil
import subprocess
import sys
import sysconfig


HOST_LIBRARIES = re.compile(r'^(?:ld-linux.*|lib(?:c|m|pthread|dl|rt|resolv|util)\.so(?:\..*)?)$')


def _dependencies(binary):
    result = subprocess.run(['ldd', str(binary)], capture_output=True, text=True)
    if result.returncode:
        if 'not a dynamic executable' in result.stderr + result.stdout:
            return []
        raise ValueError('Cannot read Linux dependencies for ' + str(binary) + ': ' + result.stderr)
    dependencies = []
    for line in result.stdout.splitlines():
        if '=> not found' in line:
            raise ValueError('Missing Linux package dependency: ' + line.strip())
        match = re.match(r'\s*(\S+)\s+=>\s+(/\S+)', line)
        if match and not HOST_LIBRARIES.fullmatch(match[1]):
            dependencies.append((match[1], Path(match[2])))
    return dependencies


def _notice(source, output):
    """Copy the installed distribution's copyright notice for each shipped file."""
    packages = set()
    for candidate in dict.fromkeys((Path(source).resolve(), Path(source))):
        result = subprocess.run(['dpkg-query', '-S', str(candidate)], capture_output=True, text=True)
        if result.returncode:
            continue
        packages = {package.strip() for line in result.stdout.splitlines() if ': ' in line
            for package in line.split(': ', 1)[0].split(',')
            if re.fullmatch(r'[a-z0-9][a-z0-9+.-]*(?::[a-z0-9-]+)?', package.strip())}
        if packages:
            break
    if not packages:
        raise ValueError('No redistribution notice owner for ' + str(source))
    for package in sorted(packages):
        listing = subprocess.check_output(['dpkg-query', '-L', package], text=True).splitlines()
        notices = [Path(name) for name in listing if name.endswith('/copyright') and Path(name).is_file()]
        conventional = Path('/usr/share/doc') / package.split(':', 1)[0] / 'copyright'
        if conventional.is_file() and conventional not in notices:
            notices.append(conventional)
        if not notices:
            raise ValueError('Missing distribution copyright notice for ' + package)
        target = output / 'notices/linux' / package.replace(':', '-')
        target.mkdir(parents=True, exist_ok=True)
        for notice in notices:
            shutil.copy2(notice, target / notice.name)


def stage(output, binaries, strip):
    """Copy CPython, its standard library, extensions, ELF imports and notices."""
    output = Path(output)
    python = output / 'python'
    version = f'python{sys.version_info.major}.{sys.version_info.minor}'
    executable = Path(sys.executable).resolve()
    stdlib = Path(sysconfig.get_path('stdlib')).resolve()
    target = python / 'lib' / version
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copytree(stdlib, target, dirs_exist_ok=True,
        ignore=shutil.ignore_patterns('__pycache__', '*.pyc', 'site-packages', 'dist-packages',
            'test', 'tests', 'idlelib', 'tkinter', 'turtledemo', 'ensurepip'))
    bundled_executable = python / 'bin' / version
    bundled_executable.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(executable, bundled_executable)
    launcher = python / 'bin/python3'
    launcher.write_text('#!/bin/sh\n'
        'case "$0" in /*) script=$0 ;; *) script=$PWD/$0 ;; esac\n'
        'root=$(CDPATH= cd -- "${script%/*}/../.." && pwd) || exit 1\n'
        'export PYTHONHOME="$root/python"\n'
        'export PYTHONDONTWRITEBYTECODE=1\n'
        'export LD_LIBRARY_PATH="$root/lib:$root/python/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"\n'
        f'exec "$root/python/bin/{version}" "$@"\n', encoding='utf-8')
    launcher.chmod(0o755)
    _notice(executable, output)
    library = output / 'lib'
    library.mkdir(exist_ok=True)
    pending = [*map(Path, binaries), bundled_executable, *target.rglob('*.so')]
    # The interpreter may use a shared libpython. ldd identifies it as an import.
    original = {str(bundled_executable): executable}
    seen = set()
    shipped = []
    while pending:
        binary = pending.pop()
        source = original.get(str(binary), binary)
        for name, dependency in _dependencies(source):
            if name in seen:
                continue
            seen.add(name)
            destination = library / name
            shutil.copy2(dependency.resolve(), destination)
            subprocess.run([str(strip), '--strip-debug', str(destination)], check=True)
            _notice(dependency, output)
            pending.append(dependency)
            shipped.append(name)
    subprocess.run([str(strip), '--strip-debug', str(bundled_executable)], check=True)
    (python / 'runtime.json').write_text(json.dumps(dict(schema='pspllr.python-runtime.v1',
        implementation=sys.implementation.name, version=sys.version.split()[0],
        bundled_standard_library=version, shared_libraries=sorted(shipped),
        host_requirements=['glibc compatible with the build host', 'graphics and audio drivers']), indent=2) + '\n', encoding='utf-8')
