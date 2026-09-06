#!/usr/bin/env python3
"""Verify the locked firmware and run its real reboot prefix in psp-runtime."""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "profile"))
import profile_tool  # noqa: E402

REBOOT_SIZE = 77320
REBOOT_SHA256 = "89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4"
REBOOT_ENTRY = 0x88600000
REBOOT_PREFIX = (
    0x401A6000, 0x3C1BFFBF, 0x377BFFF9, 0x035BD024,
    0x241B0000, 0x035BD025, 0x409A6000,
)


def wire_string(value: str) -> str:
    if any(ord(character) < 32 for character in value):
        raise ValueError("control character in boot manifest string")
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def write_json(path: Path, value: object) -> None:
    path.write_bytes(profile_tool.canonical_bytes(value))


def prepare(output: Path, status_seed: int) -> Path:
    profile = profile_tool.validate_profile(
        profile_tool.read_canonical_json(ROOT / "profiles" / "01g-661.json"))
    flash0 = ROOT.parent / "dumps" / "firmware661" / "out" / "F0"
    inventory = profile_tool.inventory_flash0(flash0)
    if profile_tool.build_profile(inventory) != profile:
        raise ValueError("local Flash0 inventory differs from the locked 01g/6.61 profile")
    reboot = flash0.parent / "PSARDUMPER" / "reboot_01g.bin"
    data = reboot.read_bytes()
    if len(data) != REBOOT_SIZE or hashlib.sha256(data).hexdigest() != REBOOT_SHA256:
        raise ValueError("local reboot image differs from the reviewed 01g/6.61 input")
    if struct.unpack_from("<7I", data) != REBOOT_PREFIX:
        raise ValueError("reboot entry instructions differ from independent prefix evidence")
    if not 0 <= status_seed <= 0xFFFFFFFF or status_seed & 0x18:
        raise ValueError("Status seed must be a 32-bit kernel-mode sample")
    profile_digest = profile_tool.machine_profile_digest(profile)
    status_evidence = (
        "explicit exploratory input sample; not a measured reset value; HW-BOOT-001"
    )
    image_evidence = (
        "exact 01g/6.61 reboot image; uOFW src/reboot/main.c _start; "
        "local entry words independently checked"
    )
    # This prefix does not read a0..a3 or any boot argument RAM. A future CPU
    # admission must not silently advance into the still-unspecified handoff.
    boundary_evidence = (
        "end of qualified entry prefix; a0/a1 boot descriptors and device state "
        "need provenance before extending this recipe; HW-BOOT-001"
    )
    lines = [
        "psprecomp.boot-handoff.v1",
        f"profile {profile_digest}",
        'recipe "01g-661-reboot-prefix-v1"',
        f"entry 0x{REBOOT_ENTRY:08x}",
        f"status 0x{status_seed:08x} {wire_string(status_evidence)}",
        f"stop_before 0x{REBOOT_ENTRY + 28:08x} {wire_string(boundary_evidence)}",
        f"image 0x{REBOOT_ENTRY:08x} {REBOOT_SIZE} {REBOOT_SHA256} "
        f"{wire_string(reboot.as_posix())} {wire_string(image_evidence)}",
    ]
    output.mkdir(parents=True, exist_ok=True)
    manifest = output / "handoff.txt"
    manifest.write_bytes(("\n".join(lines) + "\n").encode("utf-8"))
    write_json(output / "handoff-evidence.json", {
        "schema": "psprecomp.boot-evidence.v1",
        "recipe": "01g-661-reboot-prefix-v1",
        "profile_sha256": profile_digest,
        "firmware_sha256": REBOOT_SHA256,
        "entry": REBOOT_ENTRY,
        "status_seed": status_seed,
        "status_evidence": status_evidence,
        "images": [{"path": str(reboot), "sha256": REBOOT_SHA256,
                    "size": REBOOT_SIZE, "address": REBOOT_ENTRY,
                    "evidence": image_evidence}],
        "stop_before": REBOOT_ENTRY + 28,
        "boundary_evidence": boundary_evidence,
        "boot_complete": False,
        "hardware_validated_handoff": False,
        "unprovided_state": ["boot argument descriptors", "CP0 Count/reset state",
                             "interrupt controller", "clocks", "KIRK", "idstorage contents"],
    })
    return manifest


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path,
                        default=ROOT / "build-recovery" / "runtime" / "psp-runtime.exe")
    parser.add_argument("--output-dir", type=Path,
                        default=ROOT / "build-recovery" / "boot")
    parser.add_argument("--status-seed", type=lambda value: int(value, 0), default=0)
    parser.add_argument("--budget", type=int, default=1000000)
    parser.add_argument("--prepare-only", action="store_true")
    args = parser.parse_args()
    output = args.output_dir.resolve()
    try:
        manifest = prepare(output, args.status_seed)
        if args.prepare_only:
            print(json.dumps({"handoff": str(manifest)}))
            return 0
        runtime = args.runtime.resolve(strict=True)
        command = [str(runtime), "--handoff", str(manifest), "--output-dir", str(output),
                   "--budget", str(args.budget)]
        revision = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "HEAD"],
                                  check=True, capture_output=True, text=True).stdout.strip()
        changes = subprocess.run(["git", "-C", str(ROOT), "status", "--porcelain"],
                                 check=True, capture_output=True, text=True).stdout
        write_json(output / "run-identity.json", {
            "schema": "psprecomp.boot-run-identity.v1", "argv": command,
            "source_revision": revision, "source_dirty": bool(changes),
            "runtime_sha256": hashlib.sha256(runtime.read_bytes()).hexdigest(),
            "handoff_sha256": hashlib.sha256(manifest.read_bytes()).hexdigest(),
        })
        result = subprocess.run(command, check=False)
        return result.returncode
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(json.dumps({"error": str(error)}), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
