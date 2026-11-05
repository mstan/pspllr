#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Console entry point for the PSPLLR developer toolkit."""
import json
from pathlib import Path
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
COMMANDS = {'game': 'game_input.py', 'overlay': 'game_overlay.py',
            'xmb': 'xmb_delivery_overlay.py', 'native': 'xmb_build.py',
            'ui': 'pspllr_launcher.py', 'discover': 'elf_symbol_functions.py',
            'compile': 'compile_discovery.py'}
HELP = """PSPLLR 0.2.1 developer toolkit

Usage: PSPLLR <command> [arguments]
       PSPLLR --framework <checkout> <command> [arguments]

  game       Inspect/admit an external owned game input
  discover   Export checked ELF symbol and relocation discovery evidence
  compile    Compile checked symbol input with the pinned compiler adapter
  overlay    Emit a qualified title's owned AOT/service/window overlay
  xmb        Prepare the qualified PSP XMB overlay
  native     Build a prepared Windows native runtime (MSVC required)
  ui         Prepare, verify, stage or run the shared PSP menu
  python     Run a script or -m module with bundled Python
  version    Print the toolkit release/source identity

Use '<command> --help' for the existing producer's full interface.
For player builds use PSPMenu or MaverickHunterXRecomp instead.
Read docs/BUILD-TOOL.md. Supply your own original game/firmware files.
Prepared discovery/AOT inputs and external build tools remain necessary;
this toolkit does not make an arbitrary PSP ISO playable.
"""

PYTHON_ENTRY = """import os,runpy,sys
mode=sys.argv.pop(1)
sys.path.insert(0,os.getcwd() if mode.startswith('-') else os.path.dirname(os.path.abspath(mode)))
if mode=='-m':
    runpy.run_module(sys.argv.pop(1),run_name='__main__',alter_sys=True)
elif mode=='-c':
    exec(compile(sys.argv.pop(1),'<string>','exec'))
else:
    sys.argv[0]=mode
    runpy.run_path(mode,run_name='__main__')
"""


def main(argv=None):
    argv=list(sys.argv[1:] if argv is None else argv)
    framework=ROOT
    if argv and argv[0]=='--framework':
        if len(argv)<3: raise ValueError('--framework requires a checkout and command')
        framework=Path(argv[1]).resolve(strict=True);argv=argv[2:]
    if not argv or argv[0] in ('--help','-h','help'):
        print(HELP);return 0
    command=argv.pop(0)
    if command in ('version','--version'):
        identity=ROOT/'TOOLKIT-RELEASE.json'
        print(identity.read_text(encoding='utf-8') if identity.exists() else 'PSPLLR 0.2.1 (source checkout)')
        return 0
    if command=='python':
        if not argv: raise ValueError('python requires a script, -m module or -c expression')
        # Embedded Windows Python omits script/cwd imports through its _pth.
        # Restore normal entry paths explicitly without enabling host packages.
        if not argv[0].startswith('-') or (argv[0] in ('-m','-c') and len(argv)>1):
            return subprocess.call([sys.executable,'-E','-s','-B','-c',PYTHON_ENTRY,*argv])
        return subprocess.call([sys.executable,'-E','-s','-B',*argv])
    if command not in COMMANDS: raise ValueError('Unknown command: '+command+'; run PSPLLR --help')
    script=framework/('tools/baremetal' if command=='discover' else 'tools/pspref')/COMMANDS[command]
    sys.path.insert(0,str(script.parent));sys.argv=[str(script),*argv]
    runpy.run_path(str(script),run_name='__main__')
    return 0


if __name__=='__main__':
    try: raise SystemExit(main())
    except (OSError,ValueError,subprocess.CalledProcessError) as error:
        print(str(error),file=sys.stderr);raise SystemExit(2)
