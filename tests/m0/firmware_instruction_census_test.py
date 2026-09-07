#!/usr/bin/env python3
"""Test the recursive executable-PT_LOAD instruction census."""

import json
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools" / "baremetal" / "firmware_instruction_census.py"
SPEC = ROOT / "recompiler" / "isa" / "allegrex_isa.py"
FIRMWARE = ROOT.parent / "dumps" / "firmware661" / "out" / "F0"


def elf(programs, machine=8):
    """Build an ELF from (type, flags, bytes, extra-memory-size) tuples."""
    header_size = 52
    program_size = 32
    payload_offset = 0x100
    data = bytearray(payload_offset)
    data[:16] = b"\x7fELF\x01\x01\x01" + bytes(9)
    struct.pack_into("<HHIIIIIHHHHHH", data, 16,
                     2, machine, 1, 0, header_size, 0, 0,
                     header_size, program_size, len(programs), 0, 0, 0)
    for index, (kind, flags, payload, memory_extra) in enumerate(programs):
        offset = payload_offset + sum(len(item[2]) for item in programs[:index])
        struct.pack_into("<IIIIIIII", data,
                         header_size + index * program_size,
                         kind, offset, 0x88000000 + offset, 0,
                         len(payload), len(payload) + memory_extra, flags, 4)
        data.extend(payload)
    return bytes(data)


def run_census(corpus, *extra):
    return subprocess.run(
        [sys.executable, str(SCRIPT), str(corpus), str(SPEC), *extra],
        text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        check=False)


class FirmwareInstructionCensusTest(unittest.TestCase):
    def test_recursive_executable_segments_and_stable_per_file_report(self):
        with tempfile.TemporaryDirectory() as temporary:
            corpus = pathlib.Path(temporary)
            (corpus / "z").mkdir()
            (corpus / "ignored.bin").write_bytes(b"not an ELF")
            (corpus / "z" / "later.prx").write_bytes(elf([
                (1, 0, struct.pack("<I", 0xFFFFFFFF), 0),
                (4, 1, struct.pack("<I", 0xFFFFFFFF), 0),
                (1, 1, struct.pack("<II", 0x24020001, 0xFFFFFFFF), 8),
            ]))
            (corpus / "first.elf").write_bytes(elf([
                (1, 1, struct.pack("<II", 0x00000000, 0x03E00008), 0),
            ]))

            result = run_census(corpus, "--per-file")
            self.assertEqual(result.returncode, 0, result.stderr)
            report = json.loads(result.stdout)
            self.assertEqual(report["schema"],
                             "psprecomp.firmware-instruction-census.v1")
            self.assertEqual(report["profile"], "main")
            self.assertEqual(report["elf_files"], 2)
            self.assertEqual(report["executable_files"], 2)
            self.assertEqual(report["executable_segments"], 2)
            self.assertEqual(report["total_words"], 4)
            self.assertEqual(report["readiness"], {
                "executable": 3,
                "metadata_only": 0,
                "recognized_unimplemented": 0,
                "unknown": 1,
            })
            self.assertEqual(report["mnemonics"], {
                "addiu": 1, "jr": 1, "sll": 1,
            })
            self.assertEqual([item["path"] for item in report["files"]],
                             ["first.elf", "z/later.prx"])
            self.assertNotIn("ffffffff", result.stdout.lower())
            self.assertNotIn(str(corpus), result.stdout)

            repeated = run_census(corpus, "--per-file")
            self.assertEqual(repeated.stdout, result.stdout)

    def test_rejects_malformed_elf_candidate_without_raw_bytes(self):
        with tempfile.TemporaryDirectory() as temporary:
            corpus = pathlib.Path(temporary)
            (corpus / "bad.prx").write_bytes(elf([
                (1, 1, b"\x0c\x00\x00", 0),
            ]))
            result = run_census(corpus)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("not word-aligned", result.stderr)
            self.assertIn("bad.prx", result.stderr)
            self.assertNotIn(str(corpus), result.stderr)
            self.assertNotIn("0c0000", result.stderr.lower())

    def test_rejects_non_mips_elf_candidate(self):
        with tempfile.TemporaryDirectory() as temporary:
            corpus = pathlib.Path(temporary)
            (corpus / "foreign.elf").write_bytes(elf([], machine=3))
            result = run_census(corpus)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("expected MIPS ELF", result.stderr)

    def test_rejects_corpus_without_elf_inputs(self):
        with tempfile.TemporaryDirectory() as temporary:
            corpus = pathlib.Path(temporary)
            (corpus / "data.bin").write_bytes(b"not an ELF")
            result = run_census(corpus)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("contains no ELF inputs", result.stderr)

    def test_rejects_elf_without_executable_load_segment(self):
        with tempfile.TemporaryDirectory() as temporary:
            corpus = pathlib.Path(temporary)
            (corpus / "data.elf").write_bytes(elf([
                (1, 6, struct.pack("<I", 0), 0),
            ]))
            result = run_census(corpus)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("no executable PT_LOAD", result.stderr)

    def test_rejects_casefold_path_collision(self):
        with tempfile.TemporaryDirectory() as temporary:
            corpus = pathlib.Path(temporary)
            payload = elf([(1, 5, struct.pack("<I", 0), 0)])
            (corpus / "ss.elf").write_bytes(payload)
            (corpus / "ß.elf").write_bytes(payload)
            result = run_census(corpus)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("collide after case folding", result.stderr)

    def test_rejects_invalid_load_alignment(self):
        with tempfile.TemporaryDirectory() as temporary:
            corpus = pathlib.Path(temporary)
            image = bytearray(elf([(1, 5, struct.pack("<I", 0), 0)]))
            struct.pack_into("<I", image, 52 + 28, 3)
            (corpus / "bad-align.elf").write_bytes(image)
            result = run_census(corpus)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("not a power of two", result.stderr)

    def test_validates_non_executable_load_segments(self):
        with tempfile.TemporaryDirectory() as temporary:
            corpus = pathlib.Path(temporary)
            (corpus / "bad-data.elf").write_bytes(elf([
                (1, 0, struct.pack("<I", 0), -1),
            ]))
            result = run_census(corpus)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("filesz exceeds memsz", result.stderr)

    def test_locked_661_flash0_totals(self):
        if not FIRMWARE.is_dir():
            self.skipTest("locked decrypted 6.61 Flash0 corpus is absent")
        result = run_census(FIRMWARE)
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        # These totals intentionally cover executable PT_LOAD file bytes only;
        # no firmware-derived bytes or report artifact is stored in the tree.
        self.assertEqual(report["elf_files"], 288)
        self.assertEqual(report["executable_files"], 288)
        self.assertEqual(report["executable_segments"], 288)
        self.assertEqual(report["total_words"], 8275776)
        self.assertEqual(report["readiness"], {
            "executable": 7000924,
            "metadata_only": 0,
            "recognized_unimplemented": 116246,
            "unknown": 1158606,
        })
        self.assertEqual(
            {name: report["mnemonics"][name]
             for name in ("add", "addi", "sub")},
            {"add": 2843, "addi": 94335, "sub": 1369})
        self.assertEqual(report["mnemonics"]["sync"], 1027)
        # Data25 writes advertise opt-in Main initialization support; the
        # inventory does not qualify arbitrary exception-time writes.
        self.assertEqual(report["mnemonics"]["mtc0_ebase"], 12)
        # 157 exact Status-transfer encodings now advertise bounded interpreter
        # support. This metadata count does not qualify every dynamic context.
        self.assertEqual(report["mnemonics"]["mtc0_status"], 157)
        self.assertEqual(report["mnemonics"]["mfc0_config"], 53)
        # Exact no-select register-24 words; runtime still requires a seed.
        self.assertEqual(report["mnemonics"]["mfc0_register24"], 41)
        # Exact Count reads now advertise bounded interpreter support, while
        # compiled C emission remains unsupported.
        self.assertEqual(report["mnemonics"]["mfc0_count"], 11)
        # Exact Main-only zero TagLo/TagHi writes; reads remain unadmitted.
        self.assertEqual(report["mnemonics"]["mtc0_tag_lo"], 7)
        self.assertEqual(report["mnemonics"]["mtc0_tag_hi"], 7)
        self.assertEqual(
            {name: report["mnemonics"][name]
            for name in ("cfc0", "ctc0", "mfic", "mtic", "eret")},
            {"cfc0": 298, "ctc0": 115, "mfic": 44, "mtic": 174,
             "eret": 24})
        self.assertEqual(
            {name: report["mnemonics"][name]
             for name in ("mfvc", "mtvc", "vadd", "vmul", "vcmp",
                          "viim", "vfim", "vmmul", "vrot")},
            {"mfvc": 2, "mtvc": 2, "vadd": 4976, "vmul": 5792,
             "vcmp": 6599, "viim": 3004, "vfim": 3140,
             "vmmul": 9983, "vrot": 323})
        self.assertEqual(
            sum(report["mnemonics"].get("vcst_%02u" % selector, 0)
                for selector in range(1, 20)),
            28)
        scalar_cop1 = {
            "adds": 6090, "subs": 3045, "muls": 7807, "divs": 1260,
            "sqrts": 20, "abss": 15, "negs": 499,
            "truncws": 1728, "ceilws": 3, "floorws": 10, "cvtws": 0,
            "cfs": 0, "cuns": 0, "ceqs": 629, "cueqs": 0,
            "colts": 0, "cults": 2, "coles": 0, "cules": 0,
            "csfs": 0, "cngles": 0, "cseqs": 0, "cngls": 1,
            "clts": 1618, "cnges": 0, "cles": 561, "cngts": 0,
            "cvtsw": 3621,
        }
        self.assertEqual(
            {name: report["mnemonics"].get(name, 0)
             for name in scalar_cop1},
            scalar_cop1)
        self.assertEqual(sum(scalar_cop1.values()), 26909)


if __name__ == "__main__":
    unittest.main()
