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
            "executable": 351614,
            "metadata_only": 0,
            "recognized_unimplemented": 415,
            "unknown": 867,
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
        self.assertEqual(report["mnemonics"]["mfic"], 14)
        self.assertEqual(report["mnemonics"]["mtic"], 28)
        self.assertEqual(
            {name: report["mnemonics"][name]
             for name in ("vpfxs", "vpfxt", "vpfxd")},
            {"vpfxs": 55, "vpfxt": 7, "vpfxd": 6})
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
