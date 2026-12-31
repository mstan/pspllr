# SPDX-License-Identifier: GPL-3.0-only
"""Fuse pure, nontrapping scalar stretches without changing their expressions."""
from xmb_live_overlay import replace_once

POLICY = 'pspllr-scalar-jobs-v1'
PURE_OPS = frozenset(('addiu', 'addu', 'subu', 'and', 'or', 'xor', 'nor',
    'andi', 'ori', 'xori', 'lui', 'sll', 'srl', 'sra', 'sllv', 'srlv',
    'srav', 'slt', 'sltu', 'slti', 'sltiu', 'movn', 'movz'))
MIN_OPS = 6
MAX_OPS = 16

RUNTIME = r'''
// One bounded backend-admission status bit; no instruction trace or history.
bool scalarJobsUsed = false;
static bool ScalarJobReady(MIPSState *mips, IRBlockState &block, bool checks,
        u32 pc, const u32 *words, u32 count, int cycles, bool linear) {
    if (checks || observing || NativeXmbProfile::enabled || !linear ||
            mips->pc != pc || mips->inDelaySlot || mips->IsMediaEngine() ||
            coreState != CORE_RUNNING_CPU || block.endAfterNext ||
            block.skipNext || block.continueAfterNext || mips->downcount < cycles)
        return false;
    // Exact original code, in main ordinary RAM. No source writes, memory
    // operations, traps, callbacks or control boundaries occur inside a job.
    const u32 physical = pc & 0x3fffffffu;
    if ((pc & 3) || count < 6 || count > 16 ||
            physical < 0x08000000u || physical > 0x0a000000u - count * 4)
        return false;
#ifndef COMMON_BIG_ENDIAN
    return memcmp(mips->space->GetPointerUnchecked(pc), words, count * 4) == 0;
#else
    // Compare decoded words on hosts whose raw byte order differs from PSP.
    for (u32 i = 0; i < count; ++i)
        if (mips->space->ReadUnchecked_U32(pc + i * 4) != words[i]) return false;
    return true;
#endif
}
'''


def chunks(items):
    """Return bounded contiguous runs; unsupported operations split a run."""
    result, run = [], []

    def flush():
        for start in range(0, len(run), MAX_OPS):
            part = run[start:start + MAX_OPS]
            if len(part) >= MIN_OPS and sum(bool(x['body'].strip()) for x in part) >= 4:
                result.append(part)
        run.clear()

    for item in items:
        if item['op'] not in PURE_OPS or (run and item['pc'] != run[-1]['pc'] + 4):
            flush()
        if item['op'] in PURE_OPS:
            # Only register expressions are admitted, never a hidden PC change.
            if 'mips->pc' in item['body'] or 'return ' in item['body']:
                raise ValueError('Pure scalar expression unexpectedly changes control')
            run.append(item)
    flush()
    return result


def emit(part, number, next_pc):
    words = ','.join(str(x['word']) + 'u' for x in part)
    body = '\n'.join('{\n' + x['body'] + '\n}' for x in part)
    entry = part[0]['pc']
    after = part[-1]['pc'] + 4
    tail = f'goto L_{next_pc:x};' if next_pc == after else 'return result;'
    return f'''{{
static const u32 scalarWords[] = {{{words}}};
if (ScalarJobReady(mips,block,checks,{entry}u,scalarWords,{len(part)}u,
        scalarCycles[{number}],scalarLinear[{number}])) {{
    scalarJobsUsed = true;
{body}
    mips->pc = {after}u;
    mips->downcount -= scalarCycles[{number}];
    block.numInstructions += {len(part)};
    totalNativeInstructions += {len(part)};
    result.executed = true;
    // Observe asynchronous host stop requests at the bounded atomic job end.
    if (coreState != CORE_RUNNING_CPU) {{ result.ended=true; return result; }}
    {tail}
}}
}}
'''


def apply(files):
    """Expose the admission bit through the existing disabled-profile readout."""
    files = dict(files)
    name = 'Core/Debugger/WebSocket/CPUCoreSubscriber.cpp'
    text = files[name].decode()
    text = replace_once(text,
        'namespace NativeXmbAot { extern u64 instructions, unsupportedData, codeMisses; }',
        'namespace NativeXmbAot { extern u64 instructions, unsupportedData, codeMisses; extern bool scalarJobsUsed; }')
    marker = '        j.writeFloat("nativeCodeMisses",(double)NativeXmbAot::codeMisses);'
    text = replace_once(text, marker,
        marker + '\n        j.writeBool("scalarJobsUsed",NativeXmbAot::scalarJobsUsed);')
    files[name] = text.encode()
    return files
