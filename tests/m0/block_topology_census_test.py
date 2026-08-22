#!/usr/bin/env python3
"""Lock the conservative arbitrary-block candidate topology census."""

import importlib.util
import json
import pathlib
import subprocess
import sys
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools" / "baremetal" / "block_topology_census.py"
SPEC = ROOT / "recompiler" / "isa" / "allegrex_isa.py"
CORPUS = ROOT.parent / "refs" / "pspautotests" / "tests" / "cpu"


def load_script():
    module_spec = importlib.util.spec_from_file_location(
        "block_topology_census", SCRIPT
    )
    if module_spec is None or module_spec.loader is None:
        raise RuntimeError("cannot load topology census")
    module = importlib.util.module_from_spec(module_spec)
    sys.path.insert(0, str(SCRIPT.parent))
    try:
        module_spec.loader.exec_module(module)
    finally:
        sys.path.pop(0)
    return module


class BlockTopologyCensusTest(unittest.TestCase):
    def test_locked_14_prx_topology(self):
        if not CORPUS.is_dir():
            self.skipTest("workspace pspautotests reference corpus is absent")
        result = subprocess.run(
            [sys.executable, str(SCRIPT), str(CORPUS), str(SPEC)],
            text=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=False,
        )
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(
            report["schema"], "psprecomp.main-block-topology-census.v1"
        )
        self.assertIn("no relocation", report["scope"])
        self.assertIn("executable-coverage claim", report["scope"])
        self.assertEqual(len(report["programs"]), 14)
        self.assertEqual(report["grammar"], {
            "body": ["sll", "addiu", "addu", "lui", "lw", "sw"],
            "delay": ["raw-zero-nop", "addiu", "addu", "lui"],
            "maximum_block_words": 256,
            "terminal": ["beq", "bne", "j", "jal", "jalr", "jr"],
        })

        counts = report["counts"]
        self.assertEqual(counts["total_words"], 352896)
        self.assertEqual(counts["spans"], 74188)
        self.assertEqual(counts["linear_spans"], 35901)
        self.assertEqual(counts["controlled_spans"], 38287)
        self.assertEqual(counts["controlled_nonempty_body_spans"], 21134)
        self.assertEqual(counts["controlled_empty_body_spans"], 17153)
        self.assertEqual(counts["controlled_terminal_counts"], {
            "beq": 8204,
            "bne": 6654,
            "j": 6053,
            "jal": 11246,
            "jalr": 560,
            "jr": 5570,
        })
        self.assertEqual(counts["admitted_words"], 246772)
        self.assertEqual(counts["admitted_body_words"], 170198)
        self.assertEqual(counts["admitted_control_words"], 38287)
        self.assertEqual(counts["admitted_delay_words"], 38287)
        self.assertEqual(counts["maximum_span_words"], 72)
        self.assertEqual(counts["linear_membership_words"], 229257)
        self.assertEqual(counts["raw_terminal_words"], 58788)
        self.assertEqual(counts["raw_membership_words"], 288045)
        self.assertEqual(counts["rejected_supported_controls"], 20499)
        self.assertEqual(counts["rejected_supported_control_delays"], {
            "lui": 0,
            "memory": 13547,
            "missing_at_eof": 0,
            "nested_control": 2,
            "other_linear_or_unsupported": 6950,
        })
        self.assertEqual(counts["out_of_scope_delayed_controls"], 9156)
        self.assertEqual(counts["rejected_control_delay_pairs"], 29655)
        self.assertEqual(counts["rejected_control_words_without_delay"], 0)
        self.assertEqual(counts["suppressed_body_like_delay_words"], 20772)
        self.assertEqual(
            counts["supported_controls_swallowed_as_delay"], 2
        )
        self.assertEqual(counts["other_singleton_words"], 46814)
        self.assertEqual(
            counts["admitted_words"] + counts["other_singleton_words"] +
            2 * counts["rejected_control_delay_pairs"],
            counts["total_words"],
        )
        self.assertEqual(
            counts["controlled_spans"] +
            counts["rejected_supported_controls"] +
            counts["supported_controls_swallowed_as_delay"],
            counts["raw_terminal_words"],
        )

    def test_rejected_control_owns_its_delay(self):
        module = load_script()
        decoder = module.MainDecoder(module.instruction_census.load_spec(SPEC))
        addiu_t0 = 0x24080001
        addiu_t1 = 0x24090001
        bltz_t0 = 0x05000001
        beq_zero = 0x10000001
        direct_j = 0x08000000
        words = [
            addiu_t0,
            bltz_t0,
            addiu_t1,
            addiu_t0,
            beq_zero,
            direct_j,
            addiu_t1,
        ]
        counts = module.scan_words(words, decoder)
        self.assertEqual(counts["linear_spans"], 3)
        self.assertEqual(counts["controlled_spans"], 0)
        self.assertEqual(counts["admitted_words"], 3)
        self.assertEqual(counts["out_of_scope_delayed_controls"], 1)
        self.assertEqual(counts["rejected_supported_controls"], 1)
        self.assertEqual(counts["rejected_control_delay_pairs"], 2)
        self.assertEqual(counts["suppressed_body_like_delay_words"], 1)
        self.assertEqual(
            counts["supported_controls_swallowed_as_delay"], 1
        )
        self.assertEqual(counts["other_singleton_words"], 0)
        self.assertEqual(
            counts["admitted_words"] + counts["other_singleton_words"] +
            2 * counts["rejected_control_delay_pairs"],
            len(words),
        )

    def test_delayed_control_at_eof_is_partitioned(self):
        module = load_script()
        decoder = module.MainDecoder(module.instruction_census.load_spec(SPEC))
        counts = module.scan_words([0x10000001], decoder)
        self.assertEqual(counts["total_words"], 1)
        self.assertEqual(counts["rejected_supported_controls"], 1)
        self.assertEqual(
            counts["rejected_supported_control_delays"]["missing_at_eof"], 1
        )
        self.assertEqual(counts["rejected_control_delay_pairs"], 0)
        self.assertEqual(counts["rejected_control_words_without_delay"], 1)
        self.assertEqual(counts["admitted_words"], 0)
        self.assertEqual(counts["other_singleton_words"], 0)

    def test_lui_is_an_admitted_safe_delay(self):
        module = load_script()
        decoder = module.MainDecoder(module.instruction_census.load_spec(SPEC))
        counts = module.scan_words([0x10400003, 0x3C070004], decoder)
        self.assertEqual(counts["controlled_spans"], 1)
        self.assertEqual(counts["admitted_control_words"], 1)
        self.assertEqual(counts["admitted_delay_words"], 1)
        self.assertEqual(counts["admitted_words"], 2)
        self.assertEqual(
            counts["rejected_supported_control_delays"]["lui"], 0
        )


if __name__ == "__main__":
    unittest.main()
