#!/usr/bin/env python3
"""Host rejection probes for the bounded cross-thread PSP LL/SC payload."""

import importlib.util
import json
import pathlib
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
PROBE = ROOT / "tools" / "psp" / "llsc_cross_thread"


def load_module(name: str, path: pathlib.Path):
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


NORMALIZER = load_module("llsc_x_normalizer_tested",
                         PROBE / "normalize_llsc_probe.py")
AGGREGATOR = load_module("llsc_x_aggregator_tested",
                         PROBE / "aggregate_llsc_runs.py")
INSPECTOR = load_module("llsc_x_inspector_tested",
                        PROBE / "inspect_llsc_probe.py")
BUILD_ID = load_module("llsc_x_build_id_tested",
                       PROBE / "generate_build_id.py")
SOURCE_SHA = "1" * 64
SEQUENCE_SHA = "2" * 64
PROFILE_SHA = "3" * 64


def valid_record(run_id: int = 1) -> bytes:
    module_uid = 0x04064A00 + run_id
    parent_uid = 0x04100000 + run_id
    worker_uid = 0x04200000 + run_id
    data = bytearray(NORMALIZER.HEADER.pack(
        NORMALIZER.MAGIC, 1, 1, SOURCE_SHA.encode("ascii"),
        SEQUENCE_SHA.encode("ascii"), PROFILE_SHA.encode("ascii"),
        module_uid, NORMALIZER.CASE_COUNT, NORMALIZER.REPEAT_COUNT, 0,
    ))
    data.extend(NORMALIZER.LIFECYCLE.pack(
        parent_uid, worker_uid, 32, 31,
        0x04300000 + run_id, 0x04400000 + run_id, worker_uid,
        0, 0, 0, 0, 0, 0,
        NORMALIZER.STATUS_NOT_RUN, NORMALIZER.STATUS_NOT_RUN,
        0, 0, 0, 0, 224, 0,
    ))
    for case_index, case_name in enumerate(NORMALIZER.CASE_NAMES):
        for trial_index in range(NORMALIZER.REPEAT_COUNT):
            initial = NORMALIZER.trial_seed(
                0x11000000, case_index, trial_index)
            sc_value = NORMALIZER.trial_seed(
                0x22000000, case_index, trial_index)
            side_value = NORMALIZER.trial_seed(
                0x33000000, case_index, trial_index)
            worker_value = NORMALIZER.trial_seed(
                0x44000000, case_index, trial_index)
            success = case_index < 4
            target = sc_value if success else (
                worker_value if case_name == "worker_same_store"
                else initial)
            side = (worker_value if case_name in (
                "worker_near_store_plus_4",
                "worker_far_store_plus_4096") else side_value)
            operation = parent_uid if case_name == "syscall_only" else 0
            handoff = case_index >= 2
            generation = (
                NORMALIZER.expected_worker_generation(
                    case_index, trial_index) if handoff else 0)
            observation = 0
            if case_name == "worker_load_same_word":
                observation = initial
            elif case_name in (
                    "worker_same_store", "worker_near_store_plus_4",
                    "worker_far_store_plus_4096"):
                observation = worker_value
            data.extend(NORMALIZER.TRIAL.pack(
                initial, int(success), target, side, operation, 0, 0,
                generation, 0, 0, observation,
            ))
    data.extend(NORMALIZER.TAIL.pack(
        NORMALIZER.RECORD_SIZE, NORMALIZER.END_MAGIC))
    return bytes(data)


def normalized_run(run_id: int):
    uid = f"0x{0x04064A00 + run_id:08X}"
    launch = (
        "Load/Start host0:/psprecomp_llsc_xthread.prx "
        f"UID: {uid} Name: psprecomp_llsc_xthread\n"
    ).encode("ascii")
    cleanup = (
        f"Module Stop/Unload 0x00000000/{uid} Status 0x00000000\n"
    ).encode("ascii")
    return NORMALIZER.normalize(
        valid_record(run_id), run_id=run_id,
        launch_log=launch, cleanup_log=cleanup)


class LLSCCrossThreadProbeTest(unittest.TestCase):
    def test_record_layout_lifecycle_and_cases(self) -> None:
        capture = valid_record()
        self.assertEqual(len(capture), 10172)
        result = NORMALIZER.normalize(
            capture, expect_source_sha256=SOURCE_SHA,
            expect_sequence_sha256=SEQUENCE_SHA,
            expect_profile_sha256=PROFILE_SHA)
        self.assertTrue(result["lifecycle"]["lifecycle_gate_passed"])
        self.assertEqual(len(result["cases"]), 7)
        self.assertTrue(all(case["anomaly_count"] == 0
                            for case in result["cases"]))

    def test_rotated_worker_generations_are_exact(self) -> None:
        for trial in range(32):
            generations = [
                NORMALIZER.expected_worker_generation(case, trial)
                for case in range(2, 7)
            ]
            self.assertEqual(set(generations),
                             set(range(trial * 5 + 1, trial * 5 + 6)))
        result = NORMALIZER.normalize(valid_record())
        for case_index, case in enumerate(result["cases"][2:], start=2):
            for trial in case["trials"]:
                self.assertEqual(
                    trial["worker_generation"],
                    NORMALIZER.expected_worker_generation(
                        case_index, trial["index"]))

    def test_rejects_generation_and_cleanup_drift_as_anomalies(self) -> None:
        capture = bytearray(valid_record())
        first_handoff = (
            NORMALIZER.HEADER.size + NORMALIZER.LIFECYCLE.size +
            2 * 32 * NORMALIZER.TRIAL.size
        )
        generation_offset = first_handoff + 28
        capture[generation_offset:generation_offset + 4] = (99).to_bytes(
            4, "little")
        result = NORMALIZER.normalize(bytes(capture))
        self.assertIn("worker_generation",
                      result["cases"][2]["trials"][0]["anomalies"])

        capture = bytearray(valid_record())
        terminate_offset = NORMALIZER.HEADER.size + 13 * 4
        capture[terminate_offset:terminate_offset + 4] = (0).to_bytes(
            4, "little", signed=True)
        result = NORMALIZER.normalize(bytes(capture))
        self.assertFalse(result["lifecycle"]["cleanup_gate_passed"])

    def test_aggregate_requires_controls_and_distinct_resource_uids(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            paths = []
            for run_id in range(1, 4):
                path = root / f"run-{run_id}.json"
                path.write_text(json.dumps(normalized_run(run_id)),
                                encoding="utf-8")
                paths.append(path)
            result = AGGREGATOR.aggregate(paths)
            self.assertTrue(result["control_gate_passed"])
            self.assertTrue(result["worker_store_claim_eligible"])
            drift = json.loads(paths[2].read_text(encoding="utf-8"))
            drift["lifecycle"]["worker_thread_uid"] = (
                normalized_run(2)["lifecycle"]["worker_thread_uid"])
            paths[2].write_text(json.dumps(drift), encoding="utf-8")
            with self.assertRaises(AGGREGATOR.AggregateError):
                AGGREGATOR.aggregate(paths)

    def test_control_failure_blocks_worker_store_claim(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            paths = []
            root = pathlib.Path(temporary)
            for run_id in range(1, 4):
                run = normalized_run(run_id)
                control = run["cases"][2]
                for trial in control["trials"]:
                    trial["sc_result"] = 0
                    trial["target_after"] = trial["ll_value"]
                control["sc_success_count"] = 0
                control["sc_failure_count"] = 32
                control["stable_sc_result"] = 0
                path = root / f"run-{run_id}.json"
                path.write_text(json.dumps(run), encoding="utf-8")
                paths.append(path)
            result = AGGREGATOR.aggregate(paths)
            self.assertFalse(result["control_gate_passed"])
            self.assertFalse(result["worker_store_claim_eligible"])

    def test_source_is_bounded_and_preservation_first(self) -> None:
        main = (PROBE / "main.c").read_text(encoding="utf-8").lower()
        assembly = (PROBE / "llsc_sequences.S").read_text(
            encoding="utf-8").lower()
        readme = (PROBE / "README.md").read_text(
            encoding="utf-8").lower()
        combined = main + assembly
        self.assertEqual(combined.count("host0:"), 1)
        self.assertIn("psp_o_excl", combined)
        self.assertIn("parent_priority - 1", main)
        self.assertIn("scekernelterminatethread", main)
        self.assertIn("wait_timeout_us", main)
        self.assertIn("do not issue `modstun`", readme)
        for forbidden in (
                "psp_module_kernel", "scekernelexitgame", "flash0:",
                "flash1:", "ms0:", "ef0:", "mfc0", "mtc0"):
            self.assertNotIn(forbidden, combined)

    def test_import_allowlist_and_sequence_contract_are_exact(self) -> None:
        self.assertEqual(
            set(INSPECTOR.EXPECTED_IMPORTS),
            {"IoFileMgrForUser", "ModuleMgrForUser", "ThreadManForUser"})
        self.assertIn(0x616403BA,
                      INSPECTOR.EXPECTED_IMPORTS["ThreadManForUser"])
        self.assertIn("all-frames-before-ll", BUILD_ID.SEQUENCE_CONTRACT)
        self.assertIn("action4=lw+4096", BUILD_ID.SEQUENCE_CONTRACT)
        assembly = (PROBE / "llsc_sequences.S").read_text(encoding="utf-8")
        self.assertEqual(assembly.count("\n    ll      "), 3)
        self.assertEqual(assembly.count("\n    sc      "), 3)
        self.assertIn("lw      $t1, 4096($s1)", assembly)
        for name in (
                "worker_action_same_store",
                "worker_action_near_store",
                "worker_action_far_store"):
            words = BUILD_ID.WORKER_ACTION_WORDS[name]
            self.assertEqual(words[1], 0x00A01025)
            self.assertEqual(sum(word >> 26 == 0x23 for word in words), 0)

        original = BUILD_ID.WORKER_ACTION_WORDS["worker_action_far_store"]
        before = BUILD_ID.sequence_contract_sha256()
        try:
            BUILD_ID.WORKER_ACTION_WORDS["worker_action_far_store"] = (
                *original[:-1], original[-1] ^ 1)
            self.assertNotEqual(BUILD_ID.sequence_contract_sha256(), before)
        finally:
            BUILD_ID.WORKER_ACTION_WORDS["worker_action_far_store"] = original


if __name__ == "__main__":
    unittest.main()
