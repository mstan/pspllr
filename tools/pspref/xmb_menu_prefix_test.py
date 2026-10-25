# SPDX-License-Identifier: MIT
"""A selected setting's value must not hide or impersonate its label."""
import unittest
from xmb_menu_driver import canonical_label


class SelectedPrefixTests(unittest.TestCase):
    def label(self,text,labels,prefix=True):
        return canonical_label({'selected_text':{'lines':[text]}},labels,prefix)['label']

    def test_value_suffix_and_icon_noise(self):
        labels=['Slideshow Speed','System Language','System Information']
        self.assertEqual(self.label(', Slideshow Speed Normal',labels),'Slideshow Speed')
        self.assertEqual(self.label('j Slideshow Speed Narmal',labels),'Slideshow Speed')
        self.assertEqual(self.label('System Language English',labels),'System Language')
        self.assertIsNone(self.label('System Language English',labels,prefix=False))
        self.assertEqual(canonical_label({'selected_text':{'lines':['Internet Browser','Start Control']}},
            ['Change Password','Parental Control Level','Internet Browser Start Control'],True)['label'],
            'Internet Browser Start Control')

    def test_later_value_cannot_impersonate_selected_label(self):
        labels=['System Language','System Information']
        self.assertEqual(self.label('System Language System Information',labels),'System Language')
        self.assertNotEqual(self.label('System Information',labels),'System Language')
        self.assertIsNone(self.label('Wrong Control System Language',labels))

    def test_ambiguous_prefixes_and_unreadable_rows_reject(self):
        self.assertIsNone(self.label('Nickname Extra',['Nickname','Nickname Extra']))
        self.assertIsNone(self.label('???',['Nickname','System Language']))
        self.assertIsNone(self.label('Unrelated setting',['Nickname','System Language']))


if __name__=='__main__':unittest.main(verbosity=2)
