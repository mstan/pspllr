#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the private original-firmware registry fixture."""
from __future__ import annotations
import argparse
import importlib.util
import json
import os
from pathlib import Path


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference-root', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--seconds', type=int, default=120)
    parser.add_argument('--inspect', action='store_true',
                        help='resolve live sceReg owners and entry instructions without calling exports')
    parser.add_argument('--jdk', type=Path,
                        default=Path('C:/Program Files/Eclipse Adoptium/jdk-17.0.19.10-hotspot'))
    args = parser.parse_args()
    output = args.output.resolve()
    if output.drive.upper() not in {'F:', 'G:'}:
        parser.error('Use F:/G: output')
    task_tmp = output.parent / 'tmp'
    task_tmp.mkdir(parents=True, exist_ok=True)
    os.environ['TEMP'] = str(task_tmp)
    os.environ['TMP'] = str(task_tmp)
    os.environ['PYTHONDONTWRITEBYTECODE'] = '1'
    os.environ['PSPREF_REGISTRY_INSPECT'] = '1' if args.inspect else '0'
    runner_path = Path(__file__).resolve().parents[1] / 'sysmem' / 'run_reference.py'
    spec = importlib.util.spec_from_file_location('pspref_sysmem_runner', runner_path)
    if spec is None or spec.loader is None:
        raise RuntimeError('Could not load bounded reference runner')
    runner = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(runner)
    # Reuse its audited boot/copy/guard machinery while redirecting only the
    # family source lookup to this directory's vsh_profile_fixture.py.
    runner.__file__ = str(Path(__file__).with_name('vsh_profile_fixture.py'))
    run_args = argparse.Namespace(reference_root=args.reference_root, output=output,
                                  seconds=args.seconds, family='vsh-profile', jdk=args.jdk)
    receipt = runner.run(run_args)
    print(json.dumps({key: receipt.get(key) for key in
                      ('exit_code', 'elapsed_seconds', 'reference_status')}))
    if receipt['exit_code'] != 0 or receipt.get('reference_status') != 'complete':
        raise SystemExit(2)


if __name__ == '__main__':
    main()
