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
import sys
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "tools" / "profile"))
import profile_tool  # noqa: E402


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
                 extra: list[str] | None = None, profile: str = PROFILE_DIGEST) -> str:
        records = [
            "psprecomp.boot-handoff.v1",
            f"profile {profile}",
            'recipe "black-box boot runtime test"',
            f"entry 0x{entry:08x}",
            'status 0x00000000 "kernel reset status for CLI contract test"',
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


if __name__ == "__main__":
    unittest.main(argv=[sys.argv[0]])
