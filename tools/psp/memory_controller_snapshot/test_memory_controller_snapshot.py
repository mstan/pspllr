#!/usr/bin/env python3
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import generate_build_id as BUILD
import inspect_memory_controller_snapshot as INSPECT
import normalize_memory_controller_snapshot as NORMALIZE

MAGIC0 = 0x4D505350
MAGIC1 = 0x31303043
END_MAGIC = 0x3150434D


def pack_u32(value):
    return int(value & 0xFFFFFFFF).to_bytes(4, "little")


def pack_i32(value):
    return int(value).to_bytes(4, "little", signed=True)


def sha_field(text):
    return text.encode("ascii")


def make_record(values=None, addresses=None, completed=2, fatal=0, module_uid=0x04060001):
    values = values or [[0x1000 + row * 0x100 + col for col in range(BUILD.ADDRESS_COUNT)] for row in range(BUILD.SNAPSHOT_COUNT)]
    addresses = addresses or list(BUILD.MMIO_ADDRESSES)
    out = bytearray()
    out += pack_u32(MAGIC0)
    out += pack_u32(MAGIC1)
    out += pack_u32(1)
    out += pack_u32(BUILD.PAYLOAD_VERSION)
    out += sha_field("1" * 64)
    out += sha_field("2" * 64)
    out += sha_field("3" * 64)
    out += sha_field("4" * 64)
    out += sha_field(BUILD.address_digest())
    out += pack_i32(module_uid)
    out += pack_u32(BUILD.ADDRESS_COUNT)
    out += pack_u32(BUILD.SNAPSHOT_COUNT)
    out += pack_u32(BUILD.RECORD_SIZE_BYTES)
    out += pack_u32(completed)
    out += pack_u32(fatal)
    out += pack_u32(0)
    out += pack_u32(0)
    for snapshot_index in range(BUILD.SNAPSHOT_COUNT):
        out += pack_u32(snapshot_index)
        for entry_index, address in enumerate(addresses):
            out += pack_u32(address)
            out += pack_u32(values[snapshot_index][entry_index])
    out += pack_u32(BUILD.RECORD_SIZE_BYTES)
    out += pack_u32(END_MAGIC)
    return bytes(out)


class SnapshotNormalizerTests(unittest.TestCase):
    def test_valid_record_normalizes_two_snapshots(self):
        record = make_record()
        parsed = NORMALIZE.parse_record(record)
        self.assertEqual(parsed["probe_id"], BUILD.PROBE_ID)
        self.assertEqual(len(parsed["snapshots"]), 2)
        self.assertEqual(parsed["snapshots"][0]["entries"][0]["address"], "0xBC100040")
        self.assertEqual(parsed["snapshots"][1]["entries"][-1]["address"], "0xBC000048")
        self.assertEqual(len(parsed["snapshots"][0]["entries"]), 12)
        self.assertEqual(parsed["snapshots"][1]["entries"][2]["value"], "0x00001102")

    def test_rejects_wrong_record_size(self):
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "record size"):
            NORMALIZE.parse_record(make_record()[:-4])

    def test_rejects_wrong_address(self):
        addresses = list(BUILD.MMIO_ADDRESSES)
        addresses[3] ^= 4
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "address mismatch"):
            NORMALIZE.parse_record(make_record(addresses=addresses))

    def test_rejects_incomplete_or_fatal_record(self):
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "did not complete"):
            NORMALIZE.parse_record(make_record(completed=1))
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "fatal stage"):
            NORMALIZE.parse_record(make_record(fatal=2))

    def test_rejects_snapshot_index_mismatch(self):
        data = bytearray(make_record())
        second_snapshot_index_offset = NORMALIZE.HEADER_SIZE + NORMALIZE.SNAPSHOT_SIZE
        data[second_snapshot_index_offset:second_snapshot_index_offset + 4] = pack_u32(7)
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "snapshot index"):
            NORMALIZE.parse_record(bytes(data))

    def test_rejects_bad_address_digest(self):
        data = bytearray(make_record())
        digest_offset = 16 + 64 * 4
        data[digest_offset:digest_offset + 64] = sha_field("f" * 64)
        with self.assertRaisesRegex(NORMALIZE.NormalizeError, "address digest"):
            NORMALIZE.parse_record(bytes(data))

    def test_cli_writes_json(self):
        with tempfile.TemporaryDirectory() as tmp:
            raw = Path(tmp) / "snapshot.bin"
            out = Path(tmp) / "snapshot.json"
            raw.write_bytes(make_record())
            completed = subprocess.run(
                [sys.executable, str(Path(__file__).with_name("normalize_memory_controller_snapshot.py")), str(raw), "--output", str(out)],
                check=False,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            self.assertEqual(completed.returncode, 0, completed.stderr)
            self.assertIn('"0xBC000048"', out.read_text(encoding="utf-8"))


class StaticInspectorLeafTests(unittest.TestCase):
    def expect_leaf_rejected(self, index, replacement, message="exact word tuple"):
        words = list(INSPECT.EXPECTED_READ_LEAF_WORDS)
        words[index] = replacement
        with self.assertRaisesRegex(INSPECT.InspectionError, message):
            INSPECT.validate_read_leaf_words(tuple(words))

    def test_accepts_exact_read_leaf_tuple(self):
        INSPECT.validate_read_leaf_words(INSPECT.EXPECTED_READ_LEAF_WORDS)

    def test_rejects_address_producer_mutation(self):
        self.expect_leaf_rejected(1, 0x3C08BC11)

    def test_rejects_record_store_offset_mutation(self):
        self.expect_leaf_rejected(48, 0xAC8A0060)

    def test_rejects_inserted_branch_or_extra_instruction(self):
        words = list(INSPECT.EXPECTED_READ_LEAF_WORDS)
        words.insert(4, 0x10000001)
        with self.assertRaisesRegex(INSPECT.InspectionError, "exact word tuple"):
            INSPECT.validate_read_leaf_words(tuple(words))

    def test_rejects_mmio_store_mutation(self):
        self.expect_leaf_rejected(3, 0xAD090000)

    def test_rejects_wrong_late_mmio_offset(self):
        self.expect_leaf_rejected(47, 0x8D09004C)

    def test_rejects_wrong_late_record_value_store(self):
        self.expect_leaf_rejected(49, 0xAC890064)

    def test_rejects_unexpected_cop0(self):
        self.expect_leaf_rejected(22, 0x4008B000)

    def test_rejects_unexpected_cache_instruction(self):
        self.expect_leaf_rejected(22, 0xBD010000)


if __name__ == "__main__":
    unittest.main()
