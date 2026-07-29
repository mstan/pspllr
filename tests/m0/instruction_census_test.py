#!/usr/bin/env python3
"""Lock the hardware-derived instruction burndown to its explicit corpus."""

import json
import pathlib
import subprocess
import sys
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools" / "baremetal" / "instruction_census.py"
SPEC = ROOT / "recompiler" / "isa" / "allegrex_isa.py"
CORPUS = ROOT.parent / "refs" / "pspautotests" / "tests" / "cpu"


class InstructionCensusTest(unittest.TestCase):
    def test_locked_14_prx_burndown(self):
        if not CORPUS.is_dir():
            self.skipTest("workspace pspautotests reference corpus is absent")
        result = subprocess.run(
            [sys.executable, str(SCRIPT), str(CORPUS), str(SPEC)],
            text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            check=False)
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report["schema"],
                         "psprecomp.allegrex-instruction-census.v1")
        self.assertEqual(len(report["programs"]), 14)
        self.assertEqual(report["total_words"], 352896)
        self.assertEqual(report["readiness"], {
            "executable": 351656,
            "metadata_only": 0,
            "recognized_unimplemented": 1240,
            "unknown": 0,
        })
        self.assertEqual(
            {name: report["mnemonics"][name]
             for name in ("mfc1", "mtc1", "lwc1", "swc1")},
            {"mfc1": 16, "mtc1": 50, "lwc1": 741, "swc1": 422})
        self.assertEqual(report["mnemonics"]["seb"], 105)
        self.assertEqual(
            {name: report["mnemonics"][name]
             for name in ("mfv", "mtv", "lvs", "svs", "lvq", "svq")},
            {"mfv": 1, "mtv": 11, "lvs": 4, "svs": 1,
             "lvq": 316, "svq": 341})
        self.assertEqual(report["mnemonics"]["vwbq"], 4)
        self.assertEqual(report["mnemonics"]["movs"], 292)
        self.assertEqual(report["mnemonics"]["ctc1_fcr31"], 5)
        self.assertEqual(
            {name: report["mnemonics"][name]
             for name in ("adds", "subs", "muls", "divs", "sqrts",
                          "abss", "negs", "truncws", "ceilws",
                          "floorws", "cvtws", "cvtsw")},
            {"adds": 49, "subs": 56, "muls": 80, "divs": 16,
             "sqrts": 2, "abss": 1, "negs": 1, "truncws": 15,
             "ceilws": 1, "floorws": 1, "cvtws": 1, "cvtsw": 28})
        self.assertEqual(
            {name: report["mnemonics"][name]
             for name in ("cfs", "cuns", "ceqs", "cueqs", "colts",
                          "cults", "coles", "cules", "csfs", "cngles",
                          "cseqs", "cngls", "clts", "cnges", "cles",
                          "cngts")},
            {"cfs": 1, "cuns": 1, "ceqs": 16, "cueqs": 1,
             "colts": 1, "cults": 1, "coles": 1, "cules": 1,
             "csfs": 1, "cngles": 1, "cseqs": 1, "cngls": 1,
             "clts": 12, "cnges": 1, "cles": 4, "cngts": 1})
        self.assertEqual(report["mnemonics"]["mfic"], 14)
        self.assertEqual(report["mnemonics"]["mtic"], 28)
        self.assertEqual(
            {name: report["mnemonics"][name]
             for name in ("vpfxs", "vpfxt", "vpfxd")},
            {"vpfxs": 55, "vpfxt": 7, "vpfxd": 6})
        self.assertEqual(
            {name: report["mnemonics"][name]
             for name in ("mfvc", "mtvc", "vadd", "vmul", "vcmp",
                          "vmov", "viim", "vfim", "vmmul",
                          "vmzero", "vrot")},
            {"mfvc": 16, "mtvc": 1, "vadd": 9, "vmul": 26,
             "vcmp": 17, "vmov": 58, "viim": 12, "vfim": 13,
             "vmmul": 14, "vmzero": 67, "vrot": 33})
        self.assertEqual(
            sum(report["mnemonics"]["vcst_%02u" % selector]
                for selector in range(1, 20)),
            19)
        self.assertTrue(
            all(name not in report["mnemonics"] for name in (
                "mfc0_status", "mfc0_cause", "mfc0_epc", "mfc0_ebase",
                "mfc0_error_epc", "mtc0_epc", "mtc0_error_epc", "eret")))
        self.assertEqual(
            {name: report["mnemonics"][name]
             for name in ("lvlq", "lvrq", "svlq", "svrq")},
            {"lvlq": 90, "lvrq": 90, "svlq": 92, "svrq": 92})
        self.assertEqual(
            {name: report["mnemonics"][name]
             for name in ("cfc1_fcr0", "cfc1_fcr25", "cfc1_fcr26",
                          "cfc1_fcr27", "cfc1_fcr28", "cfc1_fcr31",
                          "ctc1_fcr0", "bc1f", "bc1t", "bc1fl", "bc1tl")},
            {"cfc1_fcr0": 1, "cfc1_fcr25": 1, "cfc1_fcr26": 1,
             "cfc1_fcr27": 1, "cfc1_fcr28": 1, "cfc1_fcr31": 17,
             "ctc1_fcr0": 1, "bc1f": 19, "bc1t": 6,
             "bc1fl": 2, "bc1tl": 2})


if __name__ == "__main__":
    unittest.main()
