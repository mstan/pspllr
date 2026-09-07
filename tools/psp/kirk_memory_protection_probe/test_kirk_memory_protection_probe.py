#!/usr/bin/env python3
import subprocess
import re
import sys
import tempfile
import unittest
from pathlib import Path

import generate_build_id as BUILD
import inspect_kirk_memory_protection_probe as INSPECT
import normalize_kirk_memory_protection_probe as NORMALIZE

MAGIC0 = 0x4B505350
MAGIC1 = 0x31504D43
END_MAGIC = 0x31504D4B
SHA1 = bytes.fromhex(BUILD.PAYLOAD_SHA1)
INPUT = bytes([len(BUILD.PAYLOAD_BYTES), 0, 0, 0]) + BUILD.PAYLOAD_BYTES
INPUT_MIDDLE = INPUT + bytes([0x5A]) * (64 - len(INPUT))
OUTPUT_MIDDLE_BEFORE = bytes([0xA5]) * 64
OUTPUT_MIDDLE_AFTER = SHA1 + bytes([0xA5]) * (64 - len(SHA1))


def pack_u32(value): return int(value & 0xFFFFFFFF).to_bytes(4, "little")
def pack_i32(value): return int(value).to_bytes(4, "little", signed=True)
def sha_field(text): return text.encode("ascii")
def line(base): return bytes(((base + index) & 0xFF) for index in range(64))


def make_record(fatal=0, issued=1, result=0, input_nibble=0xC, output_nibble=0xC, output_middle_after=OUTPUT_MIDDLE_AFTER, addresses=None, input_middle_after=INPUT_MIDDLE, guard_mutation=None, input_cached=0x88300040, input_physical=0x08300040, output_cached=0x88300100, output_physical=0x08300100, input_slot=12, output_slot=12, protect_word1=0xCCCCCCCC, second_protect_word1=None):
    addresses = addresses or list(BUILD.REG_ADDRESSES)
    out = bytearray()
    out += pack_u32(MAGIC0) + pack_u32(MAGIC1) + pack_u32(1) + pack_u32(BUILD.PAYLOAD_VERSION)
    for ch in "123456": out += sha_field(BUILD.PAYLOAD_SHA256 if ch == "6" else ch * 64)
    out += pack_i32(0x04060001)
    out += pack_u32(BUILD.RECORD_SIZE_BYTES) + pack_u32(BUILD.SNAPSHOT_COUNT) + pack_u32(fatal) + pack_u32(issued)
    out += pack_i32(result)
    out += pack_u32(len(INPUT)) + pack_u32(len(BUILD.PAYLOAD_BYTES))
    out += pack_u32(input_cached) + pack_u32(input_physical) + pack_u32(output_cached) + pack_u32(output_physical)
    out += pack_u32(input_slot) + pack_u32(input_nibble) + pack_u32(output_slot) + pack_u32(output_nibble)
    for snapshot_index in range(BUILD.SNAPSHOT_COUNT):
        out += pack_u32(snapshot_index)
        for entry_index, address in enumerate(addresses):
            current_protect_word1 = protect_word1 if snapshot_index == 0 or second_protect_word1 is None else second_protect_word1
            value = current_protect_word1 if address == 0xBC000004 else (0xCCCCCCCC if address == 0xBC000000 else entry_index)
            out += pack_u32(address) + pack_u32(value)
    out += SHA1
    out += bytes([0xA5]) * 20
    out += output_middle_after[:20]
    out += INPUT_MIDDLE
    out += input_middle_after
    out += OUTPUT_MIDDLE_BEFORE
    out += output_middle_after
    guards = [line(0x31), line(0x31), line(0x71), line(0x71), line(0xB1), line(0xB1), line(0xD1), line(0xD1)]
    if guard_mutation is not None:
        index, replacement = guard_mutation
        guards[index] = replacement
    for guard in guards: out += guard
    out += pack_u32(BUILD.RECORD_SIZE_BYTES) + pack_u32(END_MAGIC)
    return bytes(out)


class KirkMemoryProtectionNormalizerTests(unittest.TestCase):
    def test_valid_record_qualifies_command_success(self):
        parsed = NORMALIZE.parse_record(make_record())
        self.assertTrue(parsed["command_succeeded"])
        self.assertEqual(parsed["input_protection_nibble"], "0x0000000C")
        self.assertEqual(parsed["output_protection_nibble"], "0x0000000C")
        self.assertEqual(parsed["output_after"], BUILD.PAYLOAD_SHA1)

    def test_c_expected_sha1_initializer_matches_generated_payload(self):
        main_c = Path(__file__).with_name("main.c").read_text(encoding="utf-8")
        match = re.search(r"expected_payload_sha1\[[^\]]+\]\s*=\s*\{(?P<body>.*?)\};", main_c, re.S)
        self.assertIsNotNone(match)
        values = bytes(int(token, 16) for token in re.findall(r"0x([0-9a-fA-F]{2})u", match.group("body")))
        self.assertEqual(values.hex(), BUILD.PAYLOAD_SHA1)

    def test_rejects_wrong_record_size_and_address(self):
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "record size"):
            NORMALIZE.parse_record(make_record()[:-4])
        addresses = list(BUILD.REG_ADDRESSES); addresses[1] ^= 4
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "address mismatch"):
            NORMALIZE.parse_record(make_record(addresses=addresses))

    def test_rejects_success_without_c_nibbles_or_sha1(self):
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "nibble|C-nibble"):
            NORMALIZE.parse_record(make_record(input_nibble=0xF))
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "nibble|C-nibble"):
            NORMALIZE.parse_record(make_record(output_nibble=0xF))
        bad = b"\0" * 20 + bytes([0xA5]) * 44
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "output middle"):
            NORMALIZE.parse_record(make_record(output_middle_after=bad))


    def test_rejects_derived_address_slot_and_protection_mutations(self):
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "physical mapping"):
            NORMALIZE.parse_record(make_record(input_cached=0x88300040, input_physical=0x08300080))
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "K0 cached"):
            NORMALIZE.parse_record(make_record(input_cached=0xA8300040))
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "64-byte aligned"):
            NORMALIZE.parse_record(make_record(input_cached=0x88300044, input_physical=0x08300044))
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "recorded protection slot"):
            NORMALIZE.parse_record(make_record(input_slot=11))
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "recorded protection nibble"):
            NORMALIZE.parse_record(make_record(input_nibble=0xF))
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "C-nibble"):
            NORMALIZE.parse_record(make_record(protect_word1=0xFFFFFFFF, input_nibble=0xF, output_nibble=0xF))

    def test_rejects_middle_or_guard_mutation(self):
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "input middle"):
            NORMALIZE.parse_record(make_record(input_middle_after=b"\0" * 64))
        bad_output = SHA1 + b"\0" * 44
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "output middle"):
            NORMALIZE.parse_record(make_record(output_middle_after=bad_output))
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "guard mismatch"):
            NORMALIZE.parse_record(make_record(guard_mutation=(1, b"\0" * 64)))

    def test_accepts_precondition_fatal_without_service(self):
        parsed = NORMALIZE.parse_record(make_record(fatal=1, issued=0, result=-1, protect_word1=0xFFFFFFFF, input_nibble=0xF, output_nibble=0xF, output_middle_after=OUTPUT_MIDDLE_BEFORE))
        self.assertFalse(parsed["command_succeeded"])
        self.assertEqual(parsed["fatal_stage"], 1)
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "fatal output middle"):
            NORMALIZE.parse_record(make_record(fatal=1, issued=0, result=-1, protect_word1=0xFFFFFFFF, input_nibble=0xF, output_nibble=0xF, output_middle_after=SHA1 + bytes([0]) * 44))

    def test_cli_writes_json(self):
        with tempfile.TemporaryDirectory() as tmp:
            raw = Path(tmp) / "record.bin"; out = Path(tmp) / "record.json"
            raw.write_bytes(make_record())
            completed = subprocess.run([sys.executable, str(Path(__file__).with_name("normalize_kirk_memory_protection_probe.py")), str(raw), "--output", str(out)], check=False, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertIn('"command_succeeded": true', out.read_text(encoding="utf-8"))


class KirkMemoryProtectionInspectorTests(unittest.TestCase):
    def test_no_mmio_store_rejects_synthetic_store(self):
        class Section:
            def __init__(self):
                self.address = 0x1000
                self.data = b"".join(word.to_bytes(4, "little") for word in (0x3C01BC00, 0xAC220000))
        class Image: sections = {".text": Section()}
        with self.assertRaisesRegex(INSPECT.InspectionError, "raw MMIO store"):
            INSPECT.validate_no_raw_mmio_writes(Image())

    def test_no_mmio_store_accepts_snapshot_load(self):
        class Section:
            def __init__(self):
                self.address = 0x1000
                self.data = b"".join(word.to_bytes(4, "little") for word in (0x3C08BC00, 0x8D090000))
        class Image: sections = {".text": Section()}
        result = INSPECT.validate_no_raw_mmio_writes(Image())
        self.assertEqual(result["raw_mmio_store_count"], 0)


if __name__ == "__main__":
    unittest.main()
