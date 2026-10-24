# SPDX-License-Identifier: MIT
"""Literal OCR cells and bounded, visibly guarded cancellation regression tests."""
import unittest
from xmb_menu_driver import parse_ocr_tsv,validate_cancel_steps,check_cancel_guard


class MenuDriverChecks(unittest.TestCase):
    def test_literal_quote_does_not_consume_later_rows(self):
        text='level\tpage_num\tblock_num\tpar_num\tline_num\tword_num\tleft\ttop\twidth\theight\tconf\ttext\n'
        text+='5\t1\t1\t1\t1\t1\t0\t4\t8\t12\t95\t"Yes\n'
        text+='5\t1\t1\t1\t1\t2\t12\t4\t8\t12\t96\tNo\n'
        text+='5\t1\t2\t1\t1\t1\t0\t20\t8\t12\t97\tCancel\n'
        words,lines=parse_ocr_tsv(text)
        self.assertEqual([w['text'] for w in words],['"Yes','No','Cancel'])
        self.assertEqual(lines,['"Yes No','Cancel'])
        self.assertEqual(words[-1]['box'],[0,5,2,3])

    def test_reviewed_confirmation_passes(self):
        step={'press':'left','expect_text':['Do you want to cancel?']}
        validate_cancel_steps([step])
        check_cancel_guard({'ocr':{'lines':['Do you want to cancel?','Yes No']}},step)

    def test_wrong_dialog_rejects_before_button(self):
        with self.assertRaisesRegex(ValueError,'no further button'):
            check_cancel_guard({'ocr':{'lines':['Do you want to restore default settings?']}},
                               {'press':'cross','expect_text':['Do you want to cancel?']})

    def test_missing_or_unbounded_guards_reject(self):
        for steps in ([],[{}],[{'press':'cross'}],[{'press':'start','expect_text':['Cancel']}],
                      [{'press':'cross','expect_text':[]}],[{'press':'cross','expect_text':['???']}],
                      [{'press':'cross','expect_text':['Cancel']}]*5):
            with self.subTest(steps=steps),self.assertRaises(ValueError):validate_cancel_steps(steps)


if __name__=='__main__':unittest.main(verbosity=2)
