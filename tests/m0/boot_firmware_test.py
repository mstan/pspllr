"""Reproduce the real locked-firmware failure, distinct from boot completion."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def main() -> int:
    firmware = ROOT.parent / "dumps/firmware661/out/PSARDUMPER/reboot_01g.bin"
    if not firmware.is_file():
        print("locked firmware unavailable; real boot frontier NOT VALIDATED")
        return 77
    runtime = Path(sys.argv[1]).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="psprecomp-firmware-frontier-") as temporary:
        output = Path(temporary)
        command = [sys.executable, str(ROOT / "tools/boot/run_boot.py"),
                   "--runtime", str(runtime), "--output-dir", str(output)]
        previous = None
        for _ in range(2):
            result = subprocess.run(command, check=False, capture_output=True, text=True)
            if result.returncode != 2:
                raise RuntimeError(f"expected current firmware rejection, got {result.returncode}: "
                                   f"{result.stdout}\n{result.stderr}")
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
            misses = json.loads((output / "dispatch_misses.log").read_text(encoding="utf-8"))
            if (report["stop_reason"] != "cpu_fault" or report["retired_instructions"] != 6 or
                    report["main"]["pc"] != "0x88600018" or
                    report["main"]["fault"]["word"] != "0x409a6000" or
                    "mtc0_status" not in report["detail"] or report["boot_complete"] or
                    misses["compiled_dispatch_active"]):
                raise RuntimeError("firmware frontier changed: review first divergence and update evidence")
            if len(report["trace"]) != 7 or report["trace"][-1]["accesses"][0]["value"] != "0x409a6000":
                raise RuntimeError("faulting instruction was not captured at its actual fetch")
            if previous is not None and report != previous:
                raise RuntimeError("identical reboot inputs produced different architectural reports")
            previous = report
    print("real reboot frontier reproduced twice; MTC0 Status remains unsupported; boot NOT COMPLETE")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
