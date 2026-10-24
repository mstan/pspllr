# SPDX-License-Identifier: MIT
"""Adversarial tests for report acceptance; these are not linked HLE faults."""
import struct
import unittest
from run_adopted import compare_report


class ComparisonTests(unittest.TestCase):
    def setUp(self):
        self.calls=[{'result':'0x00000000'}]*2
        self.raw=bytearray(144)
        struct.pack_into('<4I',self.raw,0,0x4d4f444c,1,1,2)
        for offset in (16,112):struct.pack_into('<8I',self.raw,offset,*([0xa5a5a5a5]*8))
        for i in range(2):struct.pack_into('<8I',self.raw,48+32*i,0x07c586a1,0,0,276,450+i*3,0,451+i*3,0)

    def test_complete_and_wrong_return(self):
        self.assertEqual(compare_report(self.calls,self.raw)[1],[])
        struct.pack_into('<I',self.raw,52,1)
        diff=compare_report(self.calls,self.raw)[1]
        self.assertEqual([(d['call'],d['field']) for d in diff],[(0,'return')])

    def test_truncation_and_extra_bytes(self):
        for raw in (self.raw[:-1],self.raw+b'\x00'):
            with self.subTest(size=len(raw)),self.assertRaises(ValueError):compare_report(self.calls,raw)

    def test_abi_caller_import_guards_and_completion(self):
        for offset,value in ((0,0),(8,0),(12,1),(16,0),(112,0),(48,0),(56,1),(60,0),(92,277)):
            raw=bytearray(self.raw);struct.pack_into('<I',raw,offset,value)
            with self.subTest(offset=offset),self.assertRaises(ValueError):compare_report(self.calls,raw)

    def test_time_order(self):
        for offset,value in ((72,449),(96,450)):
            raw=bytearray(self.raw);struct.pack_into('<I',raw,offset,value)
            with self.subTest(offset=offset),self.assertRaises(ValueError):compare_report(self.calls,raw)


if __name__=='__main__':unittest.main()
