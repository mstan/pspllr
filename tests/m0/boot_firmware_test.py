"""Reproduce the real locked-firmware failure, distinct from boot completion."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def run_helper(command: list[str]) -> dict:
    result = subprocess.run(command, check=False, capture_output=True, text=True,
                            cwd=ROOT)
    if result.returncode != 0:
        raise RuntimeError(f"helper failed: {' '.join(command)}\n"
                           f"{result.stdout}\n{result.stderr}")
    return json.loads(result.stdout)


def validate_cache14_report(report: dict, misses: dict) -> None:
    if (report["stop_reason"] != "memory_access_rejected" or
            report["retired_instructions"] != 32359 or
            report["first_failure"]["pc"] != "0x886023d8" or
            report["first_failure"]["word"] != "0xbd78003f" or
            report["first_failure"].get("access") != "cache" or
            report["first_failure"].get("address") != "0x88000044" or
            report["main"]["pc"] != "0x886023d8" or
            report["main"]["cop0"]["config"] != "0x00000480" or
            report["cache14_profile"] != "psp-1000-hw-cache14-20260906" or
            report["boot_complete"] or misses["compiled_dispatch_active"]):
        raise RuntimeError("cache14 personalized producer frontier changed")
    if "CACHE selector" not in report["first_failure"].get("detail", ""):
        raise RuntimeError("cache14 frontier no longer stops on selector 18")
    kirk = report.get("kirk_runtime", {})
    if (kirk.get("delivered_events") != 8 or
            kirk.get("command8_latency_cycles") != 7 or
            kirk.get("command7_latency_cycles") != 7 or
            kirk.get("command1_latency_cycles") != 7):
        raise RuntimeError("KIRK event count or functional latency profile changed")
    completed = kirk.get("last_completed_transaction") or {}
    if (completed.get("command") != 1 or completed.get("result") != 0 or
            completed.get("output_size") != 42242 or
            completed.get("output_sha256") !=
            "978e40e10179c855fde109bb735e6a4fe30901b81715b4ab29a7c1cad0925c36"):
        raise RuntimeError("final SysMem CMD1 output no longer matches the independent OpenSSL oracle")
    if (completed.get("source") != "0x08800040" or
            completed.get("destination") != "0x08800000"):
        raise RuntimeError("final SysMem CMD1 DMA source/destination changed")
    boot_data = report.get("boot_data_window", {})
    if (boot_data.get("initial_sha256") !=
            "70dc7cadcad9e4b2e4622ee3d652031636a0159ad227b332ef2068248d03d7e6" or
            boot_data.get("size") != 1024):
        raise RuntimeError("post-IPL boot data window identity changed")
    static = kirk.get("static_key_profile", {})
    if (static.get("sha256") !=
            "89b6742683a978dab4674a1f14480e257aa542116eac1192cb431758538f6a05" or
            static.get("size") != 32 or
            completed.get("static_key_profile_identity") !=
            "public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1"):
        raise RuntimeError("KIRK static key profile identity changed")



def validate_cache18_report(report: dict, misses: dict) -> None:
    if (report["stop_reason"] != "cpu_fault" or
            report["retired_instructions"] != 8767567 or
            report["first_failure"]["pc"] != "0x88600880" or
            report["first_failure"]["word"] != "0x4018c000" or
            report["main"]["pc"] != "0x88600880" or
            report["main"]["fault"]["kind"] != 7 or
            report["main"]["fault"]["word"] != "0x4018c000" or
            report["main"]["fault"]["address"] != "0x88600880" or
            report["main"]["cop0"]["config"] != "0x00000480" or
            report["cache14_profile"] != "psp-1000-hw-cache14-20260906" or
            report["cache18_profile"] != "psp-1000-hw-cache18-20260906" or
            report["boot_complete"] or misses["compiled_dispatch_active"]):
        raise RuntimeError("cache18 personalized producer frontier changed")
    # Register 24 is now decoded, but this older recipe deliberately supplies
    # no seed: retain the same PC/count and require its explicit-input guard.
    if "MFC0 CP0 register 24 requires an explicit valid profile seed" not in report["main"]["fault"].get("message", ""):
        raise RuntimeError("cache18 frontier no longer stops on the unseeded CP0 register 24 read")
    kirk = report.get("kirk_runtime", {})
    if (kirk.get("delivered_events") != 8 or
            kirk.get("command8_latency_cycles") != 7 or
            kirk.get("command7_latency_cycles") != 7 or
            kirk.get("command1_latency_cycles") != 7 or
            kirk.get("command11_latency_cycles") != 7 or
            kirk.get("command17_latency_cycles") != 7):
        raise RuntimeError("KIRK event count or functional latency profile changed under cache18")
    completed = kirk.get("last_completed_transaction") or {}
    if (completed.get("command") != 1 or completed.get("result") != 0 or
            completed.get("output_size") != 42242 or
            completed.get("output_sha256") !=
            "978e40e10179c855fde109bb735e6a4fe30901b81715b4ab29a7c1cad0925c36" or
            completed.get("source") != "0x08800040" or
            completed.get("destination") != "0x08800000"):
        raise RuntimeError("final SysMem CMD1 output no longer matches the independent OpenSSL oracle")
    boot_data = report.get("boot_data_window", {})
    if (boot_data.get("initial_sha256") !=
            "70dc7cadcad9e4b2e4622ee3d652031636a0159ad227b332ef2068248d03d7e6" or
            boot_data.get("size") != 1024):
        raise RuntimeError("post-IPL boot data window identity changed under cache18")
    static = kirk.get("static_key_profile", {})
    if (static.get("sha256") !=
            "89b6742683a978dab4674a1f14480e257aa542116eac1192cb431758538f6a05" or
            static.get("size") != 32 or
            completed.get("static_key_profile_identity") !=
            "public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1"):
        raise RuntimeError("KIRK static key profile identity changed under cache18")


def personalized_required_inputs_available(label: str) -> bool:
    required = [
        ROOT.parent / "dumps/firmware661/out/PSARDUMPER/reboot_01g.bin",
        ROOT.parent / "dumps/firmware661/out_extract_only_from_DATA_PSAR_0x200/F0/kd/sysmem.prx",
        ROOT.parent / "refs/pspdecrypt/PrxDecrypter.cpp",
        ROOT.parent / "refs/pspdecrypt/libkirk/kirk_engine.c",
    ]
    if not all(path.is_file() for path in required):
        print(f"locked firmware/public compatibility inputs unavailable; {label} boot regression NOT VALIDATED")
        return False
    return True


def derive_personalized_inputs(output: Path) -> tuple[dict, dict, Path]:
    inputs = output / "derived-inputs"
    inputs.mkdir()
    seed = run_helper([
        sys.executable, str(ROOT / "tools/boot/derive_postipl_seed.py"),
        "--output-dir", str(inputs),
    ])
    keys = run_helper([
        sys.executable, str(ROOT / "tools/boot/derive_kirk_key_profile.py"),
        "--output-dir", str(inputs),
    ])
    return seed, keys, inputs


def personalized_base_command(runtime: Path, boot_output: Path, seed: dict,
                              keys: dict, budget: int) -> list[str]:
    return [
        sys.executable, str(ROOT / "tools/boot/run_boot.py"),
        "--runtime", str(runtime),
        "--output-dir", str(boot_output),
        "--recipe", "reboot-producer",
        "--module-input", "personalized",
        "--config-seed", "0x480",
        "--cache14-profile", "psp-1000-hw-cache14-20260906",
        "--kirk-latency-cycles", "7",
        "--kirk-static-keys", str(Path(keys["keys"])),
        "--kirk-static-profile", keys["profile_identity"],
        "--kirk-static-evidence",
        "pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys",
        "--boot-data-window", str(Path(seed["window"])),
        "--boot-data-profile", seed["profile_identity"],
        "--boot-data-evidence",
        "algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state",
        "--budget", str(budget),
    ]

def run_cache14(runtime: Path) -> int:
    if not personalized_required_inputs_available("cache14"):
        return 77
    with tempfile.TemporaryDirectory(prefix="psprecomp-firmware-cache14-") as temporary:
        output = Path(temporary)
        seed, keys, _inputs = derive_personalized_inputs(output)
        boot_output = output / "boot-cache14"
        command = personalized_base_command(runtime, boot_output, seed, keys,
                                            1000000)
        previous_report = None
        previous_identity = None
        for _ in range(2):
            result = subprocess.run(command, check=False, capture_output=True,
                                    text=True, cwd=ROOT)
            if result.returncode != 2:
                raise RuntimeError(f"expected cache14 frontier rejection, got {result.returncode}: "
                                   f"{result.stdout}\n{result.stderr}")
            report_bytes = (boot_output / "last_run_report.json").read_bytes()
            identity_bytes = (boot_output / "run-identity.json").read_bytes()
            report = json.loads(report_bytes)
            identity = json.loads(identity_bytes)
            misses = json.loads((boot_output / "dispatch_misses.log").read_text(encoding="utf-8"))
            validate_cache14_report(report, misses)
            if previous_report is not None and report_bytes != previous_report:
                raise RuntimeError("cache14 personalized producer report is not byte-repeatable")
            if previous_identity is not None and identity_bytes != previous_identity:
                raise RuntimeError("cache14 personalized producer run identity is not byte-repeatable")
            if (identity.get("cache14_profile") != "psp-1000-hw-cache14-20260906" or
                    identity.get("cache14_raw_sha256") !=
                    "056f4186f9cc09980b6a6e6623cd043a9ec8e87732b95ce49525b92f440e5e4a"):
                raise RuntimeError("run identity lost the cache14 profile")
            previous_report = report_bytes
            previous_identity = identity_bytes
    print("cache14 personalized firmware frontier reproduced twice; boot NOT COMPLETE")
    return 0


def run_cache18(runtime: Path) -> int:
    if not personalized_required_inputs_available("cache18"):
        return 77
    with tempfile.TemporaryDirectory(prefix="psprecomp-firmware-cache18-") as temporary:
        output = Path(temporary)
        seed, keys, _inputs = derive_personalized_inputs(output)
        boot_output = output / "boot-cache18"
        command = personalized_base_command(runtime, boot_output, seed, keys,
                                            10000000)
        command += ["--cache18-profile", "psp-1000-hw-cache18-20260906"]
        previous_report = None
        previous_identity = None
        for _ in range(2):
            result = subprocess.run(command, check=False, capture_output=True,
                                    text=True, cwd=ROOT)
            if result.returncode != 2:
                raise RuntimeError(f"expected cache18 frontier rejection, got {result.returncode}: "
                                   f"{result.stdout}\n{result.stderr}")
            report_bytes = (boot_output / "last_run_report.json").read_bytes()
            identity_bytes = (boot_output / "run-identity.json").read_bytes()
            report = json.loads(report_bytes)
            identity = json.loads(identity_bytes)
            misses = json.loads((boot_output / "dispatch_misses.log").read_text(encoding="utf-8"))
            validate_cache18_report(report, misses)
            if previous_report is not None and report_bytes != previous_report:
                raise RuntimeError("cache18 personalized producer report is not byte-repeatable")
            if previous_identity is not None and identity_bytes != previous_identity:
                raise RuntimeError("cache18 personalized producer run identity is not byte-repeatable")
            if (identity.get("cache14_profile") != "psp-1000-hw-cache14-20260906" or
                    identity.get("cache14_raw_sha256") !=
                    "056f4186f9cc09980b6a6e6623cd043a9ec8e87732b95ce49525b92f440e5e4a" or
                    identity.get("cache18_profile") != "psp-1000-hw-cache18-20260906" or
                    identity.get("cache18_raw_sha256") !=
                    "91d5d164c056add149dd2a81d861ce7c0e124fbf4ab9327302750490abc65002"):
                raise RuntimeError("run identity lost cache14/cache18 profile evidence")
            previous_report = report_bytes
            previous_identity = identity_bytes
    print("cache18 personalized firmware frontier reproduced twice; boot NOT COMPLETE")
    return 0

def main() -> int:
    encrypted = len(sys.argv) == 3 and sys.argv[2] == "--encrypted"
    cache14 = len(sys.argv) == 3 and sys.argv[2] == "--cache14"
    cache18 = len(sys.argv) == 3 and sys.argv[2] == "--cache18"
    if len(sys.argv) not in (2, 3) or (len(sys.argv) == 3 and not (encrypted or cache14 or cache18)):
        raise RuntimeError("usage: boot_firmware_test.py RUNTIME [--encrypted|--cache14|--cache18]")
    firmware = ROOT.parent / "dumps/firmware661/out/PSARDUMPER/reboot_01g.bin"
    if not firmware.is_file():
        print("locked firmware unavailable; real boot frontier NOT VALIDATED")
        return 77
    wrapped = ROOT.parent / "dumps/firmware661/out_extract_only_from_DATA_PSAR_0x200/F0/kd/sysmem.prx"
    if encrypted and not wrapped.is_file():
        print("wrapped firmware unavailable; encrypted producer NOT VALIDATED")
        return 77
    runtime = Path(sys.argv[1]).resolve(strict=True)
    if cache14:
        return run_cache14(runtime)
    if cache18:
        return run_cache18(runtime)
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
