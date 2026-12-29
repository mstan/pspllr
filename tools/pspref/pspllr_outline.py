# SPDX-License-Identifier: GPL-3.0-only
"""Keep the rarely taken parts of an instruction out of every instruction.

A compiled program repeats the single-step helpers once per guest instruction,
about a million times. Breakpoints, the profiler, unusual addresses and the
general block follower are taken for almost none of them, yet the compiler
optimised a copy of each at every place. This last pass over the generated text
gives each one definition in the main unit and leaves the common path in place.
No guard, counter or order of effects changes: every moved part is the same
code behind the same condition.

It also turns two per-instruction lists of statements into tables: Observe's
"is this address compiled" switch, which the entry pages already answer, and
the scalar job totals.
"""
import re

from pspllr_diagnostics import NEW_INSTRUCTION, OLD_INSTRUCTION
from xmb_native_leaf import replace_once

POLICY = 'outlined-rare-paths-v1'
CALL = 'if (NativeXmbProfile::enabled || observing) Diagnose(mips,pc,word);'
BEFORE = 'static bool Before('
DATA = 'static bool Data(MIPSState *mips,u32 addr,u32 size,u32 alignment) {'
CHECKS = '    if (checks) {\n        const MIPSOpcode op(word);'
CODE = '(!mainRam4 && !mips->space->IsValid4AlignedAddress(pc))'
FOLLOWER = '} else ended=StepIRBlock(block,mips,MIPSOpcode(word),pc);'
DIAGNOSE = '''[[gnu::cold]] void Diagnose(MIPSState *mips,u32 pc,u32 word) {
    NativeXmbProfile::Instruction(mips,pc,word);
    if (NativeXmbProfile::enabled || observing) ++instructions;
}
'''
# For an aligned access inside the first 32 MB of RAM the full check asks only
# whether the memory is at least that large. Everything else takes that check.
COMMON_DATA = '''    if ((addr & 0x3E000000u) == 0x08000000u && !(addr & (alignment-1)) &&
        (addr & 0x01ffffffu) <= 0x02000000u-size && Memory::g_MemorySize >= 0x02000000u) return true;
    return DataChecked(mips,addr,size,alignment);
}
'''


def _function(text, start):
    """(start, end) of the function that begins at start; helpers close at column 0."""
    return start, text.index('\n}\n', start) + 3


def _helpers(text):
    start, end = _function(text, text.index(BEFORE))
    before = text[start:end]
    at = before.index(CHECKS)
    if not before.endswith('    }\n    return true;\n}\n') or before.count('return true;') != 1:
        raise ValueError('Unexpected breakpoint check in the instruction guard')
    signature = 'MIPSState *mips,u32 pc,u32 word,Result &result'
    moved = f'[[gnu::cold]] bool BeforeChecked({signature}) {{\n' + before[at:].replace('    if (checks) {\n', '    {\n', 1)
    before = before[:at] + '    if (checks) return BeforeChecked(mips,pc,word,result);\n    return true;\n}\n'
    if CODE in before:
        moved += 'bool CodeAddressValid(MIPSState *mips,u32 pc) { return mips->space->IsValid4AlignedAddress(pc); }\n'
        before = replace_once(before, CODE, '(!mainRam4 && !CodeAddressValid(mips,pc))')
    text = text[:start] + DIAGNOSE + moved + before + text[end:]

    start, end = _function(text, text.index(DATA))
    checked = replace_once(text[start:end], DATA, DATA.replace('static bool Data(', 'bool DataChecked('))
    text = text[:start] + checked + DATA + '\n' + COMMON_DATA + text[end:]

    if FOLLOWER in text:
        # In the predecoded follower only a delay slot's own instruction comes here without ending a block.
        text = replace_once(text, FOLLOWER, '} else if (GetIRBlockEnd(MIPSOpcode(word))==IRBlockEnd::NONE) ended=FollowBlock(block,mips,word,pc);\n'
            '    else ended=StepIRBlock(block,mips,MIPSOpcode(word),pc);')
        at = text.index('static bool Advance(')
        text = (text[:at] + 'bool FollowBlock(IRBlockState &block,const MIPSState *mips,u32 word,u32 pc) {\n'
                '    return StepIRBlock(block,mips,MIPSOpcode(word),pc);\n}\n' + text[at:])
    return text


def _observe(text):
    start = text.index('void Observe(MIPSState *mips,u32 pc,u32 word) {')
    opening, closing = 'switch(pc) {\n', 'break;\ndefault:return;\n}\n'
    first_case = text.find(opening, start); last_case = text.find(closing, first_case)
    bounds = re.search(r'if \(\(pc&3u\) \|\| pc<(\d+)u \|\| pc>=(\d+)u\) return \{\};\n'
                       r'const u16 \*page=nativeEntryPages\[\(pc-\1u\)>>12\];\n', text[:start])
    if min(first_case, last_case) < 0 or not bounds: raise ValueError('Unexpected compiled-address test in Observe')
    cases = text[first_case + len(opening):last_case].splitlines()
    if any(not re.fullmatch(r'case \d+u:', case) for case in cases): raise ValueError('Unexpected case in Observe')
    observed = {int(case[5:-2]) for case in cases}
    entries = set()
    pages = {int(page): values.split(',') for page, values in
             re.findall(r'static const u16 nativeEntryPage(\d+)\[1024\]=\{([\d,]+)\};\n', text[:start])}
    for page, values in pages.items():
        entries.update((page << 12) + 4 * index for index, value in enumerate(values) if value != '0')
    if observed != entries: raise ValueError('Observe and the entry pages disagree on the compiled addresses')
    first, last = bounds.groups()
    return (text[:first_case] + f'if ((pc&3u) || pc<{first}u || pc>={last}u) return;\n'
            f'const u16 *page=nativeEntryPages[(pc-{first}u)>>12];\nif (!page || !page[(pc>>2)&1023u]) return;\n' + text[last_case + len(closing):])


def _totals(text):
    statement = r'scalarCycles\[(\d+)\]=((?:cycleCache\[\d+\]\+?)+);\nscalarLinear\[(\d+)\]=((?:linearCache\[\d+\](?:&&)?)+);\n'
    match, spans = re.search(statement, text), []
    if not match: return text
    start = end = match.start()
    while match := re.compile(statement).match(text, end):
        number, cycles, same, linear = match.groups()
        end = match.end()
        slots = [int(x) for x in re.findall(r'\[(\d+)\]', cycles)]
        if (int(number) != len(spans) or number != same or slots != [int(x) for x in re.findall(r'\[(\d+)\]', linear)] or
                slots != list(range(slots[0], slots[0] + len(slots)))):
            raise ValueError('Scalar job totals need consecutive instruction slots')
        spans.append((slots[0], len(slots)))
    table = 'static const u32 scalarSpans[][2]={' + ','.join(f'{{{a}u,{n}u}}' for a, n in spans) + '};\n'
    return text[:start] + table + f'''for (int i=0;i<{len(spans)};++i) {{
int cycles=0; bool linear=true;
for (u32 n=0;n<scalarSpans[i][1];++n) {{ cycles+=cycleCache[scalarSpans[i][0]+n]; linear=linear && linearCache[scalarSpans[i][0]+n]; }}
scalarCycles[i]=cycles; scalarLinear[i]=linear;
}}
''' + text[end:]


def apply(data):
    """The generated guest source with one copy of each rare path. Runs after every exact-text transform."""
    text = data.decode()
    if POLICY in text: raise ValueError('Rare paths are already outlined')
    text = _totals(_observe(_helpers(text)))
    # A title hook may have edited some instructions; those keep the inline form.
    gated = text.count(NEW_INSTRUCTION)
    text = text.replace(NEW_INSTRUCTION, CALL)
    # The ungated form is the same: Instruction does nothing while both switches are off.
    head, body = text[:text.index('static Result Group')], text[text.index('static Result Group'):]
    plain = body.count(OLD_INSTRUCTION)
    if not gated + plain: raise ValueError('No instruction diagnostics to outline')
    return (f'// {POLICY}\n' + head + body.replace(OLD_INSTRUCTION, CALL)).encode()
