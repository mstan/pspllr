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
            "executable": 351494,
            "metadata_only": 0,
            "recognized_unimplemented": 4,
            "unknown": 1398,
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


if __name__ == "__main__":
    unittest.main()
