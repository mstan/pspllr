"""Pin real reboot-to-SysMem/LoadCore execution frontiers."""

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
    mode = sys.argv[2] if len(sys.argv) == 3 else ""
    protection_enabled = mode == "--protection"
    count_enabled = mode == "--count"
    loadcore_enabled = mode in ("--startup", "--loadcore", "--count")
    if len(sys.argv) not in (2, 3) or (mode and not (protection_enabled or loadcore_enabled)):
        raise RuntimeError("usage: boot_sysmem_frontier_test.py RUNTIME [--protection|--startup|--loadcore|--count]")
    if not personalized_required_inputs_available("SysMem"):
        return 77
    if loadcore_enabled:
        loadcore = ROOT.parent / "dumps/firmware661/out_extract_only_from_DATA_PSAR_0x200/F0/kd/loadcore.prx"
        if not loadcore.is_file():
            print("wrapped LoadCore unavailable; LoadCore CACHE4 frontier NOT VALIDATED")
            return 77
    with tempfile.TemporaryDirectory(prefix="psprecomp-firmware-sysmem-") as temporary:
        root = Path(temporary)
        seed, keys, _ = derive_personalized_inputs(root)
        output = root / "boot"
        budget = 30000000 if loadcore_enabled else 10000000
        command = personalized_base_command(runtime, output, seed, keys, budget)
        command += ["--cache18-profile", "psp-1000-hw-cache18-20260906",
                    "--icache-index-profile", "psp-1000-hw-icache-index-20260906",
                    "--cp0-register24-seed", "0xec400000",
                    "--ram-configuration-seed", "0x30000001"]
        if protection_enabled or loadcore_enabled:
            command += ["--memory-protection-profile", "stage3-01g-661-main-kernel-cf-v1"]
        if loadcore_enabled:
            command += ["--memory-startup-profile", "sysmem-01g-no-extended-partitions-v1"]
        if count_enabled:
            command += ["--cache4-profile", "psp-1000-hw-cache4-20260907"]
        previous = None
        for _ in range(2):
            result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
            if result.returncode != 2:
                if count_enabled:
                    expected = "unresolved MFC0 Count"
                elif loadcore_enabled:
                    expected = "unresolved LoadCore CACHE4"
                else:
                    expected = "unresolved protection write"
                raise RuntimeError(f"expected {expected}: {result.stdout}\n{result.stderr}")
            report_bytes = (output / "last_run_report.json").read_bytes()
            identity_bytes = (output / "run-identity.json").read_bytes()
            report = json.loads(report_bytes)
            identity = json.loads(identity_bytes)
            failure = report["first_failure"]
            expected_retired = (12794644 if count_enabled else
                                (12786760 if loadcore_enabled else
                                 (8769396 if protection_enabled else 8769366)))
            assert report["retired_instructions"] == expected_retired
            expected_stop = "cpu_fault" if count_enabled else "memory_access_rejected"
            assert report["stop_reason"] == expected_stop and not report["boot_complete"]
            if count_enabled:
                assert (failure["pc"], failure["word"]) == ("0x8801d8cc", "0x40044800")
            elif loadcore_enabled:
                assert (failure["pc"], failure["word"], failure["access"], failure["address"]) == (
                    "0x8801e4ac", "0xbc640000", "cache", "0x00000000")
                assert "CACHE selector" in failure.get("detail", "")
            elif protection_enabled:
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
            if count_enabled:
                assert not report["main"]["pending_exception"]
                assert report["main"]["pc"] == "0x8801d8cc"
                assert report["main"]["fault"]["kind"] == 7
                assert report["main"]["fault"]["pc"] == "0x8801d8cc"
                assert report["main"]["fault"]["word"] == "0x40044800"
                assert report["main"]["fault"]["address"] == "0x8801d8cc"
                assert "mfc0_count" in report["main"]["fault"].get("message", "")
            elif loadcore_enabled:
                assert not report["main"]["pending_exception"]
                assert report["main"]["pc"] == "0x8801e4ac"
                assert report["main"]["fault"]["kind"] == 7
                assert report["main"]["fault"]["word"] == "0xbc640000"
                assert "CACHE selector" in report["main"]["fault"].get("message", "")
            else:
                assert report["main"]["pending_exception"]
            for record in (report, identity):
                assert record["ram_configuration_seed"] == "0x30000001"
                assert "d7c63c4d7ec7f68ced47e850e51de7a3e319473eef05864675f3e7373850bdc8" in record["ram_configuration_evidence"]
                assert record["icache_index_profile"] == "psp-1000-hw-icache-index-20260906"
                if loadcore_enabled:
                    assert record["memory_protection_profile"] == "stage3-01g-661-main-kernel-cf-v1"
                    assert record["memory_startup_profile"] == "sysmem-01g-no-extended-partitions-v1"
                    if count_enabled:
                        assert record["cache4_profile"] == "psp-1000-hw-cache4-20260907"
                        cache4_raw_sha256 = "e749f102a372b06df2075b5c11c9b8b3197445bc5ed69f45c8677eb8a46eccc4"
                        if "cache4_raw_sha256" in record:
                            assert record["cache4_raw_sha256"] == cache4_raw_sha256
                        else:
                            assert cache4_raw_sha256 in record["cache4_evidence"]
                        assert "HW-ICACHE-CACHE4-001-20260907" in record["cache4_evidence"]
                        assert "Config I-cache span 0x4000" in record["cache4_evidence"]
                        assert "disabled IRQ latch" in record["cache4_evidence"]
                    else:
                        assert not record.get("cache4_profile")
            if loadcore_enabled:
                assert report["memory_protection_initial_words"] == ["0xcccccccc"] * 4
                assert report["memory_protection_words"] == ["0xcccccccc"] * 2 + ["0xffffffff"] * 2
                assert report["memory_startup_initial_words"] == [
                    "0x00000000", "0x00000000", "0x00000000", "0x00000000",
                    "0x00000000", "0x01ff009f", None]
                assert report["memory_startup_words"] == [
                    "0x00000000", "0x00000000", "0x00000000", "0x00000000",
                    "0x00000000", "0x01ff009f", "0x00000001"]
            ram_accesses = [access for row in report["trace"] for access in row["accesses"]
                            if access["address"] == "0xbc100040"]
            if not loadcore_enabled:
                assert [(a["kind"], a["value"], a["accepted"]) for a in ram_accesses] == [
                    ("load", "0x30000001", True), ("store", "0x30000001", True)]
            kirk = report["kirk_runtime"]
            txn = kirk["last_completed_transaction"]
            if loadcore_enabled:
                assert kirk["delivered_events"] == 16
                assert (txn["command"], txn["result"], txn["input_size"], txn["output_size"]) == (
                    1, 0, 19200, 18915)
                assert txn["source"] == "0x0880a6c0"
                assert txn["destination"] == "0x0880a680"
                assert txn["input_sha256"] == "8a5e25b60ad7834d0ff419e0b79944aaca6c4011e79de150dce2f91043b60782"
                assert txn["output_sha256"] == "5c1bfef6a74e7343e61a8d0bdaa053d7de1aff046e56310048741e1d54c2123b"
            else:
                assert kirk["delivered_events"] == 8
                assert (txn["command"], txn["result"], txn["output_size"]) == (1, 0, 42242)
                assert txn["output_sha256"] == "978e40e10179c855fde109bb735e6a4fe30901b81715b4ab29a7c1cad0925c36"
            misses = json.loads((output / "dispatch_misses.log").read_bytes())
            assert not misses["compiled_dispatch_active"]
            current = (report_bytes, identity_bytes)
            if previous is not None:
                assert current == previous, "SysMem report/run identity did not repeat byte for byte"
            previous = current
        label = ("LoadCore MFC0 Count" if count_enabled else
                 ("LoadCore CACHE4-off" if loadcore_enabled else "Real SysMem controller"))
        print(label + " frontier reproduced twice; boot NOT COMPLETE; report " +
              hashlib.sha256(report_bytes).hexdigest())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
