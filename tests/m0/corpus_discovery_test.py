from __future__ import annotations

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


SCRIPT = Path(__file__).parents[2] / "tools" / "baremetal" / "corpus_manifest.py"


class CorpusDiscoveryTest(unittest.TestCase):
    def test_only_explicit_prx_expected_pairs_are_sorted(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "z").mkdir()
            (root / "a").mkdir()
            (root / "z" / "last.prx").write_bytes(b"last-prx")
            (root / "z" / "last.expected").write_bytes(b"last-output\n")
            (root / "a" / "first.prx").write_bytes(b"first-prx")
            (root / "a" / "first.expected").write_bytes(b"first-output\n")
            (root / "ignored.prx").write_bytes(b"missing oracle")
            (root / "orphan.expected").write_bytes(b"missing program")
            (root / "directory.prx").mkdir()
            (root / "directory.expected").write_bytes(b"not paired with a file")
            (root / "directory-oracle.prx").write_bytes(b"not paired with a file")
            (root / "directory-oracle.expected").mkdir()
            (root / "Makefile").write_text("all:\n\tfalse\n", encoding="utf-8")

            first = subprocess.run(
                [sys.executable, str(SCRIPT), str(root)],
                check=True,
                capture_output=True,
                text=True,
            ).stdout
            second = subprocess.run(
                [sys.executable, str(SCRIPT), str(root)],
                check=True,
                capture_output=True,
                text=True,
            ).stdout

            self.assertEqual(first, second)
            decoded = json.loads(first)
            self.assertEqual(decoded["schema"], "psprecomp.baremetal-corpus.v1")
            self.assertEqual(
                [item["prx"] for item in decoded["pairs"]],
                ["a/first.prx", "z/last.prx"],
            )
            self.assertEqual(decoded["pairs"][0]["expected_bytes"], 13)
            self.assertEqual(len(decoded["pairs"][0]["prx_sha256"]), 64)

    def test_symlink_candidates_are_ignored(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "program.bin").write_bytes(b"program")
            (root / "oracle.bin").write_bytes(b"oracle")
            try:
                (root / "linked-program.prx").symlink_to(root / "program.bin")
                (root / "linked-program.expected").write_bytes(b"oracle")
                (root / "linked-oracle.prx").write_bytes(b"program")
                (root / "linked-oracle.expected").symlink_to(root / "oracle.bin")
            except OSError as error:
                self.skipTest(f"symlink creation is unavailable: {error}")

            result = subprocess.run(
                [sys.executable, str(SCRIPT), str(root)],
                check=True,
                capture_output=True,
                text=True,
            )
            self.assertEqual(json.loads(result.stdout)["pairs"], [])

    def test_real_icache_pair_is_discoverable_when_refs_exist(self) -> None:
        root = Path(__file__).parents[3] / "refs" / "pspautotests" / "tests" / "cpu"
        if not root.is_dir():
            self.skipTest("workspace pspautotests reference corpus is absent")
        result = subprocess.run(
            [sys.executable, str(SCRIPT), str(root)],
            check=True,
            capture_output=True,
            text=True,
        )
        pairs = json.loads(result.stdout)["pairs"]
        by_prx = {item["prx"]: item for item in pairs}
        required = {
            "cpu_alu/cpu_alu.prx",
            "fpu/fpu.prx",
            "icache/icache.prx",
            "lsu/lsu.prx",
            "vfpu/vector.prx",
        }
        self.assertTrue(required.issubset(by_prx))
        fixture = by_prx["icache/icache.prx"]
        self.assertEqual(fixture["prx_bytes"], 111546)
        self.assertEqual(fixture["expected_bytes"], 3)


if __name__ == "__main__":
    unittest.main()
