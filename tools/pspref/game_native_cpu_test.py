# SPDX-License-Identifier: GPL-3.0-only
"""Check static VFPU admission and the existing AOT caller contract, without a game."""
import os
from pathlib import Path
import re
from types import SimpleNamespace
import unittest
from unittest.mock import Mock

from game_native_cpu import FAMILIES, Family, expression, static_primitive, static_vfpu


class StaticVfpuTests(unittest.TestCase):
    def test_reached_families_select_named_donor_primitives(self):
        cases = [
            (50 << 26, 'lv.s', 'Int_SV'), (54 << 26, 'lv.q', 'Int_SVQ'),
            (58 << 26, 'sv.s', 'Int_SV'), (62 << 26, 'sv.q', 'Int_SVQ'),
            ((18 << 26) | (7 << 21), 'mtv', 'Int_Mftv'),
            ((25 << 26) | (1 << 23), 'vdot', 'Int_VDot'),
            ((25 << 26) | (2 << 23), 'vscl', 'Int_VScl'),
            (27 << 26, 'vcmp', 'Int_Vcmp'),
            ((52 << 26) | (2 << 16), 'vneg', 'Int_VV2Op'),
            ((52 << 26) | (6 << 16), 'vzero', 'Int_VVectorInit'),
            ((52 << 26) | (16 << 16), 'vrcp', 'Int_VV2Op'),
            ((52 << 26) | (21 << 21), 'vcmov', 'Int_Vcmov'),
            (60 << 26, 'vmmul', 'Int_Vmmul'),
            ((60 << 26) | (8 << 21), 'v(h)tfm3', 'Int_Vtfm'),
            ((60 << 26) | (12 << 21), 'v(h)tfm4', 'Int_Vtfm'),
            ((60 << 26) | (20 << 21), 'vcrsp.t/vqmul.q', 'Int_CrossQuat'),
            ((60 << 26) | (28 << 21) | (3 << 16), 'vmidt', 'Int_VMatrixInit'),
        ]
        for word, mnemonic, handler in cases:
            with self.subTest(mnemonic=mnemonic):
                # Operand fields may change without changing static operation selection.
                for operands in (0, 0x0080, 0x0181):
                    operation = static_vfpu(word | operands)
                    self.assertEqual((operation.mnemonic, operation.handler), (mnemonic, handler))
                    self.assertIn(f'MIPSInt::{handler}(mips, MIPSOpcode(0x{word | operands:08x}u));', operation.expression)
                    self.assertTrue(operation.expression.endswith('mips->pc -= 4;'))

    def test_unknown_scalar_and_unadmitted_vfpu_words_never_get_a_binding(self):
        # Scalar nop/syscall, mfc2, the delay-slot branches, and holes of the donor tables.
        for word in (0, 12, 18 << 26, (18 << 26) | (8 << 21), (24 << 26) | (3 << 23), (27 << 26) | (1 << 23),
                     (52 << 26) | (8 << 16), (52 << 26) | (22 << 21), (60 << 26) | (24 << 21),
                     (60 << 26) | (28 << 21) | (1 << 16)):
            with self.subTest(word=word):
                self.assertIsNone(static_vfpu(word))
        for word in (-1, 0x100000000, True, '0xd8000000'):
            with self.subTest(word=word), self.assertRaises(ValueError):
                static_vfpu(word)

    def test_opt_in_adapter_keeps_scalar_emitter_and_rejects_unknown_vfpu(self):
        scalar = SimpleNamespace(op='addu', word=0)
        emitter = object()
        fallback = Mock(return_value='scalar statement;')
        self.assertEqual(expression(scalar, emitter, fallback), 'scalar statement;')
        fallback.assert_called_once_with(scalar, emitter)
        fallback.reset_mock()
        for op, word, handler in (('vfpu', 54 << 26, 'Int_SVQ'), ('cache', 0xbc980000, 'Int_Cache'), ('sync', 15, 'Int_Sync')):
            self.assertIn('MIPSInt::' + handler, expression(SimpleNamespace(op=op, word=word), emitter, fallback))
        fallback.assert_not_called()
        with self.assertRaisesRegex(ValueError, 'Unsupported static VFPU'):
            expression(SimpleNamespace(op='vfpu', word=(24 << 26) | (3 << 23)), emitter, fallback)
        with self.assertRaisesRegex(ValueError, 'Unsupported static CACHE'):
            expression(SimpleNamespace(op='cache', word=0), emitter, fallback)
        self.assertIsNone(static_primitive('sync', 0))
        fallback.assert_not_called()

    def test_families_are_exactly_the_pinned_donor_tables(self):
        """Every selectable donor entry with a primitive, and nothing else."""
        root = os.environ.get('PSPLLR_UPSTREAM')
        if not root:
            self.skipTest('Set PSPLLR_UPSTREAM to the pinned PPSSPP source')
        text = (Path(root) / 'Core/MIPS/MIPSTables.cpp').read_text(encoding='utf-8')
        tables = {}
        for name, body in re.findall(r'static const MIPSInstruction (table\w+)\[\d+\] =[^\n]*\n\{\n(.*?)\n\};', text, re.S):
            rows = []
            for kind, mnemonic, handler, child in re.findall(
                    r'(INSTR|ENCODING|INVALID_X_8|INVALID)\b(?:\("([^"]+)",\s*JITFUNC\(\w+\),\s*\w+,\s*(\w+)|\((\w+)\))?',
                    re.sub(r'//[^\n]*', '', body)):
                rows += [None] * 8 if kind == 'INVALID_X_8' else [
                    (mnemonic, handler) if kind == 'INSTR' and handler != '0' else child or None]
            tables[name] = rows
        self.assertEqual(len(tables['tableImmediate']), 64)
        names = {'VFPUMatrix1': 'tableVFPUMatrixSet1'}

        def same(entry, donor, path):
            if isinstance(donor, str):
                self.assertIsInstance(entry, Family, path)
                rows = tables[names.get(donor, 'table' + donor)]
                self.assertEqual(len(rows), 1 << entry.bits, path)
                for selector, row in enumerate(rows):
                    if row == 'Cop2BC2':
                        self.assertNotIn(selector, entry.operations)
                        continue
                    same(entry.operations.get(selector), row, path + (selector,))
            else:
                self.assertEqual(entry, donor, path)
        for opcode in (18, 24, 25, 27, 50, 52, 53, 54, 55, 58, 60, 61, 62, 63):
            same(FAMILIES.get(opcode), tables['tableImmediate'][opcode], (opcode,))
        self.assertEqual(len(FAMILIES), 14)


if __name__ == '__main__':
    unittest.main()
