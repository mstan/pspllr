# SPDX-License-Identifier: GPL-3.0-only
"""Run straight compiled stretches as one job, with the same checks and timing.

The single-step path proves four things before every instruction: the PC, the
live code word, the block follower's state and the debugger's switches. Inside a
straight stretch nothing can change them except a store into the stretch itself.
A job therefore proves them once, for all of its words, and checks every store
against the words still to run. A job ends after at most one branch and its
delay slot, so the block follower, the downcount and every interrupt land on the
instruction boundaries they always had.

The single-step path stays in place for every instruction. A job hands over to
it, with the exact state of that instruction boundary, when:

* a word differs from the original (any write to loaded code: mod plan, loader or game);
* a store of the job reached one of its own later words;
* an address is not plain memory of the main CPU, or an enabled FPU trap would fire;
* a debugger check, the profiler or the witness is on;
* it is entered inside a delay slot or a continued block.

System calls, cache and sync instructions and everything the compiler does not
translate are never part of a job. An instruction that a title hook edited is
not either: ``insert`` drops each job that covers one.
"""
import re
from collections import namedtuple

POLICY = 'pspllr-block-jobs-v1'
MAX_OPS = 32

Item = namedtuple('Item', 'pc word slot insn body condition')
Job = namedtuple('Job', 'pc count text referenced')

# At file scope, next to the generated unit's own includes.
INCLUDES = '''
// Declared, not included: every compiled shard sees this text, and the mod plan's header may change.
namespace PspllrModPlan { extern bool hasChangedCode; }
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif'''

RUNTIME = r'''
// Set once any job ran; the debugger reads it under its established name.
bool scalarJobsUsed = false;
// Every job's block ends were checked against the block follower's own table.
bool jobsVerified = false;
// Reached only from the entry index, which already excludes the Media Engine.
static inline bool JobsAllowed(const MIPSState *mips, const IRBlockState &block, bool checks) {
    return !checks && jobsVerified && !observing && !NativeXmbProfile::enabled &&
        !mips->inDelaySlot && !block.endAfterNext && !block.skipNext && !block.continueAfterNext &&
        coreState == CORE_RUNNING_CPU;
}
// The live words of a job in main RAM against the compiled ones. Always read from
// guest memory: nothing remembers that they matched before.
template <u32 count>
static inline bool SameCode(const MIPSState *mips, u32 pc, const u32 *words) {
#if defined(COMMON_BIG_ENDIAN)
    for (u32 i = 0; i < count; ++i)
        if (mips->space->ReadUnchecked_U32(pc + i * 4) != words[i]) return false;
    return true;
#else
    const u8 *live = mips->space->GetPointerUnchecked(pc);
#if defined(__SSE2__) || defined(_M_X64)
    if constexpr (count >= 4) {
        __m128i same = _mm_set1_epi32(-1);
        for (u32 i = 0; i + 4 <= count; i += 4)
            same = _mm_and_si128(same, _mm_cmpeq_epi32(_mm_loadu_si128((const __m128i *)(live + i * 4)),
                _mm_loadu_si128((const __m128i *)(words + i))));
        if (count % 4)
            same = _mm_and_si128(same, _mm_cmpeq_epi32(_mm_loadu_si128((const __m128i *)(live + (count - 4) * 4)),
                _mm_loadu_si128((const __m128i *)(words + count - 4))));
        return _mm_movemask_epi8(same) == 0xffff;
    }
#endif
    // Portable form, and the short jobs of the form above.
    u32 differs = 0;
    for (u32 i = 0; i < count; ++i) {
        u32 word;
        memcpy(&word, live + i * 4, 4);
        differs |= word ^ words[i];
    }
    return !differs;
#endif
}
// Plain memory of the main CPU. A refusal counts as it would after the same number of
// single steps: uncounted says that the single step that follows counts it, or never does.
static inline bool JobData(MIPSState *mips, u32 addr, u32 size, bool uncounted) {
    if ((addr & (0x3e000000u | (size - 1))) == 0x08000000u) return true;
    if (Data(mips, addr, size, size)) return true;
    if (uncounted) --unsupportedData;
    return false;
}
static inline bool JobTarget(const MIPSState *mips, u32 addr) {
    return (addr & 0x3e000003u) == 0x08000000u || (mips->space->IsValidAddress(addr) && !(addr & 3));
}
// Whether a store of size bytes at addr touched the physical range [start, start + bytes).
static inline bool JobCodeWritten(u32 addr, u32 size, u32 start, u32 bytes) {
    return (addr & 0x3fffffffu) - start + (size - 1) < bytes + (size - 1);
}
static inline u8 *JobHost(const MIPSState *mips) { return mips->space->GetPointerUnchecked(0); }
static inline u8 *JobPointer(u8 *host, u32 addr) {
#ifdef MASKED_PSP_MEMORY
    return host + (addr & Memory::MEMVIEW32_MASK);
#else
    return host + addr;
#endif
}
static inline u32 JobRead8(u8 *host, u32 a) { return *JobPointer(host, a); }
static inline u32 JobRead16(u8 *host, u32 a) { return *(u16_le *)JobPointer(host, Memory::DepthMirrored16(a)); }
static inline u32 JobRead32(u8 *host, u32 a) { return *(u32_le *)JobPointer(host, a); }
static inline void JobWrite8(u8 *host, u32 a, u32 v) { *JobPointer(host, a) = (u8)v; }
static inline void JobWrite16(u8 *host, u32 a, u32 v) { *(u16_le *)JobPointer(host, Memory::DepthMirrored16(a)) = (u16)v; }
static inline void JobWrite32(u8 *host, u32 a, u32 v) { *(u32_le *)JobPointer(host, a) = v; }
static inline void FinishJob(MIPSState *mips, IRBlockState &block, Result &result, u32 pc, int cycles, int counted, int ran) {
    mips->pc = pc;
    mips->downcount -= cycles;
    block.numInstructions += counted;
    totalNativeInstructions += ran;
    result.executed = true;
}
// StepIRBlock's decision after the delay slot of a branch that was not taken.
static inline bool JobContinues(const MIPSState *mips, IRBlockState &block, u32 branch) {
    if (!IR_CONTINUE_BRANCHES || !IsContinuableBranch(MIPSOpcode(branch)) ||
        block.numInstructions - 1 >= IR_MAX_CONTINUED_INSTRUCTIONS ||
        block.continuedBranches >= IR_MAX_CONTINUED_BRANCHES || MayHavePrefix(mips)) return false;
    ++block.continuedBranches;
    return true;
}
// What the run loop does between two blocks, when it would come straight back here.
static inline bool NextBlock(const MIPSState *mips, IRBlockState &block, Result &result) {
    if (mips->downcount < 0 || coreState != CORE_RUNNING_CPU || PspllrModPlan::hasChangedCode) return false;
    block = IRBlockState();
    result = Result();
    return true;
}
// Stop before the instruction at pc, after done (at least one) instructions of the
// job. The job names its own cycle counts, never their number in the whole program.
void LeaveJob(MIPSState *mips, IRBlockState &block, Result &result, u32 pc, const int *cycles, int done) {
    for (int i = 0; i < done; ++i) mips->downcount -= cycles[i];
    mips->pc = pc;
    block.numInstructions += done;
    totalNativeInstructions += done;
    result.executed = true;
}
// The same before a delay slot: the branch is the last of the done instructions.
void LeaveJobDelay(MIPSState *mips, IRBlockState &block, Result &result, u32 pc, const int *cycles, int done,
        bool taken, u32 destination, u32 branch) {
    LeaveJob(mips, block, result, pc, cycles, done);
    --block.numInstructions;
    if (taken) { mips->nextPC = destination; mips->inDelaySlot = true; }
    StepIRBlock(block, mips, MIPSOpcode(branch), pc - 4);
}
'''

LOADS = {'lb': 8, 'lbu': 8, 'lh': 16, 'lhu': 16, 'lw': 32, 'lwc1': 32}
STORES = {'sb': 8, 'sh': 16, 'sw': 32, 'swc1': 32}
MERGES = {'lwl', 'lwr', 'swl', 'swr'}
VFPU_MEMORY = {50: 4, 53: 16, 54: 16, 58: 4, 61: 16, 62: 16}
VFPU_STORES = {58, 61, 62}
GPR = re.compile(r'mips->r\[(\d+)\]')
GPR_WRITE = re.compile(r'mips->r\[(\d+)\]\s*=(?!=)')
SAME_REGISTER = re.compile(r'g(\d+) == g\1\b')
PRIMITIVE = re.compile(r'(MIPSInt::\w+\(mips, MIPSOpcode\(0x[0-9a-f]{8}u\)\);)\n[^\n]*\nmips->pc -= 4;\Z')


def admitted(item):
    """Whether an instruction may be the body or the delay slot of a job."""
    insn = item.insn
    if insn.has_delay_slot or insn.op in ('syscall', 'cache', 'sync'):
        return False
    if insn.op == 'vfpu':
        if not PRIMITIVE.match(item.body):
            raise ValueError('Unexpected VFPU binding at %08x' % item.pc)
        return True
    if 'mips->pc' in item.body or 'return' in item.body or 'mips->nextPC' in item.body:
        raise ValueError('Expression at %08x changes control' % item.pc)
    return True


def _once(text, old, new):
    if text.count(old) != 1:
        raise ValueError('Expected one %r in %r' % (old, text))
    return text.replace(old, new)


class _Registers:
    """Keep the job's general registers in locals; every write still goes through."""
    def __init__(self):
        self.loaded, self.known = [], set()

    def _need(self, number):
        if number not in self.known:
            self.known.add(number)
            self.loaded.append(number)

    def use(self, text, conditional=False):
        writes = [int(n) for n in GPR_WRITE.findall(text)]
        parts, last = [], 0
        for match in GPR_WRITE.finditer(text):
            parts += [text[last:match.start()], '\0%s\0' % match[1]]
            last = match.end()
        rest = ''.join(parts) + text[last:]
        for number in map(int, GPR.findall(rest)):
            self._need(number)
        if conditional:
            for number in writes: self._need(number)
        rest = GPR.sub(r'g\1', rest)
        self.written = getattr(self, 'written', set()) | set(writes)
        self.known.update(writes)
        return re.sub('\0(\\d+)\0', r'mips->r[\1]=g\1=', rest)

    def reload(self, number):
        self.written = getattr(self, 'written', set()) | {number}
        self.known.add(number)
        return f'g{number}=mips->r[{number}];'

    def declaration(self):
        fresh = sorted(getattr(self, 'written', set()) - set(self.loaded))
        names = [f'g{n}=mips->r[{n}]' for n in sorted(self.loaded)] + [f'g{n}' for n in fresh]
        return 'u32 ' + ','.join(names) + ';\n' if names else ''


def _operation(item, registers, leave, written):
    """One instruction. ``leave`` stops before it; ``written(addr, size)`` checks a store."""
    insn, op, body = item.insn, item.insn.op, item.body
    first = 'true' if leave.startswith('goto') else 'false'
    if op == 'vfpu':
        call = PRIMITIVE.match(body)[1]
        major, text = item.word >> 26, f'mips->pc={item.pc}u;'
        if major in VFPU_MEMORY:
            size, offset = VFPU_MEMORY[major], item.word & 0xfffc
            offset |= 0xffff0000 if offset & 0x8000 else 0
            address = registers.use(f'mips->r[{item.word >> 21 & 31}]+{offset}u')
            line, aligned = ('address&~15u', '(address&3)||') if major in (53, 61) else ('address', '')
            # The single step of a VFPU access never asks Data, so a refusal here is not counted.
            text = f'const u32 address={address};if({aligned}!JobData(mips,{line},{size}u,true)) {leave}\n' + text + call
            if major in VFPU_STORES: text += written(line, size)
            return '{' + text + '}\n'
        rt = (item.word >> 16) & 31
        if major == 18 and (item.word >> 21) & 31 == 3 and rt:
            return text + call + registers.reload(rt) + '\n'
        return text + call + '\n'
    if op in LOADS or op in STORES or op in MERGES:
        width = LOADS.get(op) or STORES.get(op) or 32
        size, plain = width // 8, f'mips->r[{insn.rs}]' if insn.rs else '0u'
        expression = f'({plain} + 0x{insn.imm & 0xffffffff:X}u)' if insn.imm else plain
        address = registers.use(expression)
        where = 'address&~3u' if op in MERGES else 'address'
        text = f'const u32 address={address};if(!JobData(mips,{where},{size}u,{first})) {leave}\n'
        if op in MERGES:
            call = {'lwl': 'Lwl', 'lwr': 'Lwr', 'swl': 'Swl', 'swr': 'Swr'}[op] + '(mips,'
            if insn.rt or op[0] == 's': body = _once(body, call + expression, call + 'address')
        elif op in LOADS:
            body = _once(body, f'mips->space->ReadUnchecked_U{width}({expression})', f'JobRead{width}(host,address)') \
                if insn.rt or op == 'lwc1' else ''
        else:
            body = _once(body, f'W{width}(mips,{expression},', f'JobWrite{width}(host,address,')
        text += registers.use(body)
        if op[0] == 's': text += written(where, size)
        return '{' + text + '}\n'
    if op == 'div.s':
        text = (f'if(g_Config.bEnableFPUExceptionTraps && mips->f[{insn.ft}]==0.0f && mips->f[{insn.fs}]!=0.0f && '
                f'std::isfinite(mips->f[{insn.fs}])) {leave}\n')
        return text + '{' + body + '}\n'
    body = registers.use(body, op in ('movn', 'movz'))
    return '{' + body + '}\n' if body.strip() else ''


def _flow(pc, starts, compiled, referenced):
    """Go on at pc without leaving the group, or return to the dispatcher."""
    if pc in starts:
        referenced.add(pc)
        return f'goto J_{pc:x};'
    return f'goto L_{pc:x};' if pc in compiled else 'return result;'


def _job(items, branch, delay, number, starts, compiled, decoder):
    registers, referenced = _Registers(), set()
    pc, slot = items[0].pc if items else branch.pc, (items or [branch])[0].slot
    every = items + ([branch, delay] if branch else [])
    if [x.slot for x in every] != list(range(slot, slot + len(every))) or \
            [x.pc for x in every] != list(range(pc, pc + 4 * len(every), 4)):
        raise ValueError('Job at %08x is not contiguous' % pc)
    end, text = pc + 4 * len(every), []
    physical = pc & 0x3fffffff
    if not 0x08000000 <= physical <= 0x0a000000 - 4 * len(every):
        raise ValueError('Job at %08x is outside main RAM' % pc)

    def leave(at, done):
        if not done: return f'goto S_{pc:x};'
        return f'{{LeaveJob(mips,block,result,{at}u,&cycleCache[{slot}],{done});return result;}}'

    for index, item in enumerate(items):
        after = item.pc + 4
        def written(addr, size):
            if after == end: return ''
            # On to the single step of the next instruction, which refuses and counts a changed word itself.
            return f'\nif(JobCodeWritten({addr},{size}u,{after & 0x3fffffff}u,{end - after}u)) ' + \
                leave(after, index + 1).replace('return result;', f'goto L_{after:x};')
        text.append(_operation(item, registers, leave(item.pc, index), written))
    if branch:
        insn, done = branch.insn, len(items)
        dynamic = insn.flow in (decoder.JR, decoder.JALR)
        text.append('const bool taken=(' + SAME_REGISTER.sub('true', registers.use(branch.condition)) + ');')
        if dynamic:
            text.append('const u32 destination=(' + registers.use(f'mips->r[{insn.rs}]') + ' & ~3u);\n'
                        f'if(!JobTarget(mips,destination)) {leave(branch.pc, done)}\n')
        else:
            if (insn.target & 0x3e000003) != 0x08000000:
                raise ValueError('Branch at %08x leaves main RAM' % branch.pc)
            text.append(f'const u32 destination={insn.target}u;\n')
        link = (insn.rd if insn.flow == decoder.JALR else 31) if insn.link else 0
        if link: text.append(registers.use(f'mips->r[{link}] = {(branch.pc + 8) & 0xffffffff}u;') + '\n')
        def ended(target):
            flow = _flow(target, starts, compiled, referenced)
            return '' if flow == 'return result;' else f'if(NextBlock(mips,block,result)) {flow}\n'
        finish = lambda at, ran: f'FinishJob(mips,block,result,{at},jobCycles[{number}],{done + 1},{ran});\n'
        if insn.likely:
            text.append('if(!taken){' + finish(f'{end}u', done + 1) + ended(end) + 'result.ended=true;return result;}\n')
        text.append(_operation(delay, registers,
            f'{{LeaveJobDelay(mips,block,result,{delay.pc}u,&cycleCache[{slot}],{done + 1},taken,destination,{branch.word}u);return result;}}',
            lambda addr, size: ''))
        always = insn.flow != decoder.BRANCH
        go = finish('destination', done + 2) + 'mips->nextPC=destination;\n' + ('' if dynamic else ended(insn.target)) + \
            'result.ended=true;return result;'
        if insn.likely or always: text.append(go + '\n')
        else:
            text.append('if(taken){' + go + '}\n' + finish(f'{end}u', done + 2) +
                f'if(JobContinues(mips,block,{branch.word}u)) {_flow(end, starts, compiled, referenced)}\n' + ended(end) +
                'result.ended=true;return result;\n')
    else:
        count = len(items)
        text.append(f'FinishJob(mips,block,result,{end}u,jobCycles[{number}],{count},{count});\n' +
                    _flow(end, starts, compiled, referenced) + '\n')
    body = ''.join(text)
    host = 'u8 *const host=JobHost(mips);\n' if '(host,' in body else ''
    words = ','.join(f'{x.word}u' for x in every)
    return Job(pc, len(every), (f'static const u32 jobWords[]={{{words}}};\nif(SameCode<{len(every)}>(mips,{pc}u,jobWords)){{\n'
        'scalarJobsUsed=true;\n' + registers.declaration() + host + body + '}\n'), referenced), slot


def branch_targets(words, base):
    """Constant targets of every jump, call and branch in one compiled extent."""
    found = set()
    for index, word in enumerate(words):
        op, pc = word >> 26, base + 4 * index
        if op in (2, 3):
            found.add(((pc + 4) & 0xf0000000) | ((word & 0x03ffffff) << 2))
        elif op in (1, 4, 5, 6, 7, 20, 21, 22, 23) or (op in (17, 18) and (word >> 21) & 31 == 8):
            offset = word & 0xffff
            found.add((pc + 4 + 4 * (offset - 0x10000 if offset & 0x8000 else offset)) & 0xffffffff)
    return found


class Builder:
    """Collects the jobs of a whole program while its groups are generated."""
    def __init__(self, targets, decoder):
        self.targets, self.decoder = targets, decoder
        self.jobs, self.spans, self.kinds = {}, [], {}
        self.instructions = 0

    def group(self, items):
        by_pc = {x.pc: x for x in items}
        plans, index = [], 0

        def fits(pc):
            return 0x08000000 <= (pc & 0x3fffffff) <= 0x0a000000 - 4 * (MAX_OPS + 2)
        while index < len(items):
            body, first = [], index
            while index < len(items) and len(body) < MAX_OPS and admitted(items[index]) and fits(items[index].pc) and \
                    (not body or (items[index].pc == body[-1].pc + 4 and items[index].pc not in self.targets)):
                body.append(items[index]); index += 1
            branch = delay = None
            if index < len(items) and items[index].insn.has_delay_slot and fits(items[index].pc) and \
                    (not body or (items[index].pc == body[-1].pc + 4 and items[index].pc not in self.targets)):
                candidate, after = items[index], by_pc.get(items[index].pc + 4)
                constant = candidate.insn.flow not in (self.decoder.JR, self.decoder.JALR)
                if after and admitted(after) and not (constant and (candidate.insn.target & 0x3e000003) != 0x08000000):
                    branch, delay = candidate, after
                    index += 2
            if body or branch: plans.append((body, branch, delay))
            if index == first: index += 1
        # A jump into a delay slot runs that one instruction on the single-step path.
        starts = {(body or [branch])[0].pc for body, branch, _ in plans}
        references = set()
        for body, branch, delay in plans:
            job, slot = _job(body, branch, delay, len(self.spans), starts, by_pc, self.decoder)
            self.jobs[job.pc] = job
            self.spans.append((slot, job.count))
            self.instructions += job.count
            for item in body + ([delay] if delay else []): self.kinds[item.slot] = 1
            if branch: self.kinds[branch.slot] = 2
            references |= job.referenced
        for pc in references: self.jobs[pc] = self.jobs[pc]._replace(referenced=True)
        for pc in starts - references: self.jobs[pc] = self.jobs[pc]._replace(referenced=False)

    def metadata(self, slots):
        """Static storage, and the statements PrepareMetadata runs after the per-word tables."""
        spans = ','.join(f'{{{a}u,{b}u}}' for a, b in self.spans)
        kinds = ','.join(str(self.kinds.get(n, 0)) for n in range(slots))
        return (f'static int jobCycles[{len(self.spans)}];\n',
            f'static const u32 jobSpans[][2]={{{spans}}};\nstatic const u8 jobKinds[]={{{kinds}}};\n'
            f'for (int i=0;i<{len(self.spans)};++i) {{\nint cycles=0;\n'
            'for (u32 n=0;n<jobSpans[i][1];++n) cycles+=cycleCache[jobSpans[i][0]+n];\njobCycles[i]=cycles;\n}\n'
            f'extern bool jobsVerified;\njobsVerified=true;\nfor (int i=0;i<{slots};++i) {{\nconst MIPSOpcode op(words[i]);const IRBlockEnd end=GetIRBlockEnd(op);\n'
            'if ((jobKinds[i]==1 && (end!=IRBlockEnd::NONE || (MIPSGetInfo(op) & (IS_JUMP|IS_CONDBRANCH))!=0)) || (jobKinds[i]==2 && end!=IRBlockEnd::AFTER_DELAY_SLOT)) jobsVerified=false;\n}\n'
            'if (!jobsVerified) ERROR_LOG(Log::CPU,"PSPLLR: a compiled job disagrees with the block follower; single steps only");\n')


_LABEL = re.compile(r'^ L_([0-9a-f]+): \{\n', re.M)


def _blocks(text):
    """(pc, start of body, end) of every instruction's generated block."""
    marks = [(int(m[1], 16), m.end()) for m in _LABEL.finditer(text)]
    starts = [m.start() for m in _LABEL.finditer(text)][1:] + [len(text)]
    return [(pc, start, end) for (pc, start), end in zip(marks, starts)]


def changed_instructions(before, after):
    """Instructions whose generated block a title hook edited. The last block of a
    group also carries the group's end, which no hook may change."""
    old = {pc: before[start:end] for pc, start, end in _blocks(before)}
    new = {pc: after[start:end] for pc, start, end in _blocks(after)}
    if old.keys() != new.keys():
        raise ValueError('A title hook changed the set of compiled instructions')
    return {pc for pc in old if old[pc] != new[pc]}


def insert(text, jobs, changed=frozenset()):
    """Put every job in front of the single-step code of its first instruction."""
    dropped, used = set(), set()
    for pc, job in jobs.items():
        if changed and any(pc + 4 * n in changed for n in range(job.count)): dropped.add(pc)

    def place(match):
        pc = int(match[1], 16)
        job = jobs.get(pc)
        if job is None: return match[0]
        used.add(pc)
        label = f' J_{pc:x}:;\n' if job.referenced else ''
        if pc in dropped: return match[0] + label
        alone = f' S_{pc:x}:;\n' if f'goto S_{pc:x};' in job.text else ''
        return match[0] + 'if(JobsAllowed(mips,block,checks)){\n' + label + job.text + '}\n' + alone
    result = _LABEL.sub(place, text)
    if used != set(jobs): raise ValueError('Generated instructions differ from the planned jobs')
    return result, len(dropped)
