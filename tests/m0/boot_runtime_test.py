"""Black-box contract tests for the interpreter-first psp-runtime CLI.

The guest words below are encoded here (rather than borrowed from the runtime)
so this catches errors at the boot-manifest, loader, scheduler, interpreter and
reporting boundary together.
"""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path
import subprocess
import struct
import sys
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "profile"))
import profile_tool  # noqa: E402


FIRMWARE_ROOT = REPO_ROOT.parent / "dumps/firmware661/out"


PROFILE_DIGEST = profile_tool.machine_profile_digest(
    profile_tool.validate_profile(
        profile_tool.read_canonical_json(REPO_ROOT / "profiles" / "01g-661.json")))
RAM_BASE = 0x08000000


def guest_words(*words: int) -> bytes:
    """Return independently selected little-endian Allegrex/MIPS instruction words."""
    return b"".join(word.to_bytes(4, "little") for word in words)


class BootRuntimeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        if len(sys.argv) != 2:
            raise RuntimeError("usage: boot_runtime_test.py PATH_TO_PSP_RUNTIME")
        cls.runtime = Path(sys.argv[1]).resolve()
        if not cls.runtime.is_file():
            raise RuntimeError(f"psp-runtime is not a file: {cls.runtime}")

    def write_image(self, root: Path, name: str, payload: bytes) -> tuple[str, int]:
        (root / name).write_bytes(payload)
        return hashlib.sha256(payload).hexdigest(), len(payload)

    def manifest(self, image_lines: list[str], *, entry: int = RAM_BASE,
                 extra: list[str] | None = None, profile: str = PROFILE_DIGEST,
                 status: int = 0) -> str:
        records = [
            "psprecomp.boot-handoff.v1",
            f"profile {profile}",
            'recipe "black-box boot runtime test"',
            f"entry 0x{entry:08x}",
            f'status 0x{status:08x} "kernel reset status for CLI contract test"',
        ]
        records.extend(image_lines)
        if extra:
            records.extend(extra)
        return "\n".join(records) + "\n"

    def invoke(self, root: Path, manifest: str, budget: int, *, output: Path | None = None):
        handoff = root / "handoff.txt"
        handoff.write_text(manifest, encoding="utf-8", newline="\n")
        output = output or root / "report"
        completed = subprocess.run(
            [str(self.runtime), "--handoff", str(handoff), "--output-dir", str(output),
             "--budget", str(budget)],
            cwd=root,
            text=True,
            capture_output=True,
            check=False,
        )
        return completed, output

    @staticmethod
    def image_record(address: int, size: int, digest: str, name: str = "image.bin") -> str:
        return (f'image 0x{address:08x} {size} {digest} "{name}" '
                '"generated raw guest input for black-box CLI test"')

    @staticmethod
    def boot_data_window_record(size: int, digest: str, name: str = "bootdata.bin",
                                profile: str = "synthetic-post-ipl-profile",
                                evidence: str = "synthetic post-IPL data-window test input") -> str:
        return (f'boot_data_window 0x{size:08x} {digest} "{name}" '
                f'"{profile}" "{evidence}"')

    @staticmethod
    def boot_data_window_payload(seed_word: int = 0xfeedface) -> bytes:
        payload = bytearray(0x400)
        for index in range(len(payload)):
            payload[index] = (index * 17 + 3) & 0xff
        payload[0x200:0x204] = seed_word.to_bytes(4, "little")
        payload[0x220:0x224] = (0).to_bytes(4, "little")
        return bytes(payload)

    def test_scalar_cop1_control_transport_and_legacy_rejection(self) -> None:
        # Actual CTC1 k0,$31, then CFC1 t0,$31 and an integer continuation.
        payload = guest_words(0x241A0E00, 0x44DAF800, 0x4448F800, 0x24091234)
        record = 'scalar_cop1_profile "main-control-transport-v1" "explicit corpus-backed control transport, no arithmetic"'
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            images = [self.image_record(RAM_BASE, size, digest)]
            stop = f'stop_before 0x{RAM_BASE + 16:08x} "integer continuation"'
            result, output = self.invoke(root, self.manifest(images, status=0x20000002, extra=[record, stop]), 8)
            self.assertEqual(result.returncode, 2, result.stderr)
            report = json.loads((output / "last_run_report.json").read_bytes())
            self.assertEqual(report["stop_reason"], "stop_before")
            self.assertEqual(report["retired_instructions"], 4)
            self.assertEqual(report["scalar_cop1_profile"], "main-control-transport-v1")
            self.assertFalse(report["scalar_cop1_contract"]["scalar_computation_supported"])
            self.assertFalse(report["scalar_cop1_contract"]["floating_exception_delivery_supported"])
            self.assertEqual(report["main"]["fcr31"], "0x00000e00")
            self.assertEqual(report["main"]["gpr"][8:10], ["0x00000e00", "0x00001234"])
            legacy, out = self.invoke(root, self.manifest(images, status=0x20000002, extra=[stop]), 8, output=root / "legacy")
            self.assertEqual(legacy.returncode, 2)
            previous = json.loads((out / "last_run_report.json").read_bytes())
            self.assertNotIn("scalar_cop1_profile", previous)
            self.assertEqual(previous["main"]["pc"], f"0x{RAM_BASE + 4:08x}")
            self.assertEqual(previous["main"]["fcr31"], "0x00000000")

    def test_scalar_cop1_transport_rejects_computation_and_cause(self) -> None:
        selection = 'scalar_cop1_profile "main-control-transport-v1" "explicit negative caller"'
        for instruction, prefix, expected in [
                (0x46000000, [0x241A0E00, 0x44DAF800], "scalar COP1 computation"),
                (0x44DAF800, [0x241A1800], "requires clear cause/E bits")]:
            with self.subTest(instruction=instruction), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                payload = guest_words(*prefix, instruction)
                digest, size = self.write_image(root, "image.bin", payload)
                result, output = self.invoke(root, self.manifest(
                    [self.image_record(RAM_BASE, size, digest)], status=0x20000000, extra=[selection]), 8)
                self.assertEqual(result.returncode, 2)
                report = json.loads((output / "last_run_report.json").read_bytes())
                self.assertIn(expected, report["main"]["fault"]["message"])
                self.assertEqual(report["main"]["pc"], f"0x{RAM_BASE + 4 * len(prefix):08x}")

    def test_scalar_cop1_selection_requires_known_profile_and_evidence(self) -> None:
        record = 'scalar_cop1_profile "main-control-transport-v1" "explicit input"'
        for records in [[record.replace('main-control-transport-v1', 'unknown')],
                        [record.replace('explicit input', ' \t')], [record, record],
                        ['scalar_cop1_profile "main-control-transport-v1"']]:
            with self.subTest(records=records), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                digest, size = self.write_image(root, "image.bin", guest_words(0))
                result, output = self.invoke(root, self.manifest(
                    [self.image_record(RAM_BASE, size, digest)], extra=records), 1)
                self.assertEqual(result.returncode, 1)
                report = json.loads((output / "last_run_report.json").read_bytes())
                self.assertEqual(report["stop_reason"], "input_rejected")
                self.assertFalse(report["boot_complete"])
                self.assertNotIn("main", report)

    def test_executes_raw_guest_arithmetic_branch_and_store_until_boundary(self) -> None:
        # addiu t0,zero,5; addiu t1,zero,7; addu t2,t0,t1
        # lui/ori t3,0x08000100; sw/lw t2,0(t3); beq t4,t2,+1; delay;
        # branch target.  The boundary must be checked before address +0x28.
        payload = guest_words(
            0x24080005, 0x24090007, 0x01095021, 0x3C0B0800, 0x356B0100,
            0xAD6A0000, 0x8D6C0000, 0x118A0001, 0x240D1234, 0x240E55AA,
            0x00000000,
        )
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            manifest = self.manifest(
                [self.image_record(RAM_BASE, size, digest)],
                extra=['stop_before 0x08000028 "post-branch architectural checkpoint"'],
            )
            completed, output = self.invoke(root, manifest, 100)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report_path = output / "last_run_report.json"
            self.assertTrue(report_path.is_file(), completed.stdout)
            report = json.loads(report_path.read_text(encoding="utf-8"))

        self.assertEqual(report["schema"], "psprecomp.boot-report.v1")
        self.assertEqual(report["engine"], "interpreter")
        self.assertEqual(report["stop_reason"], "stop_before")
        self.assertEqual(report["retired_instructions"], 10)
        self.assertEqual(report["main"]["pc"], "0x08000028")
        self.assertEqual(report["main"]["gpr"][10], "0x0000000c")
        self.assertEqual(report["main"]["gpr"][12], "0x0000000c")
        self.assertEqual(report["main"]["gpr"][13], "0x00001234")
        self.assertEqual(report["main"]["gpr"][14], "0x000055aa")
        self.assertFalse(report["main"]["fault"]["kind"])
        stores = [access for item in report["trace"] for access in item["accesses"]
                  if access["kind"] == "store"]
        self.assertEqual(len(stores), 1)
        self.assertEqual(stores[0]["address"], "0x08000100")
        self.assertEqual(stores[0]["value"], "0x0000000c")
        self.assertTrue(stores[0]["accepted"])

    def test_exact_nonzero_budget_is_reported_as_watchdog_exit_three(self) -> None:
        # b 0 is a self-loop; its delay slot retires once per loop.
        payload = guest_words(0x1000FFFF, 0x00000000)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            completed, output = self.invoke(
                root, self.manifest([self.image_record(RAM_BASE, size, digest)]), 7)
            self.assertEqual(completed.returncode, 3, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
        self.assertEqual(report["stop_reason"], "instruction_budget")
        self.assertEqual(report["retired_instructions"], 7)
        self.assertEqual(report["trace_total"], 7)

    def test_invalid_instruction_is_a_reported_guest_fault(self) -> None:
        payload = guest_words(0xFFFFFFFF)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            completed, output = self.invoke(
                root, self.manifest([self.image_record(RAM_BASE, size, digest)]), 1)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
        self.assertEqual(report["stop_reason"], "cpu_fault")
        self.assertNotEqual(report["main"]["fault"]["kind"], 0)
        self.assertEqual(report["main"]["fault"]["word"], "0xffffffff")

    def test_trace_is_bounded_and_reports_dropped_records(self) -> None:
        payload = guest_words(0x1000FFFF, 0x00000000)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            completed, output = self.invoke(
                root, self.manifest([self.image_record(RAM_BASE, size, digest)]), 140)
            self.assertEqual(completed.returncode, 3, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
        self.assertLessEqual(len(report["trace"]), 128)
        self.assertEqual(report["trace_total"], 140)
        self.assertEqual(report["trace_dropped"], 140 - len(report["trace"]))
        self.assertEqual(report["trace"][0]["sequence"], report["trace_dropped"])

    def test_rejects_bad_manifest_identity_and_unsafe_image_layout(self) -> None:
        payload = guest_words(0x00000000, 0x00000000)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            second_digest, second_size = self.write_image(root, "second.bin", payload)
            image = self.image_record(RAM_BASE, size, digest)
            cases = {
                "duplicate-profile": self.manifest([image], extra=[f"profile {PROFILE_DIGEST}"]),
                "missing-status": "\n".join([
                    "psprecomp.boot-handoff.v1", f"profile {PROFILE_DIGEST}",
                    'recipe "test"', f"entry 0x{RAM_BASE:08x}", image, "",
                ]),
                "uppercase-digest": self.manifest([image], profile=PROFILE_DIGEST.upper()),
                "wrong-image-digest": self.manifest([
                    self.image_record(RAM_BASE, size, "00" * 32)]),
                "overlap": self.manifest([
                    image,
                    self.image_record(RAM_BASE + 4, second_size, second_digest, "second.bin"),
                ]),
                "entry-outside-image": self.manifest([image], entry=RAM_BASE + size + 4),
                "unaligned-entry": self.manifest([image], entry=RAM_BASE + 2),
                "unsupported-entry-alias": self.manifest([image], entry=0xE8000000),
                "unknown-record": self.manifest([image], extra=['nonsense "rejected"']),
                "register24-no-evidence": self.manifest([image], extra=['cp0_register24 0xec400000 ""']),
                "register24-overflow": self.manifest([image], extra=['cp0_register24 0x100000000 "test"']),
                "register24-duplicate": self.manifest([image], extra=[
                    'cp0_register24 0xec400000 "one"', 'cp0_register24 0xec400000 "two"']),
                "unknown-cache-profile": self.manifest([image], extra=['cache14_profile "unmeasured"']),
                "empty-cache-profile": self.manifest([image], extra=['cache14_profile ""']),
                "unknown-cache18-profile": self.manifest([image], extra=['cache18_profile "unmeasured"']),
                "empty-cache18-profile": self.manifest([image], extra=['cache18_profile ""']),
                "unknown-icache-profile": self.manifest([image], extra=['icache_index_profile "unmeasured"']),
                "empty-icache-profile": self.manifest([image], extra=['icache_index_profile ""']),
                "unknown-cache4-profile": self.manifest([image], extra=['cache4_profile "unmeasured"']),
                "empty-cache4-profile": self.manifest([image], extra=['cache4_profile ""']),
                "unknown-cache8-profile": self.manifest([image], extra=['cache8_profile "unmeasured"']),
                "empty-cache8-profile": self.manifest([image], extra=['cache8_profile ""']),
                "unknown-cache1a-profile": self.manifest([image], extra=['cache1a_profile "unmeasured"']),
                "empty-cache1a-profile": self.manifest([image], extra=['cache1a_profile ""']),
                "unknown-cache1b-profile": self.manifest([image], extra=['cache1b_profile "unmeasured"']),
                "empty-cache1b-profile": self.manifest([image], extra=['cache1b_profile ""']),
                "unknown-cache1b-memlmd-buffers-profile": self.manifest([image], extra=[
                    'cache1b_memlmd_buffers_profile "unmeasured"']),
                "empty-cache1b-memlmd-buffers-profile": self.manifest([image], extra=[
                    'cache1b_memlmd_buffers_profile ""']),
                "unknown-interrupt-control-profile": self.manifest([image], extra=['interrupt_control_profile "unmeasured"']),
                "empty-interrupt-control-profile": self.manifest([image], extra=['interrupt_control_profile ""']),
                "unknown-status-im-profile": self.manifest([image], extra=['status_im_profile "unmeasured"']),
                "empty-status-im-profile": self.manifest([image], extra=['status_im_profile ""']),
                "unknown-intc-init-profile": self.manifest([image], extra=['intc_init_profile "unmeasured"']),
                "empty-intc-init-profile": self.manifest([image], extra=['intc_init_profile ""']),
                "unknown-interrupt-dispatch-profile": self.manifest([image], extra=['interrupt_dispatch_profile "unmeasured"']),
                "empty-interrupt-dispatch-profile": self.manifest([image], extra=['interrupt_dispatch_profile ""']),
                "control23-no-evidence": self.manifest([image], extra=['cp0_control23 0x00000000 ""']),
                "control23-overflow": self.manifest([image], extra=['cp0_control23 0x100000000 "seed"']),
                "control23-duplicate": self.manifest([image], extra=[
                    'cp0_control23 0x00000000 "one"', 'cp0_control23 0x00000000 "two"']),
                "unknown-nmi-init-profile": self.manifest([image], extra=['nmi_init_profile "unmeasured"']),
                "empty-nmi-init-profile": self.manifest([image], extra=['nmi_init_profile ""']),
                "duplicate-icache-profile": self.manifest([image], extra=[
                    'icache_index_profile "psp-1000-hw-icache-index-20260906"',
                    'icache_index_profile "psp-1000-hw-icache-index-20260906"']),
                "trailing-icache-profile": self.manifest([image], extra=[
                    'icache_index_profile "psp-1000-hw-icache-index-20260906" trailing']),
                "trailing-cache18-profile": self.manifest([image], extra=[
                    'cache18_profile "psp-1000-hw-cache18-20260906" trailing']),
                "trailing-cache4-profile": self.manifest([image], extra=[
                    'cache4_profile "psp-1000-hw-cache4-20260907" trailing']),
                "trailing-cache8-profile": self.manifest([image], extra=[
                    'cache8_profile "psp-1000-hw-cache8-20260907" trailing']),
                "trailing-cache1a-profile": self.manifest([image], extra=[
                    'cache1a_profile "psp-1000-hw-cache1a-20260907" trailing']),
                "trailing-cache1b-profile": self.manifest([image], extra=[
                    'cache1b_profile "psp-1000-hw-cache1b-20260907" trailing']),
                "trailing-cache1b-memlmd-buffers-profile": self.manifest([image], extra=[
                    'cache1b_memlmd_buffers_profile "memlmd-01g-bfc-buffers-checked-miss-v1" trailing']),
                "trailing-interrupt-control-profile": self.manifest([image], extra=[
                    'interrupt_control_profile "interruptman-main-cop0-init-v1" trailing']),
                "trailing-status-im-profile": self.manifest([image], extra=[
                    'status_im_profile "interruptman-main-cp0-status-im-v1" trailing']),
                "trailing-intc-init-profile": self.manifest([image], extra=[
                    'intc_init_profile "interruptman-01g-intc-init-v1" trailing']),
                "trailing-interrupt-dispatch-profile": self.manifest([image], extra=[
                    'interrupt_dispatch_profile "interruptman-01g-interrupt-dispatch-v1" trailing']),
                "trailing-nmi-init-profile": self.manifest([image], extra=[
                    'nmi_init_profile "exceptionman-01g-nmi-init-ack-v1" trailing']),
                "duplicate-cache4-profile": self.manifest([image], extra=[
                    'cache4_profile "psp-1000-hw-cache4-20260907"',
                    'cache4_profile "psp-1000-hw-cache4-20260907"']),
                "duplicate-cache8-profile": self.manifest([image], extra=[
                    'cache8_profile "psp-1000-hw-cache8-20260907"',
                    'cache8_profile "psp-1000-hw-cache8-20260907"']),
                "duplicate-cache1a-profile": self.manifest([image], extra=[
                    'cache1a_profile "psp-1000-hw-cache1a-20260907"',
                    'cache1a_profile "psp-1000-hw-cache1a-20260907"']),
                "duplicate-cache1b-profile": self.manifest([image], extra=[
                    'cache1b_profile "psp-1000-hw-cache1b-20260907"',
                    'cache1b_profile "psp-1000-hw-cache1b-20260907"']),
                "duplicate-cache1b-memlmd-buffers-profile": self.manifest([image], extra=[
                    'cache1b_memlmd_buffers_profile "memlmd-01g-bfc-buffers-checked-miss-v1"',
                    'cache1b_memlmd_buffers_profile "memlmd-01g-bfc-buffers-checked-miss-v1"']),
                "duplicate-interrupt-control-profile": self.manifest([image], extra=[
                    'interrupt_control_profile "interruptman-main-cop0-init-v1"',
                    'interrupt_control_profile "interruptman-main-cop0-init-v1"']),
                "duplicate-status-im-profile": self.manifest([image], extra=[
                    'status_im_profile "interruptman-main-cp0-status-im-v1"',
                    'status_im_profile "interruptman-main-cp0-status-im-v1"']),
                "unknown-count-compare-profile": self.manifest([image], extra=[
                    'count_compare_profile "unmeasured"']),
                "empty-count-compare-profile": self.manifest([image], extra=[
                    'count_compare_profile ""']),
                "trailing-count-compare-profile": self.manifest([image], extra=[
                    'count_compare_profile "interruptman-main-count-compare-functional-v1" trailing']),
                "duplicate-count-compare-profile": self.manifest([image], extra=[
                    'count_compare_profile "interruptman-main-count-compare-functional-v1"',
                    'count_compare_profile "interruptman-main-count-compare-functional-v1"']),
                "duplicate-intc-init-profile": self.manifest([image], extra=[
                    'intc_init_profile "interruptman-01g-intc-init-v1"',
                    'intc_init_profile "interruptman-01g-intc-init-v1"']),
                "duplicate-interrupt-dispatch-profile": self.manifest([image], extra=[
                    'interrupt_dispatch_profile "interruptman-01g-interrupt-dispatch-v1"',
                    'interrupt_dispatch_profile "interruptman-01g-interrupt-dispatch-v1"']),
                "control23-without-dispatch": self.manifest([image], extra=[
                    'cp0_control23 0x00000000 "explicit seed"']),
                "duplicate-nmi-init-profile": self.manifest([image], extra=[
                    'nmi_init_profile "exceptionman-01g-nmi-init-ack-v1"',
                    'nmi_init_profile "exceptionman-01g-nmi-init-ack-v1"']),
                "duplicate-cache18-profile": self.manifest([image], extra=[
                    'cache18_profile "psp-1000-hw-cache18-20260906"',
                    'cache18_profile "psp-1000-hw-cache18-20260906"']),
                "duplicate-cache-profile": self.manifest([image], extra=[
                    'cache14_profile "psp-1000-hw-cache14-20260906"',
                    'cache14_profile "psp-1000-hw-cache14-20260906"']),
                "bad-boundary": self.manifest([image], extra=['stop_before 0x08000029 "unaligned"']),
                "duplicate-boundary": self.manifest([image], extra=[
                    'stop_before 0x08000004 "first"', 'stop_before 0x08000004 "second"']),
            }
            for name, manifest in cases.items():
                with self.subTest(name=name):
                    completed, output = self.invoke(root, manifest, 1, output=root / name)
                    self.assertEqual(completed.returncode, 1, completed.stderr)
                    report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                    self.assertEqual(report["schema"], "psprecomp.boot-report.v1")
                    self.assertEqual(report["stop_reason"], "input_rejected")

    def test_failed_invocation_cannot_leave_a_stale_report(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            output = root / "report"
            output.mkdir()
            stale = output / "last_run_report.json"
            stale.write_text('{"schema":"old-trusted-looking-report"}\n', encoding="utf-8")
            completed, _ = self.invoke(root, "not a handoff\n", 1, output=output)
            self.assertEqual(completed.returncode, 1, completed.stderr)
            self.assertTrue(stale.is_file(), "failed run did not produce a rejection report")
            report = json.loads(stale.read_text(encoding="utf-8"))
            self.assertEqual(report["schema"], "psprecomp.boot-report.v1")
            self.assertEqual(report["stop_reason"], "input_rejected")
            self.assertFalse(report["boot_complete"])

    def test_rejects_report_output_aliases_without_mutating_boot_images(self) -> None:
        # The runtime publishes its starting report before loading images, so an
        # image which aliases that report must be rejected during preflight.
        # Exercise both the obvious same pathname and an NTFS hard-link alias.
        payload = guest_words(0x00000000, 0x00000000)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            direct_image = root / "last_run_report.json"
            direct_image.write_bytes(payload)
            direct_digest = hashlib.sha256(direct_image.read_bytes()).hexdigest()
            os.link(root / "image.bin", root / "dispatch_misses.log")
            cases = {
                "same-path": self.manifest([
                    self.image_record(RAM_BASE, size, direct_digest,
                                      "last_run_report.json")]),
                "hard-link": self.manifest([
                    self.image_record(RAM_BASE, size, digest, "image.bin")]),
                "malformed-with-image-alias": self.manifest([
                    self.image_record(RAM_BASE, size, digest, "image.bin")],
                    extra=['unknown_record "must preserve image on parse failure too"']),
                "malformed-before-personalized-alias": self.manifest([
                    'personalization malformed',
                    self.image_record(RAM_BASE, size, digest, "image.bin")
                    .replace('image ', 'personalized_image ', 1)]),
            }
            for name, manifest in cases.items():
                with self.subTest(name=name):
                    completed, _ = self.invoke(root, manifest, 1, output=root)
                    self.assertEqual(completed.returncode, 1, completed.stderr)
                    self.assertEqual(
                        hashlib.sha256((root / "image.bin").read_bytes()).hexdigest(),
                        digest, "rejected output alias modified its boot image")
                    self.assertEqual(
                        hashlib.sha256(direct_image.read_bytes()).hexdigest(),
                        direct_digest, "rejected direct alias modified its boot image")

    def test_first_rejected_memory_access_preserves_delay_exception_state(self) -> None:
        # A real load to currently unsupported MMIO in a taken branch's delay.
        # The report must identify the load PC, not misidentify the new handler PC.
        payload = guest_words(0x3C08BC00, 0x10000001, 0x8D090000, 0x00000000)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            completed, output = self.invoke(
                root, self.manifest([self.image_record(RAM_BASE, size, digest)]), 20)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
        self.assertEqual(report["stop_reason"], "memory_access_rejected")
        self.assertEqual(report["first_failure"]["pc"], "0x08000008")
        self.assertEqual(report["first_failure"]["word"], "0x8d090000")
        self.assertEqual(report["first_failure"]["address"], "0xbc000000")
        self.assertEqual(report["main"]["cop0"]["epc"], "0x08000004")
        self.assertEqual(report["main"]["cop0"]["cause"], "0x8000001c")
        self.assertTrue(report["main"]["pending_exception"])

    def test_cache14_profile_drives_real_cache_visibility_through_observer(self) -> None:
        # Dirty cached A; observe stale K1; indexed writeback/invalidate;
        # observe writeback, mutate K1, then prove K0 refills the mutation.
        payload = guest_words(
            0x3C088800, 0x35081000, 0x24091234, 0xAD090000,
            0x3C0AA800, 0x354A1000, 0x8D4B0000, 0xBD140000,
            0x8D4C0000, 0xAD400000, 0x8D0D0000, 0x00000000,
        )
        for enabled in (False, True):
            with self.subTest(enabled=enabled), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                digest, size = self.write_image(root, "image.bin", payload)
                data_digest, data_size = self.write_image(root, "data.bin", bytes(64))
                extra = ['stop_before 0x0800002c "after CACHE14 visibility checks"']
                if enabled:
                    extra.append('cache14_profile "psp-1000-hw-cache14-20260906"')
                manifest = self.manifest([
                    self.image_record(RAM_BASE, size, digest),
                    self.image_record(RAM_BASE + 0x1000, data_size, data_digest, "data.bin"),
                ], extra=extra)
                completed, output = self.invoke(root, manifest, 100)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                self.assertEqual(report["main"]["gpr"][11], "0x00000000")
                if enabled:
                    self.assertEqual(report["stop_reason"], "stop_before")
                    self.assertEqual(report["retired_instructions"], 11)
                    self.assertEqual(report["main"]["gpr"][12], "0x00001234")
                    self.assertEqual(report["main"]["gpr"][13], "0x00000000")
                    self.assertEqual(report["cache14_profile"], "psp-1000-hw-cache14-20260906")
                    cache = [a for t in report["trace"] for a in t["accesses"] if a["kind"] == "cache"]
                    self.assertEqual(len(cache), 1)
                    self.assertTrue(cache[0]["accepted"])
                    self.assertEqual(cache[0]["value"], "0x00000014")
                else:
                    self.assertEqual(report["retired_instructions"], 7)
                    self.assertEqual(report["main"]["pc"], "0x0800001c")
                    self.assertNotIn("cache14_profile", report)

    def test_cache18_cached_alias_profile_preserves_retained_data_and_bus_visibility(self) -> None:
        # KU0 target; CACHE18; uncached backing mutation; K0 indexed cleanup.
        payload = guest_words(0x3C080800, 0x35081000, 0x3C0AA800, 0x354A1000,
                              0x8D090000, 0xBD180000, 0xAD400000, 0x8D0C0000,
                              0x3C0E8800, 0x35CE1000, 0xBDD40000, 0x8D4D0000, 0)
        for alias in (False, True):
            with self.subTest(alias=alias), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                digest, size = self.write_image(root, "image.bin", payload)
                data_digest, data_size = self.write_image(root, "data.bin", guest_words(*([0x1234] * 16)))
                profile = "main-cache18-cached-alias-v2" if alias else "psp-1000-hw-cache18-20260906"
                result, output = self.invoke(root, self.manifest([
                    self.image_record(RAM_BASE, size, digest),
                    self.image_record(RAM_BASE + 0x1000, data_size, data_digest, "data.bin")], extra=[
                    f'cache18_profile "{profile}"',
                    'cache14_profile "psp-1000-hw-cache14-20260906"',
                    'config 0x480 "explicit cached-alias contract"',
                    'stop_before 0x08000030 "after physical writeback witness"']), 32)
                self.assertEqual(result.returncode, 2, result.stderr)
                report = json.loads((output / "last_run_report.json").read_bytes())
                if alias:
                    self.assertEqual(report["stop_reason"], "stop_before")
                    self.assertEqual(report["retired_instructions"], 12)
                    self.assertEqual(report["main"]["gpr"][12:14], ["0x00001234"] * 2)
                    self.assertIn("hardware CACHE18 KU0 behavior unmeasured", report["cache18_alias_evidence"])
                else:
                    self.assertEqual(report["retired_instructions"], 5)
                    self.assertEqual(report["main"]["pc"], "0x08000014")
                    self.assertNotIn("cache18_alias_evidence", report)

    def test_cache18_profile_marks_retained_clean_line_dirty(self) -> None:
        # Clean T hit; exact canonical CACHE18 displacement; mutate backing;
        # cached T remains, and indexed writeback must overwrite the mutation.
        payload = guest_words(
            0x3C088800, 0x35081000, 0x3C0AA800, 0x354A1000,
            0x8D090000, 0x250BFFC5, 0xBD78003F, 0xAD400000,
            0x8D0C0000, 0xBD140000, 0x8D4D0000, 0,
        )
        for enabled in (False, True):
            with self.subTest(enabled=enabled), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                digest, size = self.write_image(root, "image.bin", payload)
                data_digest, data_size = self.write_image(
                    root, "data.bin", guest_words(*([0x1234] * 16)))
                extra = ['stop_before 0x0800002c "after CACHE18 dirty retention checks"',
                         'cache14_profile "psp-1000-hw-cache14-20260906"']
                if enabled:
                    extra.append('cache18_profile "psp-1000-hw-cache18-20260906"')
                manifest = self.manifest([
                    self.image_record(RAM_BASE, size, digest),
                    self.image_record(RAM_BASE + 0x1000, data_size, data_digest, "data.bin"),
                ], extra=extra)
                completed, output = self.invoke(root, manifest, 100)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                self.assertEqual(report["main"]["gpr"][9], "0x00001234")
                if enabled:
                    self.assertEqual(report["stop_reason"], "stop_before")
                    self.assertEqual(report["retired_instructions"], 11)
                    self.assertEqual(report["main"]["gpr"][12:14], ["0x00001234"] * 2)
                    self.assertEqual(report["cache18_profile"], "psp-1000-hw-cache18-20260906")
                    cache = [a for t in report["trace"] for a in t["accesses"] if a["kind"] == "cache"]
                    self.assertEqual([a["value"] for a in cache], ["0x00000018", "0x00000014"])
                    self.assertTrue(all(a["accepted"] for a in cache))
                else:
                    self.assertEqual(report["retired_instructions"], 6)
                    self.assertEqual(report["main"]["pc"], "0x08000018")
                    self.assertNotIn("cache18_profile", report)

    def test_exception_control_profile_keeps_banks_and_delay_slot_distinct(self) -> None:
        # The guest initializes all three control latches, then installs data25
        # in a JR delay slot. Reads after the return must see distinct banks.
        payload = guest_words(
            0x40C0C800, 0x3C048800, 0x34840100, 0x40C44800,
            0x40C09000, 0x34850040, 0x40C59000, 0x34860080,
            0x3C1F0800, 0x37FF0034, 0x03E00008, 0x4086C800,
            0x00000000, 0x4008C800, 0x4049C800, 0x00000000)
        profile = "exceptionman-main-cop0-init-v1"
        profile_line = f'exception_control "{profile}"'
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            image = self.image_record(RAM_BASE, size, digest)
            previous = None
            for _ in range(2):
                completed, output = self.invoke(root, self.manifest([image], extra=[
                    profile_line, 'stop_before 0x0800003c "after firmware-owned control writes"']), 100)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report_bytes = (output / "last_run_report.json").read_bytes()
                report = json.loads(report_bytes)
                self.assertEqual(report["stop_reason"], "stop_before")
                self.assertEqual(report["retired_instructions"], 14)
                self.assertEqual(report["main"]["pc"], "0x0800003c")
                self.assertEqual(report["main"]["gpr"][8], "0x88000180")
                self.assertEqual(report["main"]["gpr"][9], "0x00000000")
                self.assertEqual(report["main"]["cop0"]["ebase"], "0x88000180")
                cop0 = report["main"]["cop0"]
                self.assertEqual(cop0["exception_control_profile"], profile)
                self.assertTrue(cop0["exception_base_valid"])
                for index, value in ((9, "0x88000100"), (18, "0x88000140"), (25, "0x00000000")):
                    self.assertEqual(cop0[f"control{index}"], value)
                    self.assertTrue(cop0[f"control{index}_valid"])
                self.assertEqual(report["exception_control_profile"], profile)
                self.assertIn("no reset seeds", report["exception_control_evidence"])
                initial = report["trace"][0]["before"]["cop0"]
                for name in ("exception_base_valid", "control9_valid", "control18_valid", "control25_valid"):
                    self.assertFalse(initial[name], f"{name} was seeded before guest execution")
                if previous is not None:
                    self.assertEqual(report_bytes, previous)
                previous = report_bytes
            completed, output = self.invoke(root, self.manifest([image]), 100)
            report = json.loads((output / "last_run_report.json").read_bytes())
            self.assertEqual(completed.returncode, 2, completed.stderr)
            self.assertEqual(report["retired_instructions"], 0)
            self.assertEqual(report["first_failure"]["word"], "0x40c0c800")
            self.assertNotIn("exception_control_profile", report)
            for lines in ([profile_line, profile_line], ['exception_control "unknown"'],
                          ['exception_control ""'], [profile_line + ' trailing']):
                with self.subTest(lines=lines):
                    completed, output = self.invoke(root, self.manifest([image], extra=lines), 1)
                    self.assertEqual(completed.returncode, 1, completed.stderr)
                    self.assertEqual(json.loads((output / "last_run_report.json").read_bytes())["stop_reason"], "input_rejected")

    def test_interrupt_control_profile_records_actual_control14_and_control15_ctc0(self) -> None:
        # Exact reached CTC0 forms from 6.61 InterruptMan: CTC0 v1,control14
        # stores SP_KERNEL and CTC0 zero,control15 stores the zero user stack.
        payload = guest_words(
            0x3C038802, 0x34638400, 0x40C37000, 0x40C07800, 0x00000000)
        profile = "interruptman-main-cop0-init-v1"
        profile_line = f'interrupt_control_profile "{profile}"'
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            image = self.image_record(RAM_BASE, size, digest)
            previous = None
            for _ in range(2):
                completed, output = self.invoke(root, self.manifest([image], extra=[
                    'interrupt_control 0 "explicit disabled IRQ latch"',
                    profile_line,
                    'stop_before 0x08000010 "after InterruptMan control14/control15 writes"']), 32)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report_bytes = (output / "last_run_report.json").read_bytes()
                report = json.loads(report_bytes)
                self.assertEqual(report["stop_reason"], "stop_before")
                self.assertEqual(report["retired_instructions"], 4)
                self.assertEqual(report["main"]["pc"], "0x08000010")
                self.assertFalse(report["main"]["pending_exception"])
                self.assertTrue(report["main"]["interrupt_control_valid"])
                self.assertFalse(report["main"]["interrupt_control_enabled"])
                cop0 = report["main"]["cop0"]
                self.assertEqual(cop0["interrupt_control_profile"], profile)
                self.assertEqual(cop0["control14"], "0x88028400")
                self.assertTrue(cop0["control14_valid"])
                self.assertEqual(cop0["control15"], "0x00000000")
                self.assertTrue(cop0["control15_valid"])
                self.assertEqual(report["interrupt_control_profile"], profile)
                self.assertIn("0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f",
                              report["interrupt_control_profile_evidence"])
                self.assertIn("SP_KERNEL", report["interrupt_control_profile_evidence"])
                self.assertIn("not reset state", report["interrupt_control_profile_evidence"])
                initial = report["trace"][0]["before"]["cop0"]
                self.assertEqual(initial["interrupt_control_profile"], profile)
                self.assertFalse(initial["control14_valid"])
                self.assertFalse(initial["control15_valid"])
                if previous is not None:
                    self.assertEqual(report_bytes, previous)
                previous = report_bytes
            completed, output = self.invoke(root, self.manifest([image], extra=[
                'interrupt_control 0 "explicit disabled IRQ latch"']), 32)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_bytes())
            self.assertEqual(report["retired_instructions"], 2)
            self.assertEqual(report["first_failure"]["pc"], "0x08000008")
            self.assertEqual(report["first_failure"]["word"], "0x40c37000")
            self.assertNotIn("interrupt_control_profile", report)
            for read_word, register_name in ((0x40437000, "control14"), (0x40407800, "control15")):
                with self.subTest(read=register_name):
                    read_payload = guest_words(
                        0x3C038802, 0x34638400, 0x40C37000, 0x40C07800,
                        read_word, 0x00000000)
                    read_digest, read_size = self.write_image(root, f"{register_name}.bin", read_payload)
                    read_image = self.image_record(RAM_BASE, read_size, read_digest, f"{register_name}.bin")
                    completed, output = self.invoke(root, self.manifest([read_image], extra=[
                        'interrupt_control 0 "explicit disabled IRQ latch"', profile_line]), 32)
                    self.assertEqual(completed.returncode, 2, completed.stderr)
                    read_report = json.loads((output / "last_run_report.json").read_bytes())
                    self.assertEqual(read_report["first_failure"]["pc"], "0x08000010")
                    self.assertEqual(read_report["first_failure"]["word"], f"0x{read_word:08x}")
                    self.assertIn("read", read_report["main"]["fault"].get("message", "").lower())
            completed, output = self.invoke(root, self.manifest([image], extra=[
                'interrupt_control 1 "enabled IRQ latch"', profile_line]), 32)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_bytes())
            self.assertEqual(report["retired_instructions"], 2)
            self.assertEqual(report["first_failure"]["pc"], "0x08000008")
            self.assertEqual(report["first_failure"]["word"], "0x40c37000")
            self.assertEqual(report["main"]["cop0"]["interrupt_control_profile"], profile)

    def test_count_clock_replays_busy_loop_with_explicit_seed(self) -> None:
        # The captured leaf between MFC0 reads is SW/MOVE and 1000 iterations
        # of ADDIU/BNEZ/NOP. Its measured delta is 5001, versus 3003 retired
        # instructions. This crosses parser, scheduler, interpreter and report.
        payload = guest_words(
            0x3C040801, 0x240503E8, 0x40084800, 0xAC880018,
            0x00A04825, 0x2529FFFF, 0x1520FFFE, 0x00000000,
            0x400A4800, 0xAC8A0024, 0x00000000)
        profile = "psp-1000-main-active-count-functional-v1"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            image = self.image_record(RAM_BASE, size, digest)
            boundary = 'stop_before 0x08000028 "after Count loop"'
            for seed in (0, 0xFFFFFFFF):
                with self.subTest(seed=seed):
                    record = f'count_clock "{profile}" 0x{seed:08x} "synthetic test epoch, not reset"'
                    previous = None
                    for _ in range(2):
                        completed, output = self.invoke(
                            root, self.manifest([image], extra=[record, boundary]), 10000)
                        self.assertEqual(completed.returncode, 2, completed.stderr)
                        report_bytes = (output / "last_run_report.json").read_bytes()
                        report = json.loads(report_bytes)
                        self.assertEqual(report["stop_reason"], "stop_before")
                        self.assertEqual(report["retired_instructions"], 3007)
                        self.assertEqual(report["main"]["gpr"][8], f"0x{(seed + 2) & 0xFFFFFFFF:08x}")
                        self.assertEqual(report["main"]["gpr"][10], f"0x{(seed + 5003) & 0xFFFFFFFF:08x}")
                        self.assertEqual(report["main"]["cycle"], 5005)
                        self.assertEqual(report["main"]["count_active_cycles"], 5005)
                        self.assertTrue(report["main"]["count_active_cycles_valid"])
                        self.assertEqual(report["count_clock_profile"], profile)
                        self.assertEqual(report["count_seed"], f"0x{seed:08x}")
                        self.assertIn("uncalibrated", report["count_clock_evidence"])
                        if previous is not None:
                            self.assertEqual(report_bytes, previous)
                        previous = report_bytes
            completed, output = self.invoke(root, self.manifest([image]), 10000)
            report = json.loads((output / "last_run_report.json").read_bytes())
            self.assertEqual(completed.returncode, 2, completed.stderr)
            self.assertEqual(report["retired_instructions"], 2)
            self.assertEqual(report["first_failure"]["word"], "0x40084800")
            self.assertNotIn("count_clock_profile", report)
            self.assertNotIn("count_active_cycles", report["main"])
            valid = f'count_clock "{profile}" 0 "synthetic epoch"'
            invalid_records = [
                [f'count_clock "{profile}" 0 ""'],
                [f'count_clock "{profile}" 0 "   "'],
                [f'count_clock "{profile}" 0x100000000 "overflow"'],
                ['count_clock "unknown" 0 "test"'],
                ['count_clock "" 0 "test"'],
                [f'count_clock "{profile}"'],
                [valid + ' trailing'],
                [valid, valid],
            ]
            for extra in invalid_records:
                with self.subTest(extra=extra):
                    completed, output = self.invoke(root, self.manifest([image], extra=extra), 1)
                    self.assertEqual(completed.returncode, 1, completed.stderr)
                    report = json.loads((output / "last_run_report.json").read_bytes())
                    self.assertEqual(report["stop_reason"], "input_rejected")


    def test_count_compare_profile_executes_compare_write_and_reports_state(self) -> None:
        payload = guest_words(
            0x24020010,  # addiu v0,zero,0x10
            0x40825800,  # mtc0 v0,Compare
            0x00000000,
        )
        count_profile = "psp-1000-main-active-count-functional-v1"
        count_compare_profile = "interruptman-main-count-compare-functional-v1"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "count-compare.bin", payload)
            image = self.image_record(RAM_BASE, size, digest, "count-compare.bin")
            records = [
                f'count_clock "{count_profile}" 0 "synthetic test epoch, not reset"',
                f'count_compare_profile "{count_compare_profile}"',
                'stop_before 0x08000008 "after Compare write"',
            ]
            completed, output = self.invoke(root, self.manifest([image], extra=records), 8)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
            cop0 = report["main"]["cop0"]
            self.assertEqual(report["stop_reason"], "stop_before")
            self.assertEqual(report["retired_instructions"], 2)
            self.assertEqual(report["count_compare_profile"], count_compare_profile)
            self.assertIn("timer pending unknown", report["count_compare_evidence"])
            self.assertEqual(cop0["count_compare_profile"], count_compare_profile)
            self.assertTrue(cop0["count_epoch_valid"])
            self.assertEqual(cop0["compare"], "0x00000010")
            self.assertTrue(cop0["compare_valid"])
            self.assertTrue(cop0["timer_pending_valid"])
            self.assertFalse(cop0["timer_pending"])
            self.assertTrue(cop0["timer_deadline_valid"])
            self.assertEqual(cop0["timer_deadline_active_cycle"], 16)
            self.assertTrue(report["main"]["cop0"]["cause_effective_known"])

            missing_clock, missing_output = self.invoke(
                root,
                self.manifest([image], extra=[
                    f'count_compare_profile "{count_compare_profile}"']),
                1, output=root / "missing-clock")
            self.assertEqual(missing_clock.returncode, 1, missing_clock.stderr)
            missing_report = json.loads(
                (missing_output / "last_run_report.json").read_text(encoding="utf-8"))
            self.assertEqual(missing_report["stop_reason"], "input_rejected")

    def test_config_read_requires_explicit_seed(self) -> None:
        payload = guest_words(0x40088000, 0)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            image = self.image_record(RAM_BASE, size, digest)
            completed, output = self.invoke(root, self.manifest([image], extra=[
                'config 0x480 "reviewed Main Config sample; not cold reset"',
                'stop_before 0x08000004 "after actual MFC0 Config"']), 2)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding='utf-8'))
            self.assertEqual(report["retired_instructions"], 1)
            self.assertEqual(report["main"]["gpr"][8], "0x00000480")
            self.assertEqual(report["config_seed"], "0x00000480")
            completed, output = self.invoke(root, self.manifest([image]), 2)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding='utf-8'))
            self.assertEqual(report["retired_instructions"], 0)
            self.assertIsNone(report["config_seed"])

    def test_register24_read_requires_explicit_seed(self) -> None:
        payload = guest_words(0x4018C000, 0)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            image = self.image_record(RAM_BASE, size, digest)
            for seed in (0xEC400000, 0x12345678):
                completed, output = self.invoke(root, self.manifest([image], extra=[
                    f'cp0_register24 0x{seed:08x} "explicit diagnostic input; not reset"',
                    'stop_before 0x08000004 "after actual register 24 read"']), 2)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                self.assertEqual(report["retired_instructions"], 1)
                self.assertEqual(report["main"]["gpr"][24], f"0x{seed:08x}")
                self.assertEqual(report["main"]["cop0"]["register24"], f"0x{seed:08x}")
                self.assertTrue(report["main"]["cop0"]["register24_valid"])
                self.assertEqual(report["cp0_register24_seed"], f"0x{seed:08x}")
            completed, output = self.invoke(root, self.manifest([image]), 2)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
            self.assertEqual(report["retired_instructions"], 0)
            self.assertEqual(report["main"]["gpr"][24], "0x00000000")
            self.assertEqual(report["main"]["fault"]["kind"], 7)
            self.assertNotIn("cp0_register24_seed", report)
            self.assertNotIn("register24", report["main"]["cop0"])

    def test_zero_tag_writes_preserve_unsupported_cache_boundary(self) -> None:
        # The real zero writes establish state; indexed CACHE1 still requires
        # its separately qualified device policy.
        payload = guest_words(0x4080E000, 0x4080E800, 0xBC010000)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            image = self.image_record(RAM_BASE, size, digest)
            completed, output = self.invoke(root, self.manifest([image]), 4)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
            self.assertEqual(report["retired_instructions"], 2)
            self.assertEqual(report["first_failure"]["word"], "0xbc010000")
            for name in ("tag_lo", "tag_hi"):
                self.assertEqual(report["main"]["cop0"][name], "0x00000000")
                self.assertTrue(report["main"]["cop0"][name + "_valid"])

    def test_explicit_icache_profile_executes_guest_zero_tag_pair(self) -> None:
        payload = guest_words(0x4080E000, 0x4080E800, 0xBC010000, 0xBC030000, 0)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            image = self.image_record(RAM_BASE, size, digest)
            for enabled in (False, True):
                extra = ['config 0x480 "explicit observed Main Config"',
                         'interrupt_control 0 "explicit disabled IRQ latch"',
                         'stop_before 0x08000010 "after exact zero-tag cache pair"']
                if enabled:
                    extra.append('icache_index_profile "psp-1000-hw-icache-index-20260906"')
                completed, output = self.invoke(root, self.manifest([image], extra=extra), 8)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                self.assertEqual(report["retired_instructions"], 4 if enabled else 2)
                if enabled:
                    self.assertEqual(report["icache_index_profile"], "psp-1000-hw-icache-index-20260906")
                    self.assertIn("7b37fc73b985f958b0e02fc93f72115d030be8ff120ac1211291812a91e5af25",
                                  report["icache_index_evidence"])
                else:
                    self.assertNotIn("icache_index_profile", report)
                    self.assertEqual(report["first_failure"]["word"], "0xbc010000")

    def test_explicit_cache4_profile_retires_zero_tag_guest_instruction(self) -> None:
        payload = guest_words(0x4080E000, 0x4080E800, 0xBC040000, 0)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            image = self.image_record(RAM_BASE, size, digest)
            for enabled in (False, True):
                extra = ['config 0x480 "explicit observed Main Config"',
                         'interrupt_control 0 "explicit disabled IRQ latch"',
                         'stop_before 0x0800000c "after exact zero-tag CACHE4"']
                if enabled:
                    extra.append('cache4_profile "psp-1000-hw-cache4-20260907"')
                completed, output = self.invoke(root, self.manifest([image], extra=extra), 8)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                self.assertEqual(report["retired_instructions"], 3 if enabled else 2)
                if enabled:
                    self.assertEqual(report["stop_reason"], "stop_before")
                    self.assertEqual(report["cache4_profile"], "psp-1000-hw-cache4-20260907")
                    self.assertIn("HW-ICACHE-CACHE4-001-20260907", report["cache4_evidence"])
                    self.assertIn("Config I-cache span 0x4000", report["cache4_evidence"])
                    self.assertIn("e749f102a372b06df2075b5c11c9b8b3197445bc5ed69f45c8677eb8a46eccc4",
                                  report["cache4_evidence"])
                    cache = [a for t in report["trace"] for a in t["accesses"] if a["kind"] == "cache"]
                    self.assertEqual(len(cache), 1)
                    self.assertTrue(cache[0]["accepted"])
                    self.assertEqual(cache[0]["value"], "0x00000004")
                else:
                    self.assertNotIn("cache4_profile", report)
                    self.assertEqual(report["first_failure"]["word"], "0xbc040000")

    def test_cache1a_profile_writes_back_dirty_k0_ram_line(self) -> None:
        # Dirty a cached K0 RAM line, observe the old backing value through K1,
        # then execute the actual CACHE1A word from the hardware probe surface.
        # The post-CACHE K1 read proves the native profile reaches the memory
        # policy rather than only accepting the manifest identity.
        payload = guest_words(
            0x4080E000, 0x4080E800, 0x3C0C8800, 0x358C1000,
            0x3C0AA800, 0x354A1000, 0x3C09A1A2, 0x3529A3A4,
            0xAD890000, 0x8D4B0000, 0xBD9A0000, 0x8D4D0000,
            0x00000000,
        )
        profile = "psp-1000-hw-cache1a-20260907"
        raw_sha256 = "432f3083ec08ba6aeb90d06f5a8aa677928e0ddc9fdb7556078596da72d030d5"
        backing_seed = 0x01020304
        dirty_value = 0xA1A2A3A4
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            data_digest, data_size = self.write_image(
                root, "data.bin", guest_words(backing_seed, *([0] * 15)))
            image = self.image_record(RAM_BASE, size, digest)
            data = self.image_record(RAM_BASE + 0x1000, data_size, data_digest, "data.bin")
            for enabled in (False, True):
                extra = ['config 0x480 "explicit observed Main Config"',
                         'interrupt_control 0 "explicit disabled IRQ latch"',
                         'stop_before 0x08000030 "after exact K0 CACHE1A writeback"']
                if enabled:
                    extra.append(f'cache1a_profile "{profile}"')
                completed, output = self.invoke(root, self.manifest([image, data], extra=extra), 32)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                self.assertEqual(report["main"]["gpr"][11], f"0x{backing_seed:08x}")
                if enabled:
                    self.assertEqual(report["stop_reason"], "stop_before")
                    self.assertEqual(report["retired_instructions"], 12)
                    self.assertEqual(report["main"]["gpr"][13], f"0x{dirty_value:08x}")
                    self.assertEqual(report["cache1a_profile"], profile)
                    self.assertIn(raw_sha256, report["cache1a_evidence"])
                    self.assertIn("Config D-cache span 0x4000", report["cache1a_evidence"])
                    cache = [a for t in report["trace"] for a in t["accesses"] if a["kind"] == "cache"]
                    self.assertEqual(len(cache), 1)
                    self.assertTrue(cache[0]["accepted"])
                    self.assertEqual(cache[0]["value"], "0x0000001a")
                    loads = [a for t in report["trace"] for a in t["accesses"]
                             if a["kind"] == "load" and a["address"] == "0xa8001000"]
                    self.assertEqual([load["value"] for load in loads],
                                     [f"0x{backing_seed:08x}", f"0x{dirty_value:08x}"])
                else:
                    self.assertEqual(report["retired_instructions"], 10)
                    self.assertEqual(report["first_failure"]["word"], "0xbd9a0000")
                    self.assertNotIn("cache1a_profile", report)
                    self.assertNotIn("cache1a_evidence", report)


    def test_cache1b_profile_writes_back_and_invalidates_dirty_k0_ram_line(self) -> None:
        # Execute the reached-form CACHE1B word as a not-taken BNE delay slot
        # with EA target+0x2c. A dirty K0 line must be written back, then
        # invalidated so a later K0 read refills the K1-poisoned backing value.
        payload = guest_words(
            0x4080E000, 0x4080E800, 0x3C0C8800, 0x358C1000,
            0x3C0AA800, 0x354A1000, 0x3C09A1A2, 0x3529A3A4,
            0xAD890000, 0x8D4B0000, 0x2584006C, 0x00802825,
            0x14850001, 0xBC9BFFC0, 0x8D4D0000, 0x3C0E5556,
            0x35CE5758, 0xAD4E0000, 0x8D8F0000, 0x00000000,
        )
        profile = "psp-1000-hw-cache1b-20260907"
        raw_sha256 = "b59cfa9e2000f7cebf02eb033dd33d5342eac973498b882a16b568ce49f0fbe2"
        backing_seed = 0x01020304
        dirty_value = 0xA1A2A3A4
        poison_value = 0x55565758
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            data_digest, data_size = self.write_image(
                root, "data.bin", guest_words(backing_seed, *([0] * 15)))
            image = self.image_record(RAM_BASE, size, digest)
            data = self.image_record(RAM_BASE + 0x1000, data_size, data_digest, "data.bin")
            for enabled in (False, True):
                extra = ['config 0x480 "explicit observed Main Config"',
                         'interrupt_control 0 "explicit disabled IRQ latch"',
                         'stop_before 0x0800004c "after exact K0 CACHE1B refill"']
                if enabled:
                    extra.append(f'cache1b_profile "{profile}"')
                completed, output = self.invoke(root, self.manifest([image, data], extra=extra), 64)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                self.assertEqual(report["main"]["gpr"][11], f"0x{backing_seed:08x}")
                if enabled:
                    self.assertEqual(report["stop_reason"], "stop_before")
                    self.assertEqual(report["retired_instructions"], 19)
                    self.assertEqual(report["main"]["gpr"][13], f"0x{dirty_value:08x}")
                    self.assertEqual(report["main"]["gpr"][15], f"0x{poison_value:08x}")
                    self.assertEqual(report["cache1b_profile"], profile)
                    self.assertIn(raw_sha256, report["cache1b_evidence"])
                    self.assertIn("Config0x480 D-cache span0x4000", report["cache1b_evidence"])
                    self.assertIn("measured offsets 0/0x2c/0x3c", report["cache1b_evidence"])
                    cache = [a for t in report["trace"] for a in t["accesses"] if a["kind"] == "cache"]
                    self.assertEqual(len(cache), 1)
                    self.assertTrue(cache[0]["accepted"])
                    self.assertEqual(cache[0]["value"], "0x0000001b")
                    loads = [a for t in report["trace"] for a in t["accesses"]
                             if a["kind"] == "load" and a["address"] in ("0xa8001000", "0x88001000")]
                    self.assertEqual([load["value"] for load in loads],
                                     [f"0x{backing_seed:08x}", f"0x{dirty_value:08x}",
                                      f"0x{poison_value:08x}"])
                else:
                    self.assertEqual(report["retired_instructions"], 13)
                    self.assertEqual(report["first_failure"]["pc"], "0x08000034")
                    self.assertEqual(report["first_failure"]["word"], "0xbc9bffc0")
                    self.assertNotIn("cache1b_profile", report)
                    self.assertNotIn("cache1b_evidence", report)

    def test_cache1b_bfc_profile_admits_boot_data_scratch_lines_as_misses(self) -> None:
        # HW-CACHE1B-BFC-001. sceKernelL1DcacheWritebackInvalidateRange issues
        # four CACHE 0x1B words against the staged memlmd A00 boot-data
        # scratch. Each is a checked miss: accepted, touching nothing.
        payload = guest_words(
            0x4080E000, 0x4080E800, 0x3C04BFC0, 0x34840A00,
            0xBC9B0000, 0xBC9B0040, 0xBC9B0080, 0xBC9B00C0,
            0x00000000,
        )
        profile = "psp-1000-hw-cache1b-20260907"
        bfc_profile = "psp-1000-hw-cache1b-bfc-miss-20260912"
        bfc_raw_sha256 = "579f6b3928fd0301c3ed380252db1db29275b02947ee1a32800fcc5d8c7631d9"
        bfc_prx_sha256 = "2e64b56ff04d933977e9f2f5c0c63565cde33d0ca135ef0254ad9cab96d1c060"
        scratch = ('boot_data_scratch 0xa00 0x164 '
                   '"memlmd-01g-a00-guest-written-scratch-v1" '
                   '"uOFW memlmd unsign A14 copy, A00 header and 164-byte cleanup"')
        lines = ("0xbfc00a00", "0xbfc00a40", "0xbfc00a80", "0xbfc00ac0")
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            window_hash, window_size = self.write_image(
                root, "bootdata.bin", self.boot_data_window_payload())
            image = self.image_record(RAM_BASE, size, digest)
            for enabled in (False, True):
                extra = ['config 0x480 "explicit observed Main Config"',
                         'interrupt_control 0 "explicit disabled IRQ latch"',
                         self.boot_data_window_record(window_size, window_hash),
                         scratch,
                         f'cache1b_profile "{profile}"',
                         f'stop_before 0x{RAM_BASE + 32:08x} "after the four scratch CACHE1B words"']
                if enabled:
                    extra.append(f'cache1b_bfc_profile "{bfc_profile}"')
                completed, output = self.invoke(root, self.manifest([image], extra=extra), 64)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                cache = [a for t in report["trace"] for a in t["accesses"] if a["kind"] == "cache"]
                if enabled:
                    self.assertEqual(report["stop_reason"], "stop_before")
                    self.assertEqual(report["retired_instructions"], 8)
                    self.assertIsNone(report["first_failure"])
                    self.assertEqual(report["cache1b_bfc_profile"], bfc_profile)
                    for marker in (bfc_raw_sha256, bfc_prx_sha256, "HW-CACHE1B-BFC-001",
                                   "containing-line set-index geometry inference",
                                   "docs/hardware-results/HW-CACHE1B-ENABLED-LATCH-20260908.md",
                                   "boot-data scratch byte knownness"):
                        self.assertIn(marker, report["cache1b_bfc_evidence"])
                    self.assertIn(
                        "operand forms outside K0 Main RAM and the qualified BootRom memlmd A00 scratch class",
                        report["cache1b_evidence"])
                    self.assertEqual([a["address"] for a in cache], list(lines))
                    self.assertTrue(all(a["accepted"] for a in cache))
                    self.assertEqual([a["value"] for a in cache], ["0x0000001b"] * 4)
                    self.assertFalse(report["boot_data_scratch"]["initial_bytes_known"])
                else:
                    self.assertEqual(report["stop_reason"], "memory_access_rejected")
                    self.assertEqual(report["retired_instructions"], 4)
                    self.assertEqual(report["first_failure"]["pc"], f"0x{RAM_BASE + 16:08x}")
                    self.assertEqual(report["first_failure"]["word"], "0xbc9b0000")
                    self.assertEqual(report["first_failure"]["address"], "0xbfc00a00")
                    self.assertEqual(
                        report["first_failure"]["detail"],
                        "CACHE data writeback-invalidate admits only K0 Main RAM containing lines")
                    self.assertEqual([a["address"] for a in cache], [lines[0]])
                    self.assertFalse(cache[0]["accepted"])
                    self.assertNotIn("cache1b_bfc_profile", report)
                    self.assertNotIn("cache1b_bfc_evidence", report)

    def test_cache1b_bfc_profile_requires_base_cache1b_and_exact_identity(self) -> None:
        bfc = 'cache1b_bfc_profile "psp-1000-hw-cache1b-bfc-miss-20260912"'
        base = 'cache1b_profile "psp-1000-hw-cache1b-20260907"'
        cases = {
            "missing-base": ([bfc], "requires the base cache1b hardware profile"),
            "unknown-identity": ([base, 'cache1b_bfc_profile "unmeasured"'],
                                 "unsupported cache1b boot-data scratch miss profile"),
            "duplicate": ([base, bfc, bfc], "unknown or duplicate boot record"),
        }
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", guest_words(0))
            images = [self.image_record(RAM_BASE, size, digest)]
            for name, (records, message) in cases.items():
                with self.subTest(name=name):
                    completed, _ = self.invoke(root, self.manifest(images, extra=records), 1)
                    self.assertEqual(completed.returncode, 1)
                    self.assertIn(message, completed.stderr.lower())

    def test_cache1b_memlmd_buffers_profile_admits_source_bounded_bfc_lines(self) -> None:
        # The memlmd source buffers cover BFC00280..BFC0030f and
        # BFC00340..BFC003f3. The new class extends the checked-miss admission
        # over those six lines while preserving the data visible through K1.
        payload = guest_words(
            0x4080E000, 0x4080E800,  # explicit zero TagLo/TagHi cache precondition
            0x3C04BFC0, 0x34840280,
            0x8C850000, 0xBC9B0000, 0x8C860000,
            0x24840040, 0x8C870000, 0xBC9B0000, 0x8C880000,
            0x24840040, 0x8C890000, 0xBC9B0000, 0x8C8A0000,
            0x24840040, 0x8C8B0000, 0xBC9B0000, 0x8C8C0000,
            0x24840040, 0x8C8D0000, 0xBC9B0000, 0x8C8E0000,
            0x24840040, 0x8C8F0000, 0xBC9B0000, 0x8C900000,
            0x00000000,
        )
        base_profile = "psp-1000-hw-cache1b-20260907"
        bfc_profile = "psp-1000-hw-cache1b-bfc-miss-20260912"
        buffers_profile = "memlmd-01g-bfc-buffers-checked-miss-v1"
        scratch = ('boot_data_scratch 0xa00 0x164 '
                   '"memlmd-01g-a00-guest-written-scratch-v1" '
                   '"uOFW memlmd unsign A14 copy, A00 header and 164-byte cleanup"')
        lines = [f"0xbfc00{offset:03x}" for offset in (0x280, 0x2c0, 0x300,
                                                        0x340, 0x380, 0x3c0)]
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            window_bytes = self.boot_data_window_payload()
            window_hash, window_size = self.write_image(root, "bootdata.bin", window_bytes)
            image = self.image_record(RAM_BASE, size, digest)
            extra = [
                'config 0x480 "explicit observed Main Config"',
                'interrupt_control 0 "explicit disabled IRQ latch"',
                self.boot_data_window_record(window_size, window_hash),
                scratch,
                f'cache1b_profile "{base_profile}"',
                f'cache1b_bfc_profile "{bfc_profile}"',
                f'stop_before 0x{RAM_BASE + len(payload):08x} "after source buffer CACHE1B lines"',
            ]
            for enabled in (False, True):
                run_extra = list(extra)
                if enabled:
                    run_extra.append(f'cache1b_memlmd_buffers_profile "{buffers_profile}"')
                completed, output = self.invoke(
                    root, self.manifest([image], extra=run_extra), 128)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                if not enabled:
                    self.assertEqual(report["stop_reason"], "memory_access_rejected")
                    self.assertEqual(report["first_failure"]["address"], "0xbfc00280")
                    self.assertNotIn("cache1b_memlmd_buffers_profile", report)
                    self.assertNotIn("cache1b_memlmd_buffers_evidence", report)
                    continue

        self.assertEqual(report["stop_reason"], "stop_before")
        self.assertEqual(report["cache1b_memlmd_buffers_profile"], buffers_profile)
        evidence = report["cache1b_memlmd_buffers_evidence"]
        for marker in ("HW-CACHE1B-BFC-001", "memlmd_02.c:161,167", "cleanup :448,450",
                       "[0x280,0x310)", "[0x340,0x3f4)",
                       "geometry and tag conclusion", "tag includes segment bits",
                       "full containing line required to fit the configured initial_size",
                       "no mapping, byte-knownness or seed-change claim"):
            self.assertIn(marker, evidence)
        cache = [a for item in report["trace"] for a in item["accesses"]
                 if a["kind"] == "cache"]
        self.assertEqual([a["address"] for a in cache], lines)
        self.assertTrue(all(a["accepted"] for a in cache))
        expected = [int.from_bytes(window_bytes[offset:offset + 4], "little")
                    for offset in (0x280, 0x2c0, 0x300, 0x340, 0x380, 0x3c0)]
        for (left, right), value in zip(((5, 6), (7, 8), (9, 10),
                                         (11, 12), (13, 14), (15, 16)), expected):
            self.assertEqual(report["main"]["gpr"][left], f"0x{value:08x}")
            self.assertEqual(report["main"]["gpr"][right], f"0x{value:08x}")
        self.assertEqual(report["boot_data_scratch"]["initial_bytes_known"], False)

    def test_cache1b_memlmd_buffers_profile_requires_bfc_and_base_profiles(self) -> None:
        buffers = 'cache1b_memlmd_buffers_profile "memlmd-01g-bfc-buffers-checked-miss-v1"'
        base = 'cache1b_profile "psp-1000-hw-cache1b-20260907"'
        bfc = 'cache1b_bfc_profile "psp-1000-hw-cache1b-bfc-miss-20260912"'
        cases = {
            "missing-base": ([buffers, bfc], "requires the base cache1b hardware profile"),
            "missing-bfc": ([base, buffers], "requires the cache1b boot-data scratch miss profile"),
            "unknown-identity": ([base, bfc,
                                   'cache1b_memlmd_buffers_profile "unmeasured"'],
                                  "unsupported memlmd cache1b bfc buffer checked-miss profile"),
            "duplicate": ([base, bfc, buffers, buffers], "unknown or duplicate boot record"),
        }
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", guest_words(0))
            image = self.image_record(RAM_BASE, size, digest)
            for name, (records, message) in cases.items():
                with self.subTest(name=name):
                    completed, _ = self.invoke(
                        root, self.manifest([image], extra=records), 1,
                        output=root / name)
                    self.assertEqual(completed.returncode, 1)
                    self.assertIn(message, completed.stderr.lower())

    def test_cache1b_scratch_tail_version_and_data_bounds(self) -> None:
        v1 = "memlmd-01g-bfc-buffers-checked-miss-v1"
        v2 = "memlmd-01g-bfc-buffers-and-scratch-tail-checked-miss-v2"
        prefix = [0x4080e000, 0x4080e800, 0x3c04bfc0, 0x34840b40]
        cases = [
            ("old-model", v1, [0xbc9b0000], "memory_access_rejected", "0xbfc00b40"),
            ("tail-miss", v2, [0xbc9b0000], "stop_before", None),
            ("unknown-byte", v2, [0xbc9b0000, 0x8c850000], "memory_access_rejected", "0xbfc00b40"),
            ("suffix-read", v2, [0xbc9b0000, 0x8c850024], "memory_access_rejected", "0xbfc00b64"),
            ("suffix-write", v2, [0xbc9b0000, 0xac800024], "memory_access_rejected", "0xbfc00b64"),
            ("suffix-operand", v2, [0xbc9b0024], "memory_access_rejected", "0xbfc00b64"),
            ("known-tail-word", v2,
             [0x3c081234, 0x35085678, 0xac880020, 0xbc9b0000, 0x8c890020], "stop_before", None),
        ]
        for name, profile, words, stop, address in cases:
            with self.subTest(name=name), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                payload = guest_words(*(prefix + words))
                digest, size = self.write_image(root, "image.bin", payload)
                window_hash, window_size = self.write_image(root, "bootdata.bin", self.boot_data_window_payload())
                extra = [
                    'config 0x480 "explicit Main Config"',
                    'interrupt_control 0 "explicit disabled latch"',
                    self.boot_data_window_record(window_size, window_hash),
                    'boot_data_scratch 0xa00 0x164 "memlmd-01g-a00-guest-written-scratch-v1" "source-bounded fixture"',
                    'cache1b_profile "psp-1000-hw-cache1b-20260907"',
                    'cache1b_bfc_profile "psp-1000-hw-cache1b-bfc-miss-20260912"',
                    f'cache1b_memlmd_buffers_profile "{profile}"',
                    f'stop_before 0x{RAM_BASE + size:08x} "after bounded cache program"',
                ]
                completed, output = self.invoke(root, self.manifest([self.image_record(RAM_BASE, size, digest)], extra=extra), 100)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                self.assertEqual(report["stop_reason"], stop)
                if address:
                    self.assertEqual(report["first_failure"]["address"], address)
                if profile == v2:
                    evidence = report["cache1b_memlmd_scratch_tail_evidence"]
                    for marker in ("Source/geometry inference", "not a new hardware measurement",
                                   "0xbfc00b40", "No line suffix translation", "byte-knownness change"):
                        self.assertIn(marker, evidence)
                else:
                    self.assertNotIn("cache1b_memlmd_scratch_tail_evidence", report)
                if name == "known-tail-word":
                    self.assertEqual(report["main"]["gpr"][9], "0x12345678")
                self.assertFalse(report["boot_data_scratch"]["initial_bytes_known"])

    def test_cache1b_scratch_tail_version_requires_declared_scratch(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", guest_words(0))
            extra = [
                'cache1b_profile "psp-1000-hw-cache1b-20260907"',
                'cache1b_bfc_profile "psp-1000-hw-cache1b-bfc-miss-20260912"',
                'cache1b_memlmd_buffers_profile "memlmd-01g-bfc-buffers-and-scratch-tail-checked-miss-v2"',
            ]
            completed, _ = self.invoke(root, self.manifest([self.image_record(RAM_BASE, size, digest)], extra=extra), 1)
            self.assertEqual(completed.returncode, 1)
            self.assertIn("requires the explicit a00 scratch range", completed.stderr.lower())

    def test_cache1b_scratch_tail_python_launcher_contract(self) -> None:
        # Exercise real argument admission/emission without the unavailable
        # legacy producer input tree. ONLY producer input preparation is a stub.
        from contextlib import redirect_stderr, redirect_stdout
        import importlib.util
        import io
        from unittest.mock import patch
        source = Path(__file__).resolve().parents[2] / "tools/boot/run_boot.py"
        spec = importlib.util.spec_from_file_location("scratch_tail_launcher_contract", source)
        launcher = importlib.util.module_from_spec(spec)
        with patch.object(sys, "path", sys.path[:]):
            spec.loader.exec_module(launcher)
        calls = []
        def producer_stub(target, args):
            calls.append(target)
            target.mkdir(exist_ok=False)
            manifest = target / "handoff.txt"
            manifest.write_text("# isolated producer-preparation stub; not firmware\n", encoding="utf-8")
            (target / "handoff-evidence.json").write_text("{}\n", encoding="utf-8")
            return manifest
        def run(argv):
            stdout, stderr = io.StringIO(), io.StringIO()
            with patch.object(sys, "argv", [str(source), "--prepare-only", *argv]), redirect_stdout(stdout), redirect_stderr(stderr):
                try:
                    code = launcher.main()
                except SystemExit as error:
                    code = error.code
            return code, stderr.getvalue()
        with tempfile.TemporaryDirectory() as directory, patch.object(launcher, "prepare_producer", producer_stub):
            root = Path(directory)
            window = root / "bootdata.bin"
            window.write_bytes(self.boot_data_window_payload())
            output = root / "output"
            arguments = [
                "--output-dir", str(output), "--recipe", "reboot-producer",
                "--module-input", "personalized", "--kirk-latency-cycles", "7",
                "--cache1b-profile", launcher.CACHE1B_PROFILE,
                "--cache1b-bfc-profile", launcher.CACHE1B_BFC_PROFILE,
                "--cache1b-memlmd-buffers-profile", launcher.CACHE1B_MEMLMD_SCRATCH_TAIL_PROFILE,
                "--boot-data-window", str(window), "--boot-data-profile", "isolated fixture",
                "--boot-data-evidence", "explicit synthetic fixture input",
                "--boot-data-scratch-profile", "memlmd-01g-a00-guest-written-scratch-v1",
                "--boot-data-scratch-evidence", "explicit source-bounded scratch fixture",
            ]
            code, error = run(arguments)
            self.assertEqual(code, 0, error)
            manifest = (output / "handoff.txt").read_bytes()
            evidence = (output / "handoff-evidence.json").read_bytes()
            self.assertEqual(sum(line.startswith(b"cache1b_memlmd_buffers_profile ") for line in manifest.splitlines()), 1)
            record = json.loads(evidence)
            self.assertEqual(record["cache1b_memlmd_buffers_profile"], launcher.CACHE1B_MEMLMD_SCRATCH_TAIL_PROFILE)
            self.assertEqual(record["cache1b_memlmd_scratch_tail_evidence"], launcher.CACHE1B_MEMLMD_SCRATCH_TAIL_EVIDENCE)
            self.assertEqual(len(calls), 1)
            for flags, message in [
                (("--cache1b-profile",), "requires --cache1b-profile"),
                (("--cache1b-bfc-profile",), "requires --cache1b-bfc-profile"),
                (("--boot-data-scratch-profile", "--boot-data-scratch-evidence"), "v2 requires --boot-data-scratch-profile"),
            ]:
                rejected = arguments[:]
                for flag in flags:
                    index = rejected.index(flag)
                    del rejected[index:index + 2]
                code, error = run(rejected)
                self.assertEqual(code, 1)
                self.assertIn(message, error)
                self.assertEqual((output / "handoff.txt").read_bytes(), manifest)
                self.assertEqual((output / "handoff-evidence.json").read_bytes(), evidence)
                self.assertEqual(len(calls), 1)
            ps1 = source.with_suffix(".ps1").read_text(encoding="utf-8")
            self.assertIn(launcher.CACHE1B_MEMLMD_SCRATCH_TAIL_PROFILE, ps1)
            self.assertIn('throw "Cache1bMemlmdBuffersProfile v2 requires BootDataScratchProfile."', ps1)

    def test_cache8_profile_invalidates_hit_k0_instruction_line(self) -> None:
        target = 0x88001000
        old_addiu = 0x24420001
        new_addiu = 0x24420002
        payload_words = [
            0x3C088800, 0x35081000, 0x3C09A800, 0x35291000,
            0x00001025, 0x0100F809, 0x00000000, 0x00408025,
            0x3C0A2442, 0x354A0002,
        ]
        payload_words.extend(0xAD2A0000 + offset for offset in range(0, 64, 4))
        payload_words.extend([
            0x0000000F, 0x00001025, 0x0100F809, 0x00000000,
            0x00408825, 0x4080E000, 0x4080E800, 0x25040040,
            0x24850000, 0x14850001, 0xBC88FFC0, 0x00001025,
            0x0100F809, 0x00000000, 0x00409025, 0x00000000,
        ])
        target_words = [old_addiu] * 16 + [0x03E00008, 0x00000000]
        payload = bytearray(0x1000 + len(target_words) * 4)
        payload[:len(payload_words) * 4] = guest_words(*payload_words)
        payload[0x1000:0x1000 + len(target_words) * 4] = guest_words(*target_words)
        profile = "psp-1000-hw-cache8-20260907"
        raw_sha256 = "a54b30badea5baf9f0bc6666c628ee770ebad86597200c2e05acd6c937846b73"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", bytes(payload))
            image = self.image_record(RAM_BASE, size, digest)
            for enabled in (False, True):
                extra = ['config 0x480 "explicit observed Main Config"',
                         'interrupt_control 0 "explicit disabled IRQ latch"',
                         'stop_before 0x080000a4 "after CACHE8 invalidation check"']
                if enabled:
                    extra.append(f'cache8_profile "{profile}"')
                completed, output = self.invoke(root, self.manifest([image], extra=extra), 120)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                self.assertEqual(report["main"]["gpr"][16], "0x00000010")
                self.assertEqual(report["main"]["gpr"][17], "0x00000010")
                if enabled:
                    self.assertEqual(report["stop_reason"], "stop_before")
                    self.assertEqual(report["retired_instructions"], 95)
                    self.assertEqual(report["main"]["gpr"][18], "0x00000020")
                    self.assertEqual(report["cache8_profile"], profile)
                    self.assertIn(raw_sha256, report["cache8_evidence"])
                    self.assertIn("Config0x480 I-cache span0x4000", report["cache8_evidence"])
                    self.assertIn("aligned K0 containing-line hit invalidate", report["cache8_evidence"])
                    cache = [a for t in report["trace"] for a in t["accesses"] if a["kind"] == "cache"]
                    self.assertEqual(len(cache), 1)
                    self.assertTrue(cache[0]["accepted"])
                    self.assertEqual(cache[0]["value"], "0x00000008")
                    stores = [a for t in report["trace"] for a in t["accesses"]
                              if a["kind"] == "store" and a["address"] == "0xa8001000"]
                    self.assertEqual(stores[-1]["value"], f"0x{new_addiu:08x}")
                else:
                    self.assertEqual(report["first_failure"]["pc"], "0x08000090")
                    self.assertEqual(report["first_failure"]["word"], "0xbc88ffc0")
                    self.assertNotIn("cache8_profile", report)
                    self.assertNotIn("cache8_evidence", report)

    def test_cache8_measured_offsets_profile_invalidates_hit_k0_instruction_line(self) -> None:
        target = 0x88001000
        old_addiu = 0x24420001
        new_addiu = 0x24420002
        measured_profile = "psp-1000-hw-cache8-unaligned-20260907"
        aligned_profile = "psp-1000-hw-cache8-20260907"
        raw_sha256 = "00634e246a5adef9c7ae8639001ee93f2d1ec970e284f3d383e184879af2ba56"

        def payload_for(cache_offset: int) -> bytes:
            payload_words = [
                0x3C088800, 0x35081000, 0x3C09A800, 0x35291000,
                0x00001025, 0x0100F809, 0x00000000, 0x00408025,
                0x3C0A2442, 0x354A0002,
            ]
            payload_words.extend(0xAD2A0000 + offset for offset in range(0, 64, 4))
            payload_words.extend([
                0x0000000F, 0x00001025, 0x0100F809, 0x00000000,
                0x00408825, 0x4080E000, 0x4080E800, 0x25040040 + cache_offset,
                0x24850000, 0x14850001, 0xBC88FFC0, 0x00001025,
                0x0100F809, 0x00000000, 0x00409025, 0x00000000,
            ])
            target_words = [old_addiu] * 16 + [0x03E00008, 0x00000000]
            payload = bytearray(0x1000 + len(target_words) * 4)
            payload[:len(payload_words) * 4] = guest_words(*payload_words)
            payload[0x1000:0x1000 + len(target_words) * 4] = guest_words(*target_words)
            return bytes(payload)

        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for offset in (0, 0x28, 0x3c):
                digest, size = self.write_image(root, f"image-{offset:x}.bin", payload_for(offset))
                image = self.image_record(RAM_BASE, size, digest, f"image-{offset:x}.bin")
                completed, output = self.invoke(root, self.manifest([image], extra=[
                    'config 0x480 "explicit observed Main Config"',
                    'interrupt_control 0 "explicit disabled IRQ latch"',
                    f'cache8_profile "{measured_profile}"',
                    'stop_before 0x080000a4 "after measured-offset CACHE8 invalidation check"',
                ]), 120)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                self.assertEqual(report["stop_reason"], "stop_before")
                self.assertEqual(report["retired_instructions"], 95)
                self.assertEqual(report["main"]["gpr"][16], "0x00000010")
                self.assertEqual(report["main"]["gpr"][17], "0x00000010")
                self.assertEqual(report["main"]["gpr"][18], "0x00000020")
                self.assertEqual(report["cache8_profile"], measured_profile)
                self.assertEqual(report["cache8_raw_sha256"], raw_sha256)
                self.assertIn(raw_sha256, report["cache8_evidence"])
                self.assertIn("HW-CACHE8-UNALIGNED-20260907", report["cache8_evidence"])
                self.assertIn("measured offsets0/0x28/0x3c", report["cache8_evidence"])
                self.assertIn("non-K0 operands", report["cache8_evidence"])
                cache = [a for t in report["trace"] for a in t["accesses"] if a["kind"] == "cache"]
                self.assertEqual(len(cache), 1)
                self.assertTrue(cache[0]["accepted"])
                self.assertEqual(cache[0]["value"], "0x00000008")
                self.assertEqual(cache[0]["address"], f"0x{target + offset:08x}")

            for profile, offset, detail in (
                    (aligned_profile, 0x28, "effective address must be line aligned"),
                    (measured_profile, 0x20, "offset is outside the measured 01g set")):
                digest, size = self.write_image(root, f"reject-{profile}-{offset:x}.bin", payload_for(offset))
                image = self.image_record(RAM_BASE, size, digest, f"reject-{profile}-{offset:x}.bin")
                completed, output = self.invoke(root, self.manifest([image], extra=[
                    'config 0x480 "explicit observed Main Config"',
                    'interrupt_control 0 "explicit disabled IRQ latch"',
                    f'cache8_profile "{profile}"',
                ]), 120)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                self.assertEqual(report["first_failure"]["pc"], "0x08000090")
                self.assertEqual(report["first_failure"]["word"], "0xbc88ffc0")
                self.assertEqual(report["first_failure"]["access"], "cache")
                self.assertIn(detail, report["first_failure"].get("detail", ""))



    def test_cache8_source_enabled_latch_runs_guest_hit_and_preserves_irq(self) -> None:
        words = [
            0x3C088800, 0x35081000, 0x3C09A800, 0x35291000,
            0x00001025, 0x0100F809, 0x00000000, 0x00408025,
            0x3C0A2442, 0x354A0002,
        ]
        words.extend(0xAD2A0000 + offset for offset in range(0, 64, 4))
        words.extend([
            0x0000000F, 0x00001025, 0x0100F809, 0x00000000,
            0x00408825, 0x4080E000, 0x4080E800, 0x25040040,
            0x24850000, 0x14850001, 0xBC88FFC0, 0x00001025,
            0x0100F809, 0x00000000, 0x00409025, 0x00000000,
        ])
        target = [0x24420001] * 16 + [0x03E00008, 0]
        payload = bytearray(0x1000 + len(target) * 4)
        payload[:len(words) * 4] = guest_words(*words)
        payload[0x1000:] = guest_words(*target)
        source_profile = "psp-1000-src-cache8-enabled-latch-20261029"
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", bytes(payload))
            image = self.image_record(RAM_BASE, size, digest)
            for profile in ("psp-1000-hw-cache8-20260907",
                            "psp-1000-hw-cache8-unaligned-20260907", source_profile):
                with self.subTest(profile=profile):
                    extra = [
                        'config 0x480 "explicit observed Main Config"',
                        'interrupt_control 1 "explicit enabled latch, consistent with Status.IE"',
                        'mtic_status_ie_profile "psp-1000-hw-mtic-status-ie-20260912"',
                        f'cache8_profile "{profile}"',
                        'stop_before 0x080000a4 "after CACHE8 source-model check"',
                    ]
                    completed, output = self.invoke(root, self.manifest([image], extra=extra, status=1), 120)
                    self.assertEqual(completed.returncode, 2, completed.stderr)
                    report = json.loads((output / "last_run_report.json").read_bytes())
                    self.assertEqual(report["main"]["gpr"][16:18], ["0x00000010"] * 2)
                    self.assertTrue(report["main"]["interrupt_control_valid"])
                    self.assertTrue(report["main"]["interrupt_control_enabled"])
                    self.assertEqual(report["main"]["cop0"]["status"], "0x00000001")
                    self.assertEqual(report["cache8_profile"], profile)
                    if profile == source_profile:
                        self.assertEqual(report["stop_reason"], "stop_before")
                        self.assertEqual(report["retired_instructions"], 95)
                        self.assertEqual(report["main"]["gpr"][18], "0x00000020")
                        for caveat in ("Source-backed", "not a new physical measurement",
                                       "under disabled IRQ", "pending interrupt delivery",
                                       "remain unqualified", "No new hardware capture"):
                            self.assertIn(caveat, report["cache8_evidence"])
                        accesses = [a for t in report["trace"] for a in t["accesses"] if a["kind"] == "cache"]
                        self.assertEqual(len(accesses), 1)
                        self.assertTrue(accesses[0]["accepted"])
                    else:
                        self.assertEqual(report["first_failure"]["pc"], "0x08000090")
                        self.assertIn("explicit disabled", report["first_failure"]["detail"])

    def test_cache8_source_profile_requires_mtic_status_ie_profile(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", guest_words(0))
            completed, _ = self.invoke(root, self.manifest([
                self.image_record(RAM_BASE, size, digest)], extra=[
                    'cache8_profile "psp-1000-src-cache8-enabled-latch-20261029"']), 1)
            self.assertEqual(completed.returncode, 1)
            self.assertIn("requires the measured MTIC/Status.IE profile", completed.stderr)

    def test_cache8_source_python_launcher_contract(self) -> None:
        # Real argparse and preparation wrapper; only legacy producer setup is
        # stubbed. This is not raw firmware-producer regeneration evidence.
        from contextlib import redirect_stderr, redirect_stdout
        import importlib.util
        import io
        from unittest.mock import patch
        source = REPO_ROOT / "tools/boot/run_boot.py"
        spec = importlib.util.spec_from_file_location("cache8_source_launcher_contract", source)
        launcher = importlib.util.module_from_spec(spec)
        with patch.object(sys, "path", sys.path[:]):
            spec.loader.exec_module(launcher)
        calls = []
        def producer_stub(target, args):
            calls.append(target)
            target.mkdir(exist_ok=False)
            manifest = target / "handoff.txt"
            manifest.write_text("# explicit isolated producer-preparation stub\n", encoding="utf-8")
            (target / "handoff-evidence.json").write_text("{}\n", encoding="utf-8")
            return manifest
        def run(argv):
            stdout, stderr = io.StringIO(), io.StringIO()
            with patch.object(sys, "argv", [str(source), "--prepare-only", *argv]), redirect_stdout(stdout), redirect_stderr(stderr):
                try:
                    code = launcher.main()
                except SystemExit as error:
                    code = error.code
            return code, stderr.getvalue()
        with tempfile.TemporaryDirectory() as directory, patch.object(launcher, "prepare_producer", producer_stub):
            output = Path(directory) / "output"
            args = ["--output-dir", str(output), "--recipe", "reboot-producer",
                    "--cache8-profile", launcher.CACHE8_ENABLED_LATCH_PROFILE,
                    "--mtic-status-ie-profile", launcher.MTIC_STATUS_IE_PROFILE]
            code, error = run(args)
            self.assertEqual(code, 0, error)
            manifest = (output / "handoff.txt").read_bytes()
            evidence = (output / "handoff-evidence.json").read_bytes()
            self.assertEqual(sum(line.startswith(b"cache8_profile ") for line in manifest.splitlines()), 1)
            record = json.loads(evidence)
            self.assertEqual(record["cache8_profile"], launcher.CACHE8_ENABLED_LATCH_PROFILE)
            self.assertEqual(record["cache8_raw_sha256"], launcher.CACHE8_OFFSETS_RAW_SHA256)
            self.assertEqual(record["cache8_evidence"], launcher.CACHE8_ENABLED_LATCH_EVIDENCE)
            code, error = run(args[:-2])
            self.assertEqual(code, 1)
            self.assertIn("requires --mtic-status-ie-profile", error)
            self.assertEqual((output / "handoff.txt").read_bytes(), manifest)
            self.assertEqual((output / "handoff-evidence.json").read_bytes(), evidence)
            self.assertEqual(len(calls), 1)
        ps1 = source.with_suffix(".ps1").read_text(encoding="utf-8")
        self.assertIn(launcher.CACHE8_ENABLED_LATCH_PROFILE, ps1)
        self.assertIn('throw "Cache8Profile enabled-latch model requires MticStatusIeProfile."', ps1)

    def test_status_im_profile_runs_firmware_mask_sequence_and_requires_disabled_latch(self) -> None:
        # Miniature of the reached InterruptMan Status path: read Status, apply
        # (old & 0xffff00ff) | 0x400, read back immediately, then set IM7 with
        # old | 0x8000 and read back immediately. The initial Status matches the
        # reviewed hardware rows' entry Status, but this test only exercises the
        # runtime's bounded profile and report integration.
        profile = "interruptman-main-cp0-status-im-v1"
        payload = guest_words(
            0x40026000,  # mfc0 v0, Status
            0x3C07FFFF,  # lui a3, 0xffff
            0x34E700FF,  # ori a3, a3, 0x00ff
            0x00473824,  # and a3, v0, a3
            0x34E70400,  # ori a3, a3, 0x0400
            0x40876000,  # mtc0 a3, Status
            0x40036000,  # mfc0 v1, Status
            0x34678000,  # ori a3, v1, 0x8000
            0x40876000,  # mtc0 a3, Status
            0x40046000,  # mfc0 a0, Status
            0x00000000,
        )
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "status-im.bin", payload)
            image = self.image_record(RAM_BASE, size, digest, "status-im.bin")
            completed, output = self.invoke(root, self.manifest([image], status=0x00088600, extra=[
                'interrupt_control 0 "explicit disabled IRQ latch"',
                f'status_im_profile "{profile}"',
                'stop_before 0x08000028 "after immediate Status IM readbacks"',
            ]), 16)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))

            self.assertEqual(report["stop_reason"], "stop_before")
            self.assertEqual(report["retired_instructions"], 10)
            self.assertEqual(report["status_im_profile"], profile)
            self.assertEqual(report["main"]["cop0"]["status_im_profile"], profile)
            self.assertEqual(report["main"]["gpr"][2], "0x00088600")
            self.assertEqual(report["main"]["gpr"][3], "0x00080400")
            self.assertEqual(report["main"]["gpr"][4], "0x00088400")
            self.assertEqual(report["main"]["cop0"]["status"], "0x00088400")
            self.assertFalse(report["main"]["cp0_status_readback_hazard"])
            self.assertFalse(report["main"]["pending_exception"])
            evidence = report["status_im_profile_evidence"]
            for marker in (
                    "HW-CP0-STATUS-IM-20260908",
                    "da837e824be02fa5024befefc8eb0390d7c012863041482059d34260c5654b3a",
                    "6.61 InterruptMan-owned source path", "PSP-1000 6.60ME hardware",
                    "(old & 0xffff00ff) | 0x400", "old | 0x8000",
                    "explicit disabled IRQ latch", "no IRQ delivery", "Count/Compare",
                    "user or ME claim"):
                self.assertIn(marker, evidence)

            for name, extra in {
                    "missing-latch": [f'status_im_profile "{profile}"'],
                    "enabled-latch": [
                        'interrupt_control 1 "explicit enabled IRQ latch"',
                        f'status_im_profile "{profile}"'],
            }.items():
                with self.subTest(name=name):
                    rejected, rejected_output = self.invoke(
                        root, self.manifest([image], status=0x00088600, extra=extra), 16,
                        output=root / name)
                    self.assertEqual(rejected.returncode, 1, rejected.stderr)
                    rejected_report = json.loads(
                        (rejected_output / "last_run_report.json").read_text(encoding="utf-8"))
                    self.assertEqual(rejected_report["stop_reason"], "input_rejected")
                    self.assertIn("disabled interrupt-control latch", rejected.stderr)


    def test_intc_init_profile_records_interruptman_enable_bank_initialization(self) -> None:
        # Exact reached InterruptMan sub_1030 straight-line writes:
        #   lui at,0xbc30; lui v0,0x2000; ori v0,0x000f;
        #   sw v0,8(at); sw zero,0x18(at); sw zero,0x28(at).
        profile = "interruptman-01g-intc-init-v1"
        profile_line = f'intc_init_profile "{profile}"'
        mesh_a = "00112233445566778899aabbccddeeff"
        mesh_b = "0f0e0d0c0b0a09080706050403020100"
        kirk = 'kirk_runtime 7 "explicit functional timing" "initialized test interface"'
        ram = 'ram_configuration 0x30000001 "explicit current-state fixture; not reset"'
        irq0 = 'interrupt_control 0 "explicit disabled IRQ latch"'
        raw = bytearray((7 + 17 * i) & 255 for i in range(384))
        raw[:4] = b'~PSP'
        bank_addresses = ["0x1c300008", "0x1c300018", "0x1c300028"]
        evidence_markers = (
            "BC300008=2000000f", "BC300018=0", "BC300028=0",
            "initial state unknown", "valid disabled IRQ latch",
            "no pending exception or EXL/ERL", "no reset", "readback",
            "interrupt delivery claim")

        def write_composed_fixture(root: Path, stem: str, words: list[int]):
            code = guest_words(*words)
            code += bytes(0x200 - len(code))
            code_hash, code_size = self.write_image(root, f"{stem}.bin", code)
            raw_hash, raw_size = self.write_image(root, f"{stem}-wrapped.bin", bytes(raw))
            images = [
                self.image_record(RAM_BASE, code_size, code_hash, f"{stem}.bin"),
                self.image_record(RAM_BASE + 0x1000, raw_size, raw_hash, f"{stem}-wrapped.bin")
                .replace('image ', 'personalized_image ', 1),
            ]
            seed = (f'personalization {mesh_a} {mesh_b} {code_hash} 0x100 0x110 '
                    '"synthetic CLI fixture; zero XORs from verified code image"')
            return images, [seed, kirk, ram, irq0, profile_line]

        def assert_banks(report: dict, expected: list[str | None]) -> None:
            self.assertEqual(report["intc_init_profile"], profile)
            for marker in evidence_markers:
                self.assertIn(marker, report["intc_init_evidence"])
            banks = report["intc_init_banks"]
            self.assertEqual([bank["physical_address"] for bank in banks], bank_addresses)
            for bank, expected_last_write in zip(banks, expected):
                if expected_last_write is None:
                    self.assertFalse(bank["valid"])
                    self.assertIsNone(bank["last_write"])
                    self.assertIsNone(bank["enabled_mask"])
                else:
                    self.assertTrue(bank["valid"])
                    self.assertEqual(bank["last_write"], expected_last_write)
                    self.assertEqual(bank["enabled_mask"], "0x00000000")

        words = [
            0x3C01BC30, 0x3C022000, 0x3442000F,
            0xAC220008, 0xAC200018, 0xAC200028, 0x00000000,
        ]
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            images, composed = write_composed_fixture(root, "intc-write", words)
            stages = [
                (0x0800000c, 3, [None, None, None], "before first INTC init store"),
                (0x08000010, 4, ["0x2000000f", None, None], "after bank0 INTC init store"),
                (0x08000014, 5, ["0x2000000f", "0x00000000", None], "after bank1 INTC init store"),
                (0x08000018, 6, ["0x2000000f", "0x00000000", "0x00000000"], "after bank2 INTC init store"),
            ]
            previous = None
            for stop_pc, retired, expected, label in stages:
                completed, output = self.invoke(root, self.manifest(images, extra=composed + [
                    f'stop_before 0x{stop_pc:08x} "{label}"']), 32)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report_bytes = (output / "last_run_report.json").read_bytes()
                report = json.loads(report_bytes)
                self.assertEqual(report["stop_reason"], "stop_before")
                self.assertEqual(report["retired_instructions"], retired)
                assert_banks(report, expected)
                if stop_pc == 0x08000018:
                    if previous is not None:
                        self.assertEqual(report_bytes, previous)
                    previous = report_bytes
            completed, output = self.invoke(root, self.manifest(images, extra=composed + [
                'stop_before 0x08000018 "after bank2 INTC init store"']), 32)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            self.assertEqual((output / "last_run_report.json").read_bytes(), previous)

            default_run, default_output = self.invoke(root, self.manifest(images, extra=composed[:-1] + [
                'stop_before 0x08000018 "default INTC profile remains off"']), 32)
            self.assertEqual(default_run.returncode, 2, default_run.stderr)
            default_report = json.loads((default_output / "last_run_report.json").read_text(encoding="utf-8"))
            self.assertEqual(default_report["stop_reason"], "memory_access_rejected")
            self.assertEqual(default_report["first_failure"]["pc"], "0x0800000c")
            self.assertEqual(default_report["first_failure"]["word"], "0xac220008")
            self.assertEqual(default_report["first_failure"]["address"], "0xbc300008")
            for key in ("intc_init_profile", "intc_init_evidence", "intc_init_banks"):
                self.assertNotIn(key, default_report)

            plain_digest, plain_size = self.write_image(root, "intc-plain.bin", guest_words(*words))
            plain_image = self.image_record(RAM_BASE, plain_size, plain_digest, "intc-plain.bin")
            for name, image_lines, extra in (
                    ("missing-kirk", [plain_image], [ram, irq0, profile_line]),
                    ("missing-ram", images, [composed[0], kirk, irq0, profile_line]),
                    ("missing-kirk-and-ram", [plain_image], [irq0, profile_line])):
                with self.subTest(name=name):
                    failed, failed_output = self.invoke(root, self.manifest(image_lines, extra=extra), 1)
                    self.assertEqual(failed.returncode, 1, failed.stderr)
                    failed_report = json.loads((failed_output / "last_run_report.json").read_text(encoding="utf-8"))
                    self.assertEqual(failed_report["stop_reason"], "input_rejected")

            rejection_cases = {
                "read-bank0": [0x3C01BC30, 0x8C220008, 0x00000000],
                "wrong-bank0-mask": [0x3C01BC30, 0x3C022000, 0x3442000E, 0xAC220008, 0x00000000],
                "byte-bank0": [0x3C01BC30, 0x3C022000, 0x3442000F, 0xA0220008, 0x00000000],
                "irq-enabled": words,
            }
            for name, case_words in rejection_cases.items():
                with self.subTest(name=name):
                    case_images, case_composed = write_composed_fixture(root, name, case_words)
                    if name == "irq-enabled":
                        case_composed = [record if not record.startswith("interrupt_control ")
                                         else 'interrupt_control 1 "explicit enabled IRQ latch"'
                                         for record in case_composed]
                    failed, failed_output = self.invoke(root, self.manifest(case_images, extra=case_composed), 32)
                    self.assertEqual(failed.returncode, 2, failed.stderr)
                    failed_report = json.loads((failed_output / "last_run_report.json").read_text(encoding="utf-8"))
                    self.assertEqual(failed_report["stop_reason"], "memory_access_rejected")
                    self.assertEqual(failed_report["intc_init_profile"], profile)
                    assert_banks(failed_report, [None, None, None])
                    if name == "read-bank0":
                        self.assertEqual(failed_report["first_failure"]["access"], "load")
                    else:
                        self.assertEqual(failed_report["first_failure"]["access"], "store")

    def test_nmi_init_profile_acknowledges_only_composed_all_ones_store(self) -> None:
        # ExceptionMan nmiInit writes 0xffffffff to BC100004. The profile is
        # write-only and requires the native composed KIRK + RAM controller, so
        # reads, missing composition, and other masks must fail before effects.
        profile = "exceptionman-01g-nmi-init-ack-v1"
        profile_line = f'nmi_init_profile "{profile}"'
        mesh_a = "00112233445566778899aabbccddeeff"
        mesh_b = "0f0e0d0c0b0a09080706050403020100"
        kirk = 'kirk_runtime 7 "explicit functional timing" "initialized test interface"'
        ram = 'ram_configuration 0x30000001 "explicit current-state fixture; not reset"'
        raw = bytearray((11 + 13 * i) & 255 for i in range(384))
        raw[:4] = b'~PSP'
        evidence_markers = (
            "FFFFFFFF", "BC100004", "not measured reset state",
            "readback", "NMI delivery remain unqualified")

        def write_composed_fixture(root: Path, stem: str, words: list[int]):
            code = guest_words(*words)
            code += bytes(0x200 - len(code))
            code_hash, code_size = self.write_image(root, f"{stem}.bin", code)
            raw_hash, raw_size = self.write_image(root, f"{stem}-wrapped.bin", bytes(raw))
            images = [
                self.image_record(RAM_BASE, code_size, code_hash, f"{stem}.bin"),
                self.image_record(RAM_BASE + 0x1000, raw_size, raw_hash, f"{stem}-wrapped.bin")
                .replace('image ', 'personalized_image ', 1),
            ]
            seed = (f'personalization {mesh_a} {mesh_b} {code_hash} 0x100 0x110 '
                    '"synthetic CLI fixture; zero XORs from verified code image"')
            return images, [seed, kirk, ram, profile_line]

        write_words = [
            0x3C08BC10, 0x3C09FFFF, 0x3529FFFF, 0xAD090004,
            0x00000000,
        ]
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            images, composed = write_composed_fixture(root, "nmi-write", write_words)

            initial, initial_output = self.invoke(root, self.manifest(images, extra=composed + [
                'stop_before 0x0800000c "before NMI init ack store"']), 16)
            self.assertEqual(initial.returncode, 2, initial.stderr)
            initial_report = json.loads((initial_output / "last_run_report.json").read_text(encoding="utf-8"))
            self.assertEqual(initial_report["stop_reason"], "stop_before")
            self.assertEqual(initial_report["retired_instructions"], 3)
            self.assertEqual(initial_report["nmi_init_profile"], profile)
            for marker in evidence_markers:
                self.assertIn(marker, initial_report["nmi_init_evidence"])
            self.assertFalse(initial_report["nmi_pending_valid"])
            self.assertIsNone(initial_report["nmi_pending_mask"])
            self.assertEqual(initial_report["nmi_ack_count"], 0)

            completed, output = self.invoke(root, self.manifest(images, extra=composed + [
                'stop_before 0x08000010 "after NMI init ack store"']), 16)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
            self.assertEqual(report["stop_reason"], "stop_before")
            self.assertEqual(report["retired_instructions"], 4)
            self.assertEqual(report["nmi_init_profile"], profile)
            for marker in evidence_markers:
                self.assertIn(marker, report["nmi_init_evidence"])
            self.assertTrue(report["nmi_pending_valid"])
            self.assertEqual(report["nmi_pending_mask"], "0x00000000")
            self.assertEqual(report["nmi_ack_count"], 1)
            stores = [a for t in report["trace"] for a in t["accesses"]
                      if a["kind"] == "store" and a["address"] == "0xbc100004"]
            self.assertEqual([(store["value"], store["accepted"]) for store in stores],
                             [("0xffffffff", True)])

            default_run, default_output = self.invoke(root, self.manifest(images, extra=composed[:-1] + [
                'stop_before 0x08000010 "default NMI profile remains off"']), 16)
            self.assertEqual(default_run.returncode, 2, default_run.stderr)
            default_report = json.loads((default_output / "last_run_report.json").read_text(encoding="utf-8"))
            self.assertEqual(default_report["stop_reason"], "memory_access_rejected")
            self.assertEqual(default_report["first_failure"]["word"], "0xad090004")
            stores = [a for t in default_report["trace"] for a in t["accesses"]
                      if a["kind"] == "store" and a["address"] == "0xbc100004"]
            self.assertEqual([(store["value"], store["accepted"]) for store in stores],
                             [("0xffffffff", False)])
            for key in ("nmi_init_profile", "nmi_init_evidence", "nmi_pending_valid",
                        "nmi_pending_mask", "nmi_ack_count"):
                self.assertNotIn(key, default_report)

            plain_digest, plain_size = self.write_image(root, "nmi-plain.bin", guest_words(*write_words))
            plain_image = self.image_record(RAM_BASE, plain_size, plain_digest, "nmi-plain.bin")
            for name, image_lines, extra in (
                    ("missing-kirk", [plain_image], [ram, profile_line]),
                    ("missing-ram", images, [composed[0], kirk, profile_line]),
                    ("missing-kirk-and-ram", [plain_image], [profile_line])):
                with self.subTest(name=name):
                    failed, failed_output = self.invoke(root, self.manifest(image_lines, extra=extra), 1)
                    self.assertEqual(failed.returncode, 1, failed.stderr)
                    failed_report = json.loads((failed_output / "last_run_report.json").read_text(encoding="utf-8"))
                    self.assertEqual(failed_report["stop_reason"], "input_rejected")

            rejection_cases = {
                "read-ack": [0x3C08BC10, 0x8D090004, 0x00000000],
                "read-enable-mask": [0x3C08BC10, 0x8D090000, 0x00000000],
                "wrong-mask": [0x3C08BC10, 0x3C09FFFF, 0x3529FFFE, 0xAD090004, 0x00000000],
            }
            for name, words in rejection_cases.items():
                with self.subTest(name=name):
                    case_images, case_composed = write_composed_fixture(root, name, words)
                    failed, failed_output = self.invoke(root, self.manifest(case_images, extra=case_composed), 16)
                    self.assertEqual(failed.returncode, 2, failed.stderr)
                    failed_report = json.loads((failed_output / "last_run_report.json").read_text(encoding="utf-8"))
                    self.assertEqual(failed_report["stop_reason"], "memory_access_rejected")
                    self.assertEqual(failed_report["nmi_init_profile"], profile)
                    self.assertFalse(failed_report["nmi_pending_valid"])
                    self.assertIsNone(failed_report["nmi_pending_mask"])
                    self.assertEqual(failed_report["nmi_ack_count"], 0)
                    if name == "read-enable-mask":
                        self.assertEqual(failed_report["first_failure"]["address"], "0xbc100000")
                    else:
                        self.assertEqual(failed_report["first_failure"]["address"], "0xbc100004")

    def test_explicit_ram_configuration_guest_read_and_reassertion(self) -> None:
        # Real guest LUI/LW/SW/LW, then a write to an unimplemented protection
        # register. Firmware may reassert mode 1; other controller work is open.
        payload = guest_words(0x3c08bc10, 0x8d090040, 0xad090040,
                              0x8d0a0040, 0x3c08bc00, 0xad090000)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            records = [self.image_record(RAM_BASE, size, digest)]
            completed, output = self.invoke(root, self.manifest(records, extra=[
                'ram_configuration 1 "01g mode 1 experiment; not measured reset"']), 10)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text())
            self.assertEqual(report["ram_configuration_seed"], "0x00000001")
            self.assertEqual(report["retired_instructions"], 6)  # includes exception-entry step
            self.assertEqual(report["first_failure"]["pc"], "0x08000014")
            for extra in ([], ['ram_configuration 2 "unsupported mode"'],
                          ['ram_configuration 1 ""'],
                          ['ram_configuration 1 "one"', 'ram_configuration 1 "two"']):
                completed, output = self.invoke(root, self.manifest(records, extra=extra), 10)
                self.assertNotEqual(completed.returncode, 0)
                if not extra:
                    report = json.loads((output / "last_run_report.json").read_text())
                    self.assertEqual(report["first_failure"]["pc"], "0x08000004")
                else:
                    self.assertEqual(completed.returncode, 1, completed.stderr)

    def test_protection_profile_guest_table_programming_and_boundary(self) -> None:
        profile = 'memory_protection_profile "stage3-01g-661-main-kernel-cf-v1" "entered stage3 producer fixture; not reset"'
        ram = 'ram_configuration 0x30000001 "explicit current-state fixture"'
        # Program C,C,F,F, read each word, then stop at the still-unknown 0x48.
        payload = guest_words(0x3c08bc00, 0x3c09cccc, 0x3529cccc,
                              0xad090000, 0xad090004, 0x240affff,
                              0xad0a0008, 0xad0a000c, 0x8d100000,
                              0x8d110004, 0x8d120008, 0x8d13000c,
                              0x240b0001, 0xad0b0048)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            image = self.image_record(RAM_BASE, size, digest)
            for enabled in (False, True):
                completed, output = self.invoke(root, self.manifest(
                    [image], extra=[ram, profile] if enabled else [ram]), 20)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text())
                if enabled:
                    self.assertEqual(report['memory_protection_initial_words'], ['0xcccccccc'] * 4)
                    expected = ['0xcccccccc'] * 2 + ['0xffffffff'] * 2
                    self.assertEqual(report['memory_protection_words'], expected)
                    self.assertEqual(report['main']['gpr'][16:20], expected)
                    self.assertEqual(report['first_failure']['pc'], '0x08000034')
                else:
                    self.assertNotIn('memory_protection_profile', report)
                    self.assertEqual(report['first_failure']['pc'], '0x0800000c')
            for records in ([profile], [ram, profile, profile],
                            [ram, profile + ' trailing'],
                            [ram, 'memory_protection_profile "unknown" "evidence"'],
                            [ram, 'memory_protection_profile "stage3-01g-661-main-kernel-cf-v1" ""']):
                completed, output = self.invoke(root, self.manifest([image], extra=records), 20)
                self.assertEqual(completed.returncode, 1, completed.stderr)
                report = json.loads((output / 'last_run_report.json').read_text())
                self.assertEqual(report['stop_reason'], 'input_rejected')

    def test_memory_startup_profile_defines_only_reached_controller_state(self) -> None:
        protection = ['ram_configuration 0x30000001 "explicit mode1"',
                      'memory_protection_profile "stage3-01g-661-main-kernel-cf-v1" "entered stage3 fixture"']
        startup = 'memory_startup_profile "sysmem-01g-no-extended-partitions-v1" "source-compatible noextended startup; live44 seed not reset"'
        payload = guest_words(0x3c08bc00, 0x24090001, 0xad090048, 0x8d100048,
                              0xad000030, 0xad000034, 0xad000038, 0xad00003c,
                              0xad000040, 0x8d110044, 0xad110044, 0xad000044)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, 'image.bin', payload)
            image = self.image_record(RAM_BASE, size, digest)
            completed, output = self.invoke(root, self.manifest([image], extra=protection + [startup]), 20)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / 'last_run_report.json').read_bytes())
            self.assertEqual(report['first_failure']['pc'], '0x0800002c')
            self.assertEqual(report['memory_startup_initial_words'], ['0x00000000'] * 5 + ['0x01ff009f', None])
            self.assertEqual(report['memory_startup_words'], ['0x00000000'] * 5 + ['0x01ff009f', '0x00000001'])
            self.assertEqual(report['main']['gpr'][16:18], ['0x00000001', '0x01ff009f'])
            for records in ([startup], protection + [startup, startup],
                            protection + [startup + ' trailing'],
                            protection + ['memory_startup_profile "unknown" "evidence"'],
                            protection + ['memory_startup_profile "sysmem-01g-no-extended-partitions-v1" ""']):
                completed, output = self.invoke(root, self.manifest([image], extra=records), 20)
                self.assertEqual(completed.returncode, 1, completed.stderr)
            digest, size = self.write_image(root, 'image.bin', guest_words(0x3c08bc00, 0x8d100048))
            completed, output = self.invoke(root, self.manifest(
                [self.image_record(RAM_BASE, size, digest)], extra=protection + [startup]), 10)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / 'last_run_report.json').read_bytes())
            self.assertEqual(report['first_failure']['pc'], '0x08000004')
            self.assertIsNone(report['memory_startup_words'][-1])

    def test_interrupt_control_seed_is_explicit_and_bounded(self) -> None:
        payload = guest_words(0x70020024, 0)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            image = self.image_record(RAM_BASE, size, digest)
            for seed in (0, 1):
                completed, output = self.invoke(root, self.manifest([image], extra=[
                    f'interrupt_control {seed} "explicit experiment; not measured reset"',
                    'stop_before 0x08000004 "after actual MFIC"']), 2)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text())
                self.assertEqual(report["retired_instructions"], 1)
                self.assertEqual(report["main"]["gpr"][2], f"0x{seed:08x}")
                self.assertEqual(report["interrupt_control_seed"], seed)
            completed, output = self.invoke(root, self.manifest([image]), 2)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text())
            self.assertEqual(report["retired_instructions"], 0)
            self.assertIsNone(report["interrupt_control_seed"])
            for records in ([ 'interrupt_control 2 "invalid"' ],
                            [ 'interrupt_control 0 ""' ],
                            [ 'interrupt_control 0 "first"', 'interrupt_control 1 "second"' ]):
                completed, _ = self.invoke(root, self.manifest([image], extra=records), 2)
                self.assertEqual(completed.returncode, 1, completed.stderr)

    def test_explicit_pre_kernel_seeds_are_zero_checked_and_visible_to_guest(self) -> None:
        payload = guest_words(0x3C088800, 0x8D091000, 0x8D0A1004, 0)
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", payload)
            image = self.image_record(RAM_BASE, size, digest)
            extra = ['seed32 0x88001000 0x12345678 "explicit prekernel input"',
                     'stop_before 0x0800000c "after guest reads input and adjacent zero"']
            completed, output = self.invoke(root, self.manifest([image], extra=extra), 10)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text())
            self.assertEqual(report["main"]["gpr"][9], "0x12345678")
            self.assertEqual(report["main"]["gpr"][10], "0x00000000")
            self.assertEqual(report["initial_seed_words"][0]["previous"], "0x00000000")
            self.assertEqual((root / "image.bin").read_bytes(), payload)
            protection = ['ram_configuration 0x30000001 "explicit current-state fixture"',
                          'memory_protection_profile "stage3-01g-661-main-kernel-cf-v1" "entered stage3 fixture"']
            completed, output = self.invoke(root, self.manifest([image], extra=extra + protection), 10)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text())
            self.assertEqual(report["main"]["gpr"][9], "0x12345678")
            self.assertEqual(report["main"]["gpr"][10], "0x00000000")
            for seed_lines in [
                ['seed32 0x88000000 0 "must not erase original code"'],
                ['seed32 0xbc800100 1 "not a data seed"'],
                ['seed32 0x88001001 1 "unaligned"'],
                ['seed32 0x88001000 1 "first"', 'seed32 0xa8001000 2 "physical alias"'],
                ['seed32 0x88001000 0 ""'],
            ]:
                completed, _ = self.invoke(root, self.manifest([image], extra=seed_lines), 10)
                self.assertEqual(completed.returncode, 1, completed.stderr)
                self.assertEqual((root / "image.bin").read_bytes(), payload)
                completed, _ = self.invoke(root, self.manifest([image], extra=seed_lines + protection), 10)
                self.assertEqual(completed.returncode, 1, completed.stderr)
                self.assertEqual((root / "image.bin").read_bytes(), payload)

    def test_boot_prx_maps_segments_and_zero_fills_bss_in_memory(self) -> None:
        # Sectionless ELF with independently encoded loadable segments. Its
        # file offsets differ from runtime offsets, so treating it as a raw
        # image cannot satisfy either execution or the initialized-data check.
        code = guest_words(0x3C080800, 0x8D091000, 0x8D0A1004, 0x24020007)
        initialized = guest_words(0xDEADBEEF)
        raw = bytearray(0x144)
        raw[:7] = b'\x7fELF\x01\x01\x01'
        struct.pack_into('<HHIIIIIHHHHHH', raw, 16,
                         0xFFA0, 8, 1, 0, 52, 0, 0, 52, 32, 2, 0, 0, 0)
        struct.pack_into('<8I', raw, 52, 1, 0x100, 0, 0, len(code), 32, 5, 16)
        struct.pack_into('<8I', raw, 84, 1, 0x140, 0x1000, 0, 4, 8, 6, 16)
        raw[0x100:0x110] = code
        raw[0x140:0x144] = initialized
        segments = [code + bytes(16), initialized + bytes(4)]
        flat = hashlib.sha256(b''.join(segments)).hexdigest()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, 'input.prx', bytes(raw))
            record = (f'prx 0x{RAM_BASE:08x} {size} {digest} "input.prx" '
                      f'"independent ELF segment fixture" reboot {flat}')
            completed, output = self.invoke(root, self.manifest([record], extra=[
                'stop_before 0x08000010 "end of fixture code"']), 10)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / 'last_run_report.json').read_text(encoding='utf-8'))
            self.assertEqual(report['stop_reason'], 'stop_before')
            self.assertEqual(report['main']['gpr'][9:11], ['0xdeadbeef', '0x00000000'])
            self.assertEqual(report['main']['gpr'][2], '0x00000007')
            self.assertEqual(report['inputs'][0]['kind'], 'reboot_prx')
            self.assertEqual([s['address'] for s in report['inputs'][0]['segments']],
                             ['0x08000000', '0x08001000'])
            self.assertEqual((root / 'input.prx').read_bytes(), bytes(raw))
            for name, rejected in (
                    ('bss-entry', self.manifest([record], entry=RAM_BASE + 16)),
                    ('wrong-relocated-hash', self.manifest([record.replace(flat, '00' * 32)])),
                    ('wrong-dialect', self.manifest([record.replace('reboot ', 'loadcore ')]))):
                with self.subTest(name=name):
                    failed, _ = self.invoke(root, rejected, 1)
                    self.assertEqual(failed.returncode, 1, failed.stderr)

    def test_personalization_installs_derived_bytes_and_preserves_originals(self) -> None:
        # Independent OpenSSL CBC fixture: explicit synthetic meshes and XORs.
        # The guest reads the installed wrapper through its physical RAM alias.
        code = bytearray(0x60)
        code[:16] = guest_words(0x3C08A800, 0x35081000, 0x8D090080, 0)
        code[0x40:0x50] = bytes(range(0x10, 0x20))
        code[0x50:0x60] = bytes(range(0xF0, 0x100))
        raw = bytearray((11 + 13 * i) & 255 for i in range(384))
        raw[:4] = b'~PSP'
        expected = 'b68517c860309e07a4f64fac42d0d1fd06dbe613518cb3c47ec0999b53bda11d'
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            code_hash, code_size = self.write_image(root, 'code.bin', bytes(code))
            raw_hash, raw_size = self.write_image(root, 'wrapped.bin', bytes(raw))
            images = [self.image_record(RAM_BASE, code_size, code_hash, 'code.bin'),
                      self.image_record(RAM_BASE + 0x1000, raw_size, raw_hash, 'wrapped.bin')
                      .replace('image ', 'personalized_image ', 1)]
            seed = (f'personalization 00112233445566778899aabbccddeeff '
                    f'0f0e0d0c0b0a09080706050403020100 {code_hash} 0x40 0x50 '
                    '"explicit synthetic identity and source constants"')
            boundary = 'stop_before 0x0800000c "guest consumed personalized wrapper word"'
            completed, output = self.invoke(root, self.manifest(images, extra=[seed, boundary]), 10)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / 'last_run_report.json').read_text(encoding='utf-8'))
            self.assertEqual(report['main']['gpr'][9], '0xbb73d6db')
            self.assertEqual(report['inputs'][1]['sha256'], raw_hash)
            self.assertEqual(report['inputs'][1]['personalized_sha256'], expected)
            self.assertEqual(report['inputs'][1]['segments'][0]['sha256'], expected)
            self.assertEqual(report['personalization']['xor_source_sha256'], code_hash)
            changed, changed_output = self.invoke(root, self.manifest(images, extra=[
                seed.replace('00112233', '01112233'), boundary]), 10)
            self.assertEqual(changed.returncode, 2, changed.stderr)
            second = json.loads((changed_output / 'last_run_report.json').read_text(encoding='utf-8'))
            self.assertNotEqual(second['personalization']['identity'], report['personalization']['identity'])
            self.assertNotEqual(second['inputs'][1]['personalized_sha256'], expected)
            for name, text in (
                    ('missing-seed', self.manifest(images)),
                    ('duplicate-seed', self.manifest(images, extra=[seed, seed])),
                    ('unused-seed', self.manifest(images[:1], extra=[seed])),
                    ('missing-constant-source', self.manifest(images, extra=[seed.replace(code_hash, '00' * 32)])),
                    ('transformed-constant-source', self.manifest(images, extra=[seed.replace(code_hash, raw_hash)])),
                    ('constant-overflow', self.manifest(images, extra=[seed.replace('0x40', '0xfffffff8')])),
                    ('short-mesh', self.manifest(images, extra=[seed.replace('00112233445566778899aabbccddeeff', '00')])),
                    ('personalized-entry', self.manifest(images, entry=RAM_BASE + 0x1000, extra=[seed]))):
                with self.subTest(name=name):
                    failed, _ = self.invoke(root, text, 10)
                    self.assertEqual(failed.returncode, 1, failed.stderr)
            self.assertEqual((root / 'code.bin').read_bytes(), bytes(code))
            self.assertEqual((root / 'wrapped.bin').read_bytes(), bytes(raw))

    KIRK_ASYNC_PROFILE = "psp-1000-hw-kirk-async-irq-20260912"
    KIRK_CMD17_NULL_DESTINATION_PROFILE = "psp-1000-hw-kirk-cmd17-null-destination-20260922"

    def _kirk_async_fixture(self, root: Path, prefix: list[int] | None = None,
                            post_intc: list[int] | None = None,
                            post_start: list[int] | None = None):
        # INTC bank0 enable carrying IRQ 24 (0x21c8000f is the canonical
        # sub_1030 encoding with the guest-held bits), then the memlmd async
        # register order from memlmd.c:2242-2252: command, source, destination,
        # 0x20 arm 0x33, 0x0c start 1. The polling tail stands in for the
        # interrupt handler: status, result, 0x28 ack, then 0x24 end-async.
        intc = [0x3C01BC30, 0x3C0221C8, 0x3442000F,
                0xAC220008, 0xAC200018, 0xAC200028]
        stage = [
            0x3C08A800, 0x35081000, 0x3C09A800, 0x35292000,
            0x240A0005, 0xAD2A0000, 0xAD200004, 0xAD200008,
            0x240A0100, 0xAD2A000C, 0x240A00D0, 0xAD2A0010,
            0x250A0080, 0x252B0014, 0x240C0034,
            0x8D4D0000, 0xAD6D0000, 0x254A0004, 0x256B0004,
            0x258CFFFF, 0x1580FFFA, 0x00000000,
        ]
        program = [0x3C0EBDE0, 0x240F0008, 0xADCF0010, 0x3C0F0800,
                   0x35EF2000, 0xADCF002C, 0xADCF0030]
        arm = [0x240F0033, 0xADCF0020]
        start = [0x240F0001, 0xADCF000C]
        tail = post_start or [0x8DD0001C, 0x32110001, 0x1220FFFD, 0x00000000,
                              0x8DD20014, 0xADD00028, 0x240F0033, 0xADCF0024,
                              0x8D330000, 0x8D3400CC]
        words = (prefix or []) + intc + (post_intc or []) + stage + program + arm + start + tail
        arm_store_pc = RAM_BASE + 4 * (
            len(prefix or []) + len(intc) + len(post_intc or []) +
            len(stage) + len(program) + 1)
        poll_load_pc = RAM_BASE + 4 * (len(words) - len(tail))
        ack_store_pc = poll_load_pc + 4 * 5
        code = guest_words(*words) + bytes(0x400 - 4 * len(words))
        raw = bytearray((11 + 13 * i) & 255 for i in range(384))
        raw[:4] = b'~PSP'
        code_hash, code_size = self.write_image(root, 'kirk-async.bin', code)
        raw_hash, raw_size = self.write_image(root, 'kirk-async-wrapped.bin', bytes(raw))
        images = [self.image_record(RAM_BASE, code_size, code_hash, 'kirk-async.bin'),
                  self.image_record(RAM_BASE + 0x1000, raw_size, raw_hash, 'kirk-async-wrapped.bin')
                  .replace('image ', 'personalized_image ', 1)]
        base = [
            (f'personalization 00112233445566778899aabbccddeeff '
             f'0f0e0d0c0b0a09080706050403020100 {code_hash} 0x100 0x110 '
             '"synthetic CLI fixture; zero XORs from verified code image"'),
            'kirk_runtime 7 "explicit functional test latency" "explicit initialized idle test state"',
            'ram_configuration 0x30000001 "explicit current-state fixture; not reset"',
            'interrupt_control 0 "explicit disabled IRQ latch"',
            'intc_init_profile "interruptman-01g-intc-init-v1"',
            f'stop_before 0x{RAM_BASE + 4 * len(words):08x} "guest completed the async KIRK sequence"',
        ]
        return images, base, arm_store_pc, poll_load_pc, ack_store_pc

    def test_kirk_async_profile_admits_the_memlmd_async_register_sequence(self) -> None:
        # Group A, HW-KIRK-ASYNC-IRQ-001. Without the profile the 0x20 arm write
        # is the model boundary; with it the whole measured sequence runs: arm,
        # start (status cleared), completion (status 0x01, IRQ 24 raised because
        # 0x01 & 0x33 != 0), bitwise acknowledge, end-async.
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            images, base, arm_store_pc, _, _ = self._kirk_async_fixture(root)
            for enabled in (False, True):
                extra = list(base)
                if enabled:
                    extra.append(f'kirk_async_profile "{self.KIRK_ASYNC_PROFILE}"')
                completed, output = self.invoke(root, self.manifest(images, extra=extra), 4000)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / 'last_run_report.json').read_text(encoding='utf-8'))
                if enabled:
                    self.assertEqual(report['stop_reason'], 'stop_before')
                    self.assertIsNone(report['first_failure'])
                    self.assertEqual(report['kirk_async_profile'], self.KIRK_ASYNC_PROFILE)
                    for marker in ("HW-KIRK-ASYNC-IRQ-001",
                                   "6e2b898322595e9b8f6e837f2fc0c6bcf96c266b52d32011904f0a951298a4ec",
                                   "abc49d99aa2f80a016e6349a538e957b518dac33af4f7504f1a59215189d891c",
                                   "(status & 0xBDE00020 arm pattern) != 0",
                                   "bitwise clear (status &= ~written)",
                                   "same-interface generalization",
                                   "HW-KIRK-BUSCLOCK-001"):
                        self.assertIn(marker, report['kirk_async_evidence'])
                    async_state = report['kirk_runtime']['async_interface']
                    self.assertEqual(async_state['irq_assert_predicate'],
                                     '(status & init_async_processing_pattern) != 0')
                    self.assertEqual(async_state['acknowledge_semantics'],
                                     'bitwise clear; status &= ~written')
                    self.assertEqual(async_state['stage'], 'idle')
                    self.assertIsNone(async_state['arm_pattern'])
                    self.assertFalse(async_state['interrupt_line_asserted'])
                    self.assertTrue(async_state['interrupt_sink_bound'])
                    self.assertEqual(async_state['interrupt_source_bit'], '0x01000000')
                    self.assertEqual(report['intc_init_banks'][0]['enabled_mask'], '0x01c80000')
                    self.assertEqual(report['intc_init_banks'][0]['pending_mask'], '0x00000000')
                    self.assertEqual(report['intc_init_banks'][0]['masked_pending'], '0x00000000')
                else:
                    self.assertEqual(report['stop_reason'], 'memory_access_rejected')
                    self.assertNotIn('kirk_async_profile', report)
                    self.assertNotIn('kirk_async_evidence', report)
                    self.assertNotIn('async_interface', report['kirk_runtime'])
                    self.assertEqual(report['first_failure']['pc'], f'0x{arm_store_pc:08x}')
                    self.assertEqual(report['first_failure']['address'], '0xbde00020')
                    self.assertEqual(report['first_failure']['access'], 'store')
                    self.assertEqual(report['first_failure']['detail'],
                                     'unsupported KIRK MMIO register write')
                    self.assertNotIn('pending_mask', report['intc_init_banks'][0])

    def test_kirk_async_completion_retains_intc_bit24_until_acknowledged(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            images, base, _, _, ack_store_pc = self._kirk_async_fixture(root)
            extra = [line for line in base if not line.startswith('stop_before ')]
            extra += [f'kirk_async_profile "{self.KIRK_ASYNC_PROFILE}"',
                      f'stop_before 0x{ack_store_pc:08x} "before the guest acknowledges 0x28"']
            completed, output = self.invoke(root, self.manifest(images, extra=extra), 4000)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / 'last_run_report.json').read_text(encoding='utf-8'))
            self.assertEqual(report['stop_reason'], 'stop_before')
            async_state = report['kirk_runtime']['async_interface']
            self.assertTrue(async_state['interrupt_line_asserted'])
            self.assertEqual(async_state['stage'], 'completed')
            self.assertEqual(async_state['arm_pattern'], '0x00000033')
            self.assertEqual(report['intc_init_banks'][0]['pending_mask'], '0x01000000')
            self.assertEqual(report['intc_init_banks'][0]['masked_pending'], '0x01000000')

    def test_kirk_async_profile_requires_intc_and_exact_identity(self) -> None:
        async_line = f'kirk_async_profile "{self.KIRK_ASYNC_PROFILE}"'
        intc = 'intc_init_profile "interruptman-01g-intc-init-v1"'
        cases = {
            "missing-intc": ([async_line], "requires the interruptman intc init profile"),
            "unknown-identity": ([intc, 'kirk_async_profile "unmeasured"'],
                                 "unsupported kirk async interface profile"),
            "superseded-src-identity": ([intc, 'kirk_async_profile "psp-1000-src-kirk-async-20260912"'],
                                        "unsupported kirk async interface profile"),
            "duplicate": ([intc, async_line, async_line], "unknown or duplicate boot record"),
        }
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", guest_words(0))
            images = [self.image_record(RAM_BASE, size, digest)]
            for name, (records, message) in cases.items():
                with self.subTest(name=name):
                    completed, _ = self.invoke(root, self.manifest(images, extra=records), 1)
                    self.assertEqual(completed.returncode, 1)
                    self.assertIn(message, completed.stderr.lower())

    MTIC_STATUS_IE_PROFILE = "psp-1000-hw-mtic-status-ie-20260912"

    def test_mtic_status_ie_profile_makes_mtic_write_status_bit0(self) -> None:
        # HW-MTIC-STATUS-IE-001: on hardware mtic writes CP0 Status bit 0 and
        # mfic reads it. Without the profile the runtime keeps the separate
        # HW-IRQ-002 latch and Status bit 0 does not move.
        payload = guest_words(
            0x34030001,  # ori v1,zero,1
            0x70000026,  # mtic zero,$0
            0x40046000,  # mfc0 a0,Status
            0x70020024,  # mfic v0,$0
            0x70030026,  # mtic v1,$0
            0x40056000,  # mfc0 a1,Status
            0x70060024,  # mfic a2,$0
            0x00000000,
        )
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "mtic.bin", payload)
            image = self.image_record(RAM_BASE, size, digest, "mtic.bin")
            for enabled in (False, True):
                extra = ['interrupt_control 1 "enabled latch seed matching Status bit 0"',
                         f'stop_before 0x{RAM_BASE + 28:08x} "after the second mfic"']
                if enabled:
                    extra.append(f'mtic_status_ie_profile "{self.MTIC_STATUS_IE_PROFILE}"')
                completed, output = self.invoke(
                    root, self.manifest([image], status=0x00000001, extra=extra), 100)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                self.assertEqual(report["stop_reason"], "stop_before")
                self.assertIsNone(report["first_failure"])
                self.assertTrue(report["main"]["interrupt_control_enabled"])
                self.assertEqual(report["main"]["gpr"][2], "0x00000000")  # mfic after mtic 0
                self.assertEqual(report["main"]["gpr"][6], "0x00000001")  # mfic after mtic 1
                self.assertEqual(report["main"]["cop0"]["status"], "0x00000001")
                if enabled:
                    self.assertEqual(report["mtic_status_ie_profile"], self.MTIC_STATUS_IE_PROFILE)
                    for marker in ("HW-MTIC-STATUS-IE-001",
                                   "219f696a7be4fecfaeec832cc3881f57d5d17911472e2a745e1ef9b1728156dc",
                                   "8a121b12ab160c97b042dd7d8a44783e7692ee0d989cfbf151c57e1116763db9",
                                   "MFIC/MTIC rd=0 is CP0 Status bit 0",
                                   "108/108 Status.IE == MFIC pairs",
                                   "eret, pending-IP interaction"):
                        self.assertIn(marker, report["mtic_status_ie_evidence"])
                    self.assertEqual(report["main"]["cop0"]["interrupt_latch_profile"],
                                     self.MTIC_STATUS_IE_PROFILE)
                    self.assertTrue(report["main"]["cop0"]["status_ie"])
                    # Status bit 0 followed the two mtic writes.
                    self.assertEqual(report["main"]["gpr"][4], "0x00000000")
                    self.assertEqual(report["main"]["gpr"][5], "0x00000001")
                else:
                    self.assertNotIn("mtic_status_ie_profile", report)
                    self.assertNotIn("mtic_status_ie_evidence", report)
                    self.assertNotIn("interrupt_latch_profile", report["main"]["cop0"])
                    self.assertNotIn("status_ie", report["main"]["cop0"])
                    # The separate latch moved; Status bit 0 did not.
                    self.assertEqual(report["main"]["gpr"][4], "0x00000001")
                    self.assertEqual(report["main"]["gpr"][5], "0x00000001")

    def test_mtic_status_ie_profile_requires_consistent_seed_and_exact_identity(self) -> None:
        line = f'mtic_status_ie_profile "{self.MTIC_STATUS_IE_PROFILE}"'
        cases = {
            "missing-seed": ([line], "requires an explicit interrupt_control seed"),
            "seed-disagrees-with-status": (
                [line, 'interrupt_control 1 "enabled seed against Status bit 0 clear"'],
                "equal status bit 0"),
            "unknown-identity": (['mtic_status_ie_profile "unmeasured"'],
                                 "unsupported mtic/status.ie latch profile"),
            "duplicate": (['interrupt_control 0 "disabled seed"', line, line],
                          "unknown or duplicate boot record"),
        }
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", guest_words(0))
            images = [self.image_record(RAM_BASE, size, digest)]
            for name, (records, message) in cases.items():
                with self.subTest(name=name):
                    completed, _ = self.invoke(root, self.manifest(images, extra=records), 1)
                    self.assertEqual(completed.returncode, 1)
                    self.assertIn(message, completed.stderr.lower())

    def _functional_system_time_fixture(self, root: Path, seed: int,
                                        *, clock: bool = True, omit_zero_write: bool = False):
        # Literal startup writes, two counter reads separated by a short guest
        # loop. Stop before the unrelated composed KIRK fixture executes.
        prefix = [0x3C08BC60, 0x24090001, 0xAD09000C, 0x24090030,
                  0xAD090008, 0xAD000010, 0x3C09F000, 0xAD090004,
                  0 if omit_zero_write else 0xAD000000,
                  0x8D020000, 0x240A00DE, 0x254AFFFF, 0x1540FFFE,
                  0x00000000, 0x8D030000]
        images, base, _, _, _ = self._kirk_async_fixture(root, prefix=prefix)
        records = [line for line in base if not line.startswith('stop_before ')]
        records += [
            'config 0x480 "explicit Main Config fixture"',
            'mtic_status_ie_profile "psp-1000-hw-mtic-status-ie-20260912"',
            'system_time_init_profile "interruptman-01g-systemtime-init-v1"',
            f'stop_before 0x{RAM_BASE + 4 * len(prefix):08x} "after bounded SystemTime caller; before KIRK fixture"',
        ]
        if clock:
            records.append(
                f'system_time_clock "psp-1000-main-systemtime-functional-v1" '
                f'0x{seed:08x} 0 222 "declared synthetic counter epoch; not measured reset"')
        return images, records

    def test_functional_system_time_seed_progression_wrap_and_report(self) -> None:
        for seed in (0x12345678, 0xFFFFFFFF):
            with self.subTest(seed=seed), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                images, records = self._functional_system_time_fixture(root, seed)
                completed, output = self.invoke(root, self.manifest(images, extra=records), 1000)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / 'last_run_report.json').read_bytes())
                self.assertEqual(report['stop_reason'], 'stop_before')
                self.assertIsNone(report['first_failure'])
                self.assertEqual(report['main']['gpr'][2], f'0x{seed:08x}')
                self.assertEqual(report['main']['gpr'][3], f'0x{(seed + 3) & 0xffffffff:08x}')
                self.assertEqual(report['system_time_read_profile'],
                                 'psp-1000-main-systemtime-functional-v1')
                clock = report['system_time_clock']
                self.assertEqual(clock['counter_seed'], f'0x{seed:08x}')
                self.assertEqual(clock['epoch_cycle'], 0)
                self.assertEqual(clock['cycles_per_microsecond'], 222)
                self.assertIn('idle/event', clock['time_domain'])
                self.assertIn('does not rebase', clock['startup_zero_write'])
                self.assertFalse(clock['hardware_epoch_qualified'])
                self.assertIn('HW-SYSTEMTIME-EPOCH-001', report['system_time_read_evidence'])
                self.assertFalse(report['boot_complete'])

    def test_functional_system_time_keeps_strict_and_incomplete_startup_rejection(self) -> None:
        for clock, omit_zero, message in (
                (False, False, 'SystemTime reads are not yet qualified'),
                (True, True, 'functional SystemTime requires all five startup writes')):
            with self.subTest(clock=clock, omit_zero=omit_zero), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                images, records = self._functional_system_time_fixture(
                    root, 0x12345678, clock=clock, omit_zero_write=omit_zero)
                completed, output = self.invoke(root, self.manifest(images, extra=records), 1000)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / 'last_run_report.json').read_bytes())
                self.assertEqual(report['stop_reason'], 'memory_access_rejected')
                self.assertEqual(report['first_failure']['pc'], f'0x{RAM_BASE + 36:08x}')
                self.assertEqual(report['first_failure']['address'], '0xbc600000')
                self.assertEqual(report['first_failure']['detail'], message)
                if not clock:
                    self.assertNotIn('system_time_clock', report)
                    self.assertNotIn('system_time_read_profile', report)

    def test_functional_system_time_rejects_undeclared_or_invalid_clock_inputs(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            images, records = self._functional_system_time_fixture(root, 0)
            seed = next(line for line in records if line.startswith('system_time_clock '))
            for name, malformed, expected in (
                    ('profile', [line.replace('psp-1000-main-systemtime-functional-v1', 'unknown-clock')
                                 for line in records], 'unsupported functional SystemTime'),
                    ('rate', [line.replace(' 0 222 ', ' 0 111 ') if line == seed else line
                              for line in records], 'unsupported functional SystemTime'),
                    ('provenance', [line[:line.rfind('"declared')] + '"   "' if line == seed else line
                                    for line in records], 'unsupported functional SystemTime'),
                    ('duplicate', records + [seed], 'duplicate boot record'),
                    ('startup-profile', [line for line in records
                                         if not line.startswith('system_time_init_profile ')],
                     'requires the explicit startup profile')):
                with self.subTest(name=name):
                    completed, _ = self.invoke(root, self.manifest(images, extra=malformed), 1000)
                    self.assertEqual(completed.returncode, 1, completed.stderr)
                    self.assertIn(expected, completed.stderr)

    def _software_cause_fixture(self, root: Path, selector: str, bit: int = 0x200):
        images, base, _, _, _ = self._kirk_async_fixture(
            root, prefix=[0x40026800, 0x34420000 | bit, 0x40826800, 0x40036800])
        records = [line for line in base if not line.startswith('stop_before ')]
        records += [
            'config 0x480 "explicit Main Config test seed"',
            'exception_control "exceptionman-main-cop0-init-v1"',
            'interrupt_control_profile "interruptman-main-cop0-init-v1"',
            'mtic_status_ie_profile "psp-1000-hw-mtic-status-ie-20260912"',
            f'stop_before 0x{RAM_BASE + 16:08x} "after original software Cause RMW/readback; before device fixture"',
        ]
        if selector:
            records.append(f'interrupt_dispatch_profile "{selector}"')
        return images, records

    def test_software_cause_rmw_v2_runs_original_sequence_and_reports_limits(self) -> None:
        selector = 'interruptman-01g-software-cause-rmw-v2'
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            images, records = self._software_cause_fixture(root, selector)
            completed, output = self.invoke(root, self.manifest(images, extra=records), 32)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output/'last_run_report.json').read_bytes())
            self.assertEqual(report['stop_reason'], 'stop_before')
            self.assertEqual(report['main']['gpr'][3], '0x00000200')
            self.assertEqual(report['main']['cop0']['cause_external'], '0x00000200')
            self.assertEqual(report['main']['cop0']['interrupt_dispatch_profile'], selector)
            self.assertEqual(report['interrupt_dispatch_profile'], selector)
            self.assertIn('No new hardware result', report['software_cause_rmw_evidence'])
            self.assertFalse(report['main']['interrupt_control_enabled'])
            self.assertFalse(report['boot_complete'])

    def test_software_cause_rmw_retains_v1_and_unselected_rejection(self) -> None:
        for selector in ('interruptman-01g-interrupt-dispatch-v1', ''):
            with self.subTest(selector=selector), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                images, records = self._software_cause_fixture(root, selector)
                completed, output = self.invoke(root, self.manifest(images, extra=records), 32)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output/'last_run_report.json').read_bytes())
                self.assertEqual(report['stop_reason'], 'cpu_fault')
                self.assertEqual(report['main']['pc'], f'0x{RAM_BASE + 8:08x}')
                self.assertEqual(report['main']['cop0']['cause_external'], '0x00000000')
                self.assertIn('explicit source-backed', report['main']['fault']['message'])
                self.assertNotIn('software_cause_rmw_evidence', report)

    def test_software_cause_rmw_rejects_device_pending_write(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            images, records = self._software_cause_fixture(
                root, 'interruptman-01g-software-cause-rmw-v2', bit=0x400)
            completed, output = self.invoke(root, self.manifest(images, extra=records), 32)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output/'last_run_report.json').read_bytes())
            self.assertEqual(report['stop_reason'], 'cpu_fault')
            self.assertEqual(report['main']['cop0']['cause_external'], '0x00000000')
            self.assertIn('outside software IP0/IP1', report['main']['fault']['message'])

    def test_software_cause_rmw_v2_keeps_dispatch_prerequisites(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            images, records = self._software_cause_fixture(
                root, 'interruptman-01g-software-cause-rmw-v2')
            for missing in ('intc_init_profile ', 'exception_control ',
                            'interrupt_control_profile ', 'mtic_status_ie_profile '):
                with self.subTest(missing=missing):
                    completed, output = self.invoke(root, self.manifest(
                        images, extra=[r for r in records if not r.startswith(missing)]),
                        32, output=root/missing.strip())
                    self.assertEqual(completed.returncode, 1, completed.stderr)
                    report = json.loads((output/'last_run_report.json').read_bytes())
                    self.assertEqual(report['stop_reason'], 'input_rejected')

    def test_interrupt_dispatch_profile_requires_all_prerequisites_and_control23_evidence(self) -> None:
        dispatch = 'interrupt_dispatch_profile "interruptman-01g-interrupt-dispatch-v1"'
        intc = 'intc_init_profile "interruptman-01g-intc-init-v1"'
        exception = 'exception_control "exceptionman-main-cop0-init-v1"'
        interrupt = 'interrupt_control_profile "interruptman-main-cop0-init-v1"'
        mtic = 'mtic_status_ie_profile "psp-1000-hw-mtic-status-ie-20260912"'
        latch = 'interrupt_control 0 "explicit disabled latch seed"'
        all_profiles = [latch, intc, exception, interrupt, mtic, dispatch]
        cases = {
            "missing-intc": ([latch, exception, interrupt, mtic, dispatch],
                              "requires the interruptman intc init profile"),
            "missing-exception": ([latch, intc, interrupt, mtic, dispatch],
                                   "requires the exceptionman cop0 init profile"),
            "missing-interrupt-control": ([latch, intc, exception, mtic, dispatch],
                                           "requires the interruptman cop0 init profile"),
            "missing-mtic": ([latch, intc, exception, interrupt, dispatch],
                              "requires the mtic/status.ie latch profile"),
            "control23-without-dispatch": ([latch, 'cp0_control23 0x00000000 "seed"'],
                                            "consumed only by the interrupt dispatch profile"),
            "control23-no-evidence": (all_profiles + ['cp0_control23 0x00000000 ""'],
                                       "missing cop0 control 23 seed evidence"),
        }
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", guest_words(0))
            image = self.image_record(RAM_BASE, size, digest)
            for name, (records, message) in cases.items():
                with self.subTest(name=name):
                    completed, output = self.invoke(
                        root, self.manifest([image], extra=records), 1,
                        output=root / name)
                    self.assertEqual(completed.returncode, 1, completed.stderr)
                    report = json.loads(
                        (output / "last_run_report.json").read_text(encoding="utf-8"))
                    self.assertEqual(report["stop_reason"], "input_rejected")
                    self.assertIn(message, completed.stderr.lower())

    def test_interrupt_dispatch_profile_delivers_guest_vector_and_returns_with_eret(self) -> None:
        # The fixture raises the measured KIRK IRQ 24. The vector is installed
        # by a guest MTC0 data25 write; its handler acknowledges the source and
        # executes ERET, so the scheduler must observe both entry and return.
        prefix = [
            0x3C080800,  # lui t0,0x0800
            0x35080200,  # ori t0,t0,0x0200
            0x4088C800,  # mtc0 t0,EBase
            0x00000000,
        ]
        post_intc = [
            0x24090001,  # addiu t1,zero,1
            0x70090026,  # mtic t1,$0: enable Status.IE after INTC setup
            0x00000000,
        ]
        handler = guest_words(
            0x3C1ABDE0,  # lui k0,0xbde0
            0x241B0033,  # addiu k1,zero,0x33
            0xAF5B0028,  # sw k1,0x28(k0): clear KIRK status/IRQ
            0xAF5B0024,  # sw k1,0x24(k0): finish async operation
            0x42000018,  # eret
            0x00000000,
        )
        dispatch_tail = [0x00000000] * 32 + [
            0x24080055,  # addiu t0,zero,0x55: post-ERET marker
        ]
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            images, base, _, _, _ = self._kirk_async_fixture(
                root, prefix=prefix, post_intc=post_intc, post_start=dispatch_tail)
            original_code_hash = images[0].split()[3]
            code = bytearray((root / "kirk-async.bin").read_bytes())
            code[0x200:0x200 + len(handler)] = handler
            code_hash, code_size = self.write_image(root, "kirk-dispatch.bin", bytes(code))
            images[0] = self.image_record(RAM_BASE, code_size, code_hash, "kirk-dispatch.bin")
            base[0] = base[0].replace(original_code_hash, code_hash)
            stop_line = next(line for line in base if line.startswith("stop_before "))
            extra = [
                line for line in base
                if not line.startswith("stop_before ")
            ]
            extra.extend([
                'exception_control "exceptionman-main-cop0-init-v1"',
                'interrupt_control_profile "interruptman-main-cop0-init-v1"',
                'mtic_status_ie_profile "psp-1000-hw-mtic-status-ie-20260912"',
                f'kirk_async_profile "{self.KIRK_ASYNC_PROFILE}"',
                'interrupt_dispatch_profile "interruptman-01g-interrupt-dispatch-v1"',
                'cp0_control23 0x00000000 "explicit dispatch context seed; no syscall ran before the first interrupt"',
                stop_line.replace("guest completed the async KIRK sequence", "after guest interrupt return"),
            ])
            completed, output = self.invoke(
                root, self.manifest(images, status=0x00000400, extra=extra), 4000)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
            self.assertEqual(completed.returncode, 2, completed.stderr)

        self.assertEqual(report["stop_reason"], "stop_before", report)
        self.assertEqual(report["interrupt_dispatch_profile"],
                         "interruptman-01g-interrupt-dispatch-v1")
        self.assertEqual(report["cp0_control23_seed"], "0x00000000")
        self.assertIn("no hardware capture of delivery exists",
                      report["interrupt_dispatch_evidence"])
        self.assertEqual(report["cp0_control23_evidence"],
                         "explicit dispatch context seed; no syscall ran before the first interrupt")
        trace_pcs = [item["before"]["pc"] for item in report["trace"]]
        self.assertIn("0x08000200", trace_pcs)
        self.assertIn("0x08000210", trace_pcs)
        self.assertFalse(report["main"]["pending_exception"])
        self.assertEqual(report["main"]["cop0"]["ebase"], "0x08000200")
        self.assertTrue(report["main"]["cop0"]["exception_base_valid"])
        self.assertEqual(report["kirk_runtime"]["async_interface"]["stage"], "idle")
        self.assertFalse(report["kirk_runtime"]["async_interface"]["interrupt_line_asserted"])
        self.assertEqual(report["main"]["cop0"]["status"], "0x00000401")
        self.assertEqual(report["main"]["gpr"][8], "0x00000055")

    def test_guest_copies_personalized_header_and_runs_in_place_kirk_dma(self) -> None:
        # Guest stages an unsigned command-8 header and copies the personalized
        # body through uncached RAM. Zero fixture XORs isolate the inverse CBC
        # and the firmware's 0x90/0x40 permutation without host-staging DMA input.
        words = [
            0x3C08A800, 0x35081000, 0x3C09A800, 0x35292000,
            0x240A0005, 0xAD2A0000, 0xAD200004, 0xAD200008,
            0x240A0100, 0xAD2A000C, 0x240A00D0, 0xAD2A0010,
            0x250A0080, 0x252B0014, 0x240C0034,
            # lw t5,0(t2); sw t5,0(t3); advance; bne count,zero,copy
            0x8D4D0000, 0xAD6D0000, 0x254A0004, 0x256B0004,
            0x258CFFFF, 0x1580FFFA, 0x00000000,
            # command=8; physical source=destination=0x08002000; start=1
            0x3C0EBDE0, 0x240F0008, 0xADCF0010, 0x3C0F0800,
            0x35EF2000, 0xADCF002C, 0xADCF0030, 0x240F0001, 0xADCF000C,
            # Poll phase1; read result; acknowledge; consume first/last output.
            0x8DD0001C, 0x32110001, 0x1220FFFD, 0x00000000,
            0x8DD20014, 0xADD00028, 0x8D330000, 0x8D3400CC,
        ]
        code = guest_words(*words) + bytes(0x200 - 4 * len(words))
        raw = bytearray((11 + 13 * i) & 255 for i in range(384))
        raw[:4] = b'~PSP'
        expected = raw[0x110:0x150] + raw[0x80:0x110]
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            code_hash, code_size = self.write_image(root, 'code.bin', code)
            raw_hash, raw_size = self.write_image(root, 'wrapped.bin', bytes(raw))
            images = [self.image_record(RAM_BASE, code_size, code_hash, 'code.bin'),
                      self.image_record(RAM_BASE + 0x1000, raw_size, raw_hash, 'wrapped.bin')
                      .replace('image ', 'personalized_image ', 1)]
            seed = (f'personalization 00112233445566778899aabbccddeeff '
                    f'0f0e0d0c0b0a09080706050403020100 {code_hash} 0x100 0x110 '
                    '"synthetic CLI fixture; zero XORs from verified code image"')
            runtime = 'kirk_runtime 7 "explicit functional test latency" "explicit initialized idle test state"'
            boundary = f'stop_before 0x{RAM_BASE + 4 * len(words):08x} "guest consumed DMA result"'
            manifest = self.manifest(images, extra=[seed, runtime, boundary])
            completed, output = self.invoke(root, manifest, 1000)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / 'last_run_report.json').read_text(encoding='utf-8'))
            self.assertEqual(report['stop_reason'], 'stop_before')
            self.assertEqual(report['main']['gpr'][18], '0x00000000')
            self.assertEqual(report['main']['gpr'][19], f'0x{int.from_bytes(expected[:4], "little"):08x}')
            self.assertEqual(report['main']['gpr'][20], f'0x{int.from_bytes(expected[-4:], "little"):08x}')
            kirk = report['kirk_runtime']
            self.assertEqual(kirk['command8_latency_cycles'], 7)
            self.assertEqual(kirk['delivered_events'], 1)
            self.assertEqual(kirk['mesh_identity'], report['personalization']['identity'])
            self.assertEqual(kirk['state'], {
                'bound': True, 'fatal_model_error': False, 'fatal_model_error_code': 0,
                'status_pattern': 0, 'result_valid': False, 'result': None, 'pending': None})
            txn = kirk['last_completed_command8']
            self.assertEqual(txn['source'], '0x08002000')
            self.assertEqual(txn['destination'], txn['source'])
            self.assertEqual(txn['output_sha256'], hashlib.sha256(expected).hexdigest())
            again, repeated = self.invoke(root, manifest, 1000)
            self.assertEqual(again.returncode, 2, again.stderr)
            self.assertEqual(json.loads((repeated / 'last_run_report.json').read_text(encoding='utf-8')), report)
            # Stop immediately after start, before the scheduled completion.
            pending_manifest = manifest.replace(boundary,
                f'stop_before 0x{RAM_BASE + 31 * 4:08x} "pending DMA checkpoint"')
            pending_run, pending_output = self.invoke(root, pending_manifest, 1000)
            self.assertEqual(pending_run.returncode, 2, pending_run.stderr)
            pending_report = json.loads((pending_output / 'last_run_report.json').read_text(encoding='utf-8'))
            pending_kirk = pending_report['kirk_runtime']
            self.assertEqual(pending_kirk['delivered_events'], 0)
            self.assertIsNone(pending_kirk['last_completed_command8'])
            self.assertEqual(pending_kirk['state']['pending']['source'], '0x08002000')
            self.assertGreater(pending_kirk['state']['pending']['deadline'], pending_report['cycle'])
            # The composed bus must deliver scheduled DMA and then preserve
            # the full measured RAM word through a guest load/reassertion.
            combined_words = words + [0x3C15BC10, 0x8EB60040, 0xAEB60040]
            combined_code = guest_words(*combined_words) + bytes(0x200 - 4 * len(combined_words))
            combined_hash, combined_size = self.write_image(root, 'combined.bin', combined_code)
            combined_images = [self.image_record(RAM_BASE, combined_size, combined_hash, 'combined.bin'),
                               images[1]]
            combined_boundary = f'stop_before 0x{RAM_BASE + 4 * len(combined_words):08x} "DMA and RAM reassertion complete"'
            combined_manifest = self.manifest(combined_images, extra=[
                seed.replace(code_hash, combined_hash), runtime, combined_boundary,
                'ram_configuration 0x30000001 "explicit current-state fixture; not reset"'])
            combined_run, combined_output = self.invoke(root, combined_manifest, 1000)
            self.assertEqual(combined_run.returncode, 2, combined_run.stderr)
            combined_report = json.loads((combined_output / 'last_run_report.json').read_text(encoding='utf-8'))
            self.assertEqual(combined_report['stop_reason'], 'stop_before')
            self.assertEqual(combined_report['main']['gpr'][22], '0x30000001')
            self.assertEqual(combined_report['ram_configuration_seed'], '0x30000001')
            self.assertEqual(combined_report['kirk_runtime']['delivered_events'], 1)
            self.assertEqual(combined_report['kirk_runtime']['last_completed_command8']['output_sha256'],
                             hashlib.sha256(expected).hexdigest())
            self.assertEqual(combined_report['kirk_runtime']['state'], kirk['state'])
            protected_manifest = combined_manifest + (
                'memory_protection_profile "stage3-01g-661-main-kernel-cf-v1" '
                '"entered stage3 fixture; KIRK C/F access is source-compatible inference"\n')
            protected_run, protected_output = self.invoke(root, protected_manifest, 1000)
            self.assertEqual(protected_run.returncode, 2, protected_run.stderr)
            protected_report = json.loads((protected_output / 'last_run_report.json').read_bytes())
            self.assertEqual(protected_report['stop_reason'], 'stop_before')
            self.assertEqual(protected_report['kirk_runtime'], combined_report['kirk_runtime'])
            self.assertEqual(protected_report['main']['gpr'], combined_report['main']['gpr'])
            self.assertEqual(protected_report['memory_protection_words'], ['0xcccccccc'] * 4)
            for name, extra in (
                    ('missing-mesh', [runtime]),
                    ('zero-latency', [seed, runtime.replace('runtime 7', 'runtime 0')]),
                    ('overflow-latency', [seed, runtime.replace('runtime 7', 'runtime 18446744073709551616')]),
                    ('duplicate-device', [seed, runtime, runtime]),
                    ('missing-init-evidence', [seed, 'kirk_runtime 7 "timing" ""']),
                    ('sha1-without-device', [seed, 'kirk_sha1_runtime 5 "timing"']),
                    ('zero-sha1-latency', [seed, runtime, 'kirk_sha1_runtime 0 "timing"']),
                    ('missing-sha1-evidence', [seed, runtime, 'kirk_sha1_runtime 5 ""'])):
                with self.subTest(name=name):
                    failed, _ = self.invoke(root, self.manifest(images, extra=extra), 1000)
                    self.assertEqual(failed.returncode, 1, failed.stderr)
            self.assertEqual((root / 'code.bin').read_bytes(), code)
            self.assertEqual((root / 'wrapped.bin').read_bytes(), bytes(raw))

        # Continue from the completed/acked command 8 with command 11 on the
        # same physical buffer. The guest replaces only its length word and
        # hashes bytes produced by the preceding DMA transaction.
        for body_size in (64, 0):
            with self.subTest(sha1_body_size=body_size), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                continued_words = words + [
                    0x240A0000 | body_size, 0xAD2A0000, 0x240F000B, 0xADCF0010,
                    0x240F0001, 0xADCF000C,
                    0x8DD0001C, 0x32110001, 0x1220FFFD, 0x00000000,
                    0x8DD20014, 0xADD00028, 0x8D350000, 0x8D360010,
                ]
                continued_code = guest_words(*continued_words) + bytes(0x200 - 4 * len(continued_words))
                code_hash, code_size = self.write_image(root, 'code.bin', continued_code)
                raw_hash, raw_size = self.write_image(root, 'wrapped.bin', bytes(raw))
                images = [self.image_record(RAM_BASE, code_size, code_hash, 'code.bin'),
                          self.image_record(RAM_BASE + 0x1000, raw_size, raw_hash, 'wrapped.bin')
                          .replace('image ', 'personalized_image ', 1)]
                seed = (f'personalization 00112233445566778899aabbccddeeff '
                        f'0f0e0d0c0b0a09080706050403020100 {code_hash} 0x100 0x110 '
                        '"synthetic CLI fixture"')
                boundary = f'stop_before 0x{RAM_BASE + 4 * len(continued_words):08x} "guest consumed SHA-1 result"'
                manifest = self.manifest(images, extra=[seed, runtime,
                    'kirk_sha1_runtime 5 "explicit functional SHA-1 latency"', boundary])
                completed, output = self.invoke(root, manifest, 1000)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / 'last_run_report.json').read_text(encoding='utf-8'))
                self.assertEqual(report['stop_reason'], 'stop_before')
                kirk = report['kirk_runtime']
                self.assertEqual(kirk['delivered_events'], 2)
                self.assertIsNone(kirk['last_completed_command8'])
                txn = kirk['last_completed_transaction']
                self.assertEqual((txn['transaction_id'], txn['command']), (2, 11))
                self.assertEqual(txn['input_size'], 4 + body_size)
                expected_output = hashlib.sha1(expected[4:4 + body_size]).digest() if body_size else b''
                self.assertEqual(txn['output_size'], len(expected_output))
                self.assertEqual(txn['output_sha256'], hashlib.sha256(expected_output).hexdigest())
                self.assertEqual(txn['result'], 0 if body_size else 16)
                self.assertEqual(report['main']['gpr'][18], '0x00000000' if body_size else '0x00000010')
                first = expected_output[:4] if body_size else bytes(4)
                last = expected_output[16:20] if body_size else expected[16:20]
                self.assertEqual(report['main']['gpr'][21], f'0x{int.from_bytes(first, "little"):08x}')
                self.assertEqual(report['main']['gpr'][22], f'0x{int.from_bytes(last, "little"):08x}')
                self.assertEqual((root / 'code.bin').read_bytes(), continued_code)
                self.assertEqual((root / 'wrapped.bin').read_bytes(), bytes(raw))

    def test_guest_command17_polls_signature_result_without_destination(self) -> None:
        # Independently encoded guest MMIO request, polling loop and input readback.
        words = [0x3c08bde0, 0x24090011, 0xad090010, 0x3c090800,
                 0x35291000, 0xad09002c, 0x240a0001, 0xad0a000c,
                 0x8d0b001c, 0x1160fffe, 0x00000000, 0x8d020014,
                 0x3c0ca800, 0x8d831000]
        code = guest_words(*words) + bytes(0x200 - 4 * len(words))
        # Public synthetic ECDSA fixture; provenance is documented in ec160_test.
        signature = bytes.fromhex(
            '36d9782848ff248ecf6f9ca648e49cb182e8ab10'
            'e16199d6444ad1dfc951ce17528008c254488c7b'
            '0651e2e1570aa9dcbca5339e13e2fb20f9cd000c'
            'e841928e355cb0df28e1e2c60f1ff614d36adc76'
            'af509252268850804b948f00bc823cac4f7ce926')
        wrapper = b'~PSP' + bytes(380)
        for mutation in ('valid', 'mismatch', 'unsupported-scalar'):
            with self.subTest(mutation=mutation), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                payload = bytearray(signature)
                if mutation == 'mismatch':
                    payload[40] ^= 1
                elif mutation == 'unsupported-scalar':
                    payload[60:80] = bytes(20)
                code_hash, code_size = self.write_image(root, 'code.bin', code)
                input_hash, input_size = self.write_image(root, 'signature.bin', bytes(payload))
                wrapper_hash, wrapper_size = self.write_image(root, 'wrapper.bin', wrapper)
                images = [self.image_record(RAM_BASE, code_size, code_hash, 'code.bin'),
                          self.image_record(RAM_BASE + 0x1000, input_size, input_hash, 'signature.bin'),
                          self.image_record(RAM_BASE + 0x2000, wrapper_size, wrapper_hash, 'wrapper.bin')
                          .replace('image ', 'personalized_image ', 1)]
                seed = (f'personalization 00112233445566778899aabbccddeeff '
                        f'0f0e0d0c0b0a09080706050403020100 {code_hash} 0x100 0x110 '
                        '"explicit synthetic KIRK profile"')
                runtime = 'kirk_runtime 7 "functional timing input" "initialized test interface"'
                ecdsa = 'kirk_ecdsa_runtime 7 "functional signature timing input"'
                boundary = f'stop_before 0x{RAM_BASE + 4 * len(words):08x} "guest read signature result"'
                manifest = self.manifest(images, extra=[seed, runtime, ecdsa, boundary])
                completed, output = self.invoke(root, manifest, 100)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                raw_report = (output / 'last_run_report.json').read_bytes()
                report = json.loads(raw_report)
                kirk = report['kirk_runtime']
                if mutation == 'unsupported-scalar':
                    self.assertEqual(report['stop_reason'], 'memory_access_rejected')
                    self.assertEqual(kirk['delivered_events'], 0)
                    self.assertIsNone(kirk['last_completed_transaction'])
                    self.assertIsNone(kirk['state']['pending'])
                else:
                    self.assertEqual(report['stop_reason'], 'stop_before')
                    result = 0 if mutation == 'valid' else 5
                    self.assertEqual(int(report['main']['gpr'][2], 16), result)
                    self.assertEqual(report['main']['gpr'][3], '0x2878d936')
                    self.assertEqual(kirk['delivered_events'], 1)
                    transaction = kirk['last_completed_transaction']
                    self.assertEqual(transaction['command'], 17)
                    self.assertEqual(transaction['result'], result)
                    self.assertEqual(transaction['input_sha256'], input_hash)
                    self.assertEqual(transaction['public_key_sha256'], hashlib.sha256(signature[:40]).hexdigest())
                    self.assertEqual(transaction['curve_parameter_sha256'],
                                     '91b7c05b39032e8592d9fc0ff4bc2fc2dbba1ceeec22961ea0465f240c599d63')
                    self.assertEqual(transaction['output_size'], 0)
                    self.assertEqual(transaction['output_sha256'], hashlib.sha256(b'').hexdigest())
                    repeated, _ = self.invoke(root, manifest, 100)
                    self.assertEqual(repeated.returncode, 2, repeated.stderr)
                    self.assertEqual((output / 'last_run_report.json').read_bytes(), raw_report)
                self.assertEqual((root / 'signature.bin').read_bytes(), payload)

    def test_guest_command17_explicit_zero_destination_profile_guard(self) -> None:
        # The measured profile admits the firmware's command-17 destination-zero
        # programming sequence. The unqualified path must stop at that exact
        # MMIO write; the admitted path must complete result 0/5 without output.
        words = [0x3c08bde0, 0x24090011, 0xad090010, 0x3c090800,
                 0x35291000, 0xad09002c, 0xad000030, 0x240a0001, 0xad0a000c,
                 0x8d0b001c, 0x1160fffe, 0x00000000, 0x8d020014,
                 0x3c0ca800, 0x8d831000]
        code = guest_words(*words) + bytes(0x200 - 4 * len(words))
        signature = bytes.fromhex(
            '36d9782848ff248ecf6f9ca648e49cb182e8ab10'
            'e16199d6444ad1dfc951ce17528008c254488c7b'
            '0651e2e1570aa9dcbca5339e13e2fb20f9cd000c'
            'e841928e355cb0df28e1e2c60f1ff614d36adc76'
            'af509252268850804b948f00bc823cac4f7ce926')
        wrapper = b'~PSP' + bytes(380)
        destination_pc = RAM_BASE + 4 * 6
        for mutation in ('valid', 'mismatch', 'unsupported-scalar'):
            with self.subTest(mutation=mutation), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                payload = bytearray(signature)
                if mutation == 'mismatch':
                    payload[40] ^= 1
                elif mutation == 'unsupported-scalar':
                    payload[60:80] = bytes(20)
                code_hash, code_size = self.write_image(root, 'code.bin', code)
                input_hash, input_size = self.write_image(root, 'signature.bin', bytes(payload))
                wrapper_hash, wrapper_size = self.write_image(root, 'wrapper.bin', wrapper)
                images = [self.image_record(RAM_BASE, code_size, code_hash, 'code.bin'),
                          self.image_record(RAM_BASE + 0x1000, input_size, input_hash, 'signature.bin'),
                          self.image_record(RAM_BASE + 0x2000, wrapper_size, wrapper_hash, 'wrapper.bin')
                          .replace('image ', 'personalized_image ', 1)]
                seed = (f'personalization 00112233445566778899aabbccddeeff '
                        f'0f0e0d0c0b0a09080706050403020100 {code_hash} 0x100 0x110 '
                        '"explicit synthetic KIRK profile"')
                runtime = 'kirk_runtime 7 "functional timing input" "initialized test interface"'
                ecdsa = 'kirk_ecdsa_runtime 7 "functional signature timing input"'
                off_manifest = self.manifest(images, extra=[seed, runtime, ecdsa])
                off, off_output = self.invoke(root, off_manifest, 100,
                                              output=root / 'off-report')
                self.assertEqual(off.returncode, 2, off.stderr)
                off_report = json.loads((off_output / 'last_run_report.json').read_bytes())
                self.assertEqual(off_report['stop_reason'], 'memory_access_rejected')
                self.assertEqual(off_report['first_failure']['pc'],
                                 f'0x{destination_pc:08x}')
                self.assertEqual(off_report['first_failure']['address'], '0xbde00030')
                self.assertEqual(off_report['kirk_runtime']['delivered_events'], 0)
                self.assertIsNone(off_report['kirk_runtime']['last_completed_transaction'])
                self.assertNotIn('kirk_cmd17_null_destination_profile', off_report)
                profile_extra = [
                    seed, runtime, ecdsa,
                    'ram_configuration 0x30000001 "explicit current-state fixture; not reset"',
                    'interrupt_control 0 "explicit disabled IRQ latch"',
                    'intc_init_profile "interruptman-01g-intc-init-v1"',
                    f'kirk_async_profile "{self.KIRK_ASYNC_PROFILE}"',
                    f'kirk_cmd17_null_destination_profile "{self.KIRK_CMD17_NULL_DESTINATION_PROFILE}"',
                    f'stop_before 0x{RAM_BASE + 4 * len(words):08x} "guest read signature result"',
                ]
                on_manifest = self.manifest(images, extra=profile_extra)
                on, on_output = self.invoke(root, on_manifest, 100,
                                            output=root / 'on-report')
                self.assertEqual(on.returncode, 2, on.stderr)
                on_report = json.loads((on_output / 'last_run_report.json').read_bytes())
                self.assertEqual(on_report['kirk_cmd17_null_destination_profile'],
                                 self.KIRK_CMD17_NULL_DESTINATION_PROFILE)
                kirk = on_report['kirk_runtime']
                if mutation == 'unsupported-scalar':
                    self.assertEqual(on_report['stop_reason'], 'memory_access_rejected')
                    self.assertEqual(kirk['delivered_events'], 0)
                    self.assertIsNone(kirk['last_completed_transaction'])
                else:
                    self.assertEqual(on_report['stop_reason'], 'stop_before')
                    result = 0 if mutation == 'valid' else 5
                    self.assertEqual(int(on_report['main']['gpr'][2], 16), result)
                    transaction = kirk['last_completed_transaction']
                    self.assertIsNotNone(transaction)
                    self.assertEqual(transaction['command'], 17)
                    self.assertEqual(transaction['result'], result)
                    self.assertEqual(transaction['destination'], '0x00000000')
                    self.assertEqual(transaction['output_size'], 0)
                    self.assertEqual(transaction['output_sha256'], hashlib.sha256(b'').hexdigest())
                self.assertEqual((root / 'signature.bin').read_bytes(), payload)

    def test_kirk_cmd17_null_destination_profile_requires_runtime_async_and_exact_identity(self) -> None:
        profile = f'kirk_cmd17_null_destination_profile "{self.KIRK_CMD17_NULL_DESTINATION_PROFILE}"'
        async_line = f'kirk_async_profile "{self.KIRK_ASYNC_PROFILE}"'
        runtime = 'kirk_runtime 7 "functional timing input" "initialized test interface"'
        ecdsa = 'kirk_ecdsa_runtime 7 "functional signature timing input"'
        personalization = ('personalization 00112233445566778899aabbccddeeff '
                           '0f0e0d0c0b0a09080706050403020100 '
                           + ('00' * 32) + ' 0x100 0x110 "synthetic personalization"')
        ram = 'ram_configuration 0x30000001 "explicit current-state fixture; not reset"'
        intc = 'intc_init_profile "interruptman-01g-intc-init-v1"'
        cases = {
            'missing-runtime': ([profile], 'requires the initialized kirk runtime'),
            'missing-personalization': ([runtime, ecdsa, async_line, intc, ram, profile],
                                        'requires the explicit wrapper personalization identity'),
            'missing-command17-latency': ([runtime, personalization, async_line, intc, ram, profile],
                                           'requires command17 runtime latency and evidence'),
            'missing-async': ([runtime, personalization, ecdsa, intc, ram, profile],
                              'requires the kirk async interface profile'),
            'unknown-identity': ([runtime, personalization, ecdsa, async_line, intc, ram,
                                  'kirk_cmd17_null_destination_profile "unmeasured"'],
                                 'unsupported kirk command17 null-destination profile'),
        }
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, 'image.bin', guest_words(0))
            images = [self.image_record(RAM_BASE, size, digest)]
            for name, (records, message) in cases.items():
                with self.subTest(name=name):
                    completed, _ = self.invoke(root, self.manifest(images, extra=records), 1)
                    self.assertEqual(completed.returncode, 1)
                    self.assertIn(message, completed.stderr.lower())

    def test_rejected_command15_reports_physical_input_without_dma(self) -> None:
        # The report must retain programmed registers even though no command
        # started. Changing one byte must change the captured bytes and digest.
        for source_address in (RAM_BASE + 0x2000, 0x09fffffc):
            for salt in (0, 1):
                with self.subTest(source=source_address, salt=salt), tempfile.TemporaryDirectory() as directory:
                    root = Path(directory)
                    words = guest_words(
                        0x3C0EBDE0, 0x240F000F, 0xADCF0010,
                        0x3C0F0000 | (source_address >> 16),
                        0x35EF0000 | (source_address & 0xffff),
                        0xADCF002C, 0xADCF0030, 0x240F0001, 0xADCF000C)
                    code = words + bytes(0x200 - len(words))
                    code_hash, code_size = self.write_image(root, 'code.bin', code)
                    wrapped = b'~PSP' + bytes(380)
                    wrapped_hash, wrapped_size = self.write_image(root, 'wrapped.bin', wrapped)
                    data = bytes([salt]) + bytes(range(1, 28))
                    data_hash, data_size = self.write_image(root, 'data.bin', data)
                    images = [self.image_record(RAM_BASE, code_size, code_hash, 'code.bin'),
                              self.image_record(RAM_BASE + 0x1000, wrapped_size, wrapped_hash, 'wrapped.bin')
                              .replace('image ', 'personalized_image ', 1),
                              self.image_record(RAM_BASE + 0x2000, data_size, data_hash, 'data.bin')]
                    seed = (f'personalization 00112233445566778899aabbccddeeff '
                            f'0f0e0d0c0b0a09080706050403020100 {code_hash} 0x100 0x110 '
                            '"synthetic CLI fixture; zero XORs from verified code image"')
                    completed, output = self.invoke(root, self.manifest(images, extra=[seed,
                        'kirk_runtime 7 "functional test latency" "initialized test interface"']), 30)
                    self.assertEqual(completed.returncode, 2, completed.stderr)
                    report = json.loads((output / 'last_run_report.json').read_bytes())
                    self.assertEqual(report['stop_reason'], 'memory_access_rejected')
                    kirk = report['kirk_runtime']
                    self.assertEqual(kirk['programmed'], {
                        'command': 15, 'source': f'0x{source_address:08x}',
                        'destination': f'0x{source_address:08x}'})
                    self.assertEqual(kirk['delivered_events'], 0)
                    self.assertIsNone(kirk['state']['pending'])
                    self.assertIsNone(kirk['last_completed_transaction'])
                    captured = kirk['rejected_command15_input']
                    if source_address == 0x09fffffc:
                        self.assertIsNone(captured)  # 28-byte span crosses 01g RAM end.
                    else:
                        self.assertEqual(captured['size'], 28)
                        self.assertEqual(captured['hex'], data.hex())
                        self.assertEqual(captured['sha256'], hashlib.sha256(data).hexdigest())

    def test_captured_command15_completes_once_and_binds_report(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            words = [0x3C0EBDE0, 0x240F000F, 0xADCF0010, 0x3C0F0800,
                     0x35EF2000, 0xADCF002C, 0xADCF0030, 0x240F0001, 0xADCF000C,
                     0x8DD0001C, 0x32110001, 0x1220FFFD, 0x00000000,
                     0x8DD20014, 0xADD00028,
                     0x3C13A800, 0x36732000, 0x8E740000,
                     0x240F0001, 0xADCF000C]
            code = guest_words(*words) + bytes(0x200 - 4 * len(words))
            code_hash, code_size = self.write_image(root, 'code.bin', code)
            wrapped_hash, wrapped_size = self.write_image(root, 'wrapped.bin', b'~PSP' + bytes(380))
            source = bytes(range(28))
            result = bytes(reversed(source))
            data_hash, data_size = self.write_image(root, 'data.bin', source)
            tuple_hash, _ = self.write_image(root, 'tuple.bin', source + result)
            images = [self.image_record(RAM_BASE, code_size, code_hash, 'code.bin'),
                      self.image_record(RAM_BASE + 0x1000, wrapped_size, wrapped_hash, 'wrapped.bin')
                      .replace('image ', 'personalized_image ', 1),
                      self.image_record(RAM_BASE + 0x2000, data_size, data_hash, 'data.bin')]
            seed = (f'personalization 00112233445566778899aabbccddeeff '
                    f'0f0e0d0c0b0a09080706050403020100 {code_hash} 0x100 0x110 '
                    '"synthetic CLI fixture; zero XORs from code"')
            capture = (f'kirk_cmd15_capture 7 0x08002000 0x08002000 {tuple_hash} "tuple.bin" '
                       '"synthetic-test-only" "fixture; no hardware claim" "functional test cycles"')
            manifest = self.manifest(images, extra=[seed,
                'kirk_runtime 7 "functional cycles" "initialized test interface"', capture])
            completed, output = self.invoke(root, manifest, 100)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / 'last_run_report.json').read_bytes())
            self.assertEqual(report['stop_reason'], 'memory_access_rejected')
            self.assertEqual(report['main']['gpr'][20], f'0x{int.from_bytes(result[:4], "little"):08x}')
            kirk = report['kirk_runtime']
            self.assertEqual(kirk['delivered_events'], 1)
            self.assertIsNone(kirk['state']['pending'])
            self.assertTrue(kirk['command15_capture']['consumed'])
            transaction = kirk['last_completed_transaction']
            self.assertEqual(transaction['command'], 15)
            self.assertEqual(transaction['output_sha256'], hashlib.sha256(result).hexdigest())
            self.assertEqual(transaction['captured_profile_identity'], 'synthetic-test-only')
            self.assertEqual(transaction['captured_evidence_identity'], 'fixture; no hardware claim')
            self.assertTrue(transaction['captured_seeded_state_identity'])
            self.assertEqual(kirk['command15_capture']['seeded_state_identity'],
                             transaction['captured_seeded_state_identity'])
            self.assertIn('already consumed', report['trace'][-1]['accesses'][-1]['detail'])
            for invalid in (manifest + capture + '\n', manifest.replace(tuple_hash, '0' * 64),
                            manifest.replace('kirk_cmd15_capture 7 ', 'kirk_cmd15_capture 0 ')):
                rejected, _ = self.invoke(root, invalid, 100)
                self.assertNotEqual(rejected.returncode, 0)
                self.assertIn('error', json.loads(rejected.stderr))
            # Output protection must run before overwriting an input tuple.
            alias_output = root / 'alias-output'
            alias_output.mkdir()
            os.link(root / 'tuple.bin', alias_output / 'last_run_report.json')
            rejected, _ = self.invoke(root, manifest, 100, output=alias_output)
            self.assertNotEqual(rejected.returncode, 0)
            self.assertEqual((root / 'tuple.bin').read_bytes(), source + result)

    def test_guest_static_kirk_dma_and_explicit_key_identity(self) -> None:
        # OpenSSL-generated synthetic vectors; no firmware inputs or keys.
        key = bytes.fromhex('00112233445566778899aabbccddeeff')
        cipher7 = bytes.fromhex(
            '0f584afc4fc2b6d828fb4567d9260bde29949fac767734f3654ef875988b14b1'
            'e69b75fe71f2cc6ff6f964a2dfc31a4d3b7596de48ab84e88d6f0ca1d57d45a9')
        source7 = struct.pack('<5I', 5, 0, 0, 0x43, 64) + cipher7
        expected7 = bytes((0x5a + 37 * i) & 255 for i in range(64))
        source1 = bytes.fromhex(
            '7e0e2ac3b2da92a206e9b8bd917e4cc3e9801405514c796a21e1c53b4c75cc6c'
            'add7d6c0b05d70a1c455ae3e87fdd1286214cd339e3ce91beadefea0e63fe70e'
            '7196bbe0052a4f7499bee3082d52779cc1e60b30557a9fc4e90e33587da2c7ec'
            '010000000000000000000000cdf2173c110000008000000089aed3f81d42678c'
            'b1d6fb20456a8fb4d9fe23486d92b7dc01264b7095badf04294e7398bde2072c'
            '51769bc0e50a2f54799ec3e80d32577ca1c6eb10355a7fa4c9ee13385d82a7cc'
            'f1163b6085aacff4193e6388add2f71c41668bb0d5fa1f44698eb3d8fd22476c'
            '91b6db00254a6f94b9de03284d7297bce1062b50759abfe4092e53789dc2e70c'
            '31567ba0c5ea0f34597ea3c8ed12375c7bbbf54a38c6bf07830ddde48f9f0a54'
            '0632cba094813aed59516a813af186eb')
        expected1 = bytes.fromhex('94b9de03284d7297bce1062b50759abfe4')
        cases = [(7, source7, expected7, 0), (1, source1, expected1, 0)]
        damaged = bytearray(source1)
        damaged[0x20] ^= 1
        cases.append((1, bytes(damaged), b'', 3))
        damaged = bytearray(source1)
        damaged[0x90] ^= 1
        cases.append((1, bytes(damaged), b'', 4))
        for command, payload, expected, result in cases:
            with self.subTest(command=command, result=result), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                # Program physical in-place DMA, poll, read result, ack, read the
                # destination through K1, and read the first byte after output.
                words = [0x3c08bde0, 0x24090000 | command, 0xad090010,
                         0x3c090800, 0x35291000, 0xad09002c, 0xad090030,
                         0x240a0001, 0xad0a000c, 0x8d0b001c, 0x1160fffe,
                         0, 0x8d020014, 0xad0a0028, 0x3c0ca800, 0x8d831000,
                         0x91841000 | len(expected)]
                code = guest_words(*words) + bytes(0x200 - 4 * len(words))
                code_hash, code_size = self.write_image(root, 'code.bin', code)
                input_hash, input_size = self.write_image(root, 'request.bin', payload)
                wrapped_hash, wrapped_size = self.write_image(root, 'wrapper.bin', b'~PSP' + bytes(380))
                keys_hash, _ = self.write_image(root, 'keys.bin', key + key)
                images = [self.image_record(RAM_BASE, code_size, code_hash, 'code.bin'),
                          self.image_record(RAM_BASE + 0x1000, input_size, input_hash, 'request.bin'),
                          self.image_record(RAM_BASE + 0x2000, wrapped_size, wrapped_hash, 'wrapper.bin')
                          .replace('image ', 'personalized_image ', 1)]
                extra = [f'personalization {key.hex()} {key.hex()} {code_hash} 0x100 0x110 "synthetic meshes"',
                         'kirk_runtime 7 "functional cycles" "initialized test interface"',
                         f'kirk_static_runtime 7 9 32 {keys_hash} "keys.bin" "synthetic static profile" "OpenSSL test keys" "functional cycles"',
                         f'stop_before 0x{RAM_BASE + 4 * len(words):08x} "guest read DMA output"']
                manifest = self.manifest(images, extra=extra)
                completed, output = self.invoke(root, manifest, 200)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                raw = (output / 'last_run_report.json').read_bytes()
                report = json.loads(raw)
                self.assertEqual(report['stop_reason'], 'stop_before')
                self.assertEqual(int(report['main']['gpr'][2], 16), result)
                first = expected[:4] if expected else payload[:4]
                self.assertEqual(int(report['main']['gpr'][3], 16), int.from_bytes(first, 'little'))
                self.assertEqual(int(report['main']['gpr'][4], 16), payload[len(expected)])
                kirk = report['kirk_runtime']
                self.assertEqual(kirk['delivered_events'], 1)
                self.assertEqual(kirk['command7_latency_cycles'], 7)
                self.assertEqual(kirk['command1_latency_cycles'], 9)
                self.assertEqual(kirk['static_key_profile']['sha256'], keys_hash)
                txn = kirk['last_completed_transaction']
                self.assertEqual((txn['command'], txn['result']), (command, result))
                self.assertEqual(txn['output_size'], len(expected))
                self.assertEqual(txn['output_sha256'], hashlib.sha256(expected).hexdigest())
                self.assertEqual(txn['static_key_profile_identity'], 'synthetic static profile')
                self.assertEqual(txn['command7_key_sha256'], hashlib.sha256(key).hexdigest())
                self.assertEqual(txn['command1_key_sha256'], hashlib.sha256(key).hexdigest())
                self.assertIsNone(kirk['state']['pending'])
                repeated, _ = self.invoke(root, manifest, 200)
                self.assertEqual(repeated.returncode, 2, repeated.stderr)
                self.assertEqual((output / 'last_run_report.json').read_bytes(), raw)
                self.assertEqual((root / 'request.bin').read_bytes(), payload)
                self.assertEqual((root / 'keys.bin').read_bytes(), key + key)

    def test_static_kirk_profile_rejection_and_output_aliases(self) -> None:
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            code = bytes(0x200)
            code_hash, code_size = self.write_image(root, 'code.bin', code)
            wrapper_hash, wrapper_size = self.write_image(root, 'wrapper.bin', b'~PSP' + bytes(380))
            key_bytes = bytes(range(32))
            keys_hash, _ = self.write_image(root, 'keys.bin', key_bytes)
            images = [self.image_record(RAM_BASE, code_size, code_hash, 'code.bin'),
                      self.image_record(RAM_BASE + 0x1000, wrapper_size, wrapper_hash, 'wrapper.bin')
                      .replace('image ', 'personalized_image ', 1)]
            base = [f'personalization {bytes(16).hex()} {bytes(16).hex()} {code_hash} 0x100 0x110 "synthetic meshes"',
                    'kirk_runtime 7 "functional timing" "initialized interface"']
            declaration = f'kirk_static_runtime 7 9 32 {keys_hash} "keys.bin" "profile" "key evidence" "timing"'
            variants = [declaration.replace(' 7 9 ', ' 0 9 '),
                        declaration.replace(' 7 9 ', ' 7 0 '),
                        declaration.replace(' 32 ', ' 31 '),
                        declaration.replace(keys_hash, '0' * 64),
                        declaration.replace('"profile"', '""'),
                        declaration.replace('"key evidence"', '""'),
                        declaration.replace('"timing"', '""'),
                        declaration + '\n' + declaration]
            for value in variants:
                with self.subTest(value=value):
                    completed, output = self.invoke(root, self.manifest(images, extra=base + [value]), 1)
                    self.assertEqual(completed.returncode, 1, completed.stderr)
                    self.assertEqual((root / 'keys.bin').read_bytes(), key_bytes)
            # Existing hard-link aliases must survive even when an earlier
            # malformed record prevents the normal key declaration from parsing.
            target = root / 'last_run_report.json'
            os.link(root / 'keys.bin', target)
            malformed = self.manifest(images, extra=['config invalid "bad"', declaration])
            completed, _ = self.invoke(root, malformed, 1, output=root)
            self.assertEqual(completed.returncode, 1, completed.stderr)
            self.assertIn('diagnostic output aliases', completed.stderr)
            self.assertEqual(target.read_bytes(), key_bytes)
            self.assertEqual((root / 'keys.bin').read_bytes(), key_bytes)

    def test_boot_data_window_executes_guest_k1_scalar_read_write(self) -> None:
        payload = guest_words(
            0x3c08bfc0,  # lui t0,0xbfc0
            0x8d090200,  # lw t1,0x200(t0)
            0x3c0a1234,  # lui t2,0x1234
            0x354a5678,  # ori t2,t2,0x5678
            0xad0a0220,  # sw t2,0x220(t0)
            0x8d0b0220,  # lw t3,0x220(t0)
            0x00000000,
        )
        boot_window = self.boot_data_window_payload()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            code_hash, code_size = self.write_image(root, "image.bin", payload)
            window_hash, window_size = self.write_image(root, "bootdata.bin", boot_window)
            manifest = self.manifest(
                [self.image_record(RAM_BASE, code_size, code_hash)],
                extra=[
                    self.boot_data_window_record(window_size, window_hash),
                    f'stop_before 0x{RAM_BASE + 24:08x} "guest consumed post-IPL data window"',
                ],
            )
            completed, output = self.invoke(root, manifest, 100)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
            repeated, repeated_output = self.invoke(root, manifest, 100, output=root / "repeat-report")
            self.assertEqual(repeated.returncode, 2, repeated.stderr)
            repeated_report = json.loads((repeated_output / "last_run_report.json").read_text(encoding="utf-8"))

        self.assertEqual(report, repeated_report)
        self.assertEqual(report["stop_reason"], "stop_before")
        self.assertEqual(report["retired_instructions"], 6)
        self.assertEqual(report["main"]["gpr"][9], "0xfeedface")
        self.assertEqual(report["main"]["gpr"][11], "0x12345678")
        window = report["boot_data_window"]
        self.assertEqual(window["physical_base"], "0x1fc00000")
        self.assertEqual(window["size"], 0x400)
        self.assertEqual(window["initial_sha256"], hashlib.sha256(boot_window).hexdigest())
        self.assertEqual(window["profile_identity"], "synthetic-post-ipl-profile")
        self.assertEqual(window["evidence"], "synthetic post-IPL data-window test input")
        accesses = [access for item in report["trace"] for access in item["accesses"]]
        self.assertTrue(any(access["kind"] == "load" and access["address"] == "0xbfc00200" and
                            access["value"] == "0xfeedface" and access["accepted"]
                            for access in accesses))
        self.assertTrue(any(access["kind"] == "store" and access["address"] == "0xbfc00220" and
                            access["value"] == "0x12345678" and access["accepted"]
                            for access in accesses))

    def test_memlmd_scratch_admits_only_guest_initialized_bytes(self) -> None:
        scratch = ('boot_data_scratch 0xa00 0x164 '
                   '"memlmd-01g-a00-guest-written-scratch-v1" '
                   '"uOFW memlmd unsign A14 copy, A00 header and 164-byte cleanup"')
        # Match the reached SB, then prove only that byte is readable. The
        # adjacent byte remains unknown, despite sharing the backing word.
        cases = {
            "written-byte": (guest_words(0x3c08bfc0, 0x2409003d, 0xa1090a14, 0x910a0a14, 0), True, True),
            "unknown-neighbor": (guest_words(0x3c08bfc0, 0x2409003d, 0xa1090a14, 0x910a0a15), True, False),
            "unmapped-gap": (guest_words(0x3c08bfc0, 0x2409003d, 0xa1090800), True, False),
            "default-off": (guest_words(0x3c08bfc0, 0x2409003d, 0xa1090a14), False, False),
        }
        for name, (payload, enabled, read_back) in cases.items():
            with self.subTest(name=name), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                digest, size = self.write_image(root, "image.bin", payload)
                window_hash, window_size = self.write_image(root, "bootdata.bin", self.boot_data_window_payload())
                extra = [self.boot_data_window_record(window_size, window_hash)]
                if enabled:
                    extra.append(scratch)
                if read_back:
                    extra.append(f'stop_before 0x{RAM_BASE + 16:08x} "scratch byte read back"')
                completed, output = self.invoke(root, self.manifest([self.image_record(RAM_BASE, size, digest)], extra=extra), 30)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                if read_back:
                    self.assertEqual(report["main"]["gpr"][10], "0x0000003d")
                    self.assertFalse(report["boot_data_scratch"]["initial_bytes_known"])
                    self.assertEqual(report["boot_data_scratch"]["size"], 0x164)
                else:
                    self.assertEqual(report["stop_reason"], "memory_access_rejected")
                    self.assertEqual(report["main"]["gpr"][10], "0x00000000")

    def test_memlmd_scratch_manifest_rejects_missing_window_or_wrong_extent(self) -> None:
        declaration = ('boot_data_scratch 0xa00 0x164 '
                       '"memlmd-01g-a00-guest-written-scratch-v1" "source evidence"')
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            digest, size = self.write_image(root, "image.bin", guest_words(0))
            images = [self.image_record(RAM_BASE, size, digest)]
            for records in ([declaration], [declaration.replace("0x164", "0x165")], [declaration, declaration]):
                completed, _ = self.invoke(root, self.manifest(images, extra=records), 1)
                self.assertEqual(completed.returncode, 1)
                self.assertIn("scratch", completed.stderr.lower())

    def test_boot_data_window_rejects_unconfigured_cached_fetch_and_llsc(self) -> None:
        boot_window = self.boot_data_window_payload()
        cases = {
            "unconfigured": {
                "payload": guest_words(0x3c08bfc0, 0x8d090200),
                "extra": [],
                "stop": "memory_access_rejected",
                "failure_access": "load",
                "failure_address": "0xbfc00200",
            },
            "cached-alias": {
                "payload": guest_words(0x3c089fc0, 0x8d090200),
                "extra": ["boot"],
                "stop": "memory_access_rejected",
                "failure_access": "load",
                "failure_address": "0x9fc00200",
            },
            "fetch": {
                "payload": guest_words(0x3c08bfc0, 0x35080200, 0x01000008, 0x00000000),
                "extra": ["boot"],
                "stop": "memory_access_rejected",
                "failure_access": "fetch",
                "failure_address": "0xbfc00200",
            },
            "ll": {
                "payload": guest_words(0x3c08bfc0, 0xc1020200),
                "extra": ["boot"],
                "stop": "cpu_fault",
                "fault_address": "0xbfc00200",
                "fault_message": "local LL/SC is qualified only for cached Main RAM",
                "gpr2": "0x00000000",
                "ll_valid": False,
            },
        }
        for name, case in cases.items():
            with self.subTest(name=name), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                code_hash, code_size = self.write_image(root, "image.bin", case["payload"])
                extra: list[str] = []
                if case["extra"]:
                    window_hash, window_size = self.write_image(root, "bootdata.bin", boot_window)
                    extra.append(self.boot_data_window_record(window_size, window_hash))
                completed, output = self.invoke(
                    root, self.manifest([self.image_record(RAM_BASE, code_size, code_hash)], extra=extra), 16)
                self.assertEqual(completed.returncode, 2, completed.stderr)
                report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
            self.assertEqual(report["stop_reason"], case["stop"])
            if case["stop"] == "memory_access_rejected":
                self.assertEqual(report["first_failure"]["access"], case["failure_access"])
                self.assertEqual(report["first_failure"]["address"], case["failure_address"])
            else:
                self.assertEqual(report["main"]["fault"]["address"], case["fault_address"])
                self.assertIn(case["fault_message"], report["main"]["fault"]["message"])
                self.assertEqual(report["main"]["gpr"][2], case["gpr2"])
                self.assertEqual(report["main"]["ll_valid"], case["ll_valid"])

    def test_boot_data_window_sc_rejection_preserves_ram_reservation(self) -> None:
        payload = bytearray(0x200)
        program = guest_words(
            0x3c080800,  # lui t0,0x0800
            0xc1020100,  # ll v0,0x100(t0)
            0x3c08bfc0,  # lui t0,0xbfc0
            0xe1020220,  # sc v0,0x220(t0)
        )
        payload[:len(program)] = program
        payload[0x100:0x104] = (0x10203040).to_bytes(4, "little")
        boot_window = self.boot_data_window_payload()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            code_hash, code_size = self.write_image(root, "image.bin", bytes(payload))
            window_hash, window_size = self.write_image(root, "bootdata.bin", boot_window)
            completed, output = self.invoke(
                root,
                self.manifest([self.image_record(RAM_BASE, code_size, code_hash)],
                              extra=[self.boot_data_window_record(window_size, window_hash)]),
                16,
            )
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
        self.assertEqual(report["stop_reason"], "cpu_fault")
        self.assertEqual(report["main"]["fault"]["address"], "0xbfc00220")
        self.assertIn("local LL/SC is qualified only for cached Main RAM",
                      report["main"]["fault"]["message"])
        self.assertEqual(report["main"]["gpr"][2], "0x10203040")
        self.assertTrue(report["main"]["ll_valid"])
        self.assertEqual(report["main"]["ll_address"], "0x08000100")
        stores = [access for item in report["trace"] for access in item["accesses"]
                  if access["kind"] == "store" and access["address"] == "0xbfc00220"]
        self.assertEqual(stores, [])

    def test_boot_data_window_rejects_bad_file_identity_size_and_report_alias(self) -> None:
        payload = guest_words(0x00000000)
        boot_window = self.boot_data_window_payload()
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            code_hash, code_size = self.write_image(root, "image.bin", payload)
            window_hash, window_size = self.write_image(root, "bootdata.bin", boot_window)
            image = self.image_record(RAM_BASE, code_size, code_hash)
            cases = {
                "wrong-digest": self.boot_data_window_record(window_size, "00" * 32),
                "wrong-size": self.boot_data_window_record(window_size + 1, window_hash),
                "short-size": self.boot_data_window_record(0x3ff, window_hash),
                "missing-evidence": self.boot_data_window_record(window_size, window_hash, evidence=""),
            }
            for name, record in cases.items():
                with self.subTest(name=name):
                    completed, output = self.invoke(
                        root, self.manifest([image], extra=[record]), 4,
                        output=root / f"bad-{name}")
                    self.assertEqual(completed.returncode, 1, completed.stderr)
                    report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
                    self.assertEqual(report["stop_reason"], "input_rejected")

            alias_payload = self.boot_data_window_payload(0xabcdef01)
            alias_path = root / "last_run_report.json"
            alias_path.write_bytes(alias_payload)
            alias_hash = hashlib.sha256(alias_payload).hexdigest()
            alias_manifest = self.manifest(
                [image],
                extra=[self.boot_data_window_record(len(alias_payload), alias_hash,
                                                    name="last_run_report.json")],
            )
            completed, _ = self.invoke(root, alias_manifest, 4, output=root)
            self.assertEqual(completed.returncode, 1, completed.stderr)
            self.assertEqual(alias_path.read_bytes(), alias_payload)
            self.assertIn("diagnostic output aliases", completed.stderr)

    def test_reboot_producer_recipe_replays_current_firmware_frontier(self) -> None:
        required = [
            FIRMWARE_ROOT / "F0/kd/pspbtcnf.bin",
            FIRMWARE_ROOT / "PSARDUMPER/reboot_01g.bin",
        ]
        if not all(path.is_file() for path in required):
            self.skipTest("locked 01g/6.61 firmware dump unavailable")
        with tempfile.TemporaryDirectory(prefix="psprecomp-reboot-producer-") as directory:
            output = Path(directory) / "boot-producer"
            completed = subprocess.run(
                [sys.executable, str(REPO_ROOT / "tools/boot/run_boot.py"),
                 "--recipe", "reboot-producer",
                 "--runtime", str(self.runtime),
                 "--output-dir", str(output),
                 "--budget", "1000000"],
                cwd=REPO_ROOT, text=True, capture_output=True, check=False)
            self.assertEqual(completed.returncode, 2, completed.stderr)
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
            evidence = json.loads((output / "handoff-evidence.json").read_text(encoding="utf-8"))
        self.assertEqual(report["recipe"], "01g-661-reboot-sysmem-loadcore-producer-v1")
        self.assertEqual(report["stop_reason"], "memory_access_rejected")
        self.assertEqual(report["retired_instructions"], 468)
        self.assertEqual(report["first_failure"]["pc"], "0x886056d0")
        self.assertEqual(report["first_failure"]["word"], "0x8c840040")
        self.assertEqual(report["first_failure"]["address"], "0xbc100040")
        reset_branch = next(t for t in report["trace"] if t["before"]["pc"] == "0x886055b8")
        self.assertEqual(reset_branch["before"]["gpr"][2], "0x80020148",
                         "reboot must reject the ELF-only buffer before its reset MMIO")
        self.assertEqual(report["interrupt_control_seed"], 0)
        self.assertEqual(len(report["inputs"]), 62)
        self.assertEqual(len(report["initial_seed_words"]), 2597)
        self.assertFalse(evidence["native_prx_records_used"])
        self.assertTrue(evidence["known_negative_raw_elf_producer"])
        self.assertEqual(evidence["expected_negative_rejection"]["reset_error"], "0x80020148")
        self.assertEqual(evidence["expected_negative_rejection"]["first_failure_address"], "0xbc100040")
        self.assertTrue(evidence["module_input_contract"]["current_raw_elf_module_buffers_known_negative"])
        self.assertEqual(evidence["module_input_contract"]["accepted_wrappers"], ["~PSP"])
        self.assertEqual(evidence["available_encrypted_sources"]["contract_status"],
                         "local_psar_payload_and_extract_only_wrappers_available")
        if evidence["available_encrypted_sources"]["data_psar"]["present"]:
            self.assertEqual(evidence["available_encrypted_sources"]["data_psar"]["magic"], "unknown:d5ffd304")
            self.assertEqual(evidence["available_encrypted_sources"]["data_psar"]["psar_payload_offset"], "0x200")
        self.assertEqual(evidence["config_file_destination"]["address"], "0x88613370")
        self.assertEqual(evidence["config_file_destination"]["copied_mode_string"], "/kd/sysmem.prx")


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
