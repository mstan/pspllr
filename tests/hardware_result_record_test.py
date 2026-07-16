#!/usr/bin/env python3
"""Validate committed hardware records without requiring private raw captures."""

import json
import pathlib
import re
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
RECORD = (ROOT / "docs" / "hardware-results" /
          "HW-SETUP-001-20260716.json")
QUEUE = ROOT / "docs" / "HARDWARE_ORACLE.md"
SHA256 = re.compile(r"^[0-9a-f]{64}$")


class HardwareResultRecordTest(unittest.TestCase):
    def test_setup_transport_record_is_scoped_and_nonsecret(self) -> None:
        record = json.loads(RECORD.read_text(encoding="utf-8"))
        self.assertEqual(record["schema"],
                         "psprecomp.hardware-setup-result.v1")
        self.assertEqual(record["probe_id"], "HW-SETUP-001")
        self.assertEqual(record["review"]["review_status"],
                         "captured_unreviewed")
        self.assertEqual(record["scope"]["accepted"],
                         ["psplink-host-transport-readiness"])
        self.assertIn("semantic-probe-acceptance",
                      record["scope"]["excluded"])
        self.assertIsNone(record["device"]["exact_motherboard"])
        self.assertEqual(record["device"]["psp_version_raw"],
                         "0x06060010")
        self.assertEqual(record["tools"]["vendor_id"], "054c")
        self.assertEqual(record["tools"]["product_id"], "01c9")
        self.assertEqual(record["tools"]["driver_service"], "libusb0")
        self.assertEqual(record["payload"]["installed_files"], 11)
        self.assertTrue(record["payload"]["post_copy_hash_verified"])
        self.assertEqual(record["preservation"]["backup_failed_files"], 0)
        self.assertEqual(record["preservation"]["backup_mismatches"], 0)

        for key, value in record["tools"].items():
            if key.endswith("_sha256"):
                self.assertRegex(value, SHA256)
        for name, artifact in record["artifacts"].items():
            if isinstance(artifact, dict):
                self.assertRegex(artifact["sha256"], SHA256)
                artifact = artifact["path"]
            if name.endswith("_path") or name.endswith("_log_path"):
                self.assertFalse(pathlib.PurePath(artifact).is_absolute())

        serialized = json.dumps(record, sort_keys=True).lower()
        for forbidden in (
                '"serial"', '"mac_address"', '"account"', '"idstorage"',
                '"nand"', '"firmware_bytes"', '"game_content"'):
            self.assertNotIn(forbidden, serialized)

        queue = QUEUE.read_text(encoding="utf-8")
        self.assertIn("| `HW-SETUP-001` | H0 | CAPTURED_UNREVIEWED |",
                      queue)
        self.assertIn("hardware-results/HW-SETUP-001-20260716.json", queue)


if __name__ == "__main__":
    unittest.main()
