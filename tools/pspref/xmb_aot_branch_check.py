#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Execute donor branch emission against extracted adopted interpreter bodies.

This is a bounded developer check, not native VFPU branch admission or hardware
qualification. Emitted donor functions have no cycle model; native admission
still rejects their VFPU conditions. The reference uses a one-cycle fixture
estimate for the two authored scalar delay words, not a measured PSP clock.
"""
import argparse
import json
from pathlib import Path
import subprocess

from xmb_aot import branch_condition, donor
from xmb_foundation import pin, write


def body(text, signature):
    start=text.index(signature); end=text.index('{',start)+1; depth=1
    while depth:
        depth+=int(text[end]=='{')-int(text[end]=='}');end+=1
    return text[start:end]


def run(args):
    out=args.output.resolve()
    if out.exists():raise ValueError('Use fresh test output')
    source=args.source_root/'Core/MIPS/Interpreter.cpp'
    reference_pin=pin(source)
    text=source.read_text(encoding='utf-8')
    reference='\n'.join(body(text,name) for name in [
        'static inline void DelayBranchTo(', 'static inline void SkipLikely(', 'void Int_VBranch('])
    decoder,emitter,pins=donor(args.compiler_donor)
    generated=[];cases=[];guarded=0;admitted=0
    for kind in range(4):
        for cc in range(8):
            for slot in [0x24420001,0xac820000]:  # addiu v0,v0,1 / sw v0,0(a0)
                for immediate in [1,2]:
                    entry=0x1000+len(cases)*0x100
                    word=(18<<26)|(8<<21)|(cc<<18)|(kind<<16)|immediate
                    words={entry+4*i:w for i,w in enumerate([word,slot,0x24630001,0x03e00008,0])}
                    item=decoder.decode(word,entry)
                    if item.likely!=(kind>=2):raise ValueError('Incorrect qualified likely metadata')
                    try:branch_condition(item,decoder,emitter)
                    except ValueError as error:
                        if cc<6 or str(error)!='Reserved VFPU branch condition selector':raise
                        guarded+=1
                    else:
                        if cc>=6:raise ValueError('Reserved selector admitted')
                        admitted+=1
                    for legacy in [True,False]:
                        if legacy:decoder.LIKELY.difference_update(('bvfl','bvtl'))
                        try:
                            fn=emitter.FuncInfo(entry,'authored',list(words))
                            fn.insns={pc:decoder.decode(w,pc) for pc,w in words.items()}
                            program=emitter.Program(words.__getitem__,{entry:fn},{},{},{entry})
                            code=emitter.emit_function(fn,program)
                        finally:decoder.LIKELY.update(('bvfl','bvtl'))
                        name=('Legacy' if legacy else 'Fixed')+str(len(cases))
                        generated.append(code.replace('f_'+format(entry,'08X')+'(',name+'('))
                    cases.append((entry,word,slot))
    if not any(word==0x49170001 for _,word,_ in cases):
        raise ValueError('The corpus bvtl encoding is absent from the authored cases')
    rows=',\n'.join('{'+f'{pc}u,{word}u,{slot}u,Legacy{n},Fixed{n}'+'}' for n,(pc,word,slot) in enumerate(cases))
    header=r'''
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
using u32=uint32_t; using s32=int32_t; using s16=int16_t; using MIPSOpcode=u32;
constexpr int VFPU_CTRL_CC=3, IS_JUMP=1;
struct Space {
    u32 base=0,slot=0;
    bool IsValidAddress(u32 pc) const { return base<=pc && pc<base+20; }
    bool IsValid4AlignedAddress(u32 pc) const { return IsValidAddress(pc) && !(pc&3); }
    u32 ReadUnchecked_U32(u32 pc) const { if (pc!=base+4) std::abort(); return slot; }
};
struct MIPSState {
    u32 r[32]{},vfpuCtrl[16]{},pc=0,nextPC=0; bool inDelaySlot=false;
    int downcount=100; Space *space=nullptr; u32 memory[4]{};
};
namespace ExecExceptionType { constexpr int JUMP=1; }
static void Core_ExecException(u32,u32,int) { std::abort(); }
// Only the two authored non-control scalar slots enter these fixture surfaces.
static int MIPSGetInfo(MIPSOpcode op) {
    if (op!=0x24420001u && op!=0xac820000u) std::abort(); return 0;
}
static int MIPSGetInstructionCycleEstimate(MIPSOpcode op) {
    MIPSGetInfo(op); return 1;
}
#define PC (mips->pc)
#define _SIMM16_SHL2 ((u32)(s32)(s16)(op & 0xFFFF) << 2)
'''
    harness=r'''
struct RtCtx { u32 r[32]{},cc=0,memory[4]{}; };
#define RT_VFPU_CC(c,n) (((c)->cc>>(n))&1)
static RtCtx *active=nullptr;
static void rt_w32(u32 address,u32 value) {
    if (address!=4 || !active) std::abort(); active->memory[1]=value;
}
'''
    main=r'''
struct Case { u32 pc,word,slot; void (*legacy)(RtCtx*); void (*fixed)(RtCtx*); };
static const Case cases[]={ROWS};
int main() {
    unsigned total=0,legacyMismatch=0,reserved=0; const u32 values[]={0,0x89abcdefu,0xffffffffu};
    for (const auto &item:cases) for (u32 cc=0;cc<64;++cc) for (u32 value:values) {
        Space space; space.base=item.pc; space.slot=item.slot; MIPSState original; original.space=&space;
        RtCtx legacy,fixed;
        for (int r=0;r<32;++r) original.r[r]=legacy.r[r]=fixed.r[r]=r?0x12340000u+r:0;
        original.r[2]=legacy.r[2]=fixed.r[2]=value;
        original.r[4]=legacy.r[4]=fixed.r[4]=4;
        for (int n=0;n<4;++n) original.memory[n]=legacy.memory[n]=fixed.memory[n]=0xabc00000u+n;
        original.vfpuCtrl[VFPU_CTRL_CC]=cc; legacy.cc=fixed.cc=cc;
        original.pc=item.pc; Int_VBranch(&original,item.word);
        const bool taken=bool((cc>>((item.word>>18)&7))&1)==bool((item.word>>16)&1);
        const bool likely=(item.word>>17)&1;
        const u32 wantedPC=taken?item.pc+4:item.pc+(likely?8:4);
        if (original.pc!=wantedPC || original.inDelaySlot!=taken ||
            original.downcount!=100-(!taken&&likely)) return 1;
        if (original.pc==item.pc+4) {
            if (item.slot==0x24420001u) original.r[2]+=1; else original.memory[1]=original.r[2];
            original.pc=original.inDelaySlot?original.nextPC:original.pc+4;
            original.inDelaySlot=false;
        }
        if (original.pc==item.pc+8) original.r[3]+=1;
        active=&legacy; item.legacy(&legacy); active=&fixed; item.fixed(&fixed); active=nullptr;
        if (std::memcmp(original.r,fixed.r,sizeof(fixed.r)) ||
            std::memcmp(original.memory,fixed.memory,sizeof(fixed.memory)) || fixed.cc!=cc) return 2;
        bool mismatch=std::memcmp(original.r,legacy.r,sizeof(legacy.r)) ||
            std::memcmp(original.memory,legacy.memory,sizeof(legacy.memory));
        if (mismatch!=(!taken&&likely)) return 3;
        legacyMismatch+=mismatch; ++total; reserved+=((item.word>>18)&7)>=6;
    }
    std::printf("{\"cases\":%u,\"legacy_mismatches\":%u,\"fixed_mismatches\":0,\"reserved_selector_compatibility_cases\":%u}\n",total,legacyMismatch,reserved);
    return 0;
}
'''.replace('ROWS',rows)
    out.mkdir(parents=True)
    cpp=out/'check.cpp';cpp.write_text(header+reference+harness+'\n'.join(generated)+main,encoding='utf-8',newline='\n')
    command=[str(args.compiler),'-std=c++17','-O2','-static',str(cpp),'-o',str(out/'check.exe')]
    with (out/'build.txt').open('wb') as stream:
        subprocess.run(command,stdout=stream,stderr=stream,check=True,
                       creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    result=subprocess.run([str(out/'check.exe')],capture_output=True,text=True,check=True,timeout=20,
                          creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    totals=json.loads(result.stdout)
    if totals!={'cases':24576,'legacy_mismatches':6144,'fixed_mismatches':0,'reserved_selector_compatibility_cases':6144}:
        raise ValueError('Unexpected executed branch accounting')
    if pin(source)!=reference_pin:raise ValueError('Reference source changed during the check')
    record=dict(schema='pspllr.vfpu-branch-metadata-check.v1',status='passed',**totals,
                guarded_native_selections=guarded,admitted_native_selections=admitted,reference=reference_pin,compiler_sources=pins,
                producer=pin(Path(__file__)),adapter=pin(Path(__file__).with_name('xmb_aot.py')),
                source=pin(cpp),executable=pin(out/'check.exe'),command=command,
                limitations=['Shared PPSSPP ancestry; no independent hardware qualification.',
                             'Selectors 6 and 7 are reserved and checked for emulator compatibility only.',
                             'Reference PC/delay/fixture-cycle effects checked; emitted donor functions have no cycle model.',
                             'Native branch cycles are qualified separately by the actual AOT-group check.',
                             'Authored scalar delay slots only; no control instruction in a delay slot.'])
    write(out/'receipt.json',record)
    print(json.dumps({key:record[key] for key in ['status','cases','legacy_mismatches','fixed_mismatches','guarded_native_selections']}))
    return 0


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ['source-root','compiler-donor','output','compiler']:
        parser.add_argument('--'+key,type=Path,required=True)
    return run(parser.parse_args())


if __name__=='__main__':raise SystemExit(main())
