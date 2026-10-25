# SPDX-License-Identifier: MIT
"""Literal OCR cells and bounded, visibly guarded cancellation regression tests."""
import unittest
from pathlib import Path
from unittest.mock import patch
from xmb_menu_driver import (parse_ocr_tsv,validate_cancel_steps,check_cancel_guard,
                             heuristic_entry_changed,validate_regions,check_regions,classify_selected)


class MenuDriverChecks(unittest.TestCase):
    def test_retained_unreadable_row_uses_same_bound_on_second_mask(self):
        labels=['UMD Menu Language','UMD Volume','Audio Language']
        primary={'selected_text':{'lines':['UNMoO™','MWe','nu Languare']}}
        alternate={'lines':['UMO™ Menu Languaz#e']}
        result,attempt=classify_selected(primary,labels,True,lambda:alternate)
        self.assertEqual(result['label'],'UMD Menu Language')
        self.assertIsNone(attempt['primary_classification']['label'])
        self.assertEqual(attempt['ocr'],alternate)

    def test_second_mask_cannot_overwrite_recognized_neighbor_or_ambiguity(self):
        def unexpected():self.fail('A recognized or ambiguous primary must not use another mask')
        result,attempt=classify_selected({'selected_text':{'lines':['PlayStation Store']}},
            ['Sign Up','PlayStation Store','Information Board'],True,unexpected)
        self.assertEqual(result['label'],'PlayStation Store');self.assertIsNone(attempt)
        result,attempt=classify_selected({'selected_text':{'lines':['Mode C']}},
            ['Mode A','Mode B'],False,unexpected)
        self.assertIsNone(result['label']);self.assertIsNone(attempt)

    def test_reviewed_highlight_region_threshold_preserves_text_guard(self):
        region={'box':[155,115,340,137],'text':'Ad Hoc Mode',
                'choices':['Ad Hoc Mode','Infrastructure Mode'],'white_threshold':180}
        with patch('xmb_menu_driver.ocr',return_value={'lines':['Ad Hoc Mode']}) as reader:
            self.assertTrue(check_regions(Path('actual.png'),[region],Path('result.png'))[0]['passed'])
            self.assertEqual(reader.call_args.kwargs['white_threshold'],180)
        with patch('xmb_menu_driver.ocr',return_value={'lines':['Infrastructure Mode']}):
            self.assertFalse(check_regions(Path('actual.png'),[region],Path('result.png'))[0]['passed'])
        for threshold in (159,251,True,180.5):
            with self.subTest(threshold=threshold),self.assertRaises(ValueError):
                validate_regions([dict(region,white_threshold=threshold)])

    def test_same_recognized_item_with_changed_ocr_is_not_entry(self):
        before={'selected_text':{'lines':['Oniine Instruction Manuals']},
                'selected_classification':{'label':'Online Instruction Manuals'},'ui_foreground_sha256':'before'}
        after={'selected_text':{'lines':['Online Instruction Manuals']},
               'selected_classification':{'label':'Online Instruction Manuals'},'ui_foreground_sha256':'after'}
        self.assertFalse(heuristic_entry_changed(before,after))
        self.assertTrue(heuristic_entry_changed(before,dict(after,
            selected_text={'lines':['New dialog']},selected_classification={'label':None})))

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

    def test_async_confirmation_still_requires_a_bounded_visible_guard(self):
        step={'press':'circle','expect_text':['80020134'],'guard_timeout_seconds':5}
        validate_cancel_steps([step])
        with self.assertRaisesRegex(ValueError,'no further button'):
            check_cancel_guard({'ocr':{'lines':['Network Connection','Cancel']}},step)
        check_cancel_guard({'ocr':{'lines':['An internal error has occurred.','80020134']}},step)
        for timeout in (-1,11,True,1.5):
            with self.subTest(timeout=timeout),self.assertRaises(ValueError):
                validate_cancel_steps([dict(step,guard_timeout_seconds=timeout)])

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
