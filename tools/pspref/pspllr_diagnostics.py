# SPDX-License-Identifier: GPL-3.0-only
"""Opt-in frame history for newly generated owned product builds.

Keep the existing debugger configuration and one-shot capture paths. This is
not a switch for CPU admission, residual/error reporting or correctness guards.
Historical overlays without this descriptor retain their original defaults.
"""
from xmb_native_leaf import replace_once

POLICY = 'opt-in-frame-history-v1'
INSTRUCTION_POLICY = 'guarded-instruction-diagnostics-v1'
AOT = 'Core/MIPS/NativeXmbAot.inl'
PROFILE = 'Core/MIPS/NativeXmbProfile.h'
PROFILE_GATE = '''inline void Instruction(MIPSState *mips, u32 pc, u32 op) {
    if (NativeXmbAot::observing) NativeXmbAot::Observe(mips,pc,op);
    if (!enabled || mips->IsMediaEngine()) return;'''
OLD_INSTRUCTION = '''NativeXmbProfile::Instruction(mips,pc,word);
if (NativeXmbProfile::enabled || observing) ++instructions;'''
NEW_INSTRUCTION = '''if (NativeXmbProfile::enabled || observing) {
    NativeXmbProfile::Instruction(mips,pc,word);
    if (NativeXmbProfile::enabled || observing) ++instructions;
}'''


def apply(files):
    files = dict(files)
    name = 'Core/MIPS/NativeXmbLive.h'
    text = replace_once(files[name].decode(),
                        'inline std::atomic<bool> enabled{true};',
                        'inline std::atomic<bool> enabled{false};')
    files[name] = text.encode()
    return files


def apply_instruction_calls(files, sites):
    """Skip only the callback that would return without any observable work.

    Read the flags at every instruction. Keep the original post-call counter
    gate: Observe may change either flag before profiling or counting occurs.
    Media Engine suppression belongs inside Instruction, after Observe.
    """
    files = dict(files)
    text = files[AOT].decode()
    profile = files[PROFILE].decode()
    if PROFILE_GATE not in profile and PROFILE_GATE in profile.replace('\r\n', '\n'):
        raise ValueError(f'{PROFILE}: only its line endings differ (a checkout must keep them: core.autocrlf)')
    if (type(sites) is not int or sites <= 0 or
            profile.count(PROFILE_GATE) != 1 or
            text.count(OLD_INSTRUCTION) != sites or
            text.count('NativeXmbProfile::Instruction(mips,pc,word);') != sites or
            text.count('if (NativeXmbProfile::enabled || observing) ++instructions;') != sites or
            NEW_INSTRUCTION in text):
        raise ValueError('Instruction diagnostics require every original call/count site and no-op profile gate')
    files[AOT] = text.replace(OLD_INSTRUCTION, NEW_INSTRUCTION).encode()
    return files
