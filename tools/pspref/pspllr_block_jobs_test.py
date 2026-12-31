# SPDX-License-Identifier: GPL-3.0-only
"""Block jobs against the single-step path they replace.

The planning and insertion checks always run. The differential needs the real
runtime: PSPLLR_HOST_BUILD names a native build directory (the `build` folder
beside `Source`). It generates one synthetic program twice, with and without
jobs, and runs both from equal random states in slices of random length, the way
the run loop does. At every slice end, where an interrupt can land, the PC and
the remaining cycles must match; at the end the complete CPU state, all memory
the program reaches, and the native, interpreted and refused-word counts must
match. Between slices some runs change a word of the loaded code, and the program
also stores into its own code. The jobs run as the product has them, with their rare
paths outlined, once with the vector comparison of code words and once with the
portable one. Five deliberately broken jobs must be caught.

A second, fixed program stores one new word into every place around the store,
inside and outside its own job, and counts what each side then executed.
"""
import os
from pathlib import Path
import random
import re
import subprocess
import tempfile
import unittest

import aot_units
import pspllr_block_jobs as jobs
import pspllr_outline
import xmb_aot
from xmb_live_overlay import index_dispatch, replace_once

COMPILER = Path(__file__).parent / 'third_party/allegrex-compiler'
BASE = 0x08810000
DATA = 0x08900000
STATES = 6000


def imm(op, rs, rt, value): return op << 26 | rs << 21 | rt << 16 | value & 0xffff
def reg(function, rs, rt, rd, sa=0): return rs << 21 | rt << 16 | rd << 11 | sa << 6 | function


# r9 counts by one per word; the store in the middle replaces one word by "add 256".
# The loop runs it twice: the changed word must be refused before it runs, not after.
STORE_AT = 6
SELF_CHANGE = [imm(9, 9, 9, 1)] * STORE_AT + [imm(43, 20, 15, 0)] + [imm(9, 9, 9, 1)] * 9 + \
    [imm(9, 10, 10, -1), imm(5, 10, 0, -18), imm(9, 9, 9, 1), 13, 0, 0, 0, 0]


class Program:
    """Random code: r16-r23 point at memory, r15 holds an instruction word, r24/r25 code addresses."""
    def __init__(self, seed, groups=20):
        self.rng = random.Random(seed)
        sizes = [self.rng.randrange(40, 120) for _ in range(groups)]
        self.length = sum(sizes)
        self.words = []
        while len(self.words) < self.length: self.emit()
        self.words = self.words[:self.length]
        self.words[:len(SELF_CHANGE)] = SELF_CHANGE
        # Never leave a branch without its delay slot at the end of a group.
        self.targets, at = [], 0
        for size in sizes:
            extent = self.words[at:at + size]
            if self.is_branch(extent[-1]): extent[-1] = self.words[at + size - 1] = 0
            self.targets.append(dict(address=BASE + 4 * at, words=extent, size=4 * size))
            at += size

    @staticmethod
    def is_branch(word):
        op = word >> 26
        return op in (1, 2, 3, 4, 5, 6, 7, 20, 21, 22, 23) or (op == 0 and word & 63 in (8, 9)) or \
            (op in (17, 18) and (word >> 21) & 31 == 8)

    def scratch(self): return self.rng.choice((2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14))
    def source(self): return self.rng.choice((0, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 29, 31))

    def plain(self):
        r, kind = self.rng, self.rng.random()
        s, t, d = self.source(), self.source(), self.scratch()
        if kind < .34:
            return r.choice((reg(r.choice((33, 35, 36, 37, 38, 39, 42, 43, 10, 11, 4, 6, 7, 44, 45)), s, t, d),
                reg(r.choice((0, 2, 3)), 0, t, d, r.randrange(32)), imm(r.choice((9, 10, 11, 12, 13, 14)), s, d, r.randrange(65536)),
                imm(15, 0, d, r.randrange(65536)), reg(22, s, t, d), 0))
        if kind < .42:
            return r.choice((reg(r.choice((24, 25, 26, 27, 28, 29, 46, 47)), s, t, 0), reg(r.choice((16, 18)), 0, 0, d),
                reg(r.choice((17, 19)), s, 0, 0), 31 << 26 | s << 21 | d << 16 | r.randrange(1, 9) << 11 | r.randrange(20) << 6,
                31 << 26 | t << 16 | d << 11 | r.choice((16, 24, 2, 20, 3)) << 6 | 32))
        if kind < .70:
            op = r.choice((32, 33, 34, 35, 35, 35, 36, 37, 38, 40, 41, 42, 43, 43, 43, 46, 49, 57))
            pointer = r.choice((16, 16, 17, 17, 18, 19, 20, 20, 20, 21, 22, 23))
            if op in (40, 41, 42, 43, 46, 57) and pointer == 20: op = 43
            register = r.randrange(32) if op in (49, 57) else 15 if pointer == 20 else self.source() if op >= 40 else r.choice((0, d, d, d))
            size = 1 if op in (32, 36, 40, 34, 38, 42, 46) else 2 if op in (33, 37, 41) else 4
            return imm(op, pointer, register, r.randrange(-96, 96) // size * size)
        fd, fs, ft = (r.randrange(32) for _ in range(3))
        if kind < .82:
            return r.choice((17 << 26 | 16 << 21 | ft << 16 | fs << 11 | fd << 6 | r.choice((0, 1, 2, 3, 5, 6, 7, 4, 13, 14, 15)),
                17 << 26 | 16 << 21 | ft << 16 | fs << 11 | 48 + r.randrange(16), 17 << 26 | 20 << 21 | fs << 11 | fd << 6 | 32,
                17 << 26 | d << 16 | fs << 11, 17 << 26 | 4 << 21 | s << 16 | fs << 11))
        pointer = r.choice((16, 17, 18, 19, 20, 21, 22, 23, 23, 23))
        return r.choice((imm(54, pointer, fd, r.randrange(-6, 6) * 16), imm(62, r.choice((16, 17, 18, 19, 21, 22)), fd, r.randrange(-6, 6) * 16),
            imm(50, pointer, fd, r.randrange(-24, 24) * 4), imm(58, r.choice((16, 17, 18, 19, 21, 22)), fd, r.randrange(-24, 24) * 4),
            imm(53, 16, fd, r.randrange(-24, 24) * 4 | r.choice((0, 2))), imm(61, 17, fd, r.randrange(-24, 24) * 4 | r.choice((0, 2))),
            18 << 26 | 3 << 21 | d << 16 | r.randrange(140), 18 << 26 | 7 << 21 | s << 16 | r.randrange(128),
            24 << 26 | r.randrange(1 << 21) & 0x7f7f7f | 0x8080, 25 << 26 | r.randrange(1 << 21) & 0x7f7f7f | 0x8080,
            55 << 26 | r.choice((0, 1)) << 24 | r.randrange(1 << 20), 27 << 26 | r.randrange(1 << 21) & 0x7f7f0f | 0x8080))

    def emit(self):
        if self.rng.random() > .16: self.words.append(self.plain()); return
        r, here, s, t = self.rng, len(self.words), self.source(), self.source()
        near = max(-here - 1, min(self.length - here - 2, r.randrange(-40, 40)))
        far = (BASE + 4 * r.randrange(self.length)) >> 2 & 0x03ffffff
        word = r.choice((imm(r.choice((4, 5, 20, 21)), s, t, near), imm(r.choice((4, 5, 20, 21)), s, t, near),
            imm(r.choice((6, 7, 22, 23)), s, 0, near), imm(1, s, r.choice((0, 1, 2, 3, 16, 17, 18, 19)), near),
            imm(17, 8, r.choice((0, 1, 2, 3)), near), imm(18, 8, r.randrange(24), near), 2 << 26 | far, 3 << 26 | far,
            reg(8, 31, 0, 0), reg(8, r.choice((24, 25)), 0, 0), reg(9, r.choice((24, 25)), 0, 31)))
        self.words += [word, self.plain()]


def generate(targets, block_jobs, scalar_jobs=False):
    """The product pipeline of guest_generate without its host files."""
    from game_native_cpu import expression
    from pspllr_diagnostics import NEW_INSTRUCTION, OLD_INSTRUCTION
    from pspllr_memory import NEW, OLD
    original = xmb_aot.extended_expression
    xmb_aot.extended_expression = lambda insn, emitter: expression(insn, emitter, original)
    try:
        text, summary = xmb_aot.render(None, None, None, COMPILER, limit=1, scope='whole', reached_blocks=True,
            targets_override=({}, targets), guest_only=True, block_jobs=block_jobs, scalar_jobs=scalar_jobs)
    finally:
        xmb_aot.extended_expression = original
    text, _ = index_dispatch(text)
    return replace_once(text.decode(), OLD, NEW).replace(OLD_INSTRUCTION, NEW_INSTRUCTION), summary


MAIN = r'''
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "Core/MIPS/NativeXmbAotUnit.h"
#include "Core/PspllrModPlan.h"
@@VARIANTS@@
static const u32 code[] = {@@CODE@@};
static const u32 spare[] = {@@SPARE@@};
static const u32 base = @@BASE@@u, data = @@DATA@@u, count = sizeof(code) / 4;
static u64 seed;
static u32 Random() { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (u32)(seed >> 16); }
static u32 Value() {
    static const u32 edges[] = {0, 1, 2, 0xffffffff, 0x80000000, 0x7fffffff, 0x3f800000, 0xbf800000, 0x40490fdb, 0x7f800000, 0xff800000, 0x00800000};
    return Random() % 3 ? edges[Random() % 12] : Random() % 2 ? Random() % 256 : Random();
}
struct Region { u32 address, bytes; };
static const Region regions[] = {{base, count * 4}, {data, 0x400}, {0x00010000u, 0x400}, {0x04000000u, 0x2000}, {0x09fffe00u, 0x200}};
struct Outcome {
    std::vector<u32> slices; std::vector<u8> cpu, memory; u64 native, interpreted; u64 misses, refused; int core;
    bool operator==(const Outcome &o) const { return slices == o.slices && cpu == o.cpu && memory == o.memory &&
        native == o.native && interpreted == o.interpreted && core == o.core; }
};
static int target;
static void Prepare(int state) {
    seed = 0x9e3779b97f4a7c15ull * (state + 1) | 1;
    MIPSState &cpu = mipsr4k;
    for (const Region &r : regions)
        for (u32 i = 0; i < r.bytes; i += 4) Memory::WriteUnchecked_U32(r.address == base ? code[i / 4] : Value(), r.address + i);
    for (u32 &v : cpu.r) v = Value();
    for (u32 &v : cpu.fi) v = Value();
    for (u32 &v : cpu.vi) v = Value();
    for (u32 &v : cpu.vfpuCtrl) v = Random();
    cpu.vfpuCtrl[VFPU_CTRL_SPREFIX] = cpu.vfpuCtrl[VFPU_CTRL_TPREFIX] = 0xe4; cpu.vfpuCtrl[VFPU_CTRL_DPREFIX] = 0;
    cpu.vfpuCtrl[VFPU_CTRL_CC] = Random() & 0x3f;
    cpu.r[0] = 0; cpu.r[15] = spare[Random() % (sizeof(spare) / 4)];
    cpu.r[16] = data + 0x100 + Random() % 16 * 16; cpu.r[17] = data + 0x200 + Random() % 8 * 16;
    cpu.r[18] = 0x00010100u; cpu.r[19] = 0x04001000u;
    cpu.r[20] = base + (32 + Random() % (count - 64)) / 4 * 16; cpu.r[21] = 0x40000000u | cpu.r[16];
    cpu.r[22] = 0x09ffff80u; cpu.r[23] = Random() % 8 ? cpu.r[17] : Random() % 2 ? cpu.r[17] + 1 : 0x0a000000u;
    cpu.r[24] = base + Random() % count * 4; cpu.r[25] = base + Random() % count * 4; cpu.r[31] = base + Random() % count * 4;
    cpu.lo = Value(); cpu.hi = Value(); cpu.fpcond = Random() & 1; cpu.fcr31 = 0; cpu.nextPC = 0; cpu.inDelaySlot = false; cpu.downcount = 0;
    cpu.pc = base + Random() % count * 4;
    PspllrModPlan::hasChangedCode = Random() % 4 == 0;
    if (state < 0) {
        cpu.pc = base; cpu.r[9] = 0; cpu.r[10] = 2; cpu.r[15] = spare[7]; cpu.r[20] = base + target * 4;
        PspllrModPlan::hasChangedCode = false;
    }
}
// RunUntilDowncountZeroFast without the kernel around it.
template <class Run>
static Outcome Execute(int state, Run run, const u64 &native, const u64 &misses, const u64 &refused) {
    Prepare(state);
    MIPSState &cpu = mipsr4k; Outcome out; coreState = CORE_RUNNING_CPU;
    const u64 before = native, missed = misses, refusals = refused; out.interpreted = 0;
    const bool patches = state >= 0 && state % 3 == 0;
    for (int slice = 0; slice < 8 && coreState == CORE_RUNNING_CPU; ++slice) {
        cpu.downcount += Random() % (slice % 2 ? 1500 : 60);
        if (patches) Memory::WriteUnchecked_U32(spare[Random() % (sizeof(spare) / 4)], base + Random() % count * 4);
        while (cpu.downcount >= 0 && coreState == CORE_RUNNING_CPU) {
            IRBlockState block;
            while (true) {
                const auto step = run(&cpu, block);
                if (step.executed) { if (step.ended) break; continue; }
                const u32 pc = cpu.pc;
                // Outside the program lies what earlier runs left in memory.
                if (pc - base >= count * 4 || (pc & 3)) { coreState = CORE_RUNTIME_ERROR; break; }
                const MIPSOpcode op(Memory::ReadUnchecked_U32(pc));
                const bool delay = cpu.inDelaySlot;
                MIPSInterpret(&cpu, op); ++out.interpreted;
                cpu.downcount -= MIPSGetInstructionCycleEstimate(op);
                if (cpu.inDelaySlot && delay) { cpu.pc = cpu.nextPC; cpu.inDelaySlot = false; }
                const bool ended = StepIRBlock(block, &cpu, op, pc);
                if (!cpu.inDelaySlot && (ended || coreState != CORE_RUNNING_CPU)) break;
            }
        }
        out.slices.push_back(cpu.pc); out.slices.push_back((u32)cpu.downcount);
    }
    out.native = native - before; out.misses = misses - missed; out.refused = refused - refusals; out.core = coreState;
    out.cpu.assign((u8 *)&cpu, (u8 *)&cpu + sizeof(cpu));
    for (const Region &r : regions) { const u8 *p = Memory::GetPointerUnchecked(r.address); out.memory.insert(out.memory.end(), p, p + r.bytes); }
    return out;
}
#define VARIANT(name) [](int state) { return Execute(state, [](MIPSState *m, IRBlockState &b) { return name::Run(m, b, false); }, \
    name::totalNativeInstructions, name::codeMisses, name::unsupportedData); }
int main() {
    Memory::g_MemorySize = Memory::RAM_NORMAL_SIZE;
    if (!Memory::Init(Memory::MemMapSetupFlags::Default)) { std::puts("memory"); return 2; }
    mipsr4k.space = &Memory::g_mainSpace;
    const auto stepped = VARIANT(Stepped); const auto candidate = VARIANT(Jobs); const auto portable = VARIANT(Portable);
    const auto scalar = VARIANT(Scalar); int scalarFailures = 0;
    struct { const char *name; Outcome (*run)(int); int states, caught; } broken[] = {
        {"guard", VARIANT(BrokenGuard), 600, 0}, {"store", VARIANT(BrokenStore), @@STATES@@, 0}, {"cycles", VARIANT(BrokenCycles), 600, 0},
        {"count", VARIANT(BrokenCount), 600, 0}, {"NaN operand", VARIANT(BrokenNan), @@STATES@@, 0}};
    u64 native = 0, interpreted = 0, misses = 0, refused = 0; int failures = 0, stopped = 0, late = 0;
    for (int state = 0; state < @@STATES@@; ++state) {
        const Outcome a = stepped(state), b = candidate(state), p = portable(state);
        if (!(a == p) || a.misses != p.misses || a.refused != p.refused) { if (++failures <= 5) std::printf("state %d differs with the portable comparison\n", state); }
        native += a.native; interpreted += a.interpreted; misses += a.misses; refused += a.refused; stopped += a.core != CORE_RUNNING_CPU;
        if (!(a == b) || a.misses != b.misses || a.refused != b.refused) {
            if (++failures <= 5) std::printf("state %d differs: slices %d cpu %d memory %d native %llu/%llu interpreted %llu/%llu misses %llu/%llu refused %llu/%llu\n",
                state, a.slices != b.slices, a.cpu != b.cpu, a.memory != b.memory, (unsigned long long)a.native, (unsigned long long)b.native,
                (unsigned long long)a.interpreted, (unsigned long long)b.interpreted, (unsigned long long)a.misses, (unsigned long long)b.misses,
                (unsigned long long)a.refused, (unsigned long long)b.refused);
        }
        scalarFailures += !(a == scalar(state));
        for (auto &x : broken) if (state < x.states) { const Outcome c = x.run(state); x.caught += !(a == c) || a.refused != c.refused; }
    }
    // One store, moved over every word around it.
    for (int at = 0; at < 19; ++at) {
        u32 counted[2]; Outcome out[2]; int n = 0;
        target = at;
        Outcome (*const runs[])(int) = {stepped, candidate};
        for (auto run : runs) {
            out[n] = run(-1); counted[n] = ((MIPSState *)out[n].cpu.data())->r[9]; ++n;
        }
        // Two passes of 16 counted words; the changed word adds 256 from the store on.
        const u32 passes = at == 16 || at == 6 ? 0 : at > 6 ? 2 : 1;
        const bool counter = at != 6 && at != 16 && at != 17;
        const bool right = out[0] == out[1] && (!counter || counted[1] == 32 + passes * 255);
        if (!right) { std::printf("changed word %d: counted %u and %u\n", at, counted[0], counted[1]); ++failures; }
        late += !(broken[1].run(-1) == out[0]);
    }
    // The store is word 6: without the check, every later word of its own job runs as it was.
    std::printf("broken store check: caught at %d of 19 places, expected @@CAUGHT@@\n", late);
    if (late != @@CAUGHT@@) ++failures;
    for (auto &x : broken) { std::printf("broken %s: caught in %d of %d states\n", x.name, x.caught, x.states); if (!x.caught) ++failures; }
    if (!Jobs::scalarJobsUsed || !Jobs::jobsVerified || !Portable::scalarJobsUsed || !Portable::jobsVerified || !misses || !refused || !interpreted) { std::puts("the program does not reach every path"); ++failures; }
    std::printf("scalar jobs: %d of %d states differ\n", scalarFailures, @@STATES@@);
    if (scalarFailures || !Scalar::scalarJobsUsed) { std::puts("scalar jobs fail or never ran"); ++failures; }
    std::printf("states %d native %llu interpreted %llu refused words %llu refused addresses %llu stopped %d failures %d\n", @@STATES@@,
        (unsigned long long)native, (unsigned long long)interpreted, (unsigned long long)misses, (unsigned long long)refused, stopped, failures);
    return failures != 0;
}
'''


class PlanTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.program = Program(1, 4)
        cls.text, cls.summary = generate(cls.program.targets, True)
        cls.jobs = cls.summary['block_jobs'].jobs

    def test_without_jobs_the_generated_text_is_unchanged(self):
        """The single-step code of every instruction is the same with jobs planned beside it."""
        plain, _ = generate(self.program.targets, False)
        body = lambda text: text[text.index('static Result Group0('):text.index('// Exact-address compiled-group')]
        self.assertEqual(body(plain), body(self.text))

    def test_jobs_are_contiguous_and_stop_at_entries(self):
        entries = set().union(*(jobs.branch_targets(t['words'], t['address']) for t in self.program.targets))
        self.assertTrue(self.jobs)
        for pc, job in self.jobs.items():
            inside = {pc + 4 * n for n in range(1, job.count)} & entries
            # Only a delay slot, which no job may start at, can be an entry inside a job.
            for entry in inside: self.assertTrue(Program.is_branch(self.word(entry - 4)), hex(entry))
            self.assertLessEqual(job.count, jobs.MAX_OPS + 2)

    def word(self, pc): return self.program.words[(pc - BASE) // 4]

    def test_every_job_goes_in_front_of_its_own_first_instruction(self):
        text, dropped = jobs.insert(self.text, self.jobs)
        self.assertEqual((dropped, text.count('if(JobsAllowed(mips,block,checks))')), (0, len(self.jobs)))
        for pc, job in self.jobs.items(): self.assertIn(f' L_{pc:x}: {{\nif(JobsAllowed(mips,block,checks)){{\n', text)

    def test_a_job_over_a_hooked_instruction_is_left_out(self):
        pc, job = next((pc, job) for pc, job in self.jobs.items() if job.count > 3)
        hooked = pc + 4
        label = f' L_{hooked:x}: {{\n'
        at = self.text.index('mips->pc+=', self.text.index(label))
        edited = self.text[:at] + 'TitleHook();' + self.text[at:]
        self.assertEqual(jobs.changed_instructions(self.text, edited), {hooked})
        text, dropped = jobs.insert(edited, self.jobs, {hooked})
        self.assertEqual(dropped, 1)
        self.assertNotIn(f' L_{pc:x}: {{\nif(JobsAllowed', text)
        self.assertEqual(f' J_{pc:x}:;' in text, job.referenced)

    def test_a_guide_change_rewrites_only_the_shard_it_touches(self):
        """Nothing in a shard may count instructions or jobs through the whole program."""
        def shards(targets):
            text, summary = generate(targets, True)
            text, _ = jobs.insert(text, summary['block_jobs'].jobs)
            files = aot_units.split(pspllr_outline.apply(text.encode()), 1)
            return {name: data for name, data in files.items() if 'Shard' in name and name.endswith('.cpp') or name == aot_units.SHARED}
        targets = self.program.targets
        at = next(n for n, t in enumerate(targets[:-1]) if not any(map(Program.is_branch, t['words'][-2:])))
        shorter = dict(targets[at], words=targets[at]['words'][:-1], size=targets[at]['size'] - 4)
        before, after = shards(targets), shards(targets[:at] + [shorter] + targets[at + 1:])
        self.assertEqual(len(before), len(targets) + 1)
        changed = [name for name in before if before[name] != after.get(name)]
        self.assertEqual(changed, [name for name in before if b'case %du: ' % targets[at]['address'] in before[name]])
        self.assertEqual(len(changed), 1)

    def test_the_shared_text_includes_no_engine_header_of_its_own(self):
        self.assertNotIn('#include "', jobs.INCLUDES + jobs.RUNTIME)

    def test_registers_are_loaded_before_a_conditional_write(self):
        registers = jobs._Registers()
        self.assertEqual(registers.use('if (mips->r[5] != 0) mips->r[4] = mips->r[6];', True), 'if (g5 != 0) mips->r[4]=g4= g6;')
        self.assertEqual(registers.declaration(), 'u32 g4=mips->r[4],g5=mips->r[5],g6=mips->r[6];\n')

    def test_an_expression_that_changes_control_is_refused(self):
        insn = type('Insn', (), dict(has_delay_slot=False, op='addu'))
        with self.assertRaisesRegex(ValueError, 'changes control'):
            jobs.admitted(jobs.Item(BASE, 0, 0, insn, 'mips->pc = 0;', None))


@unittest.skipUnless(os.environ.get('PSPLLR_HOST_BUILD'), 'Set PSPLLR_HOST_BUILD to a native build directory')
class BlockJobDifferential(unittest.TestCase):
    def test_jobs_match_single_steps_and_broken_jobs_are_caught(self):
        from static_primitive_test import StaticPrimitiveDifferential
        build = Path(os.environ['PSPLLR_HOST_BUILD']).resolve()
        program = Program(int(os.environ.get('PSPLLR_TEST_SEED', 20261229)))
        plain, _ = generate(program.targets, False)
        scalar, _ = generate(program.targets, False, True)
        planned, summary = generate(program.targets, True)
        candidate, _ = jobs.insert(planned, summary['block_jobs'].jobs)
        candidate = pspllr_outline.apply(candidate.encode()).decode()
        broken = dict(
            BrokenGuard=replace_once(candidate, 'return _mm_movemask_epi8(same) == 0xffff;', 'return true;'),
            BrokenStore=replace_once(candidate, 'return (addr & 0x3fffffffu) - start + (size - 1) < bytes + (size - 1);', 'return false;'),
            # What a compiler that swaps a sum's or product's operands does to two NaN operands.
            BrokenNan=re.sub(r'(PspllrFloat::(?:Add|Mul)\()(mips->f\[\d+\]), (mips->f\[\d+\])\)', r'\1\3, \2)', candidate),
            BrokenCount=candidate.replace('u,true)) {LeaveJob', 'u,false)) {LeaveJob'),
            BrokenCycles=replace_once(candidate, 'jobCycles[i]=cycles;', 'jobCycles[i]=cycles+(cycles>12);'))
        portable = replace_once(candidate, '#if defined(__SSE2__) || defined(_M_X64)\n    if constexpr', '#if 0\n    if constexpr')
        variants = ''.join(text.replace('namespace NativeXmbAot {', f'namespace {name} {{')
                           for name, text in dict(Stepped=plain, Jobs=candidate, Portable=portable, Scalar=scalar, **broken).items())
        spare = [imm(9, 9, 9, 1), imm(13, 0, 10, 77), reg(33, 11, 12, 13), 0, imm(43, 16, 9, 8), reg(8, 24, 0, 0), imm(4, 0, 0, 3), imm(9, 9, 9, 256)]
        store = BASE + 4 * 6
        caught = next((pc + 4 * job.count - store) // 4 - 1 for pc, job in summary['block_jobs'].jobs.items() if pc <= store < pc + 4 * job.count)
        self.assertGreater(caught, 4)
        source_text = MAIN.replace('@@VARIANTS@@', variants)
        for key, value in dict(CODE=','.join(f'{w}u' for w in program.words), SPARE=','.join(f'{w}u' for w in spare),
                               BASE=hex(BASE), DATA=hex(DATA), STATES=str(STATES), CAUGHT=str(caught)).items():
            source_text = source_text.replace(f'@@{key}@@', value)
        with tempfile.TemporaryDirectory(prefix='pspllr-jobs-') as name:
            program_file = StaticPrimitiveDifferential.build(self, build, Path(name), source_text)
            result = subprocess.run([str(program_file)], cwd=name, capture_output=True, text=True, timeout=1200)
        print('\n' + '\n'.join(result.stdout.strip().splitlines()[-13:]))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-2000:])

    def commands(self, build):
        from static_primitive_test import StaticPrimitiveDifferential
        return StaticPrimitiveDifferential.commands(self, build)


if __name__ == '__main__':
    unittest.main()
