# SPDX-License-Identifier: GPL-3.0-only
"""Opt-in static bindings for VFPU, cache and sync instructions.

Encoding/semantic provenance: PPSSPP, GPL-2.0-or-later, pinned revision
31e94fcf68e55d4794e436236dfcde10c817c0fb, Core/MIPS/MIPSTables.cpp and
Core/MIPS/{Interpreter,InterpreterVFPU}.{h,cpp}. MIPSTables.cpp has SHA256
51d22938ebc1ab5f543f4c4cf4cfdc139a1c68c42a5177ec179ec3365ead4c4b in the pinned export.

FAMILIES holds every VFPU encoding of those tables that has an interpreter
primitive, except the four condition branches: they own a delay slot, so they
belong to the control-flow emitter. An encoding outside the table has no
binding and stays an explicit unsupported instruction. The word-by-word
differential against the interpreter is static_primitive_test.py.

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
from collections import namedtuple
from dataclasses import dataclass


@dataclass(frozen=True)
class StaticPrimitive:
    mnemonic: str
    handler: str
    word: int

    @property
    def expression(self):
        return (f'MIPSInt::{self.handler}(mips, MIPSOpcode(0x{self.word:08x}u));\n'
                '// Preserve the semantic primitive PC; the AOT caller adds four.\n'
                'mips->pc -= 4;')


# One donor table: the field that selects an entry, and its entries.
Family = namedtuple('Family', 'shift bits operations')


def _entries(*rows):
    """(selectors, mnemonic, handler) rows; one selector or an iterable of them."""
    table = {}
    for selectors, mnemonic, handler in rows:
        for selector in (selectors,) if isinstance(selectors, int) else selectors:
            if selector in table:
                raise ValueError('Duplicate VFPU table entry')
            table[selector] = (mnemonic, handler)
    return table


VFPU4 = Family(16, 5, _entries(
    (0, 'vmov', 'Int_VV2Op'), (1, 'vabs', 'Int_VV2Op'), (2, 'vneg', 'Int_VV2Op'),
    (3, 'vidt', 'Int_Vidt'), (4, 'vsat0', 'Int_VV2Op'), (5, 'vsat1', 'Int_VV2Op'),
    (6, 'vzero', 'Int_VVectorInit'), (7, 'vone', 'Int_VVectorInit'),
    (16, 'vrcp', 'Int_VV2Op'), (17, 'vrsq', 'Int_VV2Op'), (18, 'vsin', 'Int_VV2Op'),
    (19, 'vcos', 'Int_VV2Op'), (20, 'vexp2', 'Int_VV2Op'), (21, 'vlog2', 'Int_VV2Op'),
    (22, 'vsqrt', 'Int_VV2Op'), (23, 'vasin', 'Int_VV2Op'), (24, 'vnrcp', 'Int_VV2Op'),
    (26, 'vnsin', 'Int_VV2Op'), (28, 'vrexp2', 'Int_VV2Op')))
VFPU7 = Family(16, 5, _entries(
    (0, 'vrnds', 'Int_Vrnds'), (1, 'vrndi', 'Int_VrndX'), (2, 'vrndf1', 'Int_VrndX'),
    (3, 'vrndf2', 'Int_VrndX'), (18, 'vf2h', 'Int_Vf2h'), (19, 'vh2f', 'Int_Vh2f'),
    (22, 'vsbz', 'Int_Vsbz'), (23, 'vlgb', 'Int_Vlgb'), (24, 'vuc2ifs', 'Int_Vx2i'),
    (25, 'vc2i', 'Int_Vx2i'), (26, 'vus2i', 'Int_Vx2i'), (27, 'vs2i', 'Int_Vx2i'),
    (28, 'vi2uc', 'Int_Vi2x'), (29, 'vi2c', 'Int_Vi2x'), (30, 'vi2us', 'Int_Vi2x'),
    (31, 'vi2s', 'Int_Vi2x')))
VFPU9 = Family(16, 5, _entries(
    (0, 'vsrt1', 'Int_Vsrt1'), (1, 'vsrt2', 'Int_Vsrt2'), (2, 'vbfy1', 'Int_Vbfy'),
    (3, 'vbfy2', 'Int_Vbfy'), (4, 'vocp', 'Int_Vocp'), (5, 'vsocp', 'Int_Vsocp'),
    (6, 'vfad', 'Int_Vfad'), (7, 'vavg', 'Int_Vavg'), (8, 'vsrt3', 'Int_Vsrt3'),
    (9, 'vsrt4', 'Int_Vsrt4'), (10, 'vsgn', 'Int_Vsgn'), (16, 'vmfvc', 'Int_Vmfvc'),
    (17, 'vmtvc', 'Int_Vmtvc'), (25, 'vt4444', 'Int_ColorConv'),
    (26, 'vt5551', 'Int_ColorConv'), (27, 'vt5650', 'Int_ColorConv')))
MATRIX = Family(16, 4, _entries(
    (0, 'vmmov', 'Int_Vmmov'), (3, 'vmidt', 'Int_VMatrixInit'),
    (6, 'vmzero', 'Int_VMatrixInit'), (7, 'vmone', 'Int_VMatrixInit')))
FAMILIES = {
    18: Family(21, 5, _entries((3, 'mfv', 'Int_Mftv'), (7, 'mtv', 'Int_Mftv'))),
    24: Family(23, 3, _entries((0, 'vadd', 'Int_VecDo3'), (1, 'vsub', 'Int_VecDo3'),
                              (2, 'vsbn', 'Int_Vsbn'), (7, 'vdiv', 'Int_VecDo3'))),
    25: Family(23, 3, _entries((0, 'vmul', 'Int_VecDo3'), (1, 'vdot', 'Int_VDot'),
                              (2, 'vscl', 'Int_VScl'), (4, 'vhdp', 'Int_VHdp'),
                              (5, 'vcrs', 'Int_Vcrs'), (6, 'vdet', 'Int_Vdet'))),
    27: Family(23, 3, _entries((0, 'vcmp', 'Int_Vcmp'), (2, 'vmin', 'Int_Vminmax'),
                              (3, 'vmax', 'Int_Vminmax'), (5, 'vscmp', 'Int_Vscmp'),
                              (6, 'vsge', 'Int_Vsge'), (7, 'vslt', 'Int_Vslt'))),
    50: ('lv.s', 'Int_SV'), 53: ('lv', 'Int_SVQ'), 54: ('lv.q', 'Int_SVQ'),
    52: Family(21, 5, {0: VFPU4, 1: VFPU7, 2: VFPU9} | _entries(
        (3, 'vcst', 'Int_Vcst'), (16, 'vf2in', 'Int_Vf2i'), (17, 'vf2iz', 'Int_Vf2i'),
        (18, 'vf2iu', 'Int_Vf2i'), (19, 'vf2id', 'Int_Vf2i'), (20, 'vi2f', 'Int_Vi2f'),
        (21, 'vcmov', 'Int_Vcmov'), (range(24, 32), 'vwbn', 'Int_Vwbn'))),
    55: Family(23, 3, _entries(((0, 1), 'vpfxs', 'Int_VPFX'), ((2, 3), 'vpfxt', 'Int_VPFX'),
                              ((4, 5), 'vpfxd', 'Int_VPFX'), (6, 'viim.s', 'Int_Viim'),
                              (7, 'vfim.s', 'Int_Viim'))),
    58: ('sv.s', 'Int_SV'), 61: ('sv', 'Int_SVQ'), 62: ('sv.q', 'Int_SVQ'),
    60: Family(21, 5, {28: MATRIX} | _entries(
        (range(4), 'vmmul', 'Int_Vmmul'), (range(4, 8), 'v(h)tfm2', 'Int_Vtfm'),
        (range(8, 12), 'v(h)tfm3', 'Int_Vtfm'), (range(12, 16), 'v(h)tfm4', 'Int_Vtfm'),
        (range(16, 20), 'vmscl', 'Int_Vmscl'),
        (range(20, 24), 'vcrsp.t/vqmul.q', 'Int_CrossQuat'), (29, 'vrot', 'Int_Vrot'))),
    63: ('vflush', 'Int_Vflush'),
}


def static_vfpu(word):
    """Resolve a supported constant encoding at generation time, or return None."""
    if type(word) is not int or not 0 <= word <= 0xffffffff:
        raise ValueError('Require one unsigned 32-bit instruction word')
    entry = FAMILIES.get(word >> 26)
    while isinstance(entry, Family):
        entry = entry.operations.get((word >> entry.shift) & ((1 << entry.bits) - 1))
    return StaticPrimitive(*entry, word) if entry else None


def static_primitive(op, word):
    """The binding of one decoded instruction, or None. Cache and sync have one encoding each."""
    if op == 'vfpu':
        return static_vfpu(word)
    if op == 'cache' and word >> 26 == 47:
        return StaticPrimitive('cache', 'Int_Cache', word)
    if op == 'sync' and word & 0xfc00003f == 15:
        return StaticPrimitive('sync', 'Int_Sync', word)
    return None


def expression(insn, emitter, scalar_expression):
    """Opt in around the legacy scalar emitter without changing its source."""
    if insn.op not in ('vfpu', 'cache', 'sync'):
        return scalar_expression(insn, emitter)
    operation = static_primitive(insn.op, insn.word)
    if operation is None:
        raise ValueError(f'Unsupported static {insn.op.upper()} encoding 0x{insn.word:08x}')
    return operation.expression
