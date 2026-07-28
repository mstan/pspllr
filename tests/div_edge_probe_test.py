#!/usr/bin/env python3
"""Host-only rejection tests for the bounded PSP DIV-edge payload."""

import importlib.util
import json
import pathlib
import subprocess
import sys
import tempfile
import types
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
PROBE = ROOT / "tools" / "psp" / "div_edge"
QUEUE = ROOT / "docs" / "HARDWARE_ORACLE.md"


def load_module(name: str, path: pathlib.Path):
    spec = importlib.util.spec_from_file_location(name, path)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


NORMALIZER = load_module(
    "normalize_div_edge_probe_tested",
    PROBE / "normalize_div_probe.py",
)
BUILD_ID = load_module(
    "generate_div_edge_build_id_tested",
    PROBE / "generate_build_id.py",
)
INSPECTOR = load_module(
    "inspect_div_edge_probe_tested",
    PROBE / "inspect_div_probe.py",
)
AGGREGATOR = load_module(
    "aggregate_div_edge_probe_tested",
    PROBE / "aggregate_div_runs.py",
)

SOURCE_SHA = "1" * 64
SEQUENCE_SHA = "2" * 64
PROFILE_SHA = "3" * 64


def valid_record(module_uid: int = 0x04064C01) -> bytes:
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
        NORMALIZER.CASE_COUNT * NORMALIZER.REPEAT_COUNT,
        0,
    ))
    for case_index, (case_name, operation, numerator, denominator) in enumerate(
            NORMALIZER.CASE_SPECS):
        for trial_index in range(NORMALIZER.REPEAT_COUNT):
            # Deliberately arbitrary raw outputs. Capture validity must not
            # encode the provisional emulator policy for disputed cases.
            output_hi = (
                0xC3000000 | (case_index << 8) | trial_index
            )
            output_lo = (
                0xD4000000 | (case_index << 8) | trial_index
            )
            seed_hi = NORMALIZER.trial_seed(
                0xA1000000, case_index, trial_index
            )
            seed_lo = NORMALIZER.trial_seed(
                0xB2000000, case_index, trial_index
            )
            expected_control = NORMALIZER.expected_control_output(
                case_name, operation, numerator, denominator,
                seed_hi, seed_lo
            )
            if expected_control is not None:
                output_hi, output_lo = expected_control
            data.extend(NORMALIZER.TRIAL.pack(
                case_index,
                trial_index,
                NORMALIZER.execution_ordinal(case_index, trial_index),
                NORMALIZER.OPERATION_IDS[operation],
                numerator,
                denominator,
                seed_hi,
                seed_lo,
                output_hi,
                output_lo,
            ))
    data.extend(NORMALIZER.TAIL.pack(
        NORMALIZER.RECORD_SIZE,
        NORMALIZER.END_MAGIC,
    ))
    return bytes(data)


def normalized_run(path: pathlib.Path, run_id: int,
                   module_uid: int) -> pathlib.Path:
    uid = f"0x{module_uid:08X}"
    launch = (
        "Load/Start host0:/psprecomp_div_edge.prx "
        f"UID: {uid} Name: psprecomp_div_edge\n"
    ).encode("ascii")
    cleanup = (
        f"Module Stop/Unload 0x00000000/{uid} Status 0x00000000\n"
    ).encode("ascii")
    result = NORMALIZER.normalize(
        valid_record(module_uid),
        run_id=run_id,
        launch_log=launch,
        cleanup_log=cleanup,
    )
    path.write_text(
        json.dumps(result, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )
    return path


class DivEdgeProbeTest(unittest.TestCase):
    def test_normalizes_exact_record_without_semantic_expectations(self) -> None:
        capture = valid_record()
        self.assertEqual(len(capture), 25840)
        result = NORMALIZER.normalize(
            capture,
            expect_source_sha256=SOURCE_SHA,
            expect_sequence_sha256=SEQUENCE_SHA,
            expect_profile_sha256=PROFILE_SHA,
        )
        self.assertEqual(result["probe_id"], "HW-CPU-001")
        self.assertEqual(len(result["cases"]), 20)
        self.assertEqual(
            result["capture"]["structural_anomaly_count"], 0
        )
        self.assertTrue(result["capture"]["control_gate_passed"])
        self.assertTrue(result["capture"]["capture_gate_passed"])
        disputed = next(
            case for case in result["cases"]
            if case["case"] == "signed_one_divide_negative_one"
        )
        self.assertEqual(disputed["anomaly_count"], 0)
        self.assertIsNone(disputed["stable_output"])
        self.assertTrue(
            result["interpretation_policy"][
                "disputed_results_are_not_capture_anomalies"
            ]
        )

    def test_rejects_shape_identity_and_structural_input_drift(self) -> None:
        capture = valid_record()
        for malformed in (
                capture[:-1],
                capture + b"\0",
                b"X" + capture[1:],
                capture[:-4] + b"\0\0\0\0",
        ):
            with self.subTest(length=len(malformed)):
                with self.assertRaises(NORMALIZER.DivProbeError):
                    NORMALIZER.normalize(malformed)
        for kwargs in (
                {"expect_source_sha256": "f" * 64},
                {"expect_sequence_sha256": "f" * 64},
                {"expect_profile_sha256": "f" * 64},
        ):
            with self.subTest(kwargs=kwargs):
                with self.assertRaises(NORMALIZER.DivProbeError):
                    NORMALIZER.normalize(capture, **kwargs)

        mutated = bytearray(capture)
        first_numerator = NORMALIZER.HEADER.size + 4 * 4
        mutated[first_numerator:first_numerator + 4] = (
            8
        ).to_bytes(4, "little")
        result = NORMALIZER.normalize(bytes(mutated))
        self.assertIn(
            "numerator", result["cases"][0]["trials"][0]["anomalies"]
        )
        self.assertEqual(
            result["capture"]["structural_anomaly_count"], 1
        )
        self.assertFalse(result["capture"]["capture_gate_passed"])

    def test_rejects_completion_and_detects_order_and_hilo_drift(self) -> None:
        capture = valid_record()
        header = list(NORMALIZER.HEADER.unpack_from(capture))
        header[10] -= 1
        incomplete = bytearray(capture)
        NORMALIZER.HEADER.pack_into(incomplete, 0, *header)
        with self.assertRaises(NORMALIZER.DivProbeError):
            NORMALIZER.normalize(bytes(incomplete))

        fatal_header = list(NORMALIZER.HEADER.unpack_from(capture))
        fatal_header[11] = 1
        fatal = bytearray(capture)
        NORMALIZER.HEADER.pack_into(fatal, 0, *fatal_header)
        with self.assertRaises(NORMALIZER.DivProbeError):
            NORMALIZER.normalize(bytes(fatal))

        duplicate_case = bytearray(capture)
        second_case = (
            NORMALIZER.HEADER.size +
            NORMALIZER.REPEAT_COUNT * NORMALIZER.TRIAL.size
        )
        duplicate_case[second_case:second_case + 4] = (0).to_bytes(
            4, "little"
        )
        duplicated = NORMALIZER.normalize(bytes(duplicate_case))
        self.assertIn(
            "case_id", duplicated["cases"][1]["trials"][0]["anomalies"]
        )

        swapped = bytearray(capture)
        first_trial = NORMALIZER.HEADER.size
        hi_offset = first_trial + 8 * 4
        lo_offset = first_trial + 9 * 4
        hi = swapped[hi_offset:hi_offset + 4]
        lo = swapped[lo_offset:lo_offset + 4]
        swapped[hi_offset:hi_offset + 4] = lo
        swapped[lo_offset:lo_offset + 4] = hi
        swapped_result = NORMALIZER.normalize(bytes(swapped))
        self.assertEqual(
            swapped_result["cases"][0]["trials"][0]["anomalies"],
            ["control_output_hi", "control_output_lo"],
        )

        promoted = bytearray(capture)
        promoted_case = next(
            index for index, case in enumerate(NORMALIZER.CASE_SPECS)
            if case[0] == "unsigned_promoted_runtime"
        )
        promoted_hi = (
            NORMALIZER.HEADER.size +
            promoted_case * NORMALIZER.REPEAT_COUNT * NORMALIZER.TRIAL.size +
            8 * 4
        )
        promoted[promoted_hi:promoted_hi + 4] = (
            0xDEADBEEF
        ).to_bytes(4, "little")
        promoted_result = NORMALIZER.normalize(bytes(promoted))
        self.assertIn(
            "control_output_hi",
            promoted_result["cases"][promoted_case]["trials"][0]["anomalies"],
        )
        self.assertFalse(
            promoted_result["capture"]["control_gate_passed"]
        )
        self.assertFalse(
            promoted_result["capture"]["capture_gate_passed"]
        )

        normal_input_drift = bytearray(capture)
        normal_case = next(
            index for index, case in enumerate(NORMALIZER.CASE_SPECS)
            if case[0] == "signed_normal_positive_positive"
        )
        normal_denominator = (
            NORMALIZER.HEADER.size +
            normal_case * NORMALIZER.REPEAT_COUNT * NORMALIZER.TRIAL.size +
            5 * 4
        )
        normal_input_drift[
            normal_denominator:normal_denominator + 4
        ] = (0).to_bytes(4, "little")
        drift_result = NORMALIZER.normalize(bytes(normal_input_drift))
        self.assertIn(
            "denominator",
            drift_result["cases"][normal_case]["trials"][0]["anomalies"],
        )
        self.assertFalse(drift_result["capture"]["capture_gate_passed"])

    def test_binds_exact_launch_and_clean_unload_transcripts(self) -> None:
        uid = "0x04064C01"
        launch = (
            "Load/Start host0:/psprecomp_div_edge.prx "
            f"UID: {uid} Name: psprecomp_div_edge\n"
        ).encode("ascii")
        cleanup = (
            f"Module Stop/Unload 0x00000000/{uid} Status 0x00000000\n"
        ).encode("ascii")
        result = NORMALIZER.normalize(
            valid_record(),
            run_id=1,
            launch_log=launch,
            cleanup_log=cleanup,
        )
        self.assertEqual(
            result["capture"]["invocation"]["module_uid"], uid
        )
        with self.assertRaises(NORMALIZER.DivProbeError):
            NORMALIZER.normalize(
                valid_record(),
                run_id=1,
                launch_log=launch,
                cleanup_log=cleanup.replace(
                    b"Status 0x00000000", b"Status 0x80000001"
                ),
            )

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
                    str(PROBE / "normalize_div_probe.py"),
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
            self.assertEqual(
                output.read_text(encoding="utf-8"), "preserve-me\n"
            )

    def test_case_inventory_covers_requested_edge_surface(self) -> None:
        names = {case[0] for case in NORMALIZER.CASE_SPECS}
        self.assertEqual(len(names), 20)
        for required in (
                "hilo_seed_roundtrip",
                "signed_zero_divide_by_zero",
                "signed_one_divide_by_zero",
                "signed_1234_divide_by_zero",
                "signed_negative_16_divide_by_zero",
                "signed_min_divide_by_zero",
                "unsigned_zero_divide_by_zero",
                "unsigned_one_divide_by_zero",
                "unsigned_ffff_divide_by_zero",
                "unsigned_10000_divide_by_zero",
                "unsigned_high_bit_divide_by_zero",
                "unsigned_max_divide_by_zero",
                "signed_min_divide_negative_one",
                "signed_one_divide_negative_one",
                "signed_normal_positive_positive",
                "signed_normal_positive_negative",
                "signed_normal_negative_positive",
                "signed_normal_negative_negative",
                "unsigned_normal",
                "unsigned_promoted_runtime",
        ):
            self.assertIn(required, names)
        unsigned_zero_numerators = {
            numerator
            for _, operation, numerator, denominator
            in NORMALIZER.CASE_SPECS
            if operation == "unsigned" and denominator == 0
        }
        self.assertEqual(
            unsigned_zero_numerators,
            {0, 1, 0xFFFF, 0x10000, 0x80000000, 0xFFFFFFFF},
        )

    def test_three_run_aggregate_preserves_seed_results_without_voting(
            self) -> None:
        self.assertEqual(
            AGGREGATOR.CASE_SCHEMA,
            NORMALIZER.CASE_SPECS,
        )
        self.assertEqual(AGGREGATOR.EXPECTED_COMPLETED_TRIALS, 640)
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            paths = [
                normalized_run(root / f"run-{run_id}.json", run_id,
                               0x04064C00 + run_id)
                for run_id in (1, 2, 3)
            ]
            result = AGGREGATOR.aggregate(paths)
            self.assertTrue(result["control_gate_passed"])
            self.assertTrue(result["cross_run_agreement_gate_passed"])
            self.assertTrue(result["semantic_observation_eligible"])
            disputed = next(
                case for case in result["cases"]
                if case["case"] == "signed_one_divide_negative_one"
            )
            self.assertTrue(disputed["cross_run_agreement_by_seed"])
            self.assertEqual(disputed["distinct_output_count_by_seed"], 32)
            self.assertIsNone(disputed["seed_independent_output"])
            self.assertEqual(len(disputed["observed_by_seed"]), 32)
            permuted = AGGREGATOR.aggregate(
                [paths[2], paths[0], paths[1]]
            )
            self.assertEqual(
                [
                    item["run_id"]
                    for item in permuted["cases"][1][
                        "observed_by_seed"
                    ][0]["per_run"]
                ],
                [3, 1, 2],
            )

    def test_aggregate_rejects_reuse_and_reports_cross_run_drift(
            self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            paths = [
                normalized_run(root / f"run-{run_id}.json", run_id,
                               0x04064D00 + run_id)
                for run_id in (1, 2, 3)
            ]
            with self.assertRaises(AGGREGATOR.AggregateError):
                AGGREGATOR.aggregate([paths[0], paths[0], paths[2]])

            missing = json.loads(paths[2].read_text(encoding="utf-8"))
            missing["cases"] = [
                case for case in missing["cases"]
                if case["case"] in AGGREGATOR.CONTROL_NAMES
            ]
            paths[2].write_text(
                json.dumps(missing, indent=2, sort_keys=True) + "\n",
                encoding="utf-8",
            )
            with self.assertRaises(AGGREGATOR.AggregateError):
                AGGREGATOR.aggregate(paths)

            normalized_run(paths[2], 3, 0x04064D03)

            for path in paths:
                tampered = json.loads(path.read_text(encoding="utf-8"))
                tampered["cases"][1]["trials"][0]["seed_hi"] = "0xA1BADBAD"
                path.write_text(
                    json.dumps(tampered, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8",
                )
            with self.assertRaises(AGGREGATOR.AggregateError):
                AGGREGATOR.aggregate(paths)

            envelope_mutations = (
                lambda run: run["payload"].__setitem__("version", "2"),
                lambda run: run["profile"].__setitem__("scope", "too broad"),
                lambda run: run["capture"].__setitem__(
                    "source_schema", "unbound"
                ),
                lambda run: run["capture"].__setitem__(
                    "review_status", "accepted"
                ),
                lambda run: run["interpretation_policy"].__setitem__(
                    "semantic_acceptance_requires_external_review", 1
                ),
                lambda run: (
                    run["capture"].__setitem__(
                        "module_uid", "0x80000000"
                    ),
                    run["capture"]["invocation"].__setitem__(
                        "module_uid", "0x80000000"
                    ),
                ),
            )
            for mutation_index, mutate in enumerate(envelope_mutations):
                paths = [
                    normalized_run(
                        root / f"envelope-{mutation_index}-{run_id}.json",
                        run_id, 0x04064D00 + run_id
                    )
                    for run_id in (1, 2, 3)
                ]
                malformed_envelope = json.loads(
                    paths[0].read_text(encoding="utf-8")
                )
                mutate(malformed_envelope)
                paths[0].write_text(
                    json.dumps(
                        malformed_envelope, indent=2, sort_keys=True
                    ) + "\n",
                    encoding="utf-8",
                )
                with self.subTest(envelope_mutation=mutation_index):
                    with self.assertRaises(AGGREGATOR.AggregateError):
                        AGGREGATOR.aggregate(paths)

            paths = [
                normalized_run(root / f"run-{run_id}.json", run_id,
                               0x04064D00 + run_id)
                for run_id in (1, 2, 3)
            ]
            truthy_run_id = json.loads(
                paths[0].read_text(encoding="utf-8")
            )
            truthy_run_id["capture"]["invocation"]["run_id"] = True
            paths[0].write_text(
                json.dumps(truthy_run_id, indent=2, sort_keys=True) + "\n",
                encoding="utf-8",
            )
            with self.assertRaises(AGGREGATOR.AggregateError):
                AGGREGATOR.aggregate(paths)

            paths = [
                normalized_run(root / f"run-{run_id}.json", run_id,
                               0x04064D00 + run_id)
                for run_id in (1, 2, 3)
            ]
            truthy_gate = json.loads(
                paths[0].read_text(encoding="utf-8")
            )
            truthy_gate["capture"]["control_gate_passed"] = 1
            truthy_gate["capture"]["capture_gate_passed"] = 1
            truthy_gate["capture"]["structural_anomaly_count"] = False
            paths[0].write_text(
                json.dumps(truthy_gate, indent=2, sort_keys=True) + "\n",
                encoding="utf-8",
            )
            with self.assertRaises(AGGREGATOR.AggregateError):
                AGGREGATOR.aggregate(paths)

            paths = [
                normalized_run(root / f"run-{run_id}.json", run_id,
                               0x04064D00 + run_id)
                for run_id in (1, 2, 3)
            ]
            for path in paths:
                failed_gate = json.loads(
                    path.read_text(encoding="utf-8")
                )
                failed_gate["capture"]["control_gate_passed"] = False
                failed_gate["capture"]["capture_gate_passed"] = False
                failed_gate["capture"]["undefined_mask"] = "0xFFFFFFFF"
                path.write_text(
                    json.dumps(failed_gate, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8",
                )
            with self.assertRaises(AGGREGATOR.AggregateError):
                AGGREGATOR.aggregate(paths)

            paths = [
                normalized_run(root / f"run-{run_id}.json", run_id,
                               0x04064D00 + run_id)
                for run_id in (1, 2, 3)
            ]
            for path in paths:
                malformed = json.loads(path.read_text(encoding="utf-8"))
                malformed["cases"][1]["trials"][0][
                    "output_hi"] = "0xZZZZZZZZ"
                path.write_text(
                    json.dumps(malformed, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8",
                )
            with self.assertRaises(AGGREGATOR.AggregateError):
                AGGREGATOR.aggregate(paths)

            paths = [
                normalized_run(root / f"run-{run_id}.json", run_id,
                               0x04064D00 + run_id)
                for run_id in (1, 2, 3)
            ]
            promoted_case = next(
                index for index, case in enumerate(NORMALIZER.CASE_SPECS)
                if case[0] == "unsigned_promoted_runtime"
            )
            for path in paths:
                wrong_control = json.loads(
                    path.read_text(encoding="utf-8")
                )
                wrong_control["cases"][promoted_case]["trials"][0][
                    "output_hi"] = "0xDEADBEEF"
                path.write_text(
                    json.dumps(wrong_control, indent=2, sort_keys=True) + "\n",
                    encoding="utf-8",
                )
            with self.assertRaises(AGGREGATOR.AggregateError):
                AGGREGATOR.aggregate(paths)

            paths = [
                normalized_run(root / f"run-{run_id}.json", run_id,
                               0x04064D00 + run_id)
                for run_id in (1, 2, 3)
            ]

            drift = json.loads(paths[2].read_text(encoding="utf-8"))
            drift["cases"][1]["trials"][0]["output_hi"] = "0xDEADBEEF"
            paths[2].write_text(
                json.dumps(drift, indent=2, sort_keys=True) + "\n",
                encoding="utf-8",
            )
            result = AGGREGATOR.aggregate(paths)
            self.assertFalse(result["cross_run_agreement_gate_passed"])
            self.assertFalse(result["semantic_observation_eligible"])

    def test_exact_leaves_preseed_and_capture_one_literal_divide(self) -> None:
        common_prefix = (0x00E00011, 0x01000013)
        common_suffix = (
            0x00000000, 0x00005012, 0x00004810,
            0xAC890000, 0xAC8A0004,
            0x03E00008, 0x00000000,
        )
        self.assertEqual(
            BUILD_ID.SEQUENCE_WORDS["signed"],
            common_prefix + (0x00A6001A,) + common_suffix,
        )
        self.assertEqual(
            BUILD_ID.SEQUENCE_WORDS["unsigned"],
            common_prefix + (0x00A6001B,) + common_suffix,
        )
        self.assertEqual(
            BUILD_ID.SEQUENCE_WORDS["roundtrip"],
            common_prefix + (0x00000000, 0x00000000) +
            common_suffix[1:],
        )
        for name, words in BUILD_ID.SEQUENCE_WORDS.items():
            with self.subTest(name=name):
                divides = [
                    word for word in words
                    if (word >> 26) == 0 and (word & 0x3F) in (0x1A, 0x1B)
                ]
                self.assertEqual(
                    len(divides), 0 if name == "roundtrip" else 1
                )
                guard_branches = [
                    word for word in words[:-2]
                    if (word >> 26) in (0x01, 0x04, 0x05, 0x06, 0x07)
                ]
                self.assertEqual(guard_branches, [])
        assembly = (
            PROBE / "div_sequences.S"
        ).read_text(encoding="utf-8")
        instruction_lines = [
            line.split("#", 1)[0].strip().lower()
            for line in assembly.splitlines()
        ]
        self.assertFalse(any(
            line.startswith("div ") or line.startswith("divu ")
            for line in instruction_lines
        ))
        self.assertIn(".word   0x00a6001a", assembly.lower())
        self.assertIn(".word   0x00a6001b", assembly.lower())
        self.assertNotIn("lw      $t0", assembly)
        self.assertFalse(any(
            word == 0x8FA80010
            for words in BUILD_ID.SEQUENCE_WORDS.values()
            for word in words
        ))

    def test_eabi_fifth_argument_callsites_are_pinned_to_t0(self) -> None:
        symbols = {
            "div_edge_signed": (0x100, 40),
            "div_edge_unsigned": (0x200, 40),
            "div_edge_roundtrip": (0x300, 40),
        }
        jal_words = tuple(
            0x0C000000 | ((address >> 2) & 0x03FFFFFF)
            for address, _ in symbols.values()
        )
        def branch(opcode, rs, rt, index, target):
            return (
                opcode << 26 | rs << 21 | rt << 16 |
                ((target - index - 1) & 0xFFFF)
            )

        unsigned_call = 8
        signed_call = 20
        roundtrip_call = 28
        exact = [0] * 32
        exact[0:2] = (0x3C03B200, 0x01034025)
        exact[unsigned_call - 3] = 0x24020002
        exact[unsigned_call - 2] = branch(
            0x05, 13, 2, unsigned_call - 2, signed_call - 3
        )
        exact[unsigned_call - 1] = 0x0120F025
        exact[unsigned_call] = jal_words[1]
        exact[unsigned_call + 1] = 0x03A02025
        exact[unsigned_call + 2] = 0x023E8821
        exact[unsigned_call + 3] = 0x8FA20000
        exact[signed_call - 3] = 0x24020001
        exact[signed_call - 2] = branch(
            0x05, 13, 2, signed_call - 2, roundtrip_call
        )
        exact[signed_call - 1] = 0x03A02025
        exact[signed_call] = jal_words[0]
        exact[signed_call + 1] = 0x023E8821
        exact[signed_call + 2] = branch(
            0x04, 0, 0, signed_call + 2, unsigned_call + 4
        )
        exact[signed_call + 3] = 0x8FA20000
        exact[roundtrip_call] = jal_words[2]
        exact[roundtrip_call + 1] = 0x023E8821
        exact[roundtrip_call + 2] = branch(
            0x04, 0, 0, roundtrip_call + 2, unsigned_call + 4
        )
        exact[roundtrip_call + 3] = 0x8FA20000
        exact = tuple(exact)

        def image(words):
            data = b"".join(word.to_bytes(4, "little") for word in words)
            return types.SimpleNamespace(
                sections={
                    ".text": types.SimpleNamespace(data=data, address=0)
                }
            )

        original = INSPECTOR.UTIL.function_symbols
        try:
            INSPECTOR.UTIL.function_symbols = lambda unused: symbols
            calls = INSPECTOR.validate_eabi_callsites(
                pathlib.Path("synthetic.elf"), image(exact)
            )
            self.assertEqual(set(calls), set(symbols))
            with self.assertRaises(INSPECTOR.InspectionError):
                INSPECTOR.validate_eabi_callsites(
                    pathlib.Path("synthetic.elf"),
                    image(
                        exact[:unsigned_call] + (0x25080001,) +
                        exact[unsigned_call:]
                    ),
                )
            for clobber in (
                    0x44080000,  # mfc1 t0, f0
                    0xC0080000,  # ll t0, 0(zero)
                    0x7C280000,  # representative SPECIAL3 rt=t0
            ):
                with self.subTest(t0_clobber=f"0x{clobber:08X}"):
                    self.assertTrue(INSPECTOR.writes_t0(clobber))
                    clobbered = list(exact)
                    clobbered[2] = clobber
                    with self.assertRaises(INSPECTOR.InspectionError):
                        INSPECTOR.validate_eabi_callsites(
                            pathlib.Path("synthetic.elf"),
                            image(tuple(clobbered)),
                        )
            with self.assertRaises(INSPECTOR.InspectionError):
                INSPECTOR.validate_eabi_callsites(
                    pathlib.Path("synthetic.elf"), image(exact[:-1])
                )
            with self.assertRaises(INSPECTOR.InspectionError):
                INSPECTOR.validate_eabi_callsites(
                    pathlib.Path("synthetic.elf"),
                    image(exact + (jal_words[0],)),
                )
            drifted_dispatch = list(exact)
            drifted_dispatch[signed_call - 2] = branch(
                0x05, 13, 2, signed_call - 2, roundtrip_call + 1
            )
            with self.assertRaises(INSPECTOR.InspectionError):
                INSPECTOR.validate_eabi_callsites(
                    pathlib.Path("synthetic.elf"),
                    image(tuple(drifted_dispatch)),
                )
        finally:
            INSPECTOR.UTIL.function_symbols = original

        makefile = (PROBE / "Makefile").read_text(encoding="utf-8")
        self.assertGreaterEqual(makefile.count("-mabi=eabi"), 2)

    def test_source_is_finite_bare_user_mode_and_host0_only(self) -> None:
        main = (PROBE / "main.c").read_text(encoding="utf-8").lower()
        assembly = (
            PROBE / "div_sequences.S"
        ).read_text(encoding="utf-8").lower()
        combined = main + "\n" + assembly
        self.assertIn("psp_module_user", combined)
        self.assertEqual(combined.count("host0:"), 1)
        self.assertIn("psp_o_excl", combined)
        self.assertIn("repeat_count = 32", combined)
        self.assertNotIn("psp_module_kernel", combined)
        for forbidden in (
                "flash0:", "flash1:", "ms0:", "ef0:", "idstorage",
                "scekernelexitgame", "selfstop", "scekernelcreate",
                "scekernelcache", "mtc0", "mfc0", "syscall",
        ):
            self.assertNotIn(forbidden, combined)
        self.assertNotIn("%", main)
        self.assertNotIn(" / ", main)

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

    def test_sequence_hash_changes_with_instruction_words(self) -> None:
        original = BUILD_ID.SEQUENCE_WORDS["signed"]
        original_hash = BUILD_ID.sequence_words_sha256()
        try:
            BUILD_ID.SEQUENCE_WORDS["signed"] = (
                *original[:-1], 0x00000001
            )
            self.assertNotEqual(
                BUILD_ID.sequence_words_sha256(), original_hash
            )
        finally:
            BUILD_ID.SEQUENCE_WORDS["signed"] = original

    def test_instruction_surface_rejects_unreviewed_mdu_words(self) -> None:
        exact_words = tuple(
            word
            for words in BUILD_ID.SEQUENCE_WORDS.values()
            for word in words
        )

        def image(words):
            data = b"".join(word.to_bytes(4, "little") for word in words)
            return types.SimpleNamespace(
                sections={".text": types.SimpleNamespace(data=data)}
            )

        INSPECTOR.validate_instruction_surface(image(exact_words))
        for forbidden in (
                0x01090018,  # MULT
                0x01090019,  # MULTU
                0x71090000,  # MADD
                0x71090001,  # MADDU
                0x71090004,  # MSUB
                0x71090005,  # MSUBU
        ):
            with self.subTest(word=f"0x{forbidden:08X}"):
                with self.assertRaises(INSPECTOR.InspectionError):
                    INSPECTOR.validate_instruction_surface(
                        image(exact_words + (forbidden,))
                    )

    def test_source_bundle_closes_over_aggregation_tool(self) -> None:
        makefile = (PROBE / "Makefile").read_text(encoding="utf-8")
        readme = (PROBE / "README.md").read_text(encoding="utf-8")
        self.assertIn("aggregate_div_runs.py", makefile)
        self.assertIn("aggregate_div_runs.py", readme)
        self.assertIn("../llsc_local/generate_build_id.py", makefile)
        self.assertIn("../llsc_local/generate_build_id.py", readme)

    def test_hardware_queue_records_reviewed_resolution(self) -> None:
        queue = QUEUE.read_text(encoding="utf-8")
        self.assertIn("| `HW-CPU-001` | H0 | RESOLVED |", queue)
        self.assertNotIn("| `HW-CPU-001` | H0 | SPECIFIED |", queue)
        self.assertNotIn("| `HW-CPU-001` | H0 | READY |", queue)
        self.assertIn(
            "hardware-results/HW-CPU-001-DIV-20260728.json",
            queue,
        )


if __name__ == "__main__":
    unittest.main()
