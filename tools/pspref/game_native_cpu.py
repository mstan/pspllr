# SPDX-License-Identifier: GPL-3.0-only
"""Opt-in static bindings for the reached MMX VFPU operation families.

Encoding/semantic provenance: PPSSPP, GPL-2.0-or-later, pinned revision
31e94fcf68e55d4794e436236dfcde10c817c0fb, Core/MIPS/MIPSTables.cpp and
Core/MIPS/InterpreterVFPU.{h,cpp}. The frozen table used for this audit has
SHA256 c5d2ecab02043241fa5f428ca5fa0142a844f55a52cdeb12cd28b0c9cde05184.

Selection happens in this Python generator. Emitted C++ calls one named donor
semantic primitive with a constant instruction word; it does not dispatch an
instruction through MIPSInterpret, ExecInstruction, or a runtime function table.
The reused primitive still extracts operand fields and implements the donor's
scalar/vector algorithms. This is static AOT binding, not whole-job HLE or a
claim of direct host vector code or improved performance.

The primitive owns its PC and prefix effects. The expression compensates for
the existing AOT caller's unconditional PC += 4. Before/Profile/Advance, cycle
charging, StepIRBlock and delay-slot completion remain the caller's job. There
is one MIPSState/memory authority. In particular, do not add the scalar RAM-only
Data guard to VFPU memory operations: these primitives own memory validity and
exception handling in the same address space as the retained donor floor.
"""
from dataclasses import dataclass


@dataclass(frozen=True)
class StaticVfpu:
    mnemonic: str
    handler: str
    word: int

    @property
    def expression(self):
        return (f'MIPSInt::{self.handler}(mips, MIPSOpcode(0x{self.word:08x}u));\n'
                '// Preserve the semantic primitive PC; the AOT caller adds four.\n'
                'mips->pc -= 4;')


def static_vfpu(word):
    """Resolve a supported constant encoding at generation time, or return None."""
    if type(word) is not int or not 0 <= word <= 0xffffffff:
        raise ValueError('Require one unsigned 32-bit instruction word')
    opcode = word >> 26
    operation = None
    if opcode in (50, 54, 58, 62):
        operation = {
            50: ('lv.s', 'Int_SV'), 54: ('lv.q', 'Int_SVQ'),
            58: ('sv.s', 'Int_SV'), 62: ('sv.q', 'Int_SVQ'),
        }[opcode]
    elif opcode == 18 and (word >> 21) & 31 == 7:
        operation = ('mtv', 'Int_Mftv')
    elif opcode == 25:
        operation = {1: ('vdot', 'Int_VDot'), 2: ('vscl', 'Int_VScl')}.get((word >> 23) & 7)
    elif opcode == 27 and (word >> 23) & 7 == 0:
        operation = ('vcmp', 'Int_Vcmp')
    elif opcode == 52:
        sub = (word >> 21) & 31
        if sub == 0:
            operation = {2: ('vneg', 'Int_VV2Op'), 6: ('vzero', 'Int_VVectorInit'),
                         16: ('vrcp', 'Int_VV2Op')}.get((word >> 16) & 31)
        elif sub == 21:
            operation = ('vcmov', 'Int_Vcmov')
    elif opcode == 60:
        sub = (word >> 21) & 31
        if sub < 4:
            operation = ('vmmul', 'Int_Vmmul')
        elif 8 <= sub < 12:
            operation = ('v(h)tfm3', 'Int_Vtfm')
        elif 12 <= sub < 16:
            operation = ('v(h)tfm4', 'Int_Vtfm')
        elif 20 <= sub < 24:
            operation = ('vcrsp.t/vqmul.q', 'Int_CrossQuat')
        elif sub == 28 and (word >> 16) & 15 == 3:
            operation = ('vmidt', 'Int_VMatrixInit')
    return StaticVfpu(*operation, word) if operation else None


def expression(insn, emitter, scalar_expression):
    """Opt in around the legacy scalar emitter without changing its source."""
    if insn.op != 'vfpu':
        return scalar_expression(insn, emitter)
    operation = static_vfpu(insn.word)
    if operation is None:
        raise ValueError(f'Unsupported static VFPU encoding 0x{insn.word:08x}')
    return operation.expression
