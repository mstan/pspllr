"""Reproduce the real locked-firmware failure, distinct from boot completion."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def main() -> int:
    encrypted = len(sys.argv) == 3 and sys.argv[2] == "--encrypted"
    firmware = ROOT.parent / "dumps/firmware661/out/PSARDUMPER/reboot_01g.bin"
    if not firmware.is_file():
        print("locked firmware unavailable; real boot frontier NOT VALIDATED")
        return 77
    wrapped = ROOT.parent / "dumps/firmware661/out_extract_only_from_DATA_PSAR_0x200/F0/kd/sysmem.prx"
    if encrypted and not wrapped.is_file():
        print("wrapped firmware unavailable; encrypted producer NOT VALIDATED")
        return 77
    runtime = Path(sys.argv[1]).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="psprecomp-firmware-frontier-") as temporary:
        output = Path(temporary)
        command = [sys.executable, str(ROOT / "tools/boot/run_boot.py"),
                   "--runtime", str(runtime), "--output-dir", str(output)]
        if encrypted:
            command += ["--recipe", "reboot-producer", "--module-input", "encrypted",
                        "--config-seed", "0x480"]
        previous = None
        for _ in range(2):
            result = subprocess.run(command, check=False, capture_output=True, text=True)
            if result.returncode != 2:
                raise RuntimeError(f"expected current firmware rejection, got {result.returncode}: "
                                   f"{result.stdout}\n{result.stderr}")
            report = json.loads((output / "last_run_report.json").read_text(encoding="utf-8"))
            misses = json.loads((output / "dispatch_misses.log").read_text(encoding="utf-8"))
            if encrypted:
                if (report["stop_reason"] != "cpu_fault" or
                        report["retired_instructions"] != 4128 or
                        report["first_failure"]["pc"] != "0x88600b30" or
                        report["first_failure"]["word"] != "0xbcf40000" or
                        report["main"]["gpr"][6] != "0x00000008" or
                        report["config_seed"] != "0x00000480" or
                        report["boot_complete"] or misses["compiled_dispatch_active"]):
                    raise RuntimeError("wrapped producer/cache frontier changed; review actual firmware path")
                if previous is not None and report != previous:
                    raise RuntimeError("wrapped producer reports are not repeatable")
                previous = report
                continue
            if (report["stop_reason"] != "stop_before" or report["retired_instructions"] != 634299 or
                    report["main"]["pc"] != "0x886029a8" or
                    report["main"]["fault"]["kind"] != 0 or
                    "first boot-argument read" not in report["detail"] or report["boot_complete"] or
                    misses["compiled_dispatch_active"]):
                raise RuntimeError("firmware frontier changed: review first divergence and update evidence")
            if (len(report["trace"]) != 128 or
                    report["trace"][-1]["before"]["pc"] != "0x88603d10" or
                    report["trace"][-1]["accesses"][0]["value"] != "0x27bd0010" or
                    report["main"]["gpr"][29] != "0x887fffa0" or
                    report["main"]["cp0_status_readback_hazard"]):
                raise RuntimeError("memset return delay slot or reboot stack differs from independent disassembly")
            if previous is not None and report != previous:
                raise RuntimeError("identical reboot inputs produced different architectural reports")
            previous = report
    print("real firmware frontier reproduced twice; boot NOT COMPLETE")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
