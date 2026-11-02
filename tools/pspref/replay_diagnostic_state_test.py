"""Prepared state-segment helper controls, reusing the existing boot fixture.

Baseline bytes and native results are explicit driver doubles, not a PSP
serializer/restore oracle. No application, game, firmware or state is launched.
"""
import json
import unittest
from unittest.mock import patch

import replay_diagnostic as replay
import replay_diagnostic_test as boot


class StateSegmentTest(unittest.TestCase):
    seal = boot.ReplayDiagnosticTest.seal
    prepare = boot.ReplayDiagnosticTest.prepare

    def setUp(self):
        boot.ReplayDiagnosticTest.setUp(self)
        self.baseline = self.capture / "baseline.ppst"
        self.baseline.write_bytes(b"explicit-unparsed-current-build-serializer-driver-fixture")
        self.manifest.update(origin="state", guest_us_end=5_033_333,
                             baseline=dict(path="baseline.ppst", **replay.fingerprint(self.baseline),
                                           guest_us=5_000_000, buttons=0x2010, analog=0x80808080))
        self.seal()

    def native_driver(self, prepared, origin):
        original = boot.ReplayDiagnosticTest.result_driver(self, prepared, guest_us=self.manifest["guest_us_end"])
        def driver(command, **kwargs):
            response = original(command, **kwargs)
            path = self.output / "native-result.json"
            result = json.loads(path.read_bytes())
            result["origin"] = origin
            path.write_text(json.dumps(result), encoding="utf-8")
            return response
        return driver

    def test_exact_state_copied_without_inventing_session_load_paths(self):
        original = self.baseline.read_bytes()
        prepared = self.prepare()
        session = json.loads((self.output / "session.json").read_bytes())
        self.assertEqual((self.output / "recording/baseline.ppst").read_bytes(), original)
        self.assertFalse({"state", "load_state", "diagnostic_state"} & session.keys())
        self.assertEqual(session["diagnostic_replay"], str(self.output / "recording"))
        self.assertEqual(self.baseline.read_bytes(), original)
        result = replay.run(prepared, self.native_driver(prepared, "state"))
        self.assertEqual((result["status"], result["origin"], result["candidate"]), ("verified", "state", False))

    def test_state_candidate_rejected_before_any_copy_or_output(self):
        with patch.object(replay, "copy_plain", side_effect=AssertionError("state candidate must not copy")):
            with self.assertRaisesRegex(ValueError, "candidate is boot-only"):
                self.prepare(candidate=True)
        self.assertFalse(self.output.exists())

    def test_missing_or_changed_baseline_is_rejected(self):
        original = self.baseline.read_bytes()
        self.baseline.unlink()
        with self.assertRaisesRegex(ValueError, "inventory"):
            self.prepare()
        self.baseline.write_bytes(b"x" * len(original))
        with self.assertRaisesRegex(ValueError, "input changed"):
            self.prepare()
        self.assertFalse(self.output.exists())

    def test_baseline_pin_and_held_input_metadata_cannot_be_forged(self):
        for key, value in [("path", "../owner.ppst"), ("sha256", "0" * 64), ("buttons", 2**32), ("analog", -1), ("guest_us", 6_000_000), ("guest_us", 5_033_333)]:
            with self.subTest(field=key):
                original = self.manifest["baseline"][key]
                self.manifest["baseline"][key] = value
                self.seal()
                with self.assertRaises(ValueError):
                    self.prepare()
                self.assertFalse(self.output.exists())
                self.manifest["baseline"][key] = original

    def test_another_executable_cannot_restore_current_build_state(self):
        self.exe.write_bytes(b"another-build")
        with patch.object(replay, "copy_plain", side_effect=AssertionError("incompatible state must not copy")):
            with self.assertRaisesRegex(ValueError, "Executable identity"):
                self.prepare()
        self.assertFalse(self.output.exists())

    def test_boot_native_disposition_cannot_verify_state_origin(self):
        prepared = self.prepare()
        result = replay.run(prepared, self.native_driver(prepared, "boot"))
        self.assertEqual(result["status"], "error")

    def test_late_state_segment_timeout_uses_elapsed_duration(self):
        self.manifest["baseline"]["guest_us"] = 3_600_000_000
        self.manifest["guest_us_end"] = 3_600_033_333
        self.seal()
        prepared = self.prepare()
        original = self.native_driver(prepared, "state")
        def driver(command, **kwargs):
            self.assertEqual(kwargs["timeout"], 120)
            return original(command, **kwargs)
        self.assertEqual(replay.run(prepared, driver)["status"], "verified")


if __name__ == "__main__":
    unittest.main()
