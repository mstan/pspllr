#!/usr/bin/env python3
"""Host-only rejection probes for the bounded local PSP LL/SC payload."""

import importlib.util
import json
import pathlib
import subprocess
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
PROBE = ROOT / "tools" / "psp" / "llsc_local"
QUEUE = ROOT / "docs" / "HARDWARE_ORACLE.md"


def load_module(name: str, path: pathlib.Path):
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


NORMALIZER = load_module(
    "normalize_llsc_probe_tested",
    PROBE / "normalize_llsc_probe.py",
)
BUILD_ID = load_module(
    "generate_llsc_build_id_tested",
    PROBE / "generate_build_id.py",
)
INSPECTOR = load_module(
    "inspect_llsc_probe_tested",
    PROBE / "inspect_llsc_probe.py",
)
AGGREGATOR = load_module(
    "aggregate_llsc_runs_tested",
    PROBE / "aggregate_llsc_runs.py",
)

SOURCE_SHA = "1" * 64
SEQUENCE_SHA = "2" * 64
PROFILE_SHA = "3" * 64


def valid_record(module_uid: int = 0x04064A01) -> bytes:
    data = bytearray(NORMALIZER.HEADER.pack(
        NORMALIZER.MAGIC,
        1,
        1,
        SOURCE_SHA.encode("ascii"),
        SEQUENCE_SHA.encode("ascii"),
        PROFILE_SHA.encode("ascii"),
        module_uid,
        NORMALIZER.CASE_COUNT,
        NORMALIZER.REPEAT_COUNT,
        0,
    ))
    for case_index, case_name in enumerate(NORMALIZER.CASE_NAMES):
        for trial_index in range(NORMALIZER.REPEAT_COUNT):
            initial = NORMALIZER.trial_seed(
                0x11000000, case_index, trial_index
            )
            sc_value = NORMALIZER.trial_seed(
                0x22000000, case_index, trial_index
            )
            side_value = NORMALIZER.trial_seed(
                0x33000000, case_index, trial_index
            )
            success = 1 if case_name in ("baseline", "load_control") else 0
            if success:
                target_after = sc_value
            elif case_name == "same_store":
                target_after = side_value
            else:
                target_after = initial
            data.extend(NORMALIZER.TRIAL.pack(
                initial, success, target_after, side_value
            ))
    data.extend(NORMALIZER.TAIL.pack(
        NORMALIZER.RECORD_SIZE, NORMALIZER.END_MAGIC
    ))
    return bytes(data)


def normalized_run(run_id: int, capture: bytes = None):
    if capture is None:
        capture = valid_record(0x04064A00 + run_id)
    uid = f"0x04064A{run_id:02X}"
    launch_log = (
        "Load/Start host0:/psprecomp_llsc_local.prx "
        f"UID: {uid} Name: psprecomp_llsc_local\n"
    ).encode("ascii")
    cleanup_log = (
        f"Module Stop/Unload 0x00000000/{uid} Status 0x00000000\n"
    ).encode("ascii")
    return NORMALIZER.normalize(
        capture,
        run_id=run_id,
        launch_log=launch_log,
        cleanup_log=cleanup_log,
    )


class LLSCLocalProbeTest(unittest.TestCase):
    def test_normalizes_exact_record_and_expected_hashes(self) -> None:
        capture = valid_record()
        self.assertEqual(len(capture), 2792)
        result = NORMALIZER.normalize(
            capture,
            expect_source_sha256=SOURCE_SHA,
            expect_sequence_sha256=SEQUENCE_SHA,
            expect_profile_sha256=PROFILE_SHA,
        )
        self.assertEqual(result["probe_id"], "HW-CPU-002-LLSC-001")
        self.assertEqual(len(result["cases"]), 5)
        self.assertEqual(result["cases"][0]["stable_sc_result"], 1)
        self.assertEqual(result["cases"][2]["stable_sc_result"], 0)
        self.assertTrue(all(
            case["anomaly_count"] == 0 for case in result["cases"]
        ))

    def test_rejects_malformed_structure_and_expectation_drift(self) -> None:
        capture = valid_record()
        malformed = (
            capture[:-1],
            capture + b"\0",
            b"X" + capture[1:],
            capture[:-4] + b"\0\0\0\0",
        )
        for item in malformed:
            with self.subTest(length=len(item)):
                with self.assertRaises(NORMALIZER.LLSCError):
                    NORMALIZER.normalize(item)
        for kwargs in (
                {"expect_source_sha256": "f" * 64},
                {"expect_sequence_sha256": "f" * 64},
                {"expect_profile_sha256": "f" * 64},
        ):
            with self.subTest(kwargs=kwargs):
                with self.assertRaises(NORMALIZER.LLSCError):
                    NORMALIZER.normalize(capture, **kwargs)

        with self.assertRaises(NORMALIZER.LLSCError):
            NORMALIZER.normalize(
                valid_record(0x04064A77),
                run_id=1,
                launch_log=(
                    b"Load/Start host0:/psprecomp_llsc_local.prx "
                    b"UID: 0x04064A01 Name: psprecomp_llsc_local\n"
                ),
                cleanup_log=(
                    b"Module Stop/Unload 0x00000000/0x04064A01 "
                    b"Status 0x00000000\n"
                ),
            )

    def test_preserves_structurally_valid_hardware_anomaly(self) -> None:
        capture = bytearray(valid_record())
        first_sc_result = NORMALIZER.HEADER.size + 4
        capture[first_sc_result:first_sc_result + 4] = (7).to_bytes(
            4, "little"
        )
        result = NORMALIZER.normalize(bytes(capture))
        trial = result["cases"][0]["trials"][0]
        self.assertEqual(trial["sc_result"], 7)
        self.assertIn("sc_result_nonbinary", trial["anomalies"])
        self.assertEqual(result["cases"][0]["sc_nonbinary_count"], 1)

    def test_cli_refuses_to_overwrite_normalized_evidence(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            capture = root / "capture.bin"
            output = root / "normalized.json"
            capture.write_bytes(valid_record())
            output.write_text("preserve-me\n", encoding="utf-8")
            result = subprocess.run(
                [
                    sys.executable,
                    str(PROBE / "normalize_llsc_probe.py"),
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
            self.assertIn("normalization failed", result.stderr)
            self.assertEqual(output.read_text(encoding="utf-8"),
                             "preserve-me\n")

    def test_three_run_aggregate_requires_unanimity_without_voting(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            paths = []
            for run_id in range(1, 4):
                path = root / f"run-{run_id}.json"
                path.write_text(
                    json.dumps(
                        normalized_run(run_id), indent=2, sort_keys=True
                    ) + "\n",
                    encoding="utf-8",
                )
                paths.append(path)
            result = AGGREGATOR.aggregate(paths)
            self.assertTrue(result["all_cases_stable_without_voting"])
            self.assertTrue(result["control_gate_passed"])
            self.assertTrue(result["semantic_claim_eligible"])
            self.assertTrue(all(
                case["observations"] == 96 for case in result["cases"]
            ))

            drift = json.loads(paths[2].read_text(encoding="utf-8"))
            drift["profile"]["trace_profile_sha256"] = "f" * 64
            paths[2].write_text(json.dumps(drift), encoding="utf-8")
            with self.assertRaises(AGGREGATOR.AggregateError):
                AGGREGATOR.aggregate(paths)

    def test_three_run_aggregate_preserves_instability(self) -> None:
        unstable_capture = bytearray(valid_record(0x04064A03))
        first_sc_result = NORMALIZER.HEADER.size + 4
        unstable_capture[first_sc_result:first_sc_result + 4] = (
            7
        ).to_bytes(4, "little")
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            paths = []
            for run_id in range(1, 4):
                capture = (
                    bytes(unstable_capture)
                    if run_id == 3
                    else valid_record(0x04064A00 + run_id)
                )
                run = normalized_run(run_id, capture)
                path = root / f"run-{run_id}.json"
                path.write_text(json.dumps(run), encoding="utf-8")
                paths.append(path)
            result = AGGREGATOR.aggregate(paths)
            self.assertFalse(result["all_cases_stable_without_voting"])
            self.assertFalse(result["cases"][0]["stable_without_voting"])
            self.assertGreater(result["cases"][0]["anomaly_count"], 0)

    def test_aggregate_rejects_reused_invocation_evidence(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            paths = []
            for run_id in range(1, 4):
                run = normalized_run(run_id)
                if run_id == 3:
                    run["capture"]["invocation"] = dict(
                        normalized_run(2)["capture"]["invocation"]
                    )
                    run["capture"]["invocation"]["run_id"] = 3
                path = root / f"run-{run_id}.json"
                path.write_text(json.dumps(run), encoding="utf-8")
                paths.append(path)
            with self.assertRaises(AGGREGATOR.AggregateError):
                AGGREGATOR.aggregate(paths)

    def test_aggregate_rejects_reused_raw_capture_hash(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            paths = []
            first_raw_hash = None
            for run_id in range(1, 4):
                run = normalized_run(run_id)
                if first_raw_hash is None:
                    first_raw_hash = run["capture"]["raw_sha256"]
                elif run_id == 3:
                    run["capture"]["raw_sha256"] = first_raw_hash
                path = root / f"run-{run_id}.json"
                path.write_text(json.dumps(run), encoding="utf-8")
                paths.append(path)
            with self.assertRaises(AGGREGATOR.AggregateError):
                AGGREGATOR.aggregate(paths)

    def test_stable_failed_controls_are_not_claim_eligible(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            paths = []
            for run_id in range(1, 4):
                run = normalized_run(run_id)
                for case_index in (0, 1):
                    case = run["cases"][case_index]
                    for trial in case["trials"]:
                        trial["sc_result"] = 0
                    case["sc_success_count"] = 0
                    case["sc_failure_count"] = 32
                    case["stable_sc_result"] = 0
                path = root / f"run-{run_id}.json"
                path.write_text(json.dumps(run), encoding="utf-8")
                paths.append(path)
            result = AGGREGATOR.aggregate(paths)
            self.assertTrue(result["all_cases_stable_without_voting"])
            self.assertFalse(result["control_gate_passed"])
            self.assertFalse(result["semantic_claim_eligible"])

    def test_source_has_bare_bounded_user_mode_surface(self) -> None:
        main = (PROBE / "main.c").read_text(encoding="utf-8").lower()
        assembly = (
            PROBE / "llsc_sequences.S"
        ).read_text(encoding="utf-8").lower()
        combined = main + "\n" + assembly
        self.assertIn("psp_module_user", combined)
        self.assertEqual(combined.count("host0:"), 1)
        self.assertIn("psp_o_excl", combined)
        self.assertNotIn("psp_module_kernel", combined)
        for forbidden in (
                "flash0:", "flash1:", "ms0:", "ef0:", "idstorage",
                "scekernelexitgame", "selfstop", "scekernelcreate",
                "scekernelcache", "mtc0", "mfc0", "syscall",
        ):
            self.assertNotIn(forbidden, combined)

    def test_exact_sequences_have_one_finite_ll_sc_window(self) -> None:
        for name, words in BUILD_ID.SEQUENCE_WORDS.items():
            with self.subTest(name=name):
                ll_indexes = [
                    index for index, word in enumerate(words)
                    if word >> 26 == 0x30
                ]
                sc_indexes = [
                    index for index, word in enumerate(words)
                    if word >> 26 == 0x38
                ]
                self.assertEqual(len(ll_indexes), 1)
                self.assertEqual(len(sc_indexes), 1)
                self.assertLess(ll_indexes[0], sc_indexes[0])
                window = words[ll_indexes[0] + 1:sc_indexes[0]]
                for word in window:
                    opcode = word >> 26
                    self.assertIn(opcode, (0x23, 0x2B))
        self.assertIn(
            0xACA60004, BUILD_ID.SEQUENCE_WORDS["near_store"]
        )
        self.assertIn(
            0xACA61000, BUILD_ID.SEQUENCE_WORDS["far_store"]
        )

    def test_post_link_import_allow_list_is_exact(self) -> None:
        allowed = tuple(
            INSPECTOR.BASE.Import(
                library,
                nids,
                tuple(0x1000 + index * 8 for index in range(len(nids))),
            )
            for library, nids in INSPECTOR.EXPECTED_IMPORTS.items()
        )
        original_imports = INSPECTOR.BASE.EXPECTED_IMPORTS
        try:
            INSPECTOR.BASE.EXPECTED_IMPORTS = INSPECTOR.EXPECTED_IMPORTS
            INSPECTOR.BASE.validate_imports(allowed)
            with self.assertRaises(INSPECTOR.BASE.InspectionError):
                INSPECTOR.BASE.validate_imports(allowed + (
                    INSPECTOR.BASE.Import(
                        "ThreadManForUser", (0x446D8DE6,), (0x2000,)
                    ),
                ))
        finally:
            INSPECTOR.BASE.EXPECTED_IMPORTS = original_imports

    def test_hardware_queue_marks_local_probe_resolved_and_wider_scope_gated(
            self) -> None:
        queue = QUEUE.read_text(encoding="utf-8")
        self.assertIn(
            "| `HW-CPU-002-LLSC-001` | H0 | RESOLVED |",
            queue,
        )
        self.assertIn(
            "sequence hash "
            "`8c6477e366cee8e7627542938afc3e3f99dc72a5df43c716d962f6cd57d839b9`",
            queue,
        )
        self.assertIn(
            "| `HW-CPU-002-LLSC-002` | H0 | RESOLVED |",
            queue,
        )
        self.assertIn("| `HW-CPU-002` | H1 | SPECIFIED |", queue)


if __name__ == "__main__":
    unittest.main()
