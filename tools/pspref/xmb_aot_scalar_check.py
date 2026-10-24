#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Execute emitted HI/LO arithmetic against the pinned core's actual C++ body."""
import argparse
import json
from pathlib import Path
import subprocess

from xmb_aot import SCALAR_RUNTIME,donor,extended_expression
from xmb_build import git
from xmb_foundation import REVISION,pin,write


def run(args):
    root=args.source_root.resolve(strict=True);out=args.output.resolve()
    if out.exists() or root==out or root in out.parents or out in root.parents:raise ValueError('Use fresh separate test output')
    if git(root,'rev-parse','HEAD')!=REVISION:raise ValueError('Wrong reference revision')
    text=git(root,'show','HEAD:Core/MIPS/Interpreter.cpp')
    start=text.index('void Int_MulDivType(');brace=text.index('{',start);depth=1;end=brace+1
    while depth:
        depth+=int(text[end]=='{')-int(text[end]=='}');end+=1
    reference=text[start:end]
    decoder,emitter,_=donor(args.compiler_donor)
    functions=[24,25,26,27,28,29,46,47]
    native='static void Native(MIPSState *mips,MIPSOpcode op) { switch(op&63) {\n'
    for fn in functions:
        instruction=decoder.decode((3<<21)|(4<<16)|fn,0x08800000)
        native+=f'case {fn}: '+extended_expression(instruction,emitter)+' break;\n'
    native+='} mips->pc+=4; }\n'
    source=r'''
using u32=unsigned int; using s32=int; using u64=unsigned long long; using s64=long long;
using MIPSOpcode=u32;
struct MIPSState { u32 r[32]{},lo=0,hi=0,pc=0x08800000; };
static int invalid=0;
#define _RS ((op>>21)&31)
#define _RT ((op>>16)&31)
#define _RD ((op>>11)&31)
#define R(n) (mips->r[n])
#define PC (mips->pc)
#define LO (mips->lo)
#define HI (mips->hi)
#define _dbg_assert_msg_(...) (++invalid)
'''+reference+'\n'+SCALAR_RUNTIME+'\n'+native+r'''
int main() {
    const u32 operands[]={0,1,2,3,0x7fff,0x8000,0xffff,0x10000,0x7ffffffe,
        0x7fffffff,0x80000000,0x80000001,0xfffffffe,0xffffffff,0x12345678,0x87654321};
    const u64 accumulators[]={0,1,0x7fffffffffffffffULL,0x8000000000000000ULL,0xffffffffffffffffULL};
    const u32 fns[]={24,25,26,27,28,29,46,47};
    for (u32 fn:fns) for (u32 a:operands) for (u32 b:operands) for (u64 acc:accumulators) {
        MIPSState original,native; original.r[3]=native.r[3]=a; original.r[4]=native.r[4]=b;
        original.lo=native.lo=(u32)acc;original.hi=native.hi=(u32)(acc>>32);
        const u32 op=(3<<21)|(4<<16)|fn; Int_MulDivType(&original,op); Native(&native,op);
        if (invalid || original.pc!=native.pc || original.lo!=native.lo || original.hi!=native.hi) return 1;
        for (int i=0;i<32;++i) if (original.r[i]!=native.r[i]) return 2;
    }
    return 0;
}
'''
    out.mkdir(parents=True);(out/'reference.cpp').write_text(source,encoding='utf-8',newline='\n')
    # The old reference uses signed accumulation. Define its intended wrapping
    # behavior explicitly; the emitted native version uses unsigned arithmetic.
    command=[str(args.compiler),'-std=c++17','-O2','-fwrapv','-static',str(out/'reference.cpp'),'-o',str(out/'check.exe')]
    with (out/'build.txt').open('wb') as stream:
        built=subprocess.run(command,stdout=stream,stderr=stream,creationflags=subprocess.CREATE_NO_WINDOW)
    if built.returncode:raise ValueError('Scalar differential compilation failed')
    result=subprocess.run([str(out/'check.exe')],creationflags=subprocess.CREATE_NO_WINDOW,timeout=20)
    receipt={'schema':'psprecomp.xmb-aot-scalar-check.v1','status':'passed' if result.returncode==0 else 'failed',
        'cases':8*16*16*5,'exit_code':result.returncode,'source_revision':REVISION,
        'reference':'Int_MulDivType extracted unchanged; minimal state/types/macros only',
        'command':command,'source':pin(out/'reference.cpp'),'executable':pin(out/'check.exe'),
        'producer':pin(Path(__file__)),'firmware_or_gui_launched':False}
    write(out/'receipt.json',receipt);return receipt


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for key in ['source-root','compiler-donor','output']:p.add_argument('--'+key,type=Path,required=True)
    p.add_argument('--compiler',type=Path,default=Path('C:/msys64/mingw64/bin/g++.exe'))
    result=run(p.parse_args());print(json.dumps({'status':result['status'],'cases':result['cases']}))
    return result['exit_code']


if __name__=='__main__':raise SystemExit(main())
