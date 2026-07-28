#!/usr/bin/env python3
"""Host-only rejection probes for the preservation-safe metadata handshake."""

import importlib.util
import pathlib
import subprocess
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
PROBE = ROOT / "tools" / "psp" / "metadata_handshake"
SPEC = importlib.util.spec_from_file_location(
    "normalize_metadata_handshake",
    PROBE / "normalize_metadata_handshake.py",
)
assert SPEC is not None and SPEC.loader is not None
NORMALIZER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(NORMALIZER)
INSPECT_SPEC = importlib.util.spec_from_file_location(
    "inspect_metadata_handshake",
    PROBE / "inspect_metadata_handshake.py",
)
assert INSPECT_SPEC is not None and INSPECT_SPEC.loader is not None
INSPECTOR = importlib.util.module_from_spec(INSPECT_SPEC)
sys.modules[INSPECT_SPEC.name] = INSPECTOR
INSPECT_SPEC.loader.exec_module(INSPECTOR)

SHA = "0123456789abcdef" * 4
RECORD = NORMALIZER.RECORD.pack(
    NORMALIZER.MAGIC,
    1,
    3,
    0,
    0x06060010,
    SHA.encode("ascii"),
    NORMALIZER.RECORD.size,
    NORMALIZER.END_MAGIC,
)


class MetadataHandshakeTest(unittest.TestCase):
    def test_normalizes_exact_host0_record(self) -> None:
        record = NORMALIZER.normalize(
            RECORD,
            expect_model=0,
            expect_devkit="0x06060010",
            expect_source_sha256=SHA,
        )
        self.assertEqual(record["probe_id"], "HW-SETUP-001")
        self.assertEqual(record["device"]["model"], 0)
        self.assertEqual(record["capture"]["review_status"],
                         "captured_unreviewed")

    def test_rejects_truncated_or_malformed_records(self) -> None:
        for capture in (
            RECORD + RECORD,
            RECORD[:-1],
            b"X" + RECORD[1:],
            RECORD[:8] + (2).to_bytes(4, "little") + RECORD[12:],
            RECORD[:-4] + (0).to_bytes(4, "little"),
        ):
            with self.subTest(capture=capture):
                with self.assertRaises(NORMALIZER.MetadataError):
                    NORMALIZER.normalize(capture)

    def test_rejects_expectation_mismatches(self) -> None:
        cases = (
            {"expect_model": 1},
            {"expect_devkit": "0x06610010"},
            {"expect_source_sha256": "f" * 64},
        )
        for kwargs in cases:
            with self.subTest(kwargs=kwargs):
                with self.assertRaises(NORMALIZER.MetadataError):
                    NORMALIZER.normalize(RECORD, **kwargs)

    def test_cli_refuses_to_overwrite_evidence_output(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            capture = root / "capture.log"
            output = root / "normalized.json"
            capture.write_bytes(RECORD)
            output.write_text("preserve-me\n", encoding="utf-8")

            result = subprocess.run(
                [
                    sys.executable,
                    str(PROBE / "normalize_metadata_handshake.py"),
                    str(capture),
                    "--output",
                    str(output),
                ],
                text=True,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                check=False,
            )

            self.assertEqual(result.returncode, 2)
            self.assertIn("metadata normalization failed", result.stderr)
            self.assertEqual(output.read_text(encoding="utf-8"),
                             "preserve-me\n")

    def test_psp_source_has_narrow_user_mode_surface(self) -> None:
        main = (PROBE / "main.c").read_text(encoding="utf-8")
        stub = (PROBE / "kubridge.S").read_text(encoding="utf-8")
        combined = (main + "\n" + stub).lower()

        self.assertIn("psp_module_user", combined)
        self.assertNotIn("psp_module_kernel", combined)
        self.assertIn("0x24331850", combined)
        self.assertEqual(combined.count("host0:"), 1)
        for forbidden in (
            "flash0:", "flash1:", "ms0:", "ef0:",
            "idstorage", "scepower", "scewlan", "scectrl",
            "scekernelcpu", "interrupt", "cache", "serial", "battery",
        ):
            self.assertNotIn(forbidden, combined)

        calls = {
            "kuKernelGetModel",
            "sceKernelDevkitVersion",
            "sceIoOpen",
            "sceIoWrite",
            "sceIoClose",
        }
        for call in calls:
            self.assertIn(call, main)

    def test_post_link_import_allow_list_is_exact(self) -> None:
        allowed = tuple(
            INSPECTOR.Import(
                library,
                nids,
                tuple(0x1000 + index * 8 for index in range(len(nids))),
            )
            for library, nids in INSPECTOR.EXPECTED_IMPORTS.items()
        )
        INSPECTOR.validate_imports(allowed)

        with self.assertRaises(INSPECTOR.InspectionError):
            INSPECTOR.validate_imports(allowed + (
                INSPECTOR.Import("IoFileMgrForUser", (0x109F50BC,), (0x2000,)),
            ))
        with self.assertRaises(INSPECTOR.InspectionError):
            INSPECTOR.validate_imports(tuple(reversed(allowed[:-1])))

    def test_bare_lifecycle_rejects_crt_sections(self) -> None:
        image = INSPECTOR.ElfImage(
            0,
            {
                ".text": INSPECTOR.Section(".text", 0, b"\x00\x00\x00\x00"),
                ".rodata.sceResident": INSPECTOR.Section(
                    ".rodata.sceResident", 0x1000, b"\0syslib\0"
                ),
                ".lib.ent": INSPECTOR.Section(
                    ".lib.ent", 0x1100, b"\0" * 16
                ),
            },
        )
        INSPECTOR.validate_bare_module_lifecycle(image)

        bad_image = INSPECTOR.ElfImage(
            0,
            {
                **image.sections,
                ".init": INSPECTOR.Section(
                    ".init", 0x2000, b"\x00\x00\x00\x00"
                ),
            },
        )
        with self.assertRaises(INSPECTOR.InspectionError):
            INSPECTOR.validate_bare_module_lifecycle(bad_image)


if __name__ == "__main__":
    unittest.main()
