#!/usr/bin/env python3
"""Validate committed hardware records without requiring private raw captures."""

import hashlib
import json
import pathlib
import re
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
TRANSPORT_RECORD = (ROOT / "docs" / "hardware-results" /
                    "HW-SETUP-001-20260716.json")
METADATA_RECORD = (ROOT / "docs" / "hardware-results" /
                   "HW-SETUP-002-20260728.json")
DIV_EDGE_RECORD = (ROOT / "docs" / "hardware-results" /
                   "HW-CPU-001-DIV-20260728.json")
LLSC_LOCAL_RECORD = (ROOT / "docs" / "hardware-results" /
                     "HW-CPU-002-LLSC-001-20260728.json")
LLSC_XTHREAD_RECORD = (ROOT / "docs" / "hardware-results" /
                       "HW-CPU-002-LLSC-002-20260728.json")
TRACE_PROFILE = (ROOT / "docs" / "hardware-results" /
                 "PSP-1000-660ME-20260728.profile.json")
QUEUE = ROOT / "docs" / "HARDWARE_ORACLE.md"
SHA256 = re.compile(r"^[0-9a-f]{64}$")


class HardwareResultRecordTest(unittest.TestCase):
    def test_setup_transport_record_is_scoped_and_nonsecret(self) -> None:
        record = json.loads(TRANSPORT_RECORD.read_text(encoding="utf-8"))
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
        self.assertIn("| `HW-SETUP-001` | H0 | SUPERSEDED |",
                      queue)
        self.assertIn("hardware-results/HW-SETUP-001-20260716.json", queue)

    def test_metadata_acceptance_is_bounded_and_hash_pinned(self) -> None:
        record = json.loads(METADATA_RECORD.read_text(encoding="utf-8"))
        self.assertEqual(record["schema"],
                         "psprecomp.hardware-metadata-acceptance.v1")
        self.assertEqual(record["probe_id"], "HW-SETUP-002")
        self.assertEqual(record["review"]["review_status"],
                         "reviewed_bounded_acceptance")
        self.assertEqual(record["accepted"]["model_code"], 0)
        self.assertEqual(record["accepted"]["model_family"],
                         "PSP-1000 family")
        self.assertEqual(record["accepted"]["devkit_version_raw"],
                         "0x06060010")
        self.assertEqual(record["accepted"]["payload_version"], 3)
        self.assertEqual(record["artifacts"]["raw_record"]["size"], 96)
        self.assertEqual(
            record["accepted"]["prx_sha256"],
            record["artifacts"]["served_prx"]["sha256"],
        )
        self.assertIsNone(record["unresolved"]["exact_motherboard"])
        self.assertIn("semantic-hardware-behavior",
                      record["scope"]["excluded"])

        for artifact in record["artifacts"].values():
            self.assertFalse(pathlib.PurePath(artifact["path"]).is_absolute())
            self.assertRegex(artifact["sha256"], SHA256)
            self.assertGreater(artifact["size"], 0)

        serialized = json.dumps(record, sort_keys=True).lower()
        self.assertNotIn("01g", serialized)
        for forbidden in (
                '"serial"', '"mac_address"', '"account"', '"idstorage"',
                '"nand"', '"firmware_bytes"', '"game_content"'):
            self.assertNotIn(forbidden, serialized)

    def test_trace_profile_digest_is_exact_and_narrow(self) -> None:
        profile_bytes = TRACE_PROFILE.read_bytes()
        profile = json.loads(profile_bytes.decode("utf-8"))
        acceptance = json.loads(METADATA_RECORD.read_text(encoding="utf-8"))
        profile_artifact = acceptance["artifacts"]["trace_profile"]

        self.assertEqual(profile["schema"],
                         "psprecomp.hardware-trace-profile.v1")
        self.assertEqual(profile["cpu"]["core"], "Main (MXC0)")
        self.assertEqual(profile["cpu"]["prid_register"], 15)
        self.assertEqual(profile["cpu"]["config_register"], 16)
        self.assertIn("not cold reset",
                      profile["cpu"]["capture_context"])
        self.assertIsNone(profile["device"]["exact_motherboard"])
        self.assertIn("exact-motherboard", profile["scope"]["excluded"])
        self.assertEqual(profile_artifact["size"], len(profile_bytes))
        self.assertEqual(
            profile_artifact["sha256"],
            hashlib.sha256(profile_bytes).hexdigest(),
        )
        self.assertEqual(
            profile["evidence"]["metadata_prx"]["sha256"],
            acceptance["accepted"]["prx_sha256"],
        )
        self.assertEqual(
            profile["evidence"]["metadata_prx"]["sha256"],
            acceptance["artifacts"]["served_prx"]["sha256"],
        )
        self.assertEqual(
            profile["evidence"]["metadata_record"]["sha256"],
            acceptance["artifacts"]["raw_record"]["sha256"],
        )
        self.assertEqual(
            profile["evidence"]["metadata_manifest"]["sha256"],
            acceptance["artifacts"]["manifest"]["sha256"],
        )
        self.assertEqual(
            profile["evidence"]["metadata_static_inspection"]["sha256"],
            acceptance["artifacts"]["static_inspection"]["sha256"],
        )
        self.assertEqual(
            profile["evidence"]["metadata_source_bundle_sha256"],
            acceptance["accepted"]["source_bundle_sha256"],
        )

        source = profile["evidence"]["system_software_source"]
        source_path = ROOT / pathlib.PurePosixPath(source["path"])
        self.assertEqual(
            source["sha256"],
            hashlib.sha256(source_path.read_bytes()).hexdigest(),
        )

        queue = QUEUE.read_text(encoding="utf-8")
        self.assertIn("| `HW-SETUP-001` | H0 | SUPERSEDED |", queue)
        self.assertIn("| `HW-SETUP-002` | H0 | RESOLVED |", queue)
        self.assertIn("| `HW-SETUP-003` | H0 | SPECIFIED |", queue)
        self.assertIn("superseded by `hw-setup-002` and `hw-setup-003`",
                      queue.lower())
        self.assertIn("hardware-results/HW-SETUP-002-20260728.json",
                      queue)

    def test_llsc_local_acceptance_is_clean_bounded_and_hash_pinned(
            self) -> None:
        record = json.loads(LLSC_LOCAL_RECORD.read_text(encoding="utf-8"))
        self.assertEqual(
            record["schema"],
            "psprecomp.hardware-llsc-local-acceptance.v1",
        )
        self.assertEqual(record["probe_id"], "HW-CPU-002-LLSC-001")
        self.assertEqual(record["review"]["review_status"],
                         "reviewed_bounded_acceptance")
        self.assertEqual(record["protocol"]["attempts"], 3)
        self.assertEqual(record["protocol"]["first_pass_clean_attempts"], 3)
        self.assertEqual(record["protocol"]["recovery_commands"], 0)
        self.assertTrue(record["protocol"]["postflight_module_absent"])
        self.assertTrue(record["protocol"]["postflight_psplink_responsive"])
        self.assertTrue(record["results"]["control_gate_passed"])
        self.assertTrue(record["results"]["semantic_claim_eligible"])
        self.assertTrue(record["results"]["all_cases_stable_without_voting"])

        expected_cases = {
            "baseline",
            "load_control",
            "same_store",
            "near_store_plus_4",
            "far_store_plus_4096",
        }
        self.assertEqual(
            {case["case"] for case in record["results"]["cases"]},
            expected_cases,
        )
        for case in record["results"]["cases"]:
            self.assertEqual(case["observations"], 96)
            self.assertEqual(case["observed_sc_result"], 1)
            self.assertEqual(case["anomaly_count"], 0)

        self.assertEqual([run["run_id"] for run in record["runs"]],
                         [1, 2, 3])
        self.assertEqual(len({run["module_uid"]
                              for run in record["runs"]}), 3)
        self.assertEqual(
            len({run["artifacts"]["raw_record"]["sha256"]
                 for run in record["runs"]}),
            3,
        )
        for run in record["runs"]:
            self.assertEqual(
                run["artifacts"]["served_prx"]["sha256"],
                record["identity"]["prx_sha256"],
            )
            for artifact in run["artifacts"].values():
                self.assertFalse(
                    pathlib.PurePath(artifact["path"]).is_absolute())
                self.assertRegex(artifact["sha256"], SHA256)
                self.assertGreater(artifact["size"], 0)

        for artifact in record["shared_artifacts"].values():
            self.assertFalse(pathlib.PurePath(artifact["path"]).is_absolute())
            self.assertRegex(artifact["sha256"], SHA256)
            self.assertGreater(artifact["size"], 0)
        self.assertEqual(
            record["shared_artifacts"]["trace_profile"]["sha256"],
            record["identity"]["trace_profile_sha256"],
        )
        self.assertIn(
            "same-agent-ordinary-store-does-not-unconditionally-clear-reservation",
            record["scope"]["accepted"],
        )
        for exclusion in (
                "scheduler-or-cross-thread-invalidation",
                "fault-or-exception-semantics",
                "cache-instructions-or-cache-apis",
                "global-ll-sc-runtime-promotion"):
            self.assertIn(exclusion, record["scope"]["excluded"])

        serialized = json.dumps(record, sort_keys=True).lower()
        for forbidden in (
                '"serial"', '"mac_address"', '"account"', '"idstorage"',
                '"nand"', '"firmware_bytes"', '"game_content"'):
            self.assertNotIn(forbidden, serialized)

        queue = QUEUE.read_text(encoding="utf-8")
        self.assertIn("| `HW-CPU-002-LLSC-001` | H0 | RESOLVED |",
                      queue)
        self.assertIn(
            "hardware-results/HW-CPU-002-LLSC-001-20260728.json",
            queue,
        )

    def test_div_edge_acceptance_is_clean_bounded_and_hash_pinned(
            self) -> None:
        record = json.loads(DIV_EDGE_RECORD.read_text(encoding="utf-8"))
        self.assertEqual(
            record["schema"],
            "psprecomp.hardware-div-edge-acceptance.v1",
        )
        self.assertEqual(record["probe_id"], "HW-CPU-001")
        self.assertEqual(record["review"]["review_status"],
                         "reviewed_bounded_acceptance")
        protocol = record["protocol"]
        self.assertEqual(protocol["attempts"], 3)
        self.assertEqual(protocol["first_pass_clean_module_attempts"], 3)
        self.assertEqual(protocol["psp_module_loads"], 3)
        self.assertEqual(protocol["psp_resets"], 0)
        self.assertEqual(protocol["psplink_relaunches"], 0)
        self.assertEqual(protocol["recovery_commands"], 0)
        self.assertEqual(protocol["case_count"], 20)
        self.assertEqual(protocol["trials_per_case_per_attempt"], 32)
        self.assertEqual(protocol["observations_per_case"], 96)
        self.assertTrue(protocol["postflight_module_absent"])
        self.assertTrue(protocol["postflight_psplink_responsive"])
        self.assertTrue(protocol["independent_renormalization_passed"])
        self.assertTrue(protocol["aggregate_reproduced_byte_for_byte"])

        notes = record["custody_notes"]
        self.assertEqual(len(notes), 1)
        self.assertEqual(
            notes[0]["classification"],
            "non_disqualifying_host_only_prelaunch",
        )
        self.assertEqual(notes[0]["run_id"], 2)
        self.assertTrue(notes[0]["preserved"])
        for artifact in notes[0]["artifacts"].values():
            self.assertFalse(
                pathlib.PurePath(artifact["path"]).is_absolute())
            self.assertRegex(artifact["sha256"], SHA256)
            self.assertGreater(artifact["size"], 0)

        rejected = record["custody_history"]
        self.assertEqual(len(rejected), 1)
        self.assertFalse(rejected[0]["accepted"])
        self.assertEqual(
            rejected[0]["classification"],
            "excluded_invalid_eabi_diagnostic",
        )
        self.assertEqual(rejected[0]["module_uid"], "0x04064A55")
        self.assertFalse(rejected[0]["control_gate_passed"])
        self.assertFalse(rejected[0]["capture_gate_passed"])
        self.assertEqual(rejected[0]["structural_anomaly_count"], 32)

        results = record["results"]
        self.assertTrue(results["capture_gate_passed"])
        self.assertTrue(results["control_gate_passed"])
        self.assertTrue(results["cross_run_agreement_gate_passed"])
        self.assertTrue(results["all_cases_stable_without_voting"])
        self.assertTrue(results["semantic_claim_eligible"])
        expected_outputs = {
            "hilo_seed_roundtrip": None,
            "signed_zero_divide_by_zero":
                ("0x00000000", "0xFFFFFFFF"),
            "signed_one_divide_by_zero":
                ("0x00000001", "0xFFFFFFFF"),
            "signed_1234_divide_by_zero":
                ("0x00001234", "0xFFFFFFFF"),
            "signed_negative_16_divide_by_zero":
                ("0xFFFFFFF0", "0x00000001"),
            "signed_min_divide_by_zero":
                ("0x80000000", "0x00000001"),
            "unsigned_zero_divide_by_zero":
                ("0x00000000", "0x0000FFFF"),
            "unsigned_one_divide_by_zero":
                ("0x00000001", "0x0000FFFF"),
            "unsigned_ffff_divide_by_zero":
                ("0x0000FFFF", "0x0000FFFF"),
            "unsigned_10000_divide_by_zero":
                ("0x00010000", "0xFFFFFFFF"),
            "unsigned_high_bit_divide_by_zero":
                ("0x80000000", "0xFFFFFFFF"),
            "unsigned_max_divide_by_zero":
                ("0xFFFFFFFF", "0xFFFFFFFF"),
            "signed_min_divide_negative_one":
                ("0x00000000", "0x80000000"),
            "signed_one_divide_negative_one":
                ("0x00000000", "0xFFFFFFFF"),
            "signed_normal_positive_positive":
                ("0x00000001", "0x00000021"),
            "signed_normal_positive_negative":
                ("0x00000001", "0xFFFFFFDF"),
            "signed_normal_negative_positive":
                ("0xFFFFFFFF", "0xFFFFFFDF"),
            "signed_normal_negative_negative":
                ("0xFFFFFFFF", "0x00000021"),
            "unsigned_normal": ("0x00000003", "0x0E1E1E1E"),
            "unsigned_promoted_runtime":
                ("0x80000000", "0x00000000"),
        }
        self.assertEqual(
            {case["case"] for case in results["cases"]},
            set(expected_outputs),
        )
        for case in results["cases"]:
            self.assertEqual(case["observations"], 96)
            self.assertEqual(case["anomaly_count"], 0)
            self.assertTrue(case["cross_run_agreement_by_seed"])
            expected = expected_outputs[case["case"]]
            if expected is None:
                self.assertIsNone(case["seed_independent_output"])
                self.assertEqual(case["output_relation"],
                                 {"hi": "seed_hi", "lo": "seed_lo"})
                self.assertEqual(case["distinct_output_count_by_seed"], 32)
            else:
                self.assertEqual(
                    case["seed_independent_output"],
                    {"hi": expected[0], "lo": expected[1]},
                )
                self.assertEqual(case["distinct_output_count_by_seed"], 1)

        self.assertEqual([run["run_id"] for run in record["runs"]],
                         [1, 2, 3])
        self.assertEqual(len({run["module_uid"]
                              for run in record["runs"]}), 3)
        for artifact_name in (
                "raw_record", "normalized_result", "launch_log",
                "cleanup_log"):
            self.assertEqual(
                len({run["artifacts"][artifact_name]["sha256"]
                     for run in record["runs"]}),
                3,
            )
        for run in record["runs"]:
            artifacts = run["artifacts"]
            self.assertEqual(
                artifacts["served_prx"]["sha256"],
                record["identity"]["prx_sha256"],
            )
            self.assertEqual(
                artifacts["preflight_module_list"]["sha256"],
                artifacts["postflight_module_list"]["sha256"],
            )
            self.assertEqual(
                artifacts["preflight_version"]["sha256"],
                artifacts["postflight_version"]["sha256"],
            )
            for artifact in artifacts.values():
                self.assertFalse(
                    pathlib.PurePath(artifact["path"]).is_absolute())
                self.assertRegex(artifact["sha256"], SHA256)
                self.assertGreater(artifact["size"], 0)

        for item in rejected:
            for artifact in item["artifacts"].values():
                self.assertFalse(
                    pathlib.PurePath(artifact["path"]).is_absolute())
                self.assertRegex(artifact["sha256"], SHA256)
                self.assertGreater(artifact["size"], 0)
        for artifact in record["shared_artifacts"].values():
            self.assertFalse(pathlib.PurePath(
                artifact["path"]).is_absolute())
            self.assertRegex(artifact["sha256"], SHA256)
            self.assertGreater(artifact["size"], 0)
        self.assertEqual(
            record["shared_artifacts"]["aggregate"]["sha256"],
            "af6f140e1dc8c1bca3fb38e2cdb639d3c1e9f84ad66b05aa5edfcd8aba5177d0",
        )
        self.assertEqual(
            record["shared_artifacts"]["trace_profile"]["sha256"],
            record["identity"]["trace_profile_sha256"],
        )
        for accepted in (
                "signed-divide-by-zero-listed-input-results",
                "unsigned-divide-by-zero-listed-input-results",
                "signed-minimum-divide-negative-one-result",
                "signed-one-divide-negative-one-result"):
            self.assertIn(accepted, record["scope"]["accepted"])
        for excluded in (
                "other-numerator-or-denominator-values",
                "interrupt-or-exception-interleaving",
                "hilo-interlock-or-cycle-timing",
                "media-engine-execution",
                "generic-mdu-runtime-promotion-beyond-reviewed-cases"):
            self.assertIn(excluded, record["scope"]["excluded"])

        serialized = json.dumps(record, sort_keys=True).lower()
        for forbidden in (
                '"serial"', '"mac_address"', '"account"', '"idstorage"',
                '"nand"', '"firmware_bytes"', '"game_content"'):
            self.assertNotIn(forbidden, serialized)

        queue = QUEUE.read_text(encoding="utf-8")
        self.assertIn("| `HW-CPU-001` | H0 | RESOLVED |", queue)
        self.assertIn(
            "hardware-results/HW-CPU-001-DIV-20260728.json",
            queue,
        )

    def test_llsc_cross_thread_acceptance_rejects_store_attribution(
            self) -> None:
        record = json.loads(LLSC_XTHREAD_RECORD.read_text(encoding="utf-8"))
        self.assertEqual(
            record["schema"],
            "psprecomp.hardware-llsc-cross-thread-acceptance.v1",
        )
        self.assertEqual(record["probe_id"], "HW-CPU-002-LLSC-002")
        self.assertEqual(record["review"]["review_status"],
                         "reviewed_bounded_acceptance")
        self.assertEqual(record["protocol"]["attempts"], 3)
        self.assertEqual(record["protocol"]["psp_module_loads"], 3)
        self.assertEqual(record["protocol"]["psp_resets"], 0)
        self.assertEqual(record["protocol"]["psplink_relaunches"], 0)
        self.assertTrue(record["protocol"]["postflight_module_absent"])
        self.assertTrue(record["protocol"]["postflight_psplink_responsive"])
        self.assertTrue(
            record["protocol"]["unpreserved_host_only_prelaunch_failures"])
        self.assertEqual(record["custody_notes"][0]["run_id"], 1)
        self.assertFalse(record["custody_notes"][0]["preserved"])

        results = record["results"]
        self.assertTrue(results["lifecycle_gate_passed"])
        self.assertTrue(results["all_cases_stable_without_voting"])
        self.assertTrue(results["sequence_observation_claim_eligible"])
        self.assertFalse(results["control_gate_passed"])
        self.assertFalse(results["semantic_claim_eligible"])
        self.assertFalse(results["worker_operation_attribution_eligible"])
        self.assertFalse(results["worker_store_claim_eligible"])

        expected = {
            "direct_baseline": (1, "eligible_direct_observation"),
            "syscall_only": (0, "eligible_exact_window_observation"),
            "handoff_control": (0, "eligible_exact_window_observation"),
            "worker_load_same_word": (
                0, "descriptive_only_after_failed_handoff_control"),
            "worker_same_store": (
                0, "descriptive_only_after_failed_handoff_control"),
            "worker_near_store_plus_4": (
                0, "descriptive_only_after_failed_handoff_control"),
            "worker_far_store_plus_4096": (
                0, "descriptive_only_after_failed_handoff_control"),
        }
        self.assertEqual(
            {case["case"] for case in results["cases"]},
            set(expected),
        )
        for case in results["cases"]:
            observed, role = expected[case["case"]]
            self.assertEqual(case["observations"], 96)
            self.assertEqual(case["observed_sc_result"], observed)
            self.assertEqual(case["anomaly_count"], 0)
            self.assertEqual(case["semantic_role"], role)

        self.assertEqual([run["run_id"] for run in record["runs"]],
                         [1, 2, 3])
        for identity in (
                "module_uid", "worker_thread_uid", "request_sema_uid",
                "done_sema_uid"):
            self.assertEqual(
                len({run[identity] for run in record["runs"]}),
                3,
            )
        self.assertEqual(
            len({run["artifacts"]["raw_record"]["sha256"]
                 for run in record["runs"]}),
            3,
        )
        for run in record["runs"]:
            self.assertEqual(
                run["artifacts"]["served_prx"]["sha256"],
                record["identity"]["prx_sha256"],
            )
            self.assertEqual(
                run["artifacts"]["preflight_module_list"]["sha256"],
                run["artifacts"]["postflight_module_list"]["sha256"],
            )
            self.assertEqual(
                run["artifacts"]["preflight_version"]["sha256"],
                run["artifacts"]["postflight_version"]["sha256"],
            )
            for artifact in run["artifacts"].values():
                self.assertFalse(
                    pathlib.PurePath(artifact["path"]).is_absolute())
                self.assertRegex(artifact["sha256"], SHA256)
                self.assertGreater(artifact["size"], 0)

        for artifact in record["shared_artifacts"].values():
            self.assertFalse(pathlib.PurePath(artifact["path"]).is_absolute())
            self.assertRegex(artifact["sha256"], SHA256)
            self.assertGreater(artifact["size"], 0)
        self.assertEqual(
            record["shared_artifacts"]["trace_profile"]["sha256"],
            record["identity"]["trace_profile_sha256"],
        )
        for exclusion in (
                "generic-context-switch-invalidation",
                "worker-load-or-store-causal-attribution",
                "reservation-granularity",
                "interrupt-semantics",
                "global-ll-sc-runtime-promotion"):
            self.assertIn(exclusion, record["scope"]["excluded"])

        serialized = json.dumps(record, sort_keys=True).lower()
        for forbidden in (
                '"serial"', '"mac_address"', '"account"', '"idstorage"',
                '"nand"', '"firmware_bytes"', '"game_content"'):
            self.assertNotIn(forbidden, serialized)

        queue = QUEUE.read_text(encoding="utf-8")
        self.assertIn("| `HW-CPU-002-LLSC-002` | H0 | RESOLVED |",
                      queue)
        self.assertIn(
            "hardware-results/HW-CPU-002-LLSC-002-20260728.json",
            queue,
        )


if __name__ == "__main__":
    unittest.main()
