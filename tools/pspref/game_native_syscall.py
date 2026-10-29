# SPDX-License-Identifier: GPL-3.0-only
"""Emit a statically admitted syscall into the existing native HLE domain.

Control-flow provenance: PPSSPP Project, GPL-2.0-or-later, revision
31e94fcf68e55d4794e436236dfcde10c817c0fb, Core/MIPS/Interpreter.cpp,
Int_Syscall's main-CPU branch. The normalized extracted complete function has
SHA256 23328f498a599fec93228e2bbcce4584a3703c87260956b6ef8c6cf7071675ce.

This emits no CPU instruction decoder, interpreter dispatch or runtime CPU
opcode lookup. CallSyscallWithPC remains the native HLE service boundary,
including its permission/flag/error, callback and scheduling behavior. Its
service lookup is not CPU instruction interpretation or a whole-job HLE claim.

The existing AOT Run excludes the Media Engine. Before/Profile/Advance and
fixed cycle charging remain in the generated caller. The floor charges that
instruction cycle AFTER native HLE returns; never precharge it or restore
pre-call downcount, PC, rounding state or registers after a reschedule.
"""

HEADER_INCLUDES = '#include "Core/HLE/HLE.h"\n#include "Core/MIPS/MIPS.h"\n'


def expression(insn):
    """Emit only a known syscall; the caller still owns admission and Advance."""
    word = insn.word
    if (insn.op != 'syscall' or type(word) is not int or
            not 0 <= word <= 0xffffffff or word & 0xfc00003f != 0x0000000c):
        raise ValueError('Require a statically decoded syscall instruction')
    return (
        'const u32 nativeSyscallPC = mips->pc - 4;\n'
        'if (mips->inDelaySlot) mips->pc = mips->nextPC;\n'
        'else mips->pc += 4;\n'
        'mips->inDelaySlot = false;\n'
        'RestoreHostRoundingMode();\n'
        f'CallSyscallWithPC(mips, MIPSOpcode(0x{word:08x}u), nativeSyscallPC);\n'
        'ApplyHostRoundingMode(mips);\n'
        '// Preserve the HLE continuation; the existing AOT caller adds four.\n'
        'mips->pc -= 4;'
    )
