from __future__ import annotations

import copy
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest


REPO_ROOT = Path(str(__file__).replace("\\", "/")).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "profile"))

import profile_tool as subject  # noqa: E402


class ProfileToolTests(unittest.TestCase):
    def setUp(self) -> None:
        self.manifest = {
            "files": [
                {"path": "KD/Alpha.prx", "sha256": "12" * 32, "size": 3},
                {"path": "vsh/resource.dat", "sha256": "ab" * 32, "size": 0},
            ],
            "schema": subject.FLASH_SCHEMA,
        }

    def test_inventory_preserves_case_and_hashes_bytes(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "KD").mkdir()
            payload = b"firmware-test-vector\x00"
            (root / "KD" / "MixedCase.prx").write_bytes(payload)
            manifest = subject.inventory_flash0(root)
        self.assertEqual(manifest["files"], [{
            "path": "KD/MixedCase.prx",
            "sha256": hashlib.sha256(payload).hexdigest(),
            "size": len(payload),
        }])

    def test_case_insensitive_collision_is_rejected(self) -> None:
        collision = copy.deepcopy(self.manifest)
        collision["files"] = [
            {"path": "KD/A.prx", "sha256": "00" * 32, "size": 0},
            {"path": "kd/a.prx", "sha256": "11" * 32, "size": 0},
        ]
        with self.assertRaisesRegex(subject.ProfileError, "collision"):
            subject.validate_manifest(collision)

        unicode_collision = copy.deepcopy(self.manifest)
        unicode_collision["files"] = [
            {"path": "SS", "sha256": "00" * 32, "size": 0},
            {"path": "ß", "sha256": "11" * 32, "size": 0},
        ]
        with self.assertRaisesRegex(subject.ProfileError, "collision"):
            subject.validate_manifest(unicode_collision)

    def test_unsorted_manifest_is_rejected(self) -> None:
        unsorted = copy.deepcopy(self.manifest)
        unsorted["files"].reverse()
        with self.assertRaisesRegex(subject.ProfileError, "strictly sorted"):
            subject.validate_manifest(unsorted)

    def test_traversal_absolute_backslash_and_drive_paths_are_rejected(self) -> None:
        for path in ("../escape", "/absolute", "KD\\file", "C:/drive", "a/./b", "a:stream"):
            with self.subTest(path=path), self.assertRaises(subject.ProfileError):
                subject.normalize_relative_path(path)

    def test_unknown_members_and_schemas_are_rejected(self) -> None:
        unknown_member = {**self.manifest, "extra": 1}
        with self.assertRaisesRegex(subject.ProfileError, "unknown"):
            subject.validate_manifest(unknown_member)
        unknown_schema = {**self.manifest, "schema": "psprecomp.flash0-manifest.v9"}
        with self.assertRaisesRegex(subject.ProfileError, "unknown manifest schema"):
            subject.validate_manifest(unknown_schema)

    def test_noncanonical_json_and_duplicate_keys_are_rejected(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "manifest.json"
            path.write_text(json.dumps(self.manifest, indent=2), encoding="utf-8")
            with self.assertRaisesRegex(subject.ProfileError, "not canonical"):
                subject.read_canonical_json(path)
            path.write_text('{"files":[],"schema":"x","schema":"y"}\n', encoding="utf-8")
            with self.assertRaisesRegex(subject.ProfileError, "duplicate"):
                subject.read_canonical_json(path)

    def test_manifest_digest_is_domain_separated(self) -> None:
        canonical = subject.canonical_bytes(self.manifest)
        raw_digest = hashlib.sha256(canonical).hexdigest()
        self.assertNotEqual(subject.manifest_digest(self.manifest), raw_digest)
        self.assertEqual(
            subject.manifest_digest(self.manifest),
            hashlib.sha256(subject.FLASH_DOMAIN + canonical).hexdigest(),
        )

    def test_profile_is_locked_and_idstorage_digest_is_verified(self) -> None:
        profile = subject.build_profile(self.manifest)
        self.assertEqual(profile["model_generation"], "01g")
        self.assertEqual(profile["firmware_version"], "6.61")
        self.assertEqual(profile["ram_size_bytes"], 32 * 1024 * 1024)
        self.assertEqual(profile["idstorage"]["kind"], "synthetic")
        self.assertGreater(len(profile["idstorage"]["leaf_ids"]), 20)
        self.assertEqual(subject.validate_profile(profile), profile)

        mutated = copy.deepcopy(profile)
        mutated["idstorage"]["sha256"] = "00" * 32
        with self.assertRaisesRegex(subject.ProfileError, "does not match"):
            subject.validate_profile(mutated)

    def test_profile_digest_changes_with_manifest_identity(self) -> None:
        first = subject.build_profile(self.manifest)
        changed_manifest = copy.deepcopy(self.manifest)
        changed_manifest["files"][0]["sha256"] = "34" * 32
        second = subject.build_profile(changed_manifest)
        self.assertNotEqual(
            subject.machine_profile_digest(first),
            subject.machine_profile_digest(second),
        )

    def test_committed_cpp_identity_is_exactly_generated_from_profile(self) -> None:
        profile_path = REPO_ROOT / "profiles" / "01g-661.json"
        header_path = REPO_ROOT / "profiles" / "01g-661.generated.hpp"
        profile = subject.read_canonical_json(profile_path)
        self.assertEqual(
            subject.machine_profile_digest(profile),
            "6455c6dac80a433559beb42b43ca85fddbcf243f12acbb9213980e62d6bd787d",
        )
        self.assertEqual(header_path.read_bytes(), subject.cpp_header_bytes(profile))

    def test_malformed_digest_and_wrong_locked_identity_are_rejected(self) -> None:
        profile = subject.build_profile(self.manifest)
        for digest in ("0" * 63, "0" * 63 + "G", "AB" * 32):
            invalid = copy.deepcopy(profile)
            invalid["flash0_manifest"]["sha256"] = digest
            with self.subTest(digest=digest), self.assertRaises(subject.ProfileError):
                subject.validate_profile(invalid)

        wrong_firmware = copy.deepcopy(profile)
        wrong_firmware["firmware_version"] = "6.60"
        with self.assertRaisesRegex(subject.ProfileError, "firmware_version"):
            subject.validate_profile(wrong_firmware)

        empty_flash = copy.deepcopy(profile)
        empty_flash["flash0_manifest"]["file_count"] = 0
        with self.assertRaisesRegex(subject.ProfileError, "file_count"):
            subject.validate_profile(empty_flash)

    def test_plain_integer_rules_reject_boolean_and_negative_size(self) -> None:
        for value in (True, -1):
            invalid = copy.deepcopy(self.manifest)
            invalid["files"][0]["size"] = value
            with self.subTest(value=value), self.assertRaises(subject.ProfileError):
                subject.validate_manifest(invalid)


if __name__ == "__main__":
    unittest.main()
