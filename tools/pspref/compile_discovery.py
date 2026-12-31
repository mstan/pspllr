#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Compile a checked symbol-discovery input through the qualified donor adapter.

Generated original-program code remains private. This developer producer does
not qualify a playable game, unknown pointer extents, guest cycles or hardware.
"""
import argparse
import hashlib
from io import BytesIO
import json
from pathlib import Path
import runpy
import subprocess
import sys

from xmb_aot import DONOR_REVISION, donor
from xmb_build import GIT


def run(args):
    root=args.compiler_donor.resolve(strict=True)
    output=args.output.resolve()
    if output.exists():raise ValueError('Use fresh private compiler output')
    raw=args.elf.read_bytes()
    profile_bytes=args.discovery.read_bytes()
    profile=json.loads(profile_bytes)
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'baremetal'))
    from elf_symbol_functions import extract
    if not isinstance(profile,dict) or profile.get('schema')!='psprecomp.elf-symbol-functions.v1':
        raise ValueError('Require checked ELF symbol discovery input')
    try:
        base=int(profile['image_base'],16)
        canonical=extract(raw,base,profile['symbol_values'])
    except (KeyError,TypeError) as error:raise ValueError('Invalid discovery address identity') from error
    for key in ['schema','input_sha256','input_bytes','image_base','symbol_values','functions','summary','jumptables']:
        if profile.get(key)!=canonical[key]:raise ValueError('Discovery differs from the exact ELF: '+key)
    if not canonical['functions']:raise ValueError('No sized functions authorized for compilation')
    from elftools.elf.elffile import ELFFile
    module=ELFFile(BytesIO(raw)).get_section_by_name('.rodata.sceModuleInfo')
    if (module is None or module['sh_type']!='SHT_PROGBITS' or not module['sh_flags']&2 or
            module['sh_size']<52 or module['sh_offset']+module['sh_size']>len(raw)):
        raise ValueError('Compiler requires file-backed PSP module information; discovery alone cannot supply it')
    # Load the checksum-verified adapter first. The actual driver imports these
    # same module objects, including the qualified VFPU likely correction.
    donor(root)
    from upstream_source import difference
    compiler_inputs={}
    for relative in ['recomp/recomp.py','recomp/pspelf.py','recomp/runtime_funcs.json','re/out/psp_nids_ppsspp.tsv']:
        committed=subprocess.check_output([str(GIT),'-C',str(root),'show','HEAD:'+relative],
            creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
        found=(root/relative).read_bytes()
        if found!=committed:raise ValueError(f'Pinned compiler input {relative}: {difference(found,committed)}')
        compiler_inputs[relative]=hashlib.sha256(committed).hexdigest()
    output.mkdir(parents=True)
    inputs=output/'inputs';inputs.mkdir()
    # A neutral filename prevents the donor's basename-selected game hooks from
    # silently replacing functions in an unrelated input with the same name.
    frozen_elf=inputs/'discovered.elf';frozen_elf.write_bytes(raw)
    frozen_profile=inputs/'discovery.json';frozen_profile.write_bytes(profile_bytes)
    previous=sys.argv
    try:
        sys.argv=[str(root/'recomp/recomp.py'),'--elf',str(frozen_elf),'--ghidra',str(frozen_profile),
                  '--nids',str(root/'re/out/psp_nids_ppsspp.tsv'),'--out',str(output),'--base',hex(base),
                  '--difftest','0','--boot','0','--all']
        try:runpy.run_path(sys.argv[0],run_name='__main__')
        except SystemExit as result:
            if result.code not in (None,0):raise
    finally:sys.argv=previous
    receipt=dict(schema='pspllr.discovery-compile.v1',input_sha256=hashlib.sha256(raw).hexdigest(),
                 discovery_sha256=hashlib.sha256(profile_bytes).hexdigest(),
                 compiler_revision=DONOR_REVISION,compiler_inputs=compiler_inputs,
                 producer_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
                 qualified_decoder=True,functions=len(canonical['functions']),
                 runtime_or_gameplay_qualified=False)
    (output/'discovery-consumer.json').write_text(json.dumps(receipt,indent=2)+'\n',encoding='utf-8',newline='\n')
    return 0


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ['compiler-donor','elf','discovery','output']:
        parser.add_argument('--'+name,type=Path,required=True)
    return run(parser.parse_args())


if __name__=='__main__':raise SystemExit(main())
