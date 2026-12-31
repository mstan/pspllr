# SPDX-License-Identifier: GPL-3.0-only
"""Outlined rare paths: a small program behaves the same in every state the guards distinguish."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

import pspllr_outline
from pspllr_diagnostics import AOT, NEW_INSTRUCTION, OLD_INSTRUCTION, PROFILE, apply_instruction_calls
from pspllr_memory import NEW, OLD
import xmb_aot
from xmb_live_overlay import index_dispatch
from xmb_native_leaf import replace_once

HERE = Path(__file__).resolve().parent
BASE = 0x08804000
EXTRA = 0x0a004000  # the same program in the memory only a console with 64 MB has: the full code address check decides
# Own test program: loads, stores, branches with delay slots, and a run long enough for a scalar job.
WORDS = [0x8c820000, 0xac830004, 0x24420001, 0x24630002, 0x00431021, 0x00621825, 0x24420003, 0x2463fffe, 0x00431026,
         0x10430003, 0x24840004, 0x90a20001, 0xa0a30003, 0x84c20002, 0xa4c30000, 0x88820001, 0x98820002, 0x1000fff0, 0x00000000]
# Just enough of the runtime around the generated text. Everything it can observe goes into one digest.
HOST = r'''
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>
using u8=std::uint8_t; using s8=std::int8_t; using u16=std::uint16_t; using s16=std::int16_t;
using u32=std::uint32_t; using s32=std::int32_t; using u64=std::uint64_t;
static u64 digest=1469598103934665603ull;
static void Mix(u64 v) { for (int i=0;i<8;++i) { digest^=u8(v>>(8*i)); digest*=1099511628211ull; } }
static u32 state=1; static u32 Random() { state^=state<<13; state^=state>>17; state^=state<<5; return state; }
struct sha256_context { u32 unused; };
static void sha256_starts(sha256_context *) {}
static void sha256_update(sha256_context *,const u8 *p,int n) { for (int i=0;i<n;++i) Mix(p[i]); }
static void sha256_finish(sha256_context *,u8 *p) { std::memset(p,0,32); }
namespace Memory {
u32 g_MemorySize;
u32 MaxSizeAtAddress(u32 a) {
    if ((a&0x3E000000)==0x08000000) return 0x08000000+g_MemorySize-(a&0x3FFFFFFF);
    if ((a&0xBF800000)==0x04000000) return 0x04800000-(a&0x3FFFFFFF);
    if ((a&0x3FFFC000)==0x00010000) return 0x00014000-(a&0x3FFFFFFF);
    if ((a&0x3FFFFFFF)>=0x08000000 && (a&0x3FFFFFFF)<0x08000000+g_MemorySize) return 0x08000000+g_MemorySize-(a&0x3FFFFFFF);
    return 0;
}
bool IsValidRange(u32 a,u32 size) { return size<=MaxSizeAtAddress(a); }
struct AddressSpace {
    bool me=false; std::vector<u8> bytes=std::vector<u8>(0x10000);
    bool IsMediaEngine() const { return me; }
    bool IsValidAddress(u32 a) const { return MaxSizeAtAddress(a)!=0; }
    bool IsValid4AlignedAddress(u32 a) const { return !(a&3) && ((a&0x3E000000)==0x08000000 || (!me && (a&0x0F800000)==0x04000000) ||
        (!me && (a&0x3FFFFFFF)>=0x08000000 && (a&0x3FFFFFFF)<0x08000000+g_MemorySize)); }
    u8 *At(u32 a) { return &bytes[a&0xffff]; }
    u8 *GetPointerUnchecked(u32 a) { return At(a); }
    u32 Read(u32 a,int n) { u32 v=0; for (int i=0;i<n;++i) v|=u32(*At(a+i))<<(8*i); return v; }
    void Write(u32 a,u32 v,int n) { Mix(a);Mix(v);Mix(n); for (int i=0;i<n;++i) *At(a+i)=u8(v>>(8*i)); }
    u8 ReadUnchecked_U8(u32 a) { return Read(a,1); } u16 ReadUnchecked_U16(u32 a) { return Read(a,2); }
    u32 ReadUnchecked_U32(u32 a) { return Read(a,4); }
    void WriteUnchecked_U8(u8 v,u32 a) { Write(a,v,1); } void WriteUnchecked_U16(u16 v,u32 a) { Write(a,v,2); }
    void WriteUnchecked_U32(u32 v,u32 a) { Write(a,v,4); }
};
}
struct MIPSState {
    u32 r[32]; union { u32 fi[32]; float f[32]; }; u32 lo,hi,pc,nextPC; int downcount; bool inDelaySlot; Memory::AddressSpace *space;
    bool IsMediaEngine() const { return space->IsMediaEngine(); }
};
struct MIPSOpcode { u32 encoding; explicit MIPSOpcode(u32 v) : encoding(v) {} };
struct MIPSInstruction {}; static MIPSInstruction instructionInfo;
static const MIPSInstruction *MIPSGetInstruction(MIPSOpcode) { return &instructionInfo; }
static int MIPSGetInstructionCycleEstimate(MIPSOpcode op) { return 1+(op.encoding>>26)%4; }
struct { bool HasMemChecks() { Mix(11); return state&1; } u32 GetRegBreakpointMask() { Mix(12); return state&2; } } g_breakpoints;
static bool CheckExecBreakpoints(const MIPSState *,u32 pc) { Mix(pc); return !(Random()&15); }
static bool CheckMemBreakpoints(const MIPSState *,const MIPSInstruction *,MIPSOpcode op) { Mix(op.encoding); return !(Random()&15); }
static bool CheckRegBreakpoints(const MIPSState *,const MIPSInstruction *,MIPSOpcode op,u32) { Mix(op.encoding+1); return !(Random()&15); }
struct { bool bEnableFPUExceptionTraps=false; } g_Config;
enum { CORE_RUNNING_CPU, CORE_OTHER }; static int coreState;
enum class IRBlockEnd { NONE, AFTER_DELAY_SLOT, NOW };
static IRBlockEnd GetIRBlockEnd(MIPSOpcode op) { return op.encoding>>26==4 ? IRBlockEnd::AFTER_DELAY_SLOT : IRBlockEnd::NONE; }
struct IRBlockState { int numInstructions=0; bool endAfterNext=false,continueAfterNext=false,skipNext=false; };
static bool StepIRBlock(IRBlockState &b,const MIPSState *m,MIPSOpcode op,u32 pc) {
    Mix(op.encoding);Mix(pc);Mix(m->pc); ++b.numInstructions;
    if (b.endAfterNext) { b.endAfterNext=false; return true; }
    if (b.continueAfterNext) { b.continueAfterNext=false; b.skipNext=true; return false; }
    b.skipNext=false; if (GetIRBlockEnd(op)!=IRBlockEnd::NONE) b.endAfterNext=true;
    return false;
}
namespace NativeXmbAot { extern bool observing; void Observe(MIPSState *,u32,u32); }
namespace NativeXmbProfile {
static bool enabled=false;
static void Instruction(MIPSState *m,u32 pc,u32 op) {
    if (!enabled && !NativeXmbAot::observing) return; // the real one does nothing then
    if (NativeXmbAot::observing) NativeXmbAot::Observe(m,pc,op);
    if (!(Random()&7)) enabled=NativeXmbAot::observing=false; // an observer may end the recording
    if (!enabled || m->IsMediaEngine()) return;
    Mix(pc);Mix(op);
}
}
'''
DRIVER = r'''
int main() {
    const u32 words[]={@@WORDS@@}; const u32 base=@@BASE@@u, count=sizeof(words)/4;
    const u32 starts[]={base+0x1000,base+0x1002,0x08000000u,0x09fffffcu,0x09fffffeu,0x0a000000u,0x48805000u,0x88805000u,0x04001000u,0x44001000u,0x00010100u,0x00013ffcu,0,0x08ffc000u,0x09000000u};
    u64 executed=0,stopped=0,ended=0,observed=0;
    for (u32 round=0;round<200000;++round) {
        state=round*2654435761u+1; Random();
        Memory::AddressSpace space; space.me=!(Random()&7);
        Memory::g_MemorySize=(Random()&3)==0 ? 0x01000000u : (Random()&1) ? 0x02000000u : 0x04000000u;
        MIPSState cpu{}; cpu.space=&space;
        for (u32 i=0;i<count;++i) std::memcpy(space.At(base+4*i),&words[i],4);
        if (!(Random()&7)) *space.At(base+Random()%(4*count))^=1; // changed code
        for (u32 i=1;i<32;++i) cpu.r[i]=starts[Random()%(sizeof(starts)/4)]+((Random()&3) ? 0 : (Random()&7));
        cpu.pc=base+4*(Random()%(count+2)); if (!(Random()&31)) cpu.pc+=2;
        cpu.nextPC=base+4*(Random()%count); cpu.inDelaySlot=!(Random()&7); cpu.downcount=int(Random()%64)-8;
        coreState=(Random()&15) ? CORE_RUNNING_CPU : CORE_OTHER;
        IRBlockState block; block.endAfterNext=!(Random()&7); block.continueAfterNext=!(Random()&7); block.skipNext=!(Random()&7);
        NativeXmbProfile::enabled=!(Random()&3); NativeXmbAot::observing=!(Random()&3);
        const auto r=NativeXmbAot::Run(&cpu,block,!(Random()&3));
        executed+=r.executed; stopped+=r.stopped; ended+=r.ended;
        for (u32 v:cpu.r) Mix(v);
        Mix(cpu.pc);Mix(cpu.nextPC);Mix(cpu.inDelaySlot);Mix(u32(cpu.downcount));Mix(cpu.lo);Mix(cpu.hi);
        Mix(block.numInstructions);Mix(block.endAfterNext);Mix(block.continueAfterNext);Mix(block.skipNext);
        Mix(r.executed*4+r.ended*2+r.stopped);
        Mix(NativeXmbAot::instructions);Mix(NativeXmbAot::unsupportedData);Mix(NativeXmbAot::codeMisses);Mix(NativeXmbAot::totalNativeInstructions);
        observed=NativeXmbAot::memoryEvents;Mix(observed);Mix(NativeXmbAot::memoryOutside);
    }
    std::printf("%016llx executed=%llu stopped=%llu ended=%llu observed=%llu misses=%llu refused=%llu\n",(unsigned long long)digest,(unsigned long long)executed,
        (unsigned long long)stopped,(unsigned long long)ended,(unsigned long long)observed,(unsigned long long)NativeXmbAot::codeMisses,(unsigned long long)NativeXmbAot::unsupportedData);
}
'''


def generated(*, title, scalar_jobs, base=BASE):
    """The generator's own text for the test program, through the transforms before the outlining."""
    module = dict(name='test', address=base, size=4 * len(WORDS))
    target = dict(address=base, size=4 * len(WORDS), module='test', module_info=module, words=WORDS)
    data, summary = xmb_aot.render(None, None, None, HERE / 'third_party/allegrex-compiler', limit=1, scope='whole',
        reached_blocks=True, scalar_jobs=scalar_jobs, targets_override=(module, [target]), guest_only=True)
    if summary['unsupported']: raise AssertionError(summary['unsupported'])
    data = index_dispatch(data)[0]
    if title:
        files = {AOT: replace_once(data.decode(), OLD, NEW).encode(), PROFILE: (HERE / 'runtime' / PROFILE).read_bytes()}
        data = apply_instruction_calls(files, len(WORDS))[AOT]
    return data


class OutlineTests(unittest.TestCase):
    def outcome(self, text, base=BASE):
        compiler = os.environ.get('CXX') or shutil.which('g++')
        if not compiler: self.skipTest('no C++ compiler')
        source = '\n'.join(line for line in text.splitlines() if not line.startswith('#include "'))
        driver = DRIVER.replace('@@WORDS@@', ','.join(f'{word}u' for word in WORDS)).replace('@@BASE@@', str(base))
        with tempfile.TemporaryDirectory() as folder:
            cpp, program = Path(folder) / 'a.cpp', Path(folder) / 'a.exe'
            cpp.write_text(HOST + source + driver, encoding='utf-8')
            subprocess.run([compiler, '-std=c++17', '-O1', '-w', '-fno-strict-aliasing', '-static', str(cpp), '-o', str(program)], check=True)
            return subprocess.run([str(program)], check=True, capture_output=True, text=True).stdout

    def test_every_path_behaves_as_before(self):
        for title, scalar_jobs, base in ((True, True, BASE), (True, False, BASE), (False, True, BASE), (False, False, BASE), (True, True, EXTRA)):
            with self.subTest(title=title, scalar_jobs=scalar_jobs, base=hex(base)):
                before = generated(title=title, scalar_jobs=scalar_jobs, base=base)
                after = pspllr_outline.apply(before).decode()
                outcome = self.outcome(before.decode(), base)
                self.assertEqual(self.outcome(after, base), outcome)
                counts = dict(part.split('=') for part in outcome.split()[1:])
                self.assertTrue(all(int(value) > 1000 for value in counts.values()), outcome)

    def test_the_comparison_notices_wrong_moves(self):
        before = generated(title=True, scalar_jobs=True)
        after = pspllr_outline.apply(before).decode()
        outcome = self.outcome(before.decode())
        for old, new in ((' && Memory::g_MemorySize >= 0x02000000u', ''),
                         ('!(addr & (alignment-1)) &&\n', 'true &&\n'),
                         ('if (checks) return BeforeChecked(mips,pc,word,result);', ''),
                         ('ended=FollowBlock(block,mips,word,pc);', 'ended=false;'),
                         ('    if (NativeXmbProfile::enabled || observing) ++instructions;', '    ++instructions;'),
                         ('if (!page || !page[(pc>>2)&1023u]) return;', 'return;'),
                         ('cycles+=cycleCache[scalarSpans[i][0]+n];', 'cycles+=1;')):
            with self.subTest(old):
                self.assertNotEqual(self.outcome(replace_once(after, old, new)), outcome)
        # The first 32 MB never ask the full code address check. Behind them it refuses with less memory and admits with 64 MB.
        after = pspllr_outline.apply(generated(title=True, scalar_jobs=True, base=EXTRA)).decode()
        outcome = self.outcome(after, EXTRA)
        for new in ('false', '!mainRam4'):
            with self.subTest('code address check: ' + new):
                self.assertNotEqual(self.outcome(replace_once(after, '(!mainRam4 && !CodeAddressValid(mips,pc))', new), EXTRA), outcome)

    def test_nothing_rare_is_left_in_an_instruction(self):
        for title in (True, False):
            text = pspllr_outline.apply(generated(title=title, scalar_jobs=True)).decode()
            self.assertEqual(text.count(pspllr_outline.CALL), len(WORDS))
            self.assertNotIn(NEW_INSTRUCTION, text)
            self.assertNotIn(OLD_INSTRUCTION, text[text.index('static Result Group'):])
            self.assertNotIn('case ', text[text.index('void Observe('):text.index('const u32 op=word>>26')])

    def test_unknown_text_is_refused(self):
        text = generated(title=True, scalar_jobs=True)
        for old, new in ((b'    if (checks) {\n', b'    if (checks && pc) {\n'), (b'break;\ndefault:return;\n', b'break;\ndefault:break;\n'),
                         (b'case %du:\nbreak;' % (BASE + 4 * len(WORDS) - 4), b'break;')):
            with self.subTest(old), self.assertRaises(ValueError): pspllr_outline.apply(text.replace(old, new, 1))
        with self.assertRaisesRegex(ValueError, 'already'): pspllr_outline.apply(pspllr_outline.apply(text))


if __name__ == '__main__':
    unittest.main()
