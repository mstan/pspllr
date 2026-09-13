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


COUNT_CLOCK_PROFILE = "psp-1000-main-active-count-functional-v1"
COUNT_CLOCK_IDENTITY_EVIDENCE = (
    "HW-CP0-COUNT-001-20260907; explicit functional Main active-clock profile: "
    "epoch 0, rate 1/1 Count tick per active functional CPU cycle, PSP-1000 observed "
    "CPU 222 MHz / bus 111 MHz; base instruction cost 1 and backward taken BNE cost 3 "
    "are extrapolated from one physical busy-loop leaf; other instruction costs remain "
    "uncalibrated; elapsed idle/device time is not charged; cross-thread Main activity "
    "supported by HW-CP0-COUNT-ACTIVITY-001-20260907 raw SHA256 "
    "5329208d05e10245e8530bfa35fee36fac8c07473d8d404c3839fe21d0f92888"
)
COUNT_CLOCK_REPORT_EVIDENCE = (
    "HW-CP0-COUNT-001-20260907; raw SHA256 "
    "509c6bb9bccef5e123d3a5c90c36d72b9b5c7a88951517c84ab5b0b19a3a44c8; "
    "HW-CP0-COUNT-ACTIVITY-001-20260907 raw SHA256 "
    "5329208d05e10245e8530bfa35fee36fac8c07473d8d404c3839fe21d0f92888; "
    "Main CPU activity across guest threads; elapsed idle time is not charged; "
    "measured Count/NOP spacing and busy-loop 5*N+1; taken backward BNE cost3/base1 "
    "is a functional extrapolation from that loop, other instruction costs remain "
    "uncalibrated; queried CPU222/bus111 MHz; no reset, clock-change, Count-write, "
    "Compare, timer-IRQ, user or ME qualification"
)
COUNT_CLOCK_RAW_SHA256 = "509c6bb9bccef5e123d3a5c90c36d72b9b5c7a88951517c84ab5b0b19a3a44c8"
COUNT_ON_SEED = "0x4b1e58f0"
COUNT_ON_SEED_EVIDENCE = (
    "first live HW-CP0-COUNT-001-20260907 sample projected onto handoff active-cycle "
    "epoch0; arbitrary compatibility seed; not cold reset or upstream boot Count"
)
EXCEPTION_CONTROL_PROFILE = "exceptionman-main-cop0-init-v1"
EXCEPTION_CONTROL_IDENTITY_EVIDENCE = (
    "actual 6.61 ExceptionMan PRX SHA256 "
    "0565eb11300b53f2c75c92bb5dc76f5e9a398605bcacd5652ca779ca530adf83; "
    "uOFW source ownership of the first firmware writes to Main COP0 control 25 zero, "
    "control 9 NMI handler, control 18 NMI table, and data 25 exception entry; "
    "control/data validity remains false until the guest writes; compiled dispatch is "
    "disabled while this profile is bound; other COP0 controls and unqualified states "
    "reject; live PSPLink consistency snapshot CXC9=0x880214f8 CXC18=0x88022c48 "
    "CXC25=0x00000000 MXC25=0x88021440 SHA256 "
    "a23c5679de1976b41586f02308329389c2ec913bea5bc511bc4dbcdeeb0d340c; "
    "consistency only, not reset or write-hazard measurement; no NMI behavior claim"
)
EXCEPTION_CONTROL_REPORT_EVIDENCE = (
    "source-backed firmware-written Main control8 exception-table clear, control25 profiler-disable,"
    " control9 NMI-handler, control18 NMI-table and data25 exception-entry storage; actual 6.61 "
    "ExceptionMan SHA256 0565eb11300b53f2c75c92bb5dc76f5e9a398605bcacd5652ca779ca530adf83 and uOFW "
    "ExceptionMan ownership; live PSPLink bank-separation consistency snapshot SHA256 "
    "a23c5679de1976b41586f02308329389c2ec913bea5bc511bc4dbcdeeb0d340c; validity established by guest"
    " writes, no reset seeds; write hazards, full profiler and NMI behavior remain unqualified"
)
EXCEPTIONMAN_SHA256 = "0565eb11300b53f2c75c92bb5dc76f5e9a398605bcacd5652ca779ca530adf83"
EXCEPTIONMAN_FILE_PC_BIAS = 0x88021340
SYSMEM_SHA256 = "8e91e1968d2608da5f752e47be72b92d54fac5274bb1dae2b54979340dde8af9"
SYSMEM_FILE_PC_BIAS = 0x87ffff40
EXCEPTION_CONTROL_CACHE26_FILE_OFFSET = 0xa48
EXCEPTION_CONTROL_CACHE26_PC = "0x88021d88"
EXCEPTION_CONTROL_CACHE26_WORD = "0xbcfa0000"
CACHE1A_PROFILE = "psp-1000-hw-cache1a-20260907"
CACHE1A_RAW_SHA256 = "432f3083ec08ba6aeb90d06f5a8aa677928e0ddc9fdb7556078596da72d030d5"
EXCEPTION_CONTROL_CACHE1A_FILE_OFFSET = 0x24c
EXCEPTION_CONTROL_CACHE1A_PC = "0x8802158c"
EXCEPTION_CONTROL_CACHE1A_WORD = "0xac430004"
NMI_INIT_PROFILE = "exceptionman-01g-nmi-init-ack-v1"
NMI_INIT_EVIDENCE_MARKERS = (
    "FFFFFFFF", "BC100004", "not measured reset state",
    "readback", "NMI delivery remain unqualified")
NMI_INIT_CACHE8_FILE_OFFSET = 0x1020
NMI_INIT_CACHE8_PC = "0x88000f60"
NMI_INIT_CACHE8_WORD = "0xbc88ffc0"
NMI_INIT_CACHE8_ADDRESS = "0x8801e700"
NMI_INIT_CACHE8_BASE_GPR4 = "0x8801e740"
NMI_INIT_CACHE8_BRANCH_FILE_OFFSET = 0x101c
NMI_INIT_CACHE8_BRANCH_PC = "0x88000f5c"
NMI_INIT_CACHE8_BRANCH_WORD = "0x1485fffe"
CACHE8_PROFILE = "psp-1000-hw-cache8-20260907"
CACHE8_RAW_SHA256 = "a54b30badea5baf9f0bc6666c628ee770ebad86597200c2e05acd6c937846b73"
CACHE8_UNALIGNED_PROFILE = "psp-1000-hw-cache8-unaligned-20260907"
CACHE8_UNALIGNED_RAW_SHA256 = "00634e246a5adef9c7ae8639001ee93f2d1ec970e284f3d383e184879af2ba56"
CACHE1B_PROFILE = "psp-1000-hw-cache1b-20260907"
CACHE1B_RAW_SHA256 = "b59cfa9e2000f7cebf02eb033dd33d5342eac973498b882a16b568ce49f0fbe2"
NMI_INIT_CACHE1B_FILE_OFFSET = 0x0a20
NMI_INIT_CACHE1B_PC = "0x88000960"
NMI_INIT_CACHE1B_WORD = "0xbc9bffc0"
NMI_INIT_CACHE1B_ADDRESS = "0x8801e72c"
NMI_INIT_CACHE1B_BASE_GPR4 = "0x8801e76c"
NMI_INIT_CACHE1B_BRANCH_FILE_OFFSET = 0x0a1c
NMI_INIT_CACHE1B_BRANCH_PC = "0x8800095c"
NMI_INIT_CACHE1B_BRANCH_WORD = "0x1486fffe"
INTERRUPTMAN_SHA256 = "0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f"
INTERRUPTMAN_FILE_PC_BIAS = 0x88022c40
CACHE1B_NEXT_CTC0_FILE_OFFSET = 0x11cc
CACHE1B_NEXT_CTC0_PC = "0x88023e0c"
CACHE1B_NEXT_CTC0_WORD = "0x40c37000"
CACHE1B_NEXT_CTC0_GPR3 = "0x88028400"
INTERRUPT_CONTROL_PROFILE = "interruptman-main-cop0-init-v1"
INTERRUPT_CONTROL_FRONTIER_FILE_OFFSET = 0x10fc
INTERRUPT_CONTROL_FRONTIER_PC = "0x88023d3c"
INTERRUPT_CONTROL_FRONTIER_WORD = "0xac220008"
INTERRUPT_CONTROL_FRONTIER_ADDRESS = "0xbc300008"
INTERRUPT_CONTROL_FRONTIER_RT_VALUE = "0x2000000f"
INTC_INIT_PROFILE = "interruptman-01g-intc-init-v1"
INTC_INIT_EVIDENCE_MARKERS = (
    INTERRUPTMAN_SHA256, "docs/INTC_INIT_RESULTS.md",
    "BC300008=2000000f", "BC300018=0", "BC300028=0",
    "initial state unknown", "valid disabled IRQ latch",
    "no reset", "interrupt delivery claim")
INTC_INIT_CACHE8_FILE_OFFSET = 0x1d08
INTC_INIT_CACHE8_PC = "0x88024948"
INTC_INIT_CACHE8_WORD = "0xbc880000"
INTC_INIT_CACHE8_ADDRESS = "0x88023168"
INTC_INIT_CACHE8_PREVIOUS_CACHE1A_PC = "0x88024944"
INTC_INIT_CACHE8_PREVIOUS_CACHE1A_WORD = "0xbc9a0000"
INTC_INIT_STATUS_FILE_OFFSET = 0x12b4
INTC_INIT_STATUS_PC = "0x88023ef4"
INTC_INIT_STATUS_WORD = "0x40876000"
INTC_INIT_STATUS_REQUESTED = "0x00000400"
INTC_INIT_STATUS_OLD = "0x00000000"
INTC_INIT_STATUS_DETAIL = (
    "MTC0 Status request is outside the qualified reboot-mask form Status := "
    "old & 0xffbffff9; HW-CP0-001 remains open for broader writes")
STATUS_IM_PROFILE = "interruptman-main-cp0-status-im-v1"
STATUS_IM_RAW_SHA256 = "da837e824be02fa5024befefc8eb0390d7c012863041482059d34260c5654b3a"
STATUS_IM_EVIDENCE_MARKERS = (
    "HW-CP0-STATUS-IM-20260908", STATUS_IM_RAW_SHA256,
    "docs/CP0_STATUS_IM_RESULTS.md",
    "docs/hardware-results/HW-CP0-STATUS-IM-20260908.json",
    "old & 0xffff00ff", "old | 0x8000", "no live LL",
    "no pending exception/IP", "no IRQ delivery")
INTC_INIT_STATUS_READ_PC = "0x88023ee8"
INTC_INIT_STATUS_READ_WORD = "0x40086000"
INTC_ENABLE_STATUS_READ_PC = "0x88024664"
INTC_ENABLE_STATUS_READ_WORD = "0x400f6000"
INTC_ENABLE_STATUS_OR_PC = "0x88024668"
INTC_ENABLE_STATUS_OR_WORD = "0x01f07025"
INTC_ENABLE_STATUS_WRITE_PC = "0x8802466c"
INTC_ENABLE_STATUS_WRITE_WORD = "0x408e6000"
INTC_ENABLE_STATUS_REQUESTED = "0x00008400"
INTC_INIT_COUNT_FILE_OFFSET = 0x12c0
INTC_INIT_COUNT_PC = "0x88023f00"
INTC_INIT_COUNT_WORD = "0x40804800"


def main() -> int:
    runtime = Path(sys.argv[1]).resolve(strict=True)
    mode = sys.argv[2] if len(sys.argv) == 3 else ""
    protection_enabled = mode == "--protection"
    count_off_enabled = mode == "--count"
    count_on_enabled = mode == "--count-on"
    status_im_enabled = (
        mode == "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im")
    intc_init_cache8_unaligned_enabled = (
        mode in (
            "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc",
            "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im"))
    intc_init_enabled = mode in (
        "--exception-control-cache1a-nmi-cache8-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im")
    interrupt_control_enabled = mode in (
        "--exception-control-cache1a-nmi-cache8-cache1b-control14",
        "--exception-control-cache1a-nmi-cache8-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im")
    cache1b_enabled = mode in (
        "--exception-control-cache1a-nmi-cache8-cache1b",
        "--exception-control-cache1a-nmi-cache8-cache1b-control14",
        "--exception-control-cache1a-nmi-cache8-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im")
    cache8_enabled = mode in (
        "--exception-control-cache1a-nmi-cache8",
        "--exception-control-cache1a-nmi-cache8-cache1b",
        "--exception-control-cache1a-nmi-cache8-cache1b-control14",
        "--exception-control-cache1a-nmi-cache8-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im")
    nmi_init_enabled = mode in (
        "--exception-control-cache1a-nmi",
        "--exception-control-cache1a-nmi-cache8",
        "--exception-control-cache1a-nmi-cache8-cache1b",
        "--exception-control-cache1a-nmi-cache8-cache1b-control14",
        "--exception-control-cache1a-nmi-cache8-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im")
    exception_control_enabled = mode in (
        "--exception-control", "--exception-control-cache1a",
        "--exception-control-cache1a-nmi",
        "--exception-control-cache1a-nmi-cache8",
        "--exception-control-cache1a-nmi-cache8-cache1b",
        "--exception-control-cache1a-nmi-cache8-cache1b-control14",
        "--exception-control-cache1a-nmi-cache8-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im")
    cache1a_enabled = mode in (
        "--exception-control-cache1a",
        "--exception-control-cache1a-nmi",
        "--exception-control-cache1a-nmi-cache8",
        "--exception-control-cache1a-nmi-cache8-cache1b",
        "--exception-control-cache1a-nmi-cache8-cache1b-control14",
        "--exception-control-cache1a-nmi-cache8-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc",
        "--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im")
    count_enabled = count_off_enabled or count_on_enabled or exception_control_enabled
    loadcore_enabled = mode in ("--startup", "--loadcore", "--count", "--count-on", "--exception-control", "--exception-control-cache1a", "--exception-control-cache1a-nmi", "--exception-control-cache1a-nmi-cache8", "--exception-control-cache1a-nmi-cache8-cache1b", "--exception-control-cache1a-nmi-cache8-cache1b-control14")
    loadcore_enabled = loadcore_enabled or intc_init_enabled
    if len(sys.argv) not in (2, 3) or (mode and not (protection_enabled or loadcore_enabled)):
        raise RuntimeError("usage: boot_sysmem_frontier_test.py RUNTIME [--protection|--startup|--loadcore|--count|--count-on|--exception-control|--exception-control-cache1a|--exception-control-cache1a-nmi|--exception-control-cache1a-nmi-cache8|--exception-control-cache1a-nmi-cache8-cache1b|--exception-control-cache1a-nmi-cache8-cache1b-control14|--exception-control-cache1a-nmi-cache8-cache1b-control14-intc|--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc|--exception-control-cache1a-nmi-cache8-unaligned-cache1b-control14-intc-status-im]")
    if not personalized_required_inputs_available("SysMem"):
        return 77
    if loadcore_enabled:
        flash0_kd = ROOT.parent / "dumps/firmware661/out_extract_only_from_DATA_PSAR_0x200/F0/kd"
        loadcore = flash0_kd / "loadcore.prx"
        if not loadcore.is_file():
            print("wrapped LoadCore unavailable; LoadCore CACHE4 frontier NOT VALIDATED")
            return 77
        if (count_on_enabled or exception_control_enabled) and not (flash0_kd / "exceptionman.prx").is_file():
            print("wrapped ExceptionMan unavailable; Count-on control25 frontier NOT VALIDATED")
            return 77
        if exception_control_enabled:
            actual_exceptionman = ROOT.parent / "dumps/firmware661/out/F0/kd/exceptionman.prx"
            if not actual_exceptionman.is_file():
                print("actual ExceptionMan unavailable; Exception control frontier NOT VALIDATED")
                return 77
            actual_bytes = actual_exceptionman.read_bytes()
            if hashlib.sha256(actual_bytes).hexdigest() != EXCEPTIONMAN_SHA256:
                raise RuntimeError("actual ExceptionMan identity changed")
            actual_offset = EXCEPTION_CONTROL_CACHE26_FILE_OFFSET
            actual_word = int.from_bytes(actual_bytes[actual_offset:actual_offset + 4], "little")
            actual_pc = EXCEPTIONMAN_FILE_PC_BIAS + actual_offset
            if cache1a_enabled:
                actual_offset = EXCEPTION_CONTROL_CACHE1A_FILE_OFFSET
                actual_word = int.from_bytes(actual_bytes[actual_offset:actual_offset + 4], "little")
                actual_pc = EXCEPTIONMAN_FILE_PC_BIAS + actual_offset
                if (f"0x{actual_pc:08x}", f"0x{actual_word:08x}") != (
                        EXCEPTION_CONTROL_CACHE1A_PC, EXCEPTION_CONTROL_CACHE1A_WORD):
                    raise RuntimeError("actual ExceptionMan CACHE1A NMI-store frontier word changed")
            else:
                if (f"0x{actual_pc:08x}", f"0x{actual_word:08x}") != (
                        EXCEPTION_CONTROL_CACHE26_PC, EXCEPTION_CONTROL_CACHE26_WORD):
                    raise RuntimeError("actual ExceptionMan CACHE26 frontier word changed")
            if nmi_init_enabled:
                actual_sysmem = ROOT.parent / "dumps/firmware661/out/F0/kd/sysmem.prx"
                if not actual_sysmem.is_file():
                    print("actual SysMem unavailable; NMI CACHE8 frontier NOT VALIDATED")
                    return 77
                sysmem_bytes = actual_sysmem.read_bytes()
                if hashlib.sha256(sysmem_bytes).hexdigest() != SYSMEM_SHA256:
                    raise RuntimeError("actual SysMem identity changed")
                for offset, expected_pc, expected_word, label in (
                        (NMI_INIT_CACHE8_BRANCH_FILE_OFFSET, NMI_INIT_CACHE8_BRANCH_PC,
                         NMI_INIT_CACHE8_BRANCH_WORD, "branch"),
                        (NMI_INIT_CACHE8_FILE_OFFSET, NMI_INIT_CACHE8_PC,
                         NMI_INIT_CACHE8_WORD, "CACHE8"),
                        (NMI_INIT_CACHE1B_BRANCH_FILE_OFFSET, NMI_INIT_CACHE1B_BRANCH_PC,
                         NMI_INIT_CACHE1B_BRANCH_WORD, "CACHE1B branch"),
                        (NMI_INIT_CACHE1B_FILE_OFFSET, NMI_INIT_CACHE1B_PC,
                         NMI_INIT_CACHE1B_WORD, "CACHE1B")):
                    actual_word = int.from_bytes(sysmem_bytes[offset:offset + 4], "little")
                    actual_pc = SYSMEM_FILE_PC_BIAS + offset
                    if (f"0x{actual_pc:08x}", f"0x{actual_word:08x}") != (expected_pc, expected_word):
                        raise RuntimeError(f"actual SysMem NMI {label} frontier word changed")
                if cache1b_enabled:
                    actual_interruptman = ROOT.parent / "dumps/firmware661/out/F0/kd/interruptman.prx"
                    if not actual_interruptman.is_file():
                        print("actual InterruptMan unavailable; CACHE1B-on CTC0 frontier NOT VALIDATED")
                        return 77
                    interruptman_bytes = actual_interruptman.read_bytes()
                    if hashlib.sha256(interruptman_bytes).hexdigest() != INTERRUPTMAN_SHA256:
                        raise RuntimeError("actual InterruptMan identity changed")
                    actual_word = int.from_bytes(
                        interruptman_bytes[CACHE1B_NEXT_CTC0_FILE_OFFSET:CACHE1B_NEXT_CTC0_FILE_OFFSET + 4],
                        "little")
                    actual_pc = INTERRUPTMAN_FILE_PC_BIAS + CACHE1B_NEXT_CTC0_FILE_OFFSET
                    if (f"0x{actual_pc:08x}", f"0x{actual_word:08x}") != (
                            CACHE1B_NEXT_CTC0_PC, CACHE1B_NEXT_CTC0_WORD):
                        raise RuntimeError("actual InterruptMan post-CACHE1B CTC0 frontier word changed")
                    if interrupt_control_enabled:
                        actual_word = int.from_bytes(
                            interruptman_bytes[INTERRUPT_CONTROL_FRONTIER_FILE_OFFSET:
                                               INTERRUPT_CONTROL_FRONTIER_FILE_OFFSET + 4],
                            "little")
                        actual_pc = INTERRUPTMAN_FILE_PC_BIAS + INTERRUPT_CONTROL_FRONTIER_FILE_OFFSET
                        if (f"0x{actual_pc:08x}", f"0x{actual_word:08x}") != (
                                INTERRUPT_CONTROL_FRONTIER_PC, INTERRUPT_CONTROL_FRONTIER_WORD):
                            raise RuntimeError("actual InterruptMan post-control14 MMIO frontier word changed")
                        if intc_init_enabled:
                            actual_word = int.from_bytes(
                                interruptman_bytes[INTC_INIT_CACHE8_FILE_OFFSET:
                                                   INTC_INIT_CACHE8_FILE_OFFSET + 4],
                                "little")
                            actual_pc = INTERRUPTMAN_FILE_PC_BIAS + INTC_INIT_CACHE8_FILE_OFFSET
                            if (f"0x{actual_pc:08x}", f"0x{actual_word:08x}") != (
                                    INTC_INIT_CACHE8_PC, INTC_INIT_CACHE8_WORD):
                                raise RuntimeError("actual InterruptMan post-INTC CACHE8 frontier word changed")
                            if intc_init_cache8_unaligned_enabled:
                                actual_word = int.from_bytes(
                                    interruptman_bytes[INTC_INIT_STATUS_FILE_OFFSET:
                                                       INTC_INIT_STATUS_FILE_OFFSET + 4],
                                    "little")
                                actual_pc = INTERRUPTMAN_FILE_PC_BIAS + INTC_INIT_STATUS_FILE_OFFSET
                                if (f"0x{actual_pc:08x}", f"0x{actual_word:08x}") != (
                                        INTC_INIT_STATUS_PC, INTC_INIT_STATUS_WORD):
                                    raise RuntimeError("actual InterruptMan post-CACHE8 Status frontier word changed")
                            if status_im_enabled:
                                actual_word = int.from_bytes(
                                    interruptman_bytes[INTC_INIT_COUNT_FILE_OFFSET:
                                                       INTC_INIT_COUNT_FILE_OFFSET + 4],
                                    "little")
                                actual_pc = INTERRUPTMAN_FILE_PC_BIAS + INTC_INIT_COUNT_FILE_OFFSET
                                if (f"0x{actual_pc:08x}", f"0x{actual_word:08x}") != (
                                        INTC_INIT_COUNT_PC, INTC_INIT_COUNT_WORD):
                                    raise RuntimeError("actual InterruptMan post-Status Count frontier word changed")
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
        if count_on_enabled or exception_control_enabled:
            command += ["--count-clock-profile", COUNT_CLOCK_PROFILE,
                        "--count-seed", COUNT_ON_SEED,
                        "--count-seed-evidence", COUNT_ON_SEED_EVIDENCE]
        if exception_control_enabled:
            command += ["--exception-control-profile", EXCEPTION_CONTROL_PROFILE]
        if cache1a_enabled:
            command += ["--cache1a-profile", CACHE1A_PROFILE]
        if nmi_init_enabled:
            command += ["--nmi-init-profile", NMI_INIT_PROFILE]
        if cache8_enabled:
            command += ["--cache8-profile",
                        CACHE8_UNALIGNED_PROFILE if intc_init_cache8_unaligned_enabled else CACHE8_PROFILE]
        if cache1b_enabled:
            command += ["--cache1b-profile", CACHE1B_PROFILE]
        if interrupt_control_enabled:
            command += ["--interrupt-control-profile", INTERRUPT_CONTROL_PROFILE]
        if intc_init_enabled:
            command += ["--intc-init-profile", INTC_INIT_PROFILE]
        if status_im_enabled:
            command += ["--status-im-profile", STATUS_IM_PROFILE]
        previous = None
        for _ in range(2):
            result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
            if result.returncode != 2:
                if intc_init_enabled:
                    expected = "unresolved post-INTC containing-line CACHE8 operand"
                elif interrupt_control_enabled:
                    expected = "unresolved post-control14 boot peripheral"
                elif cache1b_enabled:
                    expected = "unresolved post-CACHE1B CTC0"
                elif cache8_enabled:
                    expected = "unresolved CACHE1B"
                elif nmi_init_enabled:
                    expected = "unresolved CACHE8"
                elif cache1a_enabled:
                    expected = "unresolved NMI store"
                elif exception_control_enabled:
                    expected = "unresolved CACHE26"
                elif count_on_enabled:
                    expected = "unresolved CTC0 Count"
                elif count_off_enabled:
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
            if status_im_enabled:
                expected_retired = 13780433
            elif intc_init_cache8_unaligned_enabled:
                expected_retired = 13780365
            elif intc_init_enabled:
                expected_retired = 13777735
            else:
                expected_retired = (13777702 if interrupt_control_enabled else
                                    (13759502 if cache1b_enabled else
                                    (13747188 if cache8_enabled else
                                    (13747168 if nmi_init_enabled else
                                    (13046480 if cache1a_enabled else
                                    (13046131 if exception_control_enabled else
                                     (13045718 if count_on_enabled else
                                     (12794644 if count_off_enabled else
                                      (12786760 if loadcore_enabled else
                                       (8769396 if protection_enabled else 8769366))))))))))
            assert report["retired_instructions"] == expected_retired
            expected_stop = "cpu_fault" if (intc_init_cache8_unaligned_enabled or
                                            (cache1b_enabled and not interrupt_control_enabled) or
                                            count_on_enabled or count_off_enabled) else "memory_access_rejected"
            assert report["stop_reason"] == expected_stop and not report["boot_complete"]
            if status_im_enabled:
                assert (failure["pc"], failure["word"]) == (INTC_INIT_COUNT_PC, INTC_INIT_COUNT_WORD)
                assert failure["cycle"] == 14084801
                assert "access" not in failure
                assert "address" not in failure
                assert failure.keys() == {"pc", "cycle", "word"}
                assert "mtc0_count" in report.get("detail", "")
            elif intc_init_cache8_unaligned_enabled:
                assert (failure["pc"], failure["word"]) == (INTC_INIT_STATUS_PC, INTC_INIT_STATUS_WORD)
                assert failure["cycle"] == 14084733
                assert "access" not in failure
                assert "address" not in failure
                assert failure.keys() == {"pc", "cycle", "word"}
                assert report.get("detail") == INTC_INIT_STATUS_DETAIL
            elif intc_init_enabled:
                assert (failure["pc"], failure["word"], failure["access"], failure["address"]) == (
                    INTC_INIT_CACHE8_PC, INTC_INIT_CACHE8_WORD, "cache", INTC_INIT_CACHE8_ADDRESS)
                assert failure["cycle"] == 14081917
                assert failure.get("detail") == "CACHE instruction hit-invalidate effective address must be line aligned"
                assert report.get("detail") == "first unsupported memory access; guest exception state preserved"
            elif interrupt_control_enabled:
                assert (failure["pc"], failure["word"], failure["access"], failure["address"]) == (
                    INTERRUPT_CONTROL_FRONTIER_PC, INTERRUPT_CONTROL_FRONTIER_WORD,
                    "store", INTERRUPT_CONTROL_FRONTIER_ADDRESS)
                assert failure["cycle"] == 14081883
                assert failure.get("detail") == "unsupported boot peripheral register"
                assert report.get("detail") == "first unsupported memory access; guest exception state preserved"
            elif cache1b_enabled:
                assert (failure["pc"], failure["word"]) == (CACHE1B_NEXT_CTC0_PC, CACHE1B_NEXT_CTC0_WORD)
                assert failure["cycle"] == 14063684
            elif cache8_enabled:
                assert (failure["pc"], failure["word"], failure["access"], failure["address"]) == (
                    NMI_INIT_CACHE1B_PC, NMI_INIT_CACHE1B_WORD, "cache", NMI_INIT_CACHE1B_ADDRESS)
                assert failure["cycle"] == 14049894
                assert "CACHE selector" in failure.get("detail", "")
            elif nmi_init_enabled:
                assert (failure["pc"], failure["word"], failure["access"], failure["address"]) == (
                    NMI_INIT_CACHE8_PC, NMI_INIT_CACHE8_WORD, "cache", NMI_INIT_CACHE8_ADDRESS)
                assert failure["cycle"] == 14049874
                assert "CACHE selector" in failure.get("detail", "")
            elif cache1a_enabled:
                assert (failure["pc"], failure["word"], failure["access"], failure["address"]) == (
                    EXCEPTION_CONTROL_CACHE1A_PC, EXCEPTION_CONTROL_CACHE1A_WORD, "store", "0xbc100004")
                assert failure["cycle"] == 13318409
                assert failure.get("detail") == "unsupported boot peripheral register"
                assert report["detail"] == "first unsupported memory access; guest exception state preserved"
            elif exception_control_enabled:
                assert (failure["pc"], failure["word"], failure["access"], failure["address"]) == (
                    EXCEPTION_CONTROL_CACHE26_PC, EXCEPTION_CONTROL_CACHE26_WORD, "cache", "0x88021468")
                assert failure["cycle"] == 13318015
                assert "CACHE selector" in failure.get("detail", "")
            elif count_on_enabled:
                assert (failure["pc"], failure["word"]) == ("0x88021924", "0x40c0c800")
            elif count_off_enabled:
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
            if status_im_enabled:
                def trace_row(pc: str, word: str) -> dict:
                    matches = [row for row in report["trace"]
                               if row["before"]["pc"] == pc and
                               row["accesses"][0]["value"] == word]
                    assert len(matches) == 1
                    return matches[0]

                first_read = trace_row(INTC_INIT_STATUS_READ_PC, INTC_INIT_STATUS_READ_WORD)
                first_write = trace_row(INTC_INIT_STATUS_PC, INTC_INIT_STATUS_WORD)
                enable_read = trace_row(INTC_ENABLE_STATUS_READ_PC, INTC_ENABLE_STATUS_READ_WORD)
                enable_or = trace_row(INTC_ENABLE_STATUS_OR_PC, INTC_ENABLE_STATUS_OR_WORD)
                enable_write = trace_row(INTC_ENABLE_STATUS_WRITE_PC, INTC_ENABLE_STATUS_WRITE_WORD)
                assert first_read["before"]["cop0"]["status"] == INTC_INIT_STATUS_OLD
                assert not first_read["before"]["cp0_status_readback_hazard"]
                assert first_write["before"]["gpr"][7] == INTC_INIT_STATUS_REQUESTED
                assert first_write["before"]["cop0"]["status"] == INTC_INIT_STATUS_OLD
                assert enable_read["before"]["cop0"]["status"] == INTC_INIT_STATUS_REQUESTED
                assert enable_read["before"]["cp0_status_readback_hazard"] is False
                assert enable_or["before"]["gpr"][15] == INTC_INIT_STATUS_REQUESTED
                assert enable_or["before"]["gpr"][16] == "0x00008000"
                assert enable_write["before"]["gpr"][14] == INTC_ENABLE_STATUS_REQUESTED
                assert enable_write["before"]["cop0"]["status"] == INTC_INIT_STATUS_REQUESTED
                assert not report["main"]["pending_exception"]
                assert report["main"]["pc"] == INTC_INIT_COUNT_PC
                assert report["main"]["fault"]["kind"] == 7
                assert report["main"]["fault"]["pc"] == INTC_INIT_COUNT_PC
                assert report["main"]["fault"]["word"] == INTC_INIT_COUNT_WORD
                assert report["main"]["fault"]["address"] == INTC_INIT_COUNT_PC
                assert "mtc0_count" in report["main"]["fault"].get("message", "")
                assert report["trace"][-1]["before"]["pc"] == INTC_INIT_COUNT_PC
                assert not report["trace"][-1]["before"]["delay"]
                assert not report["trace"][-1]["before"]["ll_valid"]
                assert not report["trace"][-1]["before"]["cp0_status_readback_hazard"]
                assert report["trace"][-1]["before"]["cop0"]["status"] == INTC_ENABLE_STATUS_REQUESTED
                assert report["trace"][-1]["before"]["cop0"]["cause"] == "0x00000000"
                assert report["trace"][-1]["before"]["gpr"][0] == "0x00000000"
                assert report["main"]["ll_valid"] is False
                assert report["main"]["cp0_status_readback_hazard"] is False
                assert report["main"]["cop0"]["status"] == INTC_ENABLE_STATUS_REQUESTED
                assert report["main"]["cop0"]["cause"] == "0x00000000"
                assert report["main"]["cop0"]["status_im_profile"] == STATUS_IM_PROFILE
                assert report["main"]["interrupt_control_valid"]
                assert not report["main"]["interrupt_control_enabled"]
                assert report["main"]["count_active_cycles_valid"]
                assert report["main"]["count_active_cycles"] == 14084801
            elif intc_init_cache8_unaligned_enabled:
                assert not report["main"]["pending_exception"]
                assert report["main"]["pc"] == INTC_INIT_STATUS_PC
                assert report["main"]["fault"]["kind"] == 7
                assert report["main"]["fault"]["pc"] == INTC_INIT_STATUS_PC
                assert report["main"]["fault"]["word"] == INTC_INIT_STATUS_WORD
                assert report["main"]["fault"]["address"] == INTC_INIT_STATUS_PC
                assert report["main"]["fault"].get("message") == INTC_INIT_STATUS_DETAIL
                assert report["trace"][-1]["before"]["pc"] == INTC_INIT_STATUS_PC
                assert not report["trace"][-1]["before"]["delay"]
                assert report["trace"][-1]["before"]["gpr"][7] == INTC_INIT_STATUS_REQUESTED
                assert report["trace"][-1]["before"]["gpr"][8] == INTC_INIT_STATUS_OLD
                assert not report["main"]["ll_valid"]
                assert report["main"]["cop0"]["status"] == INTC_INIT_STATUS_OLD
                assert report["main"]["cop0"]["cause"] == "0x00000000"
                assert report["main"]["interrupt_control_valid"]
                assert not report["main"]["interrupt_control_enabled"]
                assert report["main"]["count_active_cycles_valid"]
                assert report["main"]["count_active_cycles"] == 14084733
            elif intc_init_enabled:
                assert not report["main"]["pending_exception"]
                assert report["main"]["pc"] == INTC_INIT_CACHE8_PC
                assert report["main"]["fault"]["kind"] == 7
                assert report["main"]["fault"]["pc"] == INTC_INIT_CACHE8_PC
                assert report["main"]["fault"]["word"] == INTC_INIT_CACHE8_WORD
                assert report["main"]["fault"]["address"] == INTC_INIT_CACHE8_PC
                assert report["main"]["fault"].get("message") == (
                    "CACHE instruction hit-invalidate effective address must be line aligned")
                assert report["trace"][-1]["before"]["pc"] == INTC_INIT_CACHE8_PC
                assert not report["trace"][-1]["before"]["delay"]
                assert report["trace"][-1]["before"]["gpr"][4] == INTC_INIT_CACHE8_ADDRESS
                assert report["trace"][-2]["before"]["pc"] == INTC_INIT_CACHE8_PREVIOUS_CACHE1A_PC
                assert report["trace"][-2]["accesses"][0]["value"] == INTC_INIT_CACHE8_PREVIOUS_CACHE1A_WORD
                assert report["trace"][-2]["accesses"][1]["kind"] == "cache"
                assert report["trace"][-2]["accesses"][1]["accepted"]
                assert report["trace"][-2]["accesses"][1]["address"] == INTC_INIT_CACHE8_ADDRESS
                assert report["main"]["interrupt_control_valid"]
                assert not report["main"]["interrupt_control_enabled"]
                assert report["main"]["count_active_cycles_valid"]
                assert report["main"]["count_active_cycles"] == 14081917
            elif interrupt_control_enabled:
                assert report["main"]["pending_exception"]
                assert report["main"]["pc"] == "0x88021440"
                assert report["main"]["cop0"]["status"] == "0x00000002"
                assert report["main"]["cop0"]["cause"] == "0x0000001c"
                assert report["main"]["cop0"]["epc"] == INTERRUPT_CONTROL_FRONTIER_PC
                assert report["trace"][-1]["before"]["pc"] == INTERRUPT_CONTROL_FRONTIER_PC
                assert report["trace"][-1]["before"]["gpr"][2] == INTERRUPT_CONTROL_FRONTIER_RT_VALUE
                assert report["main"]["interrupt_control_valid"]
                assert not report["main"]["interrupt_control_enabled"]
                assert report["main"]["count_active_cycles_valid"]
                assert report["main"]["count_active_cycles"] == 14081884
            elif cache1b_enabled:
                assert not report["main"]["pending_exception"]
                assert report["main"]["pc"] == CACHE1B_NEXT_CTC0_PC
                assert report["main"]["fault"]["kind"] == 7
                assert report["main"]["fault"]["pc"] == CACHE1B_NEXT_CTC0_PC
                assert report["main"]["fault"]["word"] == CACHE1B_NEXT_CTC0_WORD
                assert report["main"]["fault"]["address"] == CACHE1B_NEXT_CTC0_PC
                assert "CTC0 control index" in report["main"]["fault"].get("message", "")
                assert report["trace"][-1]["before"]["pc"] == CACHE1B_NEXT_CTC0_PC
                assert not report["trace"][-1]["before"]["delay"]
                assert report["trace"][-1]["before"]["gpr"][3] == CACHE1B_NEXT_CTC0_GPR3
                assert report["main"]["interrupt_control_valid"]
                assert not report["main"]["interrupt_control_enabled"]
                assert report["main"]["count_active_cycles_valid"]
                assert report["main"]["count_active_cycles"] == 14063684
            elif cache8_enabled:
                assert not report["main"]["pending_exception"]
                assert report["main"]["pc"] == NMI_INIT_CACHE1B_PC
                assert report["main"]["fault"]["kind"] == 7
                assert report["main"]["fault"]["pc"] == NMI_INIT_CACHE1B_PC
                assert report["main"]["fault"]["word"] == NMI_INIT_CACHE1B_WORD
                assert report["main"]["fault"]["address"] == NMI_INIT_CACHE1B_PC
                assert "CACHE selector" in report["main"]["fault"].get("message", "")
                assert report["trace"][-1]["before"]["pc"] == NMI_INIT_CACHE1B_PC
                assert report["trace"][-1]["before"]["delay"]
                assert report["trace"][-1]["before"]["delay_owner"] == NMI_INIT_CACHE1B_BRANCH_PC
                assert report["trace"][-2]["before"]["pc"] == NMI_INIT_CACHE1B_BRANCH_PC
                assert report["trace"][-2]["accesses"][0]["value"] == NMI_INIT_CACHE1B_BRANCH_WORD
                assert report["trace"][-1]["before"]["gpr"][4] == NMI_INIT_CACHE1B_BASE_GPR4
                assert report["trace"][-1]["before"]["gpr"][16] == NMI_INIT_CACHE1B_ADDRESS
            elif nmi_init_enabled:
                assert not report["main"]["pending_exception"]
                assert report["main"]["pc"] == NMI_INIT_CACHE8_PC
                assert report["main"]["fault"]["kind"] == 7
                assert report["main"]["fault"]["pc"] == NMI_INIT_CACHE8_PC
                assert report["main"]["fault"]["word"] == NMI_INIT_CACHE8_WORD
                assert report["main"]["fault"]["address"] == NMI_INIT_CACHE8_PC
                assert "CACHE selector" in report["main"]["fault"].get("message", "")
                assert report["trace"][-1]["before"]["pc"] == NMI_INIT_CACHE8_PC
                assert report["trace"][-1]["before"]["delay"]
                assert report["trace"][-1]["before"]["delay_owner"] == NMI_INIT_CACHE8_BRANCH_PC
                assert report["trace"][-2]["before"]["pc"] == NMI_INIT_CACHE8_BRANCH_PC
                assert report["trace"][-2]["accesses"][0]["value"] == NMI_INIT_CACHE8_BRANCH_WORD
                assert report["trace"][-1]["before"]["gpr"][4] == NMI_INIT_CACHE8_BASE_GPR4
                assert report["trace"][-1]["before"]["gpr"][5] == NMI_INIT_CACHE8_BASE_GPR4
            elif cache1a_enabled:
                assert report["main"]["pending_exception"]
                assert report["main"]["pc"] == "0x88021440"
                assert report["main"]["cop0"]["status"] == "0x00000002"
                assert report["main"]["cop0"]["cause"] == "0x0000001c"
                assert report["main"]["cop0"]["epc"] == EXCEPTION_CONTROL_CACHE1A_PC
                assert report["trace"][-1]["before"]["gpr"][3] == "0xffffffff"
            elif exception_control_enabled:
                assert not report["main"]["pending_exception"]
                assert report["main"]["pc"] == EXCEPTION_CONTROL_CACHE26_PC
                assert report["main"]["fault"]["kind"] == 7
                assert report["main"]["fault"]["pc"] == EXCEPTION_CONTROL_CACHE26_PC
                assert report["main"]["fault"]["word"] == EXCEPTION_CONTROL_CACHE26_WORD
                assert report["main"]["fault"]["address"] == EXCEPTION_CONTROL_CACHE26_PC
                assert (report["main"]["fault"].get("message", "") ==
                        "CACHE selector is outside the bounded 01g index writeback-invalidate policy")
            elif count_on_enabled:
                assert not report["main"]["pending_exception"]
                assert report["main"]["pc"] == "0x88021924"
                assert report["main"]["fault"]["kind"] == 7
                assert report["main"]["fault"]["pc"] == "0x88021924"
                assert report["main"]["fault"]["word"] == "0x40c0c800"
                assert report["main"]["fault"]["address"] == "0x88021924"
                assert (report["main"]["fault"].get("message", "") ==
                        "COP0 control index outside the firmware-pinned interrupt-context latch")
            elif count_off_enabled:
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
            for record_name, record in (("report", report), ("identity", identity)):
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
                        if count_on_enabled or exception_control_enabled:
                            expected_active_cycles = (14081884 if interrupt_control_enabled else
                                                        (14063684 if cache1b_enabled else
                                                       (14049894 if cache8_enabled else
                                                       (14049874 if nmi_init_enabled else
                                                       (13318410 if cache1a_enabled else
                                                       (13318015 if exception_control_enabled else 13317556))))))
                            if status_im_enabled:
                                expected_active_cycles = 14084801
                            elif intc_init_cache8_unaligned_enabled:
                                expected_active_cycles = 14084733
                            elif intc_init_enabled:
                                expected_active_cycles = 14081917
                            assert record["count_clock_profile"] == COUNT_CLOCK_PROFILE
                            assert record["count_seed"] == COUNT_ON_SEED
                            assert record["count_seed_evidence"] == COUNT_ON_SEED_EVIDENCE
                            expected_count_evidence = (
                                COUNT_CLOCK_REPORT_EVIDENCE if record_name == "report"
                                else COUNT_CLOCK_IDENTITY_EVIDENCE)
                            assert record["count_clock_evidence"] == expected_count_evidence
                            if record_name == "report":
                                assert record["count_seed_active_cycle"] == 0
                                assert record["count_ticks_per_active_cycle_numerator"] == 1
                                assert record["count_ticks_per_active_cycle_denominator"] == 1
                                assert record["count_active_cycles"] == expected_active_cycles
                            else:
                                assert record["count_clock_input_epoch"] == 0
                                assert record["count_clock_rate"] == {
                                    "ticks_per_active_cycle_numerator": 1,
                                    "ticks_per_active_cycle_denominator": 1}
                                assert record["count_clock_raw_sha256"] == COUNT_CLOCK_RAW_SHA256
                            if exception_control_enabled:
                                assert record["exception_control_profile"] == EXCEPTION_CONTROL_PROFILE
                                expected_exception_evidence = (
                                    EXCEPTION_CONTROL_REPORT_EVIDENCE if record_name == "report"
                                    else EXCEPTION_CONTROL_IDENTITY_EVIDENCE)
                                assert record["exception_control_evidence"] == expected_exception_evidence
                                if cache1a_enabled:
                                    assert record["cache1a_profile"] == CACHE1A_PROFILE
                                    if "cache1a_raw_sha256" in record:
                                        assert record["cache1a_raw_sha256"] == CACHE1A_RAW_SHA256
                                    else:
                                        assert CACHE1A_RAW_SHA256 in record["cache1a_evidence"]
                                    assert "Config D-cache span 0x4000" in record["cache1a_evidence"]
                                else:
                                    assert not record.get("cache1a_profile")
                                if nmi_init_enabled:
                                    assert record["nmi_init_profile"] == NMI_INIT_PROFILE
                                    for marker in NMI_INIT_EVIDENCE_MARKERS:
                                        assert marker in record["nmi_init_evidence"]
                                    if cache8_enabled:
                                        expected_cache8_profile = (
                                            CACHE8_UNALIGNED_PROFILE
                                            if intc_init_cache8_unaligned_enabled else CACHE8_PROFILE)
                                        expected_cache8_raw_sha256 = (
                                            CACHE8_UNALIGNED_RAW_SHA256
                                            if intc_init_cache8_unaligned_enabled else CACHE8_RAW_SHA256)
                                        assert record["cache8_profile"] == expected_cache8_profile
                                        if intc_init_cache8_unaligned_enabled:
                                            assert record["cache8_raw_sha256"] == expected_cache8_raw_sha256
                                        elif "cache8_raw_sha256" in record:
                                            assert record["cache8_raw_sha256"] == expected_cache8_raw_sha256
                                        else:
                                            assert expected_cache8_raw_sha256 in record["cache8_evidence"]
                                        if intc_init_cache8_unaligned_enabled:
                                            assert "HW-CACHE8-UNALIGNED-20260907" in record["cache8_evidence"]
                                            assert "docs/CACHE8_UNALIGNED_RESULTS.md" in record["cache8_evidence"]
                                            assert "measured offsets0/0x28/0x3c" in record["cache8_evidence"]
                                            assert "other offsets" in record["cache8_evidence"]
                                        else:
                                            assert "HW-CACHE-008-20260907" in record["cache8_evidence"]
                                        assert "exact Config0x480" in record["cache8_evidence"]
                                        assert "zero TagLo/TagHi" in record["cache8_evidence"]
                                        if cache1b_enabled:
                                            assert record["cache1b_profile"] == CACHE1B_PROFILE
                                            if "cache1b_raw_sha256" in record:
                                                assert record["cache1b_raw_sha256"] == CACHE1B_RAW_SHA256
                                            else:
                                                assert CACHE1B_RAW_SHA256 in record["cache1b_evidence"]
                                            assert "HW-CACHE-01B-20260907" in record["cache1b_evidence"]
                                            assert "Config0x480 D-cache span0x4000" in record["cache1b_evidence"]
                                            assert "measured offsets 0/0x2c/0x3c" in record["cache1b_evidence"]
                                            assert ("operand forms outside K0 Main RAM and the qualified "
                                                    "BootRom memlmd A00 scratch class remain unsupported"
                                                    ) in record["cache1b_evidence"]
                                            if interrupt_control_enabled:
                                                assert record["interrupt_control_profile"] == INTERRUPT_CONTROL_PROFILE
                                                assert INTERRUPTMAN_SHA256 in record["interrupt_control_profile_evidence"]
                                                assert "control14 SP_KERNEL" in record["interrupt_control_profile_evidence"]
                                                assert "control15 zero" in record["interrupt_control_profile_evidence"]
                                                assert "not reset state" in record["interrupt_control_profile_evidence"]
                                                if intc_init_enabled:
                                                    assert record["intc_init_profile"] == INTC_INIT_PROFILE
                                                    for marker in INTC_INIT_EVIDENCE_MARKERS:
                                                        assert marker in record["intc_init_evidence"]
                                                    if status_im_enabled:
                                                        assert record["status_im_profile"] == STATUS_IM_PROFILE
                                                        for marker in STATUS_IM_EVIDENCE_MARKERS:
                                                            assert marker in record["status_im_profile_evidence"]
                                                else:
                                                    assert "intc_init_profile" not in record
                                                    assert "status_im_profile" not in record
                                            else:
                                                assert "interrupt_control_profile" not in record
                                                assert "intc_init_profile" not in record
                                        else:
                                            assert not record.get("cache1b_profile")
                                    else:
                                        assert not record.get("cache8_profile")
                                        assert not record.get("cache1b_profile")
                                else:
                                    assert not record.get("nmi_init_profile")
                                    assert not record.get("cache8_profile")
                            else:
                                assert not record.get("exception_control_profile")
                                assert not record.get("cache1a_profile")
                        else:
                            assert not record.get("count_clock_profile")
                            assert not record.get("exception_control_profile")
                    else:
                        assert not record.get("cache4_profile")
                        assert not record.get("count_clock_profile")
                        assert not record.get("exception_control_profile")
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
            if exception_control_enabled:
                expected_cycle = (14081884 if interrupt_control_enabled else
                                  (14063684 if cache1b_enabled else
                                  (14049894 if cache8_enabled else
                                  (14049874 if nmi_init_enabled else
                                   (13318410 if cache1a_enabled else 13318015)))))
                if status_im_enabled:
                    expected_cycle = 14084801
                elif intc_init_cache8_unaligned_enabled:
                    expected_cycle = 14084733
                elif intc_init_enabled:
                    expected_cycle = 14081917
                assert report["cycle"] == expected_cycle
                assert report["main"]["count_active_cycles_valid"]
                assert report["main"]["count_active_cycles"] == expected_cycle
                cop0 = report["main"]["cop0"]
                assert cop0["exception_control_profile"] == EXCEPTION_CONTROL_PROFILE
                assert cop0["ebase"] == "0x88021440" and cop0["exception_base_valid"]
                assert cop0["control9"] == "0x880214f8" and cop0["control9_valid"]
                if nmi_init_enabled:
                    assert cop0["control18"] == "0x88022c48" and cop0["control18_valid"]
                elif cache1a_enabled:
                    assert cop0["control18"] == "0x00000000" and cop0["control18_valid"]
                else:
                    assert cop0["control18"] == "0x00000000" and not cop0["control18_valid"]
                assert cop0["control25"] == "0x00000000" and cop0["control25_valid"]
                if interrupt_control_enabled:
                    assert cop0["interrupt_control_profile"] == INTERRUPT_CONTROL_PROFILE
                    assert cop0["control14"] == "0x88028400" and cop0["control14_valid"]
                    assert cop0["control15"] == "0x00000000" and cop0["control15_valid"]
                    assert report["interrupt_control_profile"] == INTERRUPT_CONTROL_PROFILE
                    assert INTERRUPTMAN_SHA256 in report["interrupt_control_profile_evidence"]
                    assert "control14 SP_KERNEL" in report["interrupt_control_profile_evidence"]
                    assert "valid disabled interrupt-control latch" in report["interrupt_control_profile_evidence"]
                    assert "not reset state" in report["interrupt_control_profile_evidence"]
                    assert report["interrupt_control_seed"] == 0
                    assert "disabled" in report["interrupt_control_evidence"]
                    if intc_init_enabled:
                        assert report["intc_init_profile"] == INTC_INIT_PROFILE
                        for marker in INTC_INIT_EVIDENCE_MARKERS:
                            assert marker in report["intc_init_evidence"]
                        if status_im_enabled:
                            assert report["status_im_profile"] == STATUS_IM_PROFILE
                            for marker in STATUS_IM_EVIDENCE_MARKERS:
                                assert marker in report["status_im_profile_evidence"]
                        assert report["intc_init_banks"] == [
                            {"physical_address": "0x1c300008", "valid": True,
                             "last_write": "0x2000000f", "enabled_mask": "0x00000000"},
                            {"physical_address": "0x1c300018", "valid": True,
                             "last_write": "0x00000000", "enabled_mask": "0x00000000"},
                            {"physical_address": "0x1c300028", "valid": True,
                             "last_write": "0x00000000", "enabled_mask": "0x00000000"},
                        ]
                    else:
                        assert "intc_init_profile" not in report
                else:
                    assert "interrupt_control_profile" not in report
                    assert "intc_init_profile" not in report
                if nmi_init_enabled:
                    assert kirk["delivered_events"] == 32
                    assert (txn["command"], txn["result"], txn["input_size"], txn["output_size"]) == (
                        1, 0, 9328, 9041)
                    assert txn["source"] == "0x0880fcc0"
                    assert txn["destination"] == "0x0880fc80"
                    assert txn["input_sha256"] == "79a026349c2575354ecb6d6b158ae78f92a517dbfbe6bdbda9df65ffd67299df"
                    assert txn["output_sha256"] == "9668ed70b408a98fe22d1961567a419782643757f1eb8d089b9ed8ff99082662"
                    assert report["nmi_init_profile"] == NMI_INIT_PROFILE
                    for marker in NMI_INIT_EVIDENCE_MARKERS:
                        assert marker in report["nmi_init_evidence"]
                    assert report["nmi_pending_valid"]
                    assert report["nmi_pending_mask"] == "0x00000000"
                    assert report["nmi_ack_count"] == 1
                    if cache8_enabled:
                        expected_cache8_profile = (
                            CACHE8_UNALIGNED_PROFILE
                            if intc_init_cache8_unaligned_enabled else CACHE8_PROFILE)
                        expected_cache8_raw_sha256 = (
                            CACHE8_UNALIGNED_RAW_SHA256
                            if intc_init_cache8_unaligned_enabled else CACHE8_RAW_SHA256)
                        assert report["cache8_profile"] == expected_cache8_profile
                        if intc_init_cache8_unaligned_enabled:
                            assert report["cache8_raw_sha256"] == expected_cache8_raw_sha256
                        elif "cache8_raw_sha256" in report:
                            assert report["cache8_raw_sha256"] == expected_cache8_raw_sha256
                        else:
                            assert expected_cache8_raw_sha256 in report["cache8_evidence"]
                        if cache1b_enabled:
                            assert report["cache1b_profile"] == CACHE1B_PROFILE
                            if "cache1b_raw_sha256" in report:
                                assert report["cache1b_raw_sha256"] == CACHE1B_RAW_SHA256
                            else:
                                assert CACHE1B_RAW_SHA256 in report["cache1b_evidence"]
                            assert "HW-CACHE-01B-20260907" in report["cache1b_evidence"]
                            assert "Config0x480 D-cache span0x4000" in report["cache1b_evidence"]
                            assert "measured offsets 0/0x2c/0x3c" in report["cache1b_evidence"]
                            assert ("operand forms outside K0 Main RAM and the qualified "
                                    "BootRom memlmd A00 scratch class remain unsupported"
                                    ) in report["cache1b_evidence"]
                        else:
                            assert "cache1b_profile" not in report
                    else:
                        assert "cache8_profile" not in report
                        assert "cache1b_profile" not in report
                else:
                    assert kirk["delivered_events"] == 24
                    assert (txn["command"], txn["result"], txn["input_size"], txn["output_size"]) == (
                        1, 0, 2656, 2379)
                    assert txn["source"] == "0x0880f200"
                    assert txn["destination"] == "0x0880f1c0"
                    assert txn["input_sha256"] == "0c5d1f48d5d85b3c932c2c0d57c8246bceec8ddb713a8ec8dbf692956ec68d6f"
                    assert txn["output_sha256"] == "72b39eff176cc0093fcba4b9c11e381eec54a8c36e70a517b0db2edc505a4169"
                    for key in ("nmi_init_profile", "nmi_init_evidence", "nmi_pending_valid",
                                "nmi_pending_mask", "nmi_ack_count"):
                        assert key not in report
            elif count_on_enabled:
                assert report["cycle"] == 13317556
                assert report["main"]["count_active_cycles_valid"]
                assert report["main"]["count_active_cycles"] == 13317556
                assert kirk["delivered_events"] == 24
                assert (txn["command"], txn["result"], txn["input_size"], txn["output_size"]) == (
                    1, 0, 2656, 2379)
                assert txn["source"] == "0x0880f200"
                assert txn["destination"] == "0x0880f1c0"
                assert txn["input_sha256"] == "0c5d1f48d5d85b3c932c2c0d57c8246bceec8ddb713a8ec8dbf692956ec68d6f"
                assert txn["output_sha256"] == "72b39eff176cc0093fcba4b9c11e381eec54a8c36e70a517b0db2edc505a4169"
            elif loadcore_enabled:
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
        label = (("ExceptionMan control CACHE1A NMI CACHE8 CACHE1B control14-on" if interrupt_control_enabled else
                  ("ExceptionMan control CACHE1A NMI CACHE8 CACHE1B CTC0" if cache1b_enabled else
                  ("ExceptionMan control CACHE1A NMI CACHE1B-off" if cache8_enabled else
                  ("ExceptionMan control CACHE1A NMI CACHE8-off" if nmi_init_enabled else
                  ("ExceptionMan control CACHE1A NMI-store" if cache1a_enabled else
                   "ExceptionMan control CACHE26"))))) if exception_control_enabled else
                 ("ExceptionMan Count-on control25" if count_on_enabled else
                  ("LoadCore MFC0 Count" if count_off_enabled else
                   ("LoadCore CACHE4-off" if loadcore_enabled else "Real SysMem controller"))))
        if intc_init_enabled:
            label = (
                "ExceptionMan control CACHE1A NMI measured-offset CACHE8 CACHE1B control14 INTC Status IM"
                if status_im_enabled else
                ("ExceptionMan control CACHE1A NMI measured-offset CACHE8 CACHE1B control14 INTC"
                 if intc_init_cache8_unaligned_enabled else
                 "ExceptionMan control CACHE1A NMI CACHE8 CACHE1B control14 INTC"))
        report_sha256 = hashlib.sha256(report_bytes).hexdigest()
        if interrupt_control_enabled:
            # Temporary input paths belong to this invocation's identity;
            # the canonical command's full report hash cannot pin this fixture.
            # Both report and identity bytes must still repeat above.
            assert identity["runtime_sha256"] == hashlib.sha256(runtime.read_bytes()).hexdigest()
        print(label + " frontier reproduced twice; boot NOT COMPLETE; report " +
              report_sha256)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
