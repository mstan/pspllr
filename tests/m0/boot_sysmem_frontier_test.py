"""Pin real reboot-to-SysMem execution with and without C/F protection."""

import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

from boot_firmware_test import (
    ROOT, derive_personalized_inputs, personalized_base_command,
    personalized_required_inputs_available,
)


def main() -> int:
    runtime = Path(sys.argv[1]).resolve(strict=True)
    protection_enabled = len(sys.argv) == 3 and sys.argv[2] == "--protection"
    if not personalized_required_inputs_available("SysMem"):
        return 77
    with tempfile.TemporaryDirectory(prefix="psprecomp-firmware-sysmem-") as temporary:
        root = Path(temporary)
        seed, keys, _ = derive_personalized_inputs(root)
        output = root / "boot"
        command = personalized_base_command(runtime, output, seed, keys, 10000000)
        command += ["--cache18-profile", "psp-1000-hw-cache18-20260906",
                    "--icache-index-profile", "psp-1000-hw-icache-index-20260906",
                    "--cp0-register24-seed", "0xec400000",
                    "--ram-configuration-seed", "0x30000001"]
        if protection_enabled:
            command += ["--memory-protection-profile", "stage3-01g-661-main-kernel-cf-v1"]
        previous = None
        for _ in range(2):
            result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
            if result.returncode != 2:
                raise RuntimeError(f"expected an unresolved protection write: {result.stdout}\n{result.stderr}")
            report_bytes = (output / "last_run_report.json").read_bytes()
            identity_bytes = (output / "run-identity.json").read_bytes()
            report = json.loads(report_bytes)
            identity = json.loads(identity_bytes)
            failure = report["first_failure"]
            assert report["retired_instructions"] == (8769396 if protection_enabled else 8769366)
            assert report["stop_reason"] == "memory_access_rejected" and not report["boot_complete"]
            if protection_enabled:
                assert (failure["pc"], failure["word"], failure["access"], failure["address"]) == (
                    "0x8800a4b4", "0xac310048", "store", "0xbc000048")
                assert report["trace"][-1]["before"]["gpr"][17] == "0x00000001"
                assert report["main"]["cop0"]["epc"] == "0x8800a4b0"
                assert report["main"]["cop0"]["cause"] == "0x8000001c"
                assert report["memory_protection_initial_words"] == ["0xcccccccc"] * 4
                assert report["memory_protection_words"] == ["0xcccccccc"] * 2 + ["0xffffffff"] * 2
                stores = [a for t in report["trace"] for a in t["accesses"]
                          if a["kind"] == "store" and a["address"] in
                          ("0xbc000000", "0xbc000004", "0xbc000008", "0xbc00000c")]
                assert [(a["address"], a["value"], a["accepted"]) for a in stores] == [
                    ("0xbc000000", "0xcccccccc", True), ("0xbc000004", "0xcccccccc", True),
                    ("0xbc000008", "0xffffffff", True), ("0xbc00000c", "0xffffffff", True)]
            else:
                assert (failure["pc"], failure["word"], failure["access"], failure["address"]) == (
                    "0x8800a33c", "0xaca40000", "store", "0xbc000000")
                assert report["trace"][-1]["before"]["gpr"][4] == "0xcccccccc"
                assert report["main"]["cop0"]["epc"] == failure["pc"]
            assert report["main"]["pending_exception"]
            for record in (report, identity):
                assert record["ram_configuration_seed"] == "0x30000001"
                assert "d7c63c4d7ec7f68ced47e850e51de7a3e319473eef05864675f3e7373850bdc8" in record["ram_configuration_evidence"]
                assert record["icache_index_profile"] == "psp-1000-hw-icache-index-20260906"
            ram_accesses = [access for row in report["trace"] for access in row["accesses"]
                            if access["address"] == "0xbc100040"]
            assert [(a["kind"], a["value"], a["accepted"]) for a in ram_accesses] == [
                ("load", "0x30000001", True), ("store", "0x30000001", True)]
            kirk = report["kirk_runtime"]
            txn = kirk["last_completed_transaction"]
            assert kirk["delivered_events"] == 8
            assert (txn["command"], txn["result"], txn["output_size"]) == (1, 0, 42242)
            assert txn["output_sha256"] == "978e40e10179c855fde109bb735e6a4fe30901b81715b4ab29a7c1cad0925c36"
            misses = json.loads((output / "dispatch_misses.log").read_bytes())
            assert not misses["compiled_dispatch_active"]
            current = (report_bytes, identity_bytes)
            if previous is not None:
                assert current == previous, "SysMem report/run identity did not repeat byte for byte"
            previous = current
        print("Real SysMem controller frontier reproduced twice; boot NOT COMPLETE; report " +
              hashlib.sha256(report_bytes).hexdigest())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
