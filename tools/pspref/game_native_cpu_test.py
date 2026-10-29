# SPDX-License-Identifier: GPL-3.0-only
"""Check static VFPU admission and the existing AOT caller contract, without a game."""
from types import SimpleNamespace
import unittest
from unittest.mock import Mock

from game_native_cpu import expression, static_vfpu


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
        # Scalar nop/syscall, a VFPU prefix, vadd and unsupported matrix init.
        for word in (0, 12, 55 << 26, 24 << 26, (60 << 26) | (28 << 21)):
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
        body = expression(SimpleNamespace(op='vfpu', word=54 << 26), emitter, fallback)
        self.assertIn('MIPSInt::Int_SVQ', body)
        fallback.assert_not_called()
        with self.assertRaisesRegex(ValueError, 'Unsupported static VFPU'):
            expression(SimpleNamespace(op='vfpu', word=55 << 26), emitter, fallback)
        fallback.assert_not_called()


if __name__ == '__main__':
    unittest.main()
