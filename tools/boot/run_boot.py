#!/usr/bin/env python3
"""Verify locked firmware and run reviewed boot handoff recipes in psp-runtime."""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "profile"))
sys.path.insert(0, str(ROOT / "tools" / "boot"))
import profile_tool  # noqa: E402
import derive_boot_layout  # noqa: E402

REBOOT_SIZE = 77320
REBOOT_SHA256 = "89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4"
REBOOT_ENTRY = 0x88600000
REBOOT_ARGUMENT_READ = 0x886029A8
REBOOT_PREFIX = (
    0x401A6000, 0x3C1BFFBF, 0x377BFFF9, 0x035BD024,
    0x241B0000, 0x035BD025, 0x409A6000,
)
KERNEL_RAM_START = 0x88000000
KERNEL_RAM_END = 0x8A000000
MAX_SEED32 = 4096
MAX_BOOT_IMAGES = 256
PRODUCER_RECIPE = "01g-661-reboot-sysmem-loadcore-producer-v1"
PERSONALIZATION_MESH1_LABEL = b"psprecomp.synthetic.kirk.mesh1.v1"
PERSONALIZATION_MESH2_LABEL = b"psprecomp.synthetic.kirk.mesh2.v1"
PERSONALIZATION_XOR0_OFFSET = 0x12058
PERSONALIZATION_XOR1_OFFSET = 0x12068
PREFIX_RECIPE = "01g-661-reboot-prefix-v2"
MEMORY_PROTECTION_PROFILE = "stage3-01g-661-main-kernel-cf-v1"
MEMORY_STARTUP_PROFILE = "sysmem-01g-no-extended-partitions-v1"
NMI_INIT_PROFILE = "exceptionman-01g-nmi-init-ack-v1"
BUS_CLOCK_PROFILE = "memlmd-01g-bus-clock-storage-v1"
NMI_INIT_EVIDENCE = (
    "Actual 6.61 ExceptionMan PRX SHA256 "
    "0565eb11300b53f2c75c92bb5dc76f5e9a398605bcacd5652ca779ca530adf83; "
    "nmiInit writes FFFFFFFF to BC100004; uOFW handler acknowledges observed causes; "
    "Primary register documentation and compatibility evidence in docs/NMI_INIT_RESULTS.md support a source-compatible "
    "clear-all inference: unknown initial NMI latch becomes known zero after guest acknowledgement; "
    "not measured reset state; BC100000/004 readback, other masks, asynchronous sources and NMI delivery remain unqualified"
)
CACHE8_OFFSETS_PROFILE = 'psp-1000-hw-cache8-unaligned-20260907'
CACHE8_OFFSETS_RAW_SHA256 = '00634e246a5adef9c7ae8639001ee93f2d1ec970e284f3d383e184879af2ba56'
CACHE8_OFFSETS_EVIDENCE = 'HW-CACHE8-UNALIGNED-20260907; Main kernel K0 measured offsets0/0x28/0x3c containing-line hit invalidate; docs/CACHE8_UNALIGNED_RESULTS.md; explicit disabled IRQ latch, exact Config0x480 I-cache span0x4000 and zero TagLo/TagHi: resident A changes stale16 to new32; cold M miss does not fill; same-index B, off-index C and dirty D/backing controls unchanged; other offsets, non-K0 operands, replacement-age changes, invalid-line tag/data, lock state and timing remain unqualified'
CACHE8_PROFILE = "psp-1000-hw-cache8-20260907"
CACHE8_ENABLED_LATCH_PROFILE = "psp-1000-src-cache8-enabled-latch-20261029"
CACHE8_ENABLED_LATCH_EVIDENCE = (
    "Source-backed enabled-latch inference, not a new physical measurement: "
    "uOFW sysmem/start.S:1190-1218 short I-cache range path executes CACHE8 "
    "without disabling interrupts; only its long indexed path :1221-1223 "
    "saves and disables the latch. Existing HW-CACHE-008-20260907 and "
    "HW-CACHE8-UNALIGNED-20260907 establish hit invalidation/miss no-fill "
    "with same-index/off-index and dirty-D controls under disabled IRQ. "
    "This model retains measured offsets0/0x28/0x3c and all core, privilege, "
    "LL, Config, zero-tag, geometry, mapping and protection guards. "
    "Explicit latch must agree with Status.IE; no latch or Status change, "
    "no fabricated IRQ acknowledgement or suppressed delivery. Enabled "
    "CACHE8 effects are inferred from firmware usage; pending interrupt "
    "delivery, exact timing and guest6.61 hardware correspondence remain "
    "unqualified. No new hardware capture is claimed"
)
CACHE8_RAW_SHA256 = "a54b30badea5baf9f0bc6666c628ee770ebad86597200c2e05acd6c937846b73"
CACHE8_EVIDENCE = (
    "HW-CACHE-008-20260907; Main kernel aligned K0 containing-line hit invalidate; "
    "docs/CACHE8_RESULTS.md; explicit disabled IRQ latch, exact Config0x480 I-cache span0x4000 "
    "and zero TagLo/TagHi: hit A observes stale16 before CACHE8 and new32 after CACHE8; "
    "cold M miss remains non-filled until later fetch; off-index I and D controls unchanged; "
    "unmeasured tag/data/lock state and non-K0 operand forms remain unsupported"
)
CACHE1B_PROFILE = "psp-1000-hw-cache1b-20260907"
CACHE1B_RAW_SHA256 = "b59cfa9e2000f7cebf02eb033dd33d5342eac973498b882a16b568ce49f0fbe2"
CACHE1B_EVIDENCE = (
    "HW-CACHE-01B-20260907; Main kernel K0 containing-line writeback-invalidate; "
    "docs/CACHE1B_RESULTS.md; explicit disabled IRQ latch, no live LL, exact Config0x480 D-cache span0x4000, "
    "zero TagLo/TagHi and pinned 01g 64-byte/128-set/2-way D-cache geometry: dirty hit writes back and invalidates "
    "so a later K0 read refills K1-poisoned backing; clean hit invalidates while preserving backing; miss does not fill; "
    "same-index and off-index cached final controls remain retained dirty; measured offsets 0/0x2c/0x3c, with containing-line "
    "behavior for other byte offsets as the explicit runtime generalization; replacement age, tag/data/lock state and operand forms "
    "outside K0 Main RAM and the qualified BootRom memlmd A00 scratch class remain unsupported"
)
CACHE1B_BFC_PROFILE = "psp-1000-hw-cache1b-bfc-miss-20260912"
CACHE1B_BFC_RAW_SHA256 = "579f6b3928fd0301c3ed380252db1db29275b02947ee1a32800fcc5d8c7631d9"
CACHE1B_BFC_PRX_SHA256 = "2e64b56ff04d933977e9f2f5c0c63565cde33d0ca135ef0254ad9cab96d1c060"
CACHE1B_BFC_EVIDENCE = (
    "HW-CACHE1B-BFC-001; raw SHA256 "
    "579f6b3928fd0301c3ed380252db1db29275b02947ee1a32800fcc5d8c7631d9; probe PRX SHA256 "
    "2e64b56ff04d933977e9f2f5c0c63565cde33d0ca135ef0254ad9cab96d1c060; "
    "PSP-1000 6.60 ME Main kernel CACHE 0x1B on a staged memlmd A00 boot-data scratch line is a checked miss: "
    "with Config 0x480, zero TagLo/TagHi, no live LL, interrupt latch suspended (MTIC 0) and both ways of D-cache set 0x28 "
    "holding dirty owned K0 Main RAM lines 0x88238A00/0x8823AA00, executing word 0xBC9BFFC0 with a0=0xBFC00A40 "
    "(containing line 0xBFC00A00) left raw tags identical before and after (no fill, no eviction), left the K1 backing of both "
    "peers unchanged (no writeback), kept cached peer reads returning the dirty data, and left Status 0x88600, Cause 0x90000020, "
    "latch 0 and CP0 TagLo/TagHi zero unchanged across the word; the Allegrex D-cache tag holds address bits 31..13 including "
    "segment bits with state in bits 19..20; only line 0xBFC00A00 was measured, so 0xBFC00A40/0xBFC00A80/0xBFC00AC0 are a "
    "containing-line set-index geometry inference; only the suspended latch was measured, so admitting the canonical "
    "valid-and-enabled latch is the same enabled-latch generalization already applied to the K0 CACHE1B admission per "
    "docs/hardware-results/HW-CACHE1B-ENABLED-LATCH-20260908.md; no claim is made for other BFC operands, for a resident BFC line, "
    "or for boot-data scratch byte knownness"
)
CACHE1B_MEMLMD_BUFFERS_PROFILE = "memlmd-01g-bfc-buffers-checked-miss-v1"
CACHE1B_MEMLMD_SCRATCH_TAIL_PROFILE = "memlmd-01g-bfc-buffers-and-scratch-tail-checked-miss-v2"
CACHE1B_MEMLMD_SCRATCH_TAIL_EVIDENCE = (
    "Source/geometry inference, not a new hardware measurement: uOFW "
    "memlmd_02.c:164,711 declares A00 scratch through offset 0xb63; "
    "sysmem/start.S:690-700 rounds CACHE1B range operations to containing "
    "lines. The reached operand 0xbfc00b40 names the partial final line. "
    "HW-CACHE1B-BFC-001 measured only 0xbfc00a00; its checked-miss result "
    "is generalized to the scratch tail, requiring no matching resident "
    "tag and all existing Main/kernel/Config/tag/LL/latch guards. Only "
    "operands within the declared scratch are admitted. No line suffix "
    "translation, mapping expansion, backing access or byte-knownness change; "
    "resident BFC behavior and guest 6.61 hardware correspondence remain open"
)
CACHE1B_MEMLMD_BUFFERS_EVIDENCE = (
    "HW-CACHE1B-BFC-001; refs/uofw/src/kd/memlmd/memlmd_02.c:161,167 "
    "and cleanup :448,450 source-back buffer extents [0x280,0x310) and "
    "[0x340,0x3f4), placing the K1 BootRom lines 0x280,0x2c0,0x300,0x340, "
    "0x380,0x3c0 wholly inside the initial post-IPL boot-data window; "
    "refs/uofw/src/kd/sysmem/start.S:690-700 supplies the containing-line "
    "helper shape. The scalar stores are already admitted by the initial "
    "window and this profile only admits their CACHE 0x1B checked-miss "
    "classification, with the full containing line required to fit the "
    "configured initial_size. The geometry and tag conclusion is an inference "
    "from HW-CACHE1B-BFC-001, which measured only line 0xBFC00A00 and showed "
    "that the D-cache tag includes segment bits; extension to the listed lines "
    "is not a new mapping or byte-knownness measurement. This class inherits "
    "the A00 checked-residency result and all existing Main-kernel, Config "
    "0x480, LL, latch and boot-window guards; no mapping, byte-knownness or "
    "seed-change claim is made"
)
KIRK_ASYNC_PROFILE = "psp-1000-hw-kirk-async-irq-20260912"
KIRK_ASYNC_RAW_SHA256 = "6e2b898322595e9b8f6e837f2fc0c6bcf96c266b52d32011904f0a951298a4ec"
KIRK_ASYNC_PRX_SHA256 = "abc49d99aa2f80a016e6349a538e957b518dac33af4f7504f1a59215189d891c"
KIRK_ASYNC_EVIDENCE = (
    "HW-KIRK-ASYNC-IRQ-001; record docs/hardware-results/HW-KIRK-ASYNC-IRQ-20260912.md; raw SHA256 "
    "6e2b898322595e9b8f6e837f2fc0c6bcf96c266b52d32011904f0a951298a4ec; probe PRX SHA256 "
    "abc49d99aa2f80a016e6349a538e957b518dac33af4f7504f1a59215189d891c; PSP-1000 6.60 ME Main kernel, "
    "interrupt latch suspended, KIRK bus clock enabled through 0xBC100050 |= 0x80, 12 rows, zero "
    "anomalies, unambiguous completion timing, all 17 hypotheses true, clean unload with identical "
    "preflight/postflight meminfo and modlist. Measured: writing 1 to 0xBDE0000C clears 0xBDE0001C to 0 "
    "until completion, which publishes status 0x01 (PHASE1_FINISH) and result 0; INTC bank-0 raw and "
    "masked pending bit 24 with Cause.IP2 (Cause 0x90000420) assert at completion exactly when (status & "
    "0xBDE00020 arm pattern) != 0 (arm 0x33 asserts, arm 0x01 asserts, arm 0x00 does not, and the polled "
    "shape that never writes 0x20 does not); 0xBDE00028 is a bitwise clear (status &= ~written) with the "
    "line following the same predicate - writing 0x10 while the status is 0x01 left status 0x01 and the "
    "pending bit set, then writing 0x01 cleared both, and writing the superset 0x33 cleared both; "
    "0xBDE00024 after the acknowledgement was inert for 0x33, 0 and 1. This disproves the exact-match "
    "acknowledgement reading and resolves BOOT-GAP-ENUMERATION-20260912.md Q1, Q7 and Q8: the polled "
    "InitSys self-test raises no interrupt, so the earlier polled KIRK jobs did not silently diverge. "
    "Register names are refs/uofw/src/kd/memlmd/memlmd_02.c:16-26, the 01g control flow is "
    "memlmd.c:2206-2333 (async) and memlmd.c:2082-2204 (polling, which acknowledges on every exit path), "
    "status bits are refs/uofw/include/common/hardware.h:88-90 and the interrupt source is memlmd_02.c:34"
    " KIRK_INTERRUPT 0x18. Limits: the capture used SHA-1 command 0x0B with a 64-byte input and verified "
    "digest; applying the same semantics to command 8 is an explicit same-interface generalization, "
    "inferred from memlmd driving every command through one register sequence (memlmd.c:2206-2333 takes "
    "the command only as an argument), not measured per command. Phase-2 computation, the 0x1C error bits"
    " 0x20/0x22 and the 0x08 readback remain unmodelled. The same session measured that the whole KIRK "
    "block is clock-gated by 0xBC100050 bit 7 (with the clock off, writes are inert and reads return "
    "latched values; the register read 0x0000DE1D at idle and 0x0000DE9D with the KIRK bit set, restored "
    "exactly), but this model still treats the block as ungated because the reboot-era clock state is "
    "unmeasured - HW-KIRK-BUSCLOCK-001"
)
KIRK_CMD17_NULL_DESTINATION_PROFILE = "psp-1000-hw-kirk-cmd17-null-destination-20260922"
KIRK_CMD17_NULL_DESTINATION_EVIDENCE = (
    "HW-KIRK-CMD17-NULLDST-001; record docs/hardware-results/HW-KIRK-CMD17-DESTINATION-20260922.md; "
    "raw SHA256 31c4834a6557bddd1fe6dd666c894942287f0bf84e981334caeb579886ff4025; "
    "probe PRX SHA256 359a6a066c926ebc235e274f1d9fed5f5bf95f488ea620427a40c5d6b60ab0aa; "
    "PSP-1000 6.60 ME API sceUtilsBufferCopyWithRange command 17, eight rows (valid result 0 and "
    "digest-mismatch result 5, each with NULL/size-zero and owned/100-byte destinations, two repetitions), "
    "all 256-byte source/output buffers unchanged, module UID 0x04064A21, clean unload with byte-identical "
    "pre/post version, module-list and memory-information records. The capture qualifies the official API "
    "boundary and is paired with the explicit functional command17 runtime latency/evidence; the null output "
    "destination write is source-backed by refs/uofw/src/kd/memlmd/memlmd_02.c:51,1080-1091,1199-1217 and "
    "the fixed command17 source-only path by refs/uofw/src/kirk/kirk-rom.c:2471-2506. It does not directly "
    "sample raw KIRK MMIO writes, map physical address zero, or relax any output-command DMA range check. "
    "Limits: PSP-1000 6.60 ME API behavior only; guest 6.61, raw MMIO register readback, timing, reset, "
    "bus-clock, IRQ and acknowledgement behavior remain unmeasured; no output mapping, byte-knownness or "
    "destination DMA behavior is claimed"
)
MTIC_STATUS_IE_PROFILE = "psp-1000-hw-mtic-status-ie-20260912"
MTIC_STATUS_IE_RAW_SHA256 = "219f696a7be4fecfaeec832cc3881f57d5d17911472e2a745e1ef9b1728156dc"
MTIC_STATUS_IE_PRX_SHA256 = "8a121b12ab160c97b042dd7d8a44783e7692ee0d989cfbf151c57e1116763db9"
MTIC_STATUS_IE_EVIDENCE = (
    "HW-MTIC-STATUS-IE-001; record docs/hardware-results/HW-MTIC-STATUS-IE-20260912.md; raw SHA256 "
    "219f696a7be4fecfaeec832cc3881f57d5d17911472e2a745e1ef9b1728156dc; probe PRX SHA256 "
    "8a121b12ab160c97b042dd7d8a44783e7692ee0d989cfbf151c57e1116763db9; PSP-1000 6.60 ME Main kernel at a "
    "PSPLink idle prompt, Config 0x480, entry Status 0x00088601, Cause 0x90000020, latch 1, 12 rows (three "
    "operation classes x two sample orders x two repetitions), zero anomalies, all gating hypotheses true, "
    "clean unload with identical preflight/postflight modlist and meminfo. Measured: mtic $zero moved "
    "Status to 0x00088600 and mtic 1 back to 0x00088601, with mfic 0/1 agreeing; with the latch never "
    "written by mtic, mtc0 Status 0x00088600 made mfic read 0 and mtc0 Status 0x00088601 made it read 1; "
    "under a suspended latch, mtc0 Status setting bit 0 made mfic read 1 and clearing it made mfic read 0; "
    "every value was identical in the read immediately after the operation word and eight NOPs later, in "
    "both Status-first and MFIC-first read orders, in both reads of each sample and in both repetitions "
    "(108/108 Status.IE == MFIC pairs). This disproves the separate interrupt-control latch model: "
    "MFIC/MTIC rd=0 is CP0 Status bit 0. Model: mtic rt,$0 writes Status bit 0 with rt & 1, mfic reads "
    "Status bit 0, an admitted MTC0 Status keeps the latch mirror equal to bit 0, and no readback hazard "
    "applies to these three paths. Limits: mtic inputs 0/1 and Status writes differing from the read "
    "value in bit 0 only; EXL = ERL = 0 and Cause.IP = 0 throughout; delivery, dispatcher, EBase entry, "
    "eret, pending-IP interaction with an mtc0 enable, user mode, the Media Engine and reset state remain "
    "unmeasured; PSP-1000 6.60 vs guest 6.61 boundary open"
)
INTERRUPT_DISPATCH_PROFILE = "interruptman-01g-interrupt-dispatch-v1"
INTERRUPT_DISPATCH_EVIDENCE = (
    "Group B (beads-tud.23.3), source-backed 01g ExceptionMan/InterruptMan interrupt dispatch model; no hardware capture of delivery exists. INTC bank layout established twice independently: refs/uofw/src/kd/interruptman/start.S:106,120-122 (dispatcher reads masked pending at +0x00/+0x10/+0x20), :1278-1290 (raw pending at +0x04/+0x14/+0x24), :1293-1305 (enable at +0x08/+0x18/+0x28) and the recorded external reference INTC handler (+0x00/10/20 = triggered AND enabled, +0x04/14/24 = triggered, +0x08/18/28 = enabled; docs/reference-results/BOOT-GAP-ENUMERATION-20260912.md section 3.2); the CPU interrupt request line is any bank with (pending & enable) != 0 (same reference handler), mirrored into CP0 Cause.IP2 at every scheduler boundary; the pending content is produced by this runtime's own device models (KIRK IRQ 24 under HW-KIRK-ASYNC-IRQ-001), so no reset or foreign-device pending value is claimed and unknown latches fail closed. Entry: CP0 exception entry at EBase with ExcCode 0 (interrupt) into refs/uofw/src/kd/exceptionman/excep.S:40-58, which stores v0/v1/Cause/Status/EPC into COP0 control 4/5/3/2/0 and dispatches through ExcepManCB; refs/uofw/src/kd/interruptman/start.S:34-120 (intrExcepHandler) reads control 13/14/4/5/2/3/0/23, issues CACHE 0x18 on the kernel interrupt stack, writes Status := old | 0x20000000 then Status := old & 0x0FFFFFE0 (start.S:70-80), stores the context frame in control 8 (:81), reads the INTC enable and masked pending banks and calls the registered handler with the latch re-enabled (:299-306); return at start.S:719-780 restores INTC enables, control 3/0/23/2/4/5 and Status := old | 0x20000000, and intrExcepHandler2 (:706-725) restores EPC and Status from control 0/2 before eret. Admitted under this profile: control 0/2/3/4/5/23 as plain firmware-owned storage valid after a guest write or explicit seed, control 8 as the interrupt context frame pointer, CFC0 control 14, the Status forms above and the context-restore family Status := merge(control2, old) optionally | 0x20000000 and | EXL, where merge keeps the exception-entry word saved in control 2 except that the IM byte and bit 19 may come from the current Status (start.S:400-409 and :455-456 in InterruptManagerForKernel_551097F2, :751-754 at the dispatcher return), all without a readback hazard (bit 0 and the IM byte are measured immediately readable by HW-MTIC-STATUS-IE-001 and HW-CP0-STATUS-IM-20260908; the remaining fields are a stated same-path inference), INTC masked pending reads for banks 0-2 and raw pending for bank 0 while interrupts are undeliverable (latch disabled or EXL/ERL), and register jump targets with bits 1:0 set fetching from the word-aligned address (InterruptMan stores each handler as func | flags, interruptman.c:220-224, and JALRs it unmasked at start.S:299-306; the recorded external reference emulator masks the same bits; the PC value the low bits would leave in EPC or a link register is unmeasured, HW-CPU-JR-LOWBITS-001). Requires the INTC init, ExceptionMan, InterruptMan and MTIC/Status.IE profiles. Limits: ExcCode 0 only; nested interrupts, the syscall path, software and timer IP bits, INTC pending acknowledgement writes at +0x00, banks 1/2 raw pending, reset values of every control register, priority and edge/level semantics remain unqualified"
)
COUNT_CLOCK_PROFILE = "psp-1000-main-active-count-functional-v1"
COUNT_CLOCK_RAW_SHA256 = "509c6bb9bccef5e123d3a5c90c36d72b9b5c7a88951517c84ab5b0b19a3a44c8"
COUNT_CLOCK_PROFILE_EVIDENCE = (
    "HW-CP0-COUNT-001-20260907; explicit functional Main active-clock profile: "
    "epoch 0, rate 1/1 Count tick per active functional CPU cycle, PSP-1000 observed "
    "CPU 222 MHz / bus 111 MHz; base instruction cost 1 and backward taken BNE cost 3 "
    "are extrapolated from one physical busy-loop leaf; other instruction costs remain "
    "uncalibrated; elapsed idle/device time is not charged; cross-thread Main activity "
    "supported by HW-CP0-COUNT-ACTIVITY-001-20260907 raw SHA256 "
    "5329208d05e10245e8530bfa35fee36fac8c07473d8d404c3839fe21d0f92888"
)
COUNT_CLOCK_RATE = {
    "ticks_per_active_cycle_numerator": 1,
    "ticks_per_active_cycle_denominator": 1,
}
COUNT_CLOCK_FREQUENCY_OBSERVATION = {"cpu_mhz": 222, "bus_mhz": 111}
COUNT_COMPARE_PROFILE = "interruptman-main-count-compare-functional-v1"
COUNT_COMPARE_EVIDENCE = (
    "Actual 6.61 InterruptMan reaches MTC0 Count after Status IM setup at PC "
    "0x88023f00 word 0x40804800; MIPS PRA rev2.50 specifies Count writable "
    "and Compare write clears timer interrupt; staged reboot_01g.bin has no "
    "pre-kernel Count/Compare seed, so profile entry marks timer pending unknown "
    "until a guest Compare write; equal/write-crossing timing remains unqualified"
)
EXCEPTION_CONTROL_PROFILE = "exceptionman-main-cop0-init-v1"
EXCEPTION_CONTROL_EVIDENCE = (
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
INTERRUPT_CONTROL_PROFILE = "interruptman-main-cop0-init-v1"
INTERRUPT_CONTROL_PROFILE_EVIDENCE = (
    "actual 6.61 InterruptMan PRX SHA256 "
    "0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f; "
    "docs/INTERRUPT_CONTROL_RESULTS.md; source-compatible Main COP0 control14 SP_KERNEL "
    "and control15 zero user-stack storage; qualified for Main kernel execution, no live LL, "
    "valid disabled interrupt-control latch at instruction time, and no pending exception or EXL/ERL; live "
    "CP0 read consistency is evidence only, not reset state; no write-hazard, write-mask, "
    "readback, interrupt delivery or full interrupt-controller claim"
)
STATUS_IM_PROFILE = "interruptman-main-cp0-status-im-v1"
STATUS_IM_PROFILE_EVIDENCE = (
    "HW-CP0-STATUS-IM-20260908; raw binary size 704 SHA256 "
    "da837e824be02fa5024befefc8eb0390d7c012863041482059d34260c5654b3a; "
    "docs/CP0_STATUS_IM_RESULTS.md and docs/hardware-results/HW-CP0-STATUS-IM-20260908.json; "
    "actual 6.61 InterruptMan-owned source path, with PSP-1000 6.60ME hardware Status IM rows under MTIC0: entry Status "
    "0x00088600, Cause 0x90000020, IRQ latch 1; disabled-latch rows observed prep "
    "0x00080000, init 0x00080400 and enable 0x00088400 with immediate and 4NOP "
    "MFC0 readback; final Status/Cause/IRQ restored; qualifies only Main kernel IM-byte "
    "data transitions (old & 0xffff00ff) | 0x400 and old | 0x8000 with no live LL, "
    "no pending exception/IP and an explicit disabled IRQ latch; no IRQ delivery, "
    "general Status hazard, Count/Compare, user or ME claim"
)
INTC_INIT_PROFILE = 'interruptman-01g-intc-init-v1'
SYSTEM_TIME_INIT_PROFILE = 'interruptman-01g-systemtime-init-v1'
SYSTIMER0_INIT_PREFIX_PROFILE = 'systimer0-01g-timer0-init-prefix-v2'
SYSTIMER0_INIT_PROFILE = 'systimer0-01g-timer0-init-prefix-read-v3'
SYSTIMER0_INIT_PROFILES = (SYSTIMER0_INIT_PREFIX_PROFILE, SYSTIMER0_INIT_PROFILE)
SYSTIMER1_INIT_PROFILE = 'systimer1-01g-timer1-init-prefix-read-v1'
SYSTIMER2_INIT_PROFILE = 'systimer2-01g-timer2-init-prefix-read-v1'
SYSTIMER3_INIT_PROFILE = 'systimer3-01g-timer3-init-prefix-read-v1'
INTC_INIT_EVIDENCE = 'source-compatible InterruptMan enable-bank disable initialization; actual 6.61 PRX SHA256 0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f; docs/INTC_INIT_RESULTS.md; guest writes BC300008=2000000f, BC300018=0, BC300028=0 establish per-bank validity and functional disabled enables; initial state unknown; Main kernel, no LL, valid disabled IRQ latch, no pending exception or EXL/ERL at access; no reset, reserved-bit readback, other values, pending/acknowledgement or interrupt delivery claim'

MEMORY_STARTUP_EVIDENCE = (
    "source-compatible SysMem extSize==0 startup write BC000048=1; initial48 unknown; "
    "no extended partitions under locked 01g/32MiB profile; wider effects unqualified; "
    "BC000030/34/38/3c/40 zero seeds from entered stage3 routine; "
    "BC000044 seed01ff009f from live PSP snapshot HW-MEMCTL-002-20260907 "
    "SHA256 80a851f3f1f41abbc8b85b4ca07832e93e9b15884e99fc1478fe1acc42306d53; "
    "only same-value adjacent-register writes admitted; not reset state"
)
STAGE3_NANDIPL_SIZE = 66016
STAGE3_NANDIPL_SHA256 = "88495418741143eabc1dea3a1c5a2604af8190424f5987ec2996f3e356d56dae"
STAGE3_NANDIPL_PATH = ROOT.parent / "dumps" / "firmware661" / "out" / "PSARDUMPER" / "stage3_nandipl_01g.bin"
STAGE3_PROTECTION_STORES = (0x27C8, 0x27D8, 0x27E8, 0x27F8)
STAGE3_PROTECTION_STORE_WORDS = (0xAC2B0000, 0xAC2B0004, 0xAC2B0008, 0xAC2B000C)



def wire_string(value: str) -> str:
    if any(ord(character) < 32 for character in value):
        raise ValueError("control character in boot manifest string")
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def write_json(path: Path, value: object) -> None:
    path.write_bytes(profile_tool.canonical_bytes(value))


def parse_int(value: str) -> int:
    return int(value, 0)


def u32(value: int) -> int:
    return value & 0xFFFFFFFF


def hex32(value: int) -> str:
    return f"0x{u32(value):08x}"


def parse_hex32(value: str) -> int:
    return int(value, 16) if value.startswith("0x") else int(value, 0)


def check_u32(value: int, name: str) -> int:
    if not 0 <= value <= 0xFFFFFFFF:
        raise ValueError(f"{name} must be a 32-bit value")
    return value


def validate_stage3_memory_protection_profile() -> dict[str, Any]:
    if not STAGE3_NANDIPL_PATH.is_file():
        return {
            "path": STAGE3_NANDIPL_PATH.as_posix(),
            "available": False,
            "sha256": STAGE3_NANDIPL_SHA256,
            "size": STAGE3_NANDIPL_SIZE,
            "store_offsets": [hex32(offset) for offset in STAGE3_PROTECTION_STORES],
            "store_values": ["0xcccccccc"] * 4,
            "boundary": (
                "stage3 artifact not present locally during launcher preparation; "
                "profile identity still pins the reviewed producer-compatible seed evidence"
            ),
        }
    data = STAGE3_NANDIPL_PATH.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if len(data) != STAGE3_NANDIPL_SIZE or digest != STAGE3_NANDIPL_SHA256:
        raise ValueError("stage3 NAND IPL memory-protection seed artifact changed")
    for offset, expected in zip(STAGE3_PROTECTION_STORES, STAGE3_PROTECTION_STORE_WORDS):
        if offset + 4 > len(data) or struct.unpack_from("<I", data, offset)[0] != expected:
            raise ValueError("stage3 NAND IPL protection store map changed")
    return {
        "path": STAGE3_NANDIPL_PATH.as_posix(),
        "available": True,
        "sha256": STAGE3_NANDIPL_SHA256,
        "size": STAGE3_NANDIPL_SIZE,
        "store_offsets": [hex32(offset) for offset in STAGE3_PROTECTION_STORES],
        "store_words": [hex32(word) for word in STAGE3_PROTECTION_STORE_WORDS],
        "store_addresses": ["0xbc000000", "0xbc000004", "0xbc000008", "0xbc00000c"],
        "store_values": ["0xcccccccc"] * 4,
        "boundary": (
            "static decode of 01g 6.61 stage3 NAND IPL bytes; producer-compatible "
            "seed evidence for entered stage3 routine, not a complete previous-stage "
            "transfer, reset, or live-table claim"
        ),
    }


def read_reboot_image(flash0: Path) -> tuple[Path, bytes]:
    reboot = flash0.parent / "PSARDUMPER" / "reboot_01g.bin"
    data = reboot.read_bytes()
    if len(data) != REBOOT_SIZE or hashlib.sha256(data).hexdigest() != REBOOT_SHA256:
        raise ValueError("local reboot image differs from the reviewed 01g/6.61 input")
    if struct.unpack_from("<7I", data) != REBOOT_PREFIX:
        raise ValueError("reboot entry instructions differ from independent prefix evidence")
    return reboot, data


def prepare_prefix(output: Path, status_seed: int) -> Path:
    profile = profile_tool.validate_profile(
        profile_tool.read_canonical_json(ROOT / "profiles" / "01g-661.json"))
    flash0 = ROOT.parent / "dumps" / "firmware661" / "out" / "F0"
    inventory = profile_tool.inventory_flash0(flash0)
    if profile_tool.build_profile(inventory) != profile:
        raise ValueError("local Flash0 inventory differs from the locked 01g/6.61 profile")
    reboot, data = read_reboot_image(flash0)
    # The original entry establishes its stack and enters reboot main at
    # +0x2950. That prologue saves caller arguments, clears Status and BSS,
    # then first reads the caller's descriptor at +0x29a8. Pin both control
    # transfer and the input consumer before extending the executable prefix.
    continuation = (0x0000D821, 0x3C1D8880, 0x27BDFFC0, 0x3C028860,
                    0x24422950, 0x00400008, 0x00000000)
    if (struct.unpack_from('<7I', data, 0x1C) != continuation or
            struct.unpack_from('<I', data, 0x29A8)[0] != 0x8E230040):
        raise ValueError('reboot continuation or first argument read changed')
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
    boundary_evidence = (
        "first boot-argument read; a0/a1 boot descriptors and device state "
        "need provenance before extending this recipe; HW-BOOT-001"
    )
    lines = [
        "psprecomp.boot-handoff.v1",
        f"profile {profile_digest}",
        f"recipe {wire_string(PREFIX_RECIPE)}",
        f"entry 0x{REBOOT_ENTRY:08x}",
        f"status 0x{status_seed:08x} {wire_string(status_evidence)}",
        f"stop_before 0x{REBOOT_ARGUMENT_READ:08x} {wire_string(boundary_evidence)}",
        f"image 0x{REBOOT_ENTRY:08x} {REBOOT_SIZE} {REBOOT_SHA256} "
        f"{wire_string(reboot.as_posix())} {wire_string(image_evidence)}",
    ]
    output.mkdir(parents=True, exist_ok=True)
    manifest = output / "handoff.txt"
    manifest.write_bytes(("\n".join(lines) + "\n").encode("utf-8"))
    write_json(output / "handoff-evidence.json", {
        "schema": "psprecomp.boot-evidence.v1",
        "recipe": PREFIX_RECIPE,
        "profile_sha256": profile_digest,
        "firmware_sha256": REBOOT_SHA256,
        "entry": REBOOT_ENTRY,
        "status_seed": status_seed,
        "status_evidence": status_evidence,
        "images": [{"path": str(reboot), "sha256": REBOOT_SHA256,
                    "size": REBOOT_SIZE, "address": REBOOT_ENTRY,
                    "evidence": image_evidence}],
        "stop_before": REBOOT_ARGUMENT_READ,
        "boundary_evidence": boundary_evidence,
        "boot_complete": False,
        "hardware_validated_handoff": False,
        "unprovided_state": ["boot argument descriptors", "CP0 Count/reset state",
                             "interrupt controller", "clocks", "KIRK", "idstorage contents"],
    })
    return manifest


def ensure_ram_range(address: int, size: int, label: str) -> None:
    if size < 0:
        raise ValueError(f"negative range size for {label}")
    end = address + size
    if address < KERNEL_RAM_START or end > KERNEL_RAM_END or end < address:
        raise ValueError(f"{label} range outside 01g kernel RAM: {hex32(address)} size {size}")


def ranges_overlap(left: tuple[int, int], right: tuple[int, int]) -> bool:
    return left[0] < right[1] and right[0] < left[1]


def add_seed32(seeds: dict[int, tuple[int, str]], address: int, value: int, evidence: str) -> None:
    check_u32(address, "seed address")
    check_u32(value, "seed value")
    if address & 3:
        raise ValueError(f"unaligned seed32 address {hex32(address)}")
    ensure_ram_range(address, 4, "seed32")
    if address in seeds:
        raise ValueError(f"duplicate seed32 address {hex32(address)}")
    if not evidence:
        raise ValueError("seed32 evidence is required")
    seeds[address] = (u32(value), evidence)


def seed_zero_words(seeds: dict[int, tuple[int, str]], address: int, size: int, evidence: str) -> None:
    if size & 3:
        raise ValueError(f"generated word range is not u32-aligned: {hex32(address)} size {size}")
    for offset in range(0, size, 4):
        add_seed32(seeds, address + offset, 0, evidence)


def seed_bytes_as_words(seeds: dict[int, tuple[int, str]], address: int, size: int,
                        data: bytes, evidence: str) -> None:
    if size & 3:
        raise ValueError(f"generated byte range is not u32-aligned: {hex32(address)} size {size}")
    if len(data) > size:
        raise ValueError("generated byte payload exceeds destination")
    payload = data + bytes(size - len(data))
    for offset in range(0, size, 4):
        add_seed32(seeds, address + offset,
                   struct.unpack_from("<I", payload, offset)[0], evidence)


def install_reboot_info_seeds(seeds: dict[int, tuple[int, str]], recipe: dict[str, Any]) -> None:
    base = parse_hex32(recipe["struct_layout"]["reboot_info"])
    seed_zero_words(seeds, base, 0x1000, "generated reboot_info zero/default word")
    for name, value in recipe["reboot_info_fields"].items():
        if value is None:
            raise ValueError(f"unresolved reboot_info field {name}")
        offset_text = name.split()[0]
        offset = int(offset_text[1:], 16)
        address = base + offset
        if address not in seeds:
            raise ValueError(f"reboot_info field outside seeded structure: {name}")
        seeds[address] = (parse_hex32(value), f"generated reboot_info field {name}")


def install_descriptor_seeds(seeds: dict[int, tuple[int, str]], recipe: dict[str, Any]) -> None:
    for descriptor in recipe["boot_module_descriptors"]:
        base = parse_hex32(descriptor["descriptor_address"])
        values = [
            parse_hex32(descriptor["path_pointer"]),
            parse_hex32(descriptor["buffer_address"]) if descriptor["buffer_address"] else 0,
            int(descriptor["raw_size"]),
            0,
            parse_hex32(descriptor["attr"]),
            int(descriptor["boot_data"]),
            int(descriptor["arg_size"]),
            int(descriptor["arg_part_id"]),
        ]
        for index, value in enumerate(values):
            add_seed32(seeds, base + index * 4, value,
                       f"generated boot module descriptor {descriptor['source_index']} word +0x{index * 4:02x}")


def producer_layout_args(args: argparse.Namespace) -> argparse.Namespace:
    return argparse.Namespace(
        repo_root=ROOT,
        output=None,
        mem_base=0x88000000,
        mem_size=0x02000000,
        model=0,
        mode_id=2,
        unknown24=0,
        dips_lo=check_u32(args.dips_lo, "dips-lo"),
        dips_hi=check_u32(args.dips_hi, "dips-hi"),
        dips_mask_lo=check_u32(args.dips_mask_lo, "dips-mask-lo"),
        dips_mask_hi=check_u32(args.dips_mask_hi, "dips-mask-hi"),
        build_version=check_u32(args.build_version, "build-version"),
        cp_time=check_u32(args.cp_time, "cp-time"),
        reboot_a3=check_u32(args.reboot_a3, "reboot-a3"),
        cp0_count=check_u32(args.cp0_count, "cp0-count"),
        stack_pointer=check_u32(args.stack_pointer, "stack-pointer"),
        module_input="encrypted" if args.module_input == "personalized" else args.module_input,
        module_input_root=args.module_input_root,
        predecrypt_profile=getattr(args, "predecrypt_profile", None),
        protect_address=0,
        protect=[],
    )


def personalization_mesh(label: bytes) -> bytes:
    return hashlib.sha256(label).digest()[:16]


def personalization_identity(mesh1: bytes, mesh2: bytes, xor0: bytes, xor1: bytes) -> str:
    digest = hashlib.sha256()
    digest.update(b"psprecomp.wrapper-personalization.v1\0")
    digest.update(mesh1)
    digest.update(mesh2)
    digest.update(xor0)
    digest.update(xor1)
    return digest.hexdigest()


def build_personalization_record(reboot_data: bytes) -> dict[str, Any]:
    for label, offset in (("xor0", PERSONALIZATION_XOR0_OFFSET), ("xor1", PERSONALIZATION_XOR1_OFFSET)):
        if offset < 0 or offset + 16 > len(reboot_data):
            raise ValueError(f"personalization {label} offset outside reviewed reboot image")
    mesh1 = personalization_mesh(PERSONALIZATION_MESH1_LABEL)
    mesh2 = personalization_mesh(PERSONALIZATION_MESH2_LABEL)
    xor0 = reboot_data[PERSONALIZATION_XOR0_OFFSET:PERSONALIZATION_XOR0_OFFSET + 16]
    xor1 = reboot_data[PERSONALIZATION_XOR1_OFFSET:PERSONALIZATION_XOR1_OFFSET + 16]
    return {
        "mesh1": mesh1.hex(),
        "mesh2": mesh2.hex(),
        "mesh1_label": PERSONALIZATION_MESH1_LABEL.decode("ascii"),
        "mesh2_label": PERSONALIZATION_MESH2_LABEL.decode("ascii"),
        "mesh1_rule": "first 16 bytes of SHA256(label)",
        "mesh2_rule": "first 16 bytes of SHA256(label)",
        "xor_image_sha256": REBOOT_SHA256,
        "xor0_offset": PERSONALIZATION_XOR0_OFFSET,
        "xor1_offset": PERSONALIZATION_XOR1_OFFSET,
        "xor0_sha256": hashlib.sha256(xor0).hexdigest(),
        "xor1_sha256": hashlib.sha256(xor1).hexdigest(),
        "identity": personalization_identity(mesh1, mesh2, xor0, xor1),
        "evidence": (
            "explicit synthetic KIRK mesh identity for clean-room pre-kernel handoff; "
            "forward wrapper personalization is applied in memory only; not a private hardware-key or reset-state claim"
        ),
    }


def prepare_producer(output: Path, args: argparse.Namespace) -> Path:
    personalized_mode = args.module_input == "personalized"
    if personalized_mode:
        if args.kirk_latency_cycles is None:
            raise ValueError("--kirk-latency-cycles is required for personalized module input")
        if args.kirk_latency_cycles <= 0:
            raise ValueError("--kirk-latency-cycles must be positive for personalized module input")
        if args.kirk_latency_cycles > 0x7FFFFFFFFFFFFFFF:
            raise ValueError("--kirk-latency-cycles exceeds the signed 64-bit launcher limit")
    elif args.kirk_latency_cycles is not None:
        raise ValueError("--kirk-latency-cycles is only valid with --module-input personalized")

    profile = profile_tool.validate_profile(
        profile_tool.read_canonical_json(ROOT / "profiles" / "01g-661.json"))
    profile_digest = profile_tool.machine_profile_digest(profile)
    flash0 = ROOT.parent / "dumps" / "firmware661" / "out" / "F0"
    inventory = profile_tool.inventory_flash0(flash0)
    if profile_tool.build_profile(inventory) != profile:
        raise ValueError("local Flash0 inventory differs from the locked 01g/6.61 profile")
    reboot, reboot_data = read_reboot_image(flash0)
    recipe = derive_boot_layout.build_recipe(producer_layout_args(args))
    if recipe["recipe"] != PRODUCER_RECIPE:
        raise ValueError("unexpected producer recipe identity")
    if recipe["review_status"] != "structural_pending_runtime_boundary_input_installation":
        raise ValueError("unexpected producer recipe review status")
    if recipe["protect_entries"]:
        raise ValueError("producer recipe unexpectedly enabled protect entries")

    images: list[dict[str, Any]] = [{
        "address": REBOOT_ENTRY,
        "size": REBOOT_SIZE,
        "sha256": REBOOT_SHA256,
        "path": reboot,
        "evidence": "exact 01g/6.61 reboot image; producer entry covered by raw executable input",
    }]
    module_end = parse_hex32(recipe["struct_layout"]["module_buffer_base"])
    for descriptor in recipe["boot_module_descriptors"]:
        if not descriptor["buffer_address"]:
            continue
        raw_path = Path(descriptor["raw_path"])
        raw_size = int(descriptor["raw_size"])
        digest = descriptor["raw_sha256"]
        if not raw_path.is_file() or raw_size <= 0 or hashlib.sha256(raw_path.read_bytes()).hexdigest() != digest:
            raise ValueError(f"module input identity mismatch: {raw_path}")
        address = parse_hex32(descriptor["buffer_address"])
        images.append({
            "address": address,
            "size": raw_size,
            "sha256": digest,
            "path": raw_path,
            "personalized": personalized_mode,
            "evidence": (
                f"verified pre-decrypt Flash0 {descriptor['raw_magic']} module buffer for {descriptor['psp_path']}"
                if descriptor["raw_magic"] == "~PSP" and not personalized_mode
                else f"verified pre-decrypt Flash0 {descriptor['raw_magic']} module buffer for {descriptor['psp_path']}; "
                     "native runtime forward-personalizes this wrapper in memory with the explicit synthetic KIRK identity"
                if descriptor["raw_magic"] == "~PSP"
                else f"known-negative decrypted Flash0 {descriptor['raw_magic']} module buffer for "
                     f"{descriptor['psp_path']}; reboot's pre-decrypt validator expects ~PSP wrapper bytes"
            ),
        })
        module_end = max(module_end, address + raw_size)
    if len(images) > MAX_BOOT_IMAGES:
        raise ValueError(f"producer image count exceeds native limit: {len(images)}")

    image_ranges: list[tuple[int, int, dict[str, Any]]] = []
    for image in images:
        ensure_ram_range(image["address"], image["size"], f"image {image['path']}")
        current = (image["address"], image["address"] + image["size"])
        for start, end, other in image_ranges:
            if ranges_overlap(current, (start, end)):
                raise ValueError(f"overlapping boot images: {image['path']} and {other['path']}")
        image_ranges.append((current[0], current[1], image))
    if not (REBOOT_ENTRY <= parse_hex32(recipe["entry"]["address"]) and
            parse_hex32(recipe["entry"]["address"]) + 4 <= REBOOT_ENTRY + REBOOT_SIZE):
        raise ValueError("producer entry is not covered by the raw reboot image")
    ensure_ram_range(parse_hex32(recipe["struct_layout"]["module_buffer_base"]),
                     module_end - parse_hex32(recipe["struct_layout"]["module_buffer_base"]),
                     "module buffer packing")

    seeds: dict[int, tuple[int, str]] = {}
    install_reboot_info_seeds(seeds, recipe)
    config = recipe["raw_reboot_derivations"]["config_file_destination"]
    config_address = parse_hex32(config["address"])
    config_string = config["copied_mode_string"].encode("ascii") + b"\0"
    seed_bytes_as_words(seeds, config_address, 0x100, config_string,
                        "generated pspbtcnf selected mode config string copy")
    seed_zero_words(seeds, parse_hex32(recipe["struct_layout"]["cleared_pspbtcnf_buffer"]),
                    int(recipe["locked_inputs"]["pspbtcnf"]["size"]),
                    "cleared pspbtcnf parser buffer after reboot parse")
    install_descriptor_seeds(seeds, recipe)
    writes_record = next(record for record in recipe["native_runtime_integration_record_v1"]["records"]
                         if record["kind"] == "generated_word_writes")
    for write in writes_record["writes"]:
        add_seed32(seeds, parse_hex32(write["address"]), parse_hex32(write["value"]),
                   "generated reboot boundary global prerequisite")
    if len(seeds) > MAX_SEED32:
        raise ValueError(f"producer seed32 count exceeds native limit: {len(seeds)}")

    zero_checked_overlaps: list[dict[str, Any]] = []
    image_bytes = {str(reboot): reboot_data}
    for image in images[1:]:
        image_bytes[str(image["path"])] = Path(image["path"]).read_bytes()
    for address, (value, evidence) in sorted(seeds.items()):
        for start, end, image in image_ranges:
            if start <= address and address + 4 <= end:
                previous = struct.unpack_from("<I", image_bytes[str(image["path"])], address - start)[0]
                if previous != 0:
                    raise ValueError(
                        f"seed32 would replace nonzero input word at {hex32(address)} from {image['path']}")
                zero_checked_overlaps.append({
                    "address": hex32(address),
                    "value": hex32(value),
                    "image": str(image["path"]),
                    "evidence": evidence,
                })
    bss = recipe["raw_reboot_derivations"]["bss_clear"]
    bss_range = (parse_hex32(bss["start"]), parse_hex32(bss["end"]))
    bss_image_overlaps = []
    for start, end, image in image_ranges:
        if ranges_overlap(bss_range, (start, end)):
            overlap = (max(start, bss_range[0]), min(end, bss_range[1]))
            for offset in range(overlap[0] - start, overlap[1] - start, 4):
                if struct.unpack_from("<I", image_bytes[str(image["path"])], offset)[0] != 0:
                    raise ValueError(f"raw image has nonzero word in derived BSS clear overlap: {image['path']}")
            bss_image_overlaps.append({"path": str(image["path"]), "start": hex32(overlap[0]), "end": hex32(overlap[1])})

    status_seed = check_u32(args.status_seed, "status-seed")
    if status_seed & 0x18:
        raise ValueError("Status seed must be a 32-bit kernel-mode sample")
    status_evidence = "explicit exploratory Status input for producer boundary; not a measured reset value; HW-BOOT-001"
    lines = [
        "psprecomp.boot-handoff.v1",
        f"profile {profile_digest}",
        f"recipe {wire_string(PRODUCER_RECIPE)}",
        f"entry {recipe['entry']['address']}",
        f"status {hex32(status_seed)} {wire_string(status_evidence)}",
        f"gpr 4 {recipe['entry']['gpr']['4']} {wire_string('a0 points to generated reboot_info structure derived from local pspbtcnf')}",
        f"gpr 5 {recipe['entry']['gpr']['5']} {wire_string('a1 boot_random equals u32(reboot a3 seed plus CP0 Count seed)')}",
        f"gpr 29 {recipe['entry']['stack_pointer']} {wire_string('producer stack pointer explicit pre-kernel seed; no direct SysMem return frame fabricated')}",
    ]
    lines.append(
        f"interrupt_control {int(args.interrupt_control)} "
        f"{wire_string('explicit exploratory interrupt-control seed; disabled does not claim hardware reset state')}"
    )
    personalization: dict[str, Any] | None = None
    if personalized_mode:
        personalization = build_personalization_record(reboot_data)
        lines.append(
            f"personalization {personalization['mesh1']} {personalization['mesh2']} "
            f"{personalization['xor_image_sha256']} "
            f"{hex32(personalization['xor0_offset'])} {hex32(personalization['xor1_offset'])} "
            f"{wire_string(personalization['evidence'])}"
        )
        lines.append(
            f"kirk_runtime {int(args.kirk_latency_cycles)} "
            f"{wire_string('explicit synthetic KIRK latency seed for personalized pre-kernel handoff; not measured hardware timing')} "
            f"{wire_string('explicit initialized KIRK CPU-interface seed paired with the personalization identity; not a hardware reset-state claim')}"
        )
        lines.append(
            f"kirk_sha1_runtime {int(args.kirk_latency_cycles)} "
            f"{wire_string('explicit uniform functional KIRK command 11 latency; not measured hardware timing')}"
        )
        lines.append(
            f"kirk_ecdsa_runtime {int(args.kirk_latency_cycles)} "
            f"{wire_string('explicit uniform functional KIRK command 17 latency; not measured hardware timing')}"
        )
    if args.stop_before is not None:
        lines.append(
            f"stop_before {hex32(check_u32(args.stop_before, 'stop-before'))} "
            f"{wire_string('explicit producer debug stop boundary')}"
        )
    for image in images:
        record_kind = "personalized_image" if image.get("personalized") else "image"
        lines.append(
            f"{record_kind} {hex32(image['address'])} {image['size']} {image['sha256']} "
            f"{wire_string(Path(image['path']).as_posix())} {wire_string(image['evidence'])}"
        )
    for address, (value, evidence) in sorted(seeds.items()):
        lines.append(f"seed32 {hex32(address)} {hex32(value)} {wire_string(evidence)}")

    output.mkdir(parents=True, exist_ok=True)
    manifest = output / "handoff.txt"
    manifest.write_bytes(("\n".join(lines) + "\n").encode("utf-8"))
    write_json(output / "handoff-recipe.json", recipe)
    write_json(output / "handoff-evidence.json", {
        "schema": "psprecomp.boot-evidence.v1",
        "recipe": PRODUCER_RECIPE,
        "profile_sha256": profile_digest,
        "entry": parse_hex32(recipe["entry"]["address"]),
        "status_seed": status_seed,
        "status_evidence": status_evidence,
        "interrupt_control_seed": int(args.interrupt_control),
        "image_count": len(images),
        "seed32_count": len(seeds),
        "raw_module_count": len(images) - 1,
        "public_module_input": args.module_input,
        "personalized_module_count": sum(1 for image in images if image.get("personalized")),
        "personalization": personalization,
        "kirk_runtime": (None if not personalized_mode else {
            "latency_cycles": int(args.kirk_latency_cycles),
            "timing_evidence": "explicit synthetic KIRK latency seed for personalized pre-kernel handoff; not measured hardware timing",
            "initialized_cpu_interface_evidence": "explicit initialized KIRK CPU-interface seed paired with the personalization identity; not a hardware reset-state claim",
            "command11_latency_cycles": int(args.kirk_latency_cycles),
            "command17_latency_cycles": int(args.kirk_latency_cycles),
            "command17_timing_evidence": "explicit uniform functional KIRK command 17 latency; not measured hardware timing",
            "command11_timing_evidence": "explicit uniform functional KIRK command 11 latency; not measured hardware timing",
        }),
        "known_negative_raw_elf_producer": bool(recipe["module_input_contract"]["current_raw_elf_module_buffers_known_negative"]),
        "module_input_contract": recipe["module_input_contract"],
        "available_encrypted_sources": recipe["available_encrypted_sources"],
        "expected_negative_rejection": recipe["module_input_contract"]["observed_negative_frontier"],
        "module_buffer_end": hex32(module_end),
        "zero_checked_seed_image_overlaps": zero_checked_overlaps,
        "bss_clear": bss,
        "bss_image_overlaps": bss_image_overlaps,
        "config_file_destination": config,
        "protect_entries_enabled": False,
        "native_prx_records_used": False,
        "boot_complete": False,
        "hardware_validated_handoff": False,
        "unresolved_execution_dependencies": [
            *([] if recipe["module_input_contract"]["valid_predecrypt_input_status"] == "format_and_provenance_valid_predecrypt_module_inputs_available"
              else ["format/provenance-valid encrypted ~PSP module buffers for reboot's pre-decrypt validator are missing from the current workspace"]),
            "interrupt controller behavior after first MFIC/MTIC sites",
            "hardware provenance for exploratory Status and CP0 Count seeds",
            "KIRK command execution remains firmware-driven; personalized mode provides an explicit synthetic mesh input, not KIRK success",
            "cache semantics and KIRK MMIO behavior are required before the personalized producer can advance beyond the current frontier",
            "protected memory table normalization when nonempty protect inputs are needed",
        ],
    })
    return manifest


def unique_json_object(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate JSON key in capture profile: {key}")
        result[key] = value
    return result


def prepare(output: Path, args: argparse.Namespace) -> Path:
    command15_capture = None
    capture_path = getattr(args, "kirk_cmd15_profile", None)
    if capture_path is not None:
        if args.recipe != "reboot-producer" or args.module_input != "personalized":
            raise ValueError("captured KIRK command 15 requires the personalized reboot-producer recipe")
        capture_path = Path(capture_path).resolve(strict=True)
        capture_bytes = capture_path.read_bytes()
        command15_capture = json.loads(capture_bytes, object_pairs_hook=unique_json_object)
        required = {"schema", "tuple_path", "tuple_sha256", "source", "destination",
                    "latency_cycles", "profile_identity", "evidence", "timing_evidence"}
        if not isinstance(command15_capture, dict) or not required <= command15_capture.keys():
            raise ValueError("incomplete captured KIRK command-15 profile")
        if command15_capture.get("schema") != "psprecomp.kirk-cmd15-captured-profile.v1":
            raise ValueError("unsupported captured KIRK command-15 profile schema")
        for key in ("tuple_path", "tuple_sha256", "profile_identity", "evidence", "timing_evidence"):
            if not isinstance(command15_capture[key], str) or not command15_capture[key]:
                raise ValueError(f"captured KIRK command-15 {key} must be a nonempty string")
        tuple_path = (capture_path.parent / command15_capture["tuple_path"]).resolve(strict=True)
        for input_path in (capture_path, tuple_path):
            for name in ("handoff.txt", "handoff-recipe.json", "handoff-evidence.json",
                         "run-identity.json", "last_run_report.json", "dispatch_misses.log"):
                destination = output / name
                if input_path == destination.resolve() or (destination.exists() and input_path.samefile(destination)):
                    raise ValueError("captured KIRK command-15 input aliases a launcher output")
        if tuple_path.stat().st_size != 56:
            raise ValueError("captured KIRK command-15 tuple must contain exactly 56 bytes")
        tuple_bytes = tuple_path.read_bytes()
        if len(tuple_bytes) != 56 or hashlib.sha256(tuple_bytes).hexdigest() != command15_capture["tuple_sha256"]:
            raise ValueError("captured KIRK command-15 tuple identity mismatch")
        for key in ("source", "destination", "latency_cycles"):
            value = command15_capture[key]
            maximum = (1 << 64) - 1 if key == "latency_cycles" else 0xffffffff
            if type(value) is not int or not 0 < value <= maximum:
                raise ValueError(f"captured KIRK command-15 {key} is outside its unsigned range")
        for key in ("profile_identity", "evidence", "timing_evidence"):
            if not command15_capture[key]:
                raise ValueError(f"captured KIRK command-15 {key} is required")
            wire_string(command15_capture[key])
        command15_capture.update(tuple_path=tuple_path.as_posix(),
                                 capture_profile_sha256=hashlib.sha256(capture_bytes).hexdigest())
    static_path = getattr(args, "kirk_static_keys", None)
    static_profile = getattr(args, "kirk_static_profile", None)
    static_evidence = getattr(args, "kirk_static_evidence", None)
    static = None
    if any(value is not None for value in (static_path, static_profile, static_evidence)):
        if not all((static_path, static_profile, static_evidence)):
            raise ValueError("KIRK static keys require a file, profile identity, and evidence")
        if args.recipe != "reboot-producer" or args.module_input != "personalized":
            raise ValueError("KIRK static keys require the personalized reboot-producer recipe")
        path = Path(static_path).resolve(strict=True)
        for name in ("handoff.txt", "handoff-recipe.json", "handoff-evidence.json",
                     "run-identity.json", "last_run_report.json", "dispatch_misses.log"):
            destination = output / name
            if path == destination.resolve() or (destination.exists() and path.samefile(destination)):
                raise ValueError("KIRK static keys alias a launcher output")
        if path.stat().st_size != 32:
            raise ValueError("KIRK static keys must contain exactly 32 bytes")
        data = path.read_bytes()
        if len(data) != 32:
            raise ValueError("KIRK static keys changed while reading")
        wire_string(static_profile)
        wire_string(static_evidence)
        static = {"path": path.as_posix(), "size": 32,
                  "sha256": hashlib.sha256(data).hexdigest(),
                  "profile_identity": static_profile, "evidence": static_evidence,
                  "command7_latency_cycles": args.kirk_latency_cycles,
                  "command1_latency_cycles": args.kirk_latency_cycles,
                  "timing_evidence": "explicit functional scheduling input; not measured KIRK timing"}
    window_path = getattr(args, "boot_data_window", None)
    window_profile = getattr(args, "boot_data_profile", None)
    window_evidence = getattr(args, "boot_data_evidence", None)
    window = None
    if any(value is not None for value in (window_path, window_profile, window_evidence)):
        if not all((window_path, window_profile, window_evidence)):
            raise ValueError("boot data window requires a file, profile identity, and evidence")
        if args.recipe != "reboot-producer":
            raise ValueError("boot data window is only valid with --recipe reboot-producer")
        path = Path(window_path).resolve(strict=True)
        # Protect this input before any launcher output is written, including
        # aliases through existing hard links and directory symlinks.
        for name in ("handoff.txt", "handoff-recipe.json", "handoff-evidence.json",
                     "run-identity.json", "last_run_report.json", "dispatch_misses.log"):
            destination = output / name
            if path == destination.resolve() or (destination.exists() and path.samefile(destination)):
                raise ValueError("boot data window aliases a launcher output")
        size = path.stat().st_size
        if not 0x400 <= size <= 4 * 1024 * 1024:
            raise ValueError("boot data window must contain 1024 through 4194304 bytes")
        data = path.read_bytes()
        if len(data) != size:
            raise ValueError("boot data window changed while reading")
        wire_string(window_profile)
        wire_string(window_evidence)
        window = {"path": path.as_posix(), "size": size,
                  "sha256": hashlib.sha256(data).hexdigest(),
                  "profile_identity": window_profile, "evidence": window_evidence}
    scratch_profile = getattr(args, "boot_data_scratch_profile", None)
    scratch_evidence = getattr(args, "boot_data_scratch_evidence", None)
    scratch = None
    if scratch_profile is not None or scratch_evidence is not None:
        if (scratch_profile != "memlmd-01g-a00-guest-written-scratch-v1" or
                not scratch_evidence or not scratch_evidence.strip() or window is None):
            raise ValueError("boot data scratch requires the memlmd A00 profile, evidence, and a staged boot data window")
        if window["size"] > 0xA00:
            raise ValueError("boot data scratch must not overlap staged initial bytes")
        wire_string(scratch_evidence)
        scratch = {"offset": 0xA00, "size": 0x164,
                   "profile_identity": scratch_profile, "evidence": scratch_evidence,
                   "initial_bytes_known": False}
    count_profile = getattr(args, "count_clock_profile", None)
    count_seed_arg = getattr(args, "count_seed", None)
    count_seed_evidence = getattr(args, "count_seed_evidence", None)
    if count_profile not in (None, COUNT_CLOCK_PROFILE):
        raise ValueError("unsupported Count clock profile")
    if any(value is not None for value in (count_profile, count_seed_arg, count_seed_evidence)):
        if count_profile is None or count_seed_arg is None or count_seed_evidence is None:
            raise ValueError("Count clock profile, seed, and seed evidence must be supplied together")
        if not count_seed_evidence.strip():
            raise ValueError("Count seed evidence must be nonempty")
        wire_string(count_seed_evidence)
    count_seed = None if count_seed_arg is None else check_u32(count_seed_arg, "count-seed")
    count_compare_profile = getattr(args, "count_compare_profile", None)
    if count_compare_profile not in (None, COUNT_COMPARE_PROFILE):
        raise ValueError("unsupported CP0 Count/Compare profile")
    if count_compare_profile is not None and count_seed is None:
        raise ValueError("CP0 Count/Compare profile requires --count-clock-profile, --count-seed, and --count-seed-evidence")
    exception_control_profile = getattr(args, "exception_control_profile", None)
    if exception_control_profile not in (None, EXCEPTION_CONTROL_PROFILE):
        raise ValueError("unsupported Exception control profile")
    intc_init_profile = getattr(args, "intc_init_profile", None)
    if intc_init_profile not in (None, INTC_INIT_PROFILE):
        raise ValueError("unsupported INTC init profile")
    system_time_init_profile = getattr(args, "system_time_init_profile", None)
    if system_time_init_profile not in (None, SYSTEM_TIME_INIT_PROFILE):
        raise ValueError("unsupported SystemTime initialization profile")
    systimer0_init_profile = getattr(args, "systimer0_init_profile", None)
    if systimer0_init_profile not in (None, *SYSTIMER0_INIT_PROFILES):
        raise ValueError("unsupported SYSTIMER0 initialization profile")
    systimer1_init_profile = getattr(args, "systimer1_init_profile", None)
    if systimer1_init_profile not in (None, SYSTIMER1_INIT_PROFILE):
        raise ValueError("unsupported SYSTIMER1 initialization profile")
    systimer2_init_profile = getattr(args, "systimer2_init_profile", None)
    if systimer2_init_profile not in (None, SYSTIMER2_INIT_PROFILE):
        raise ValueError("unsupported SYSTIMER2 initialization profile")
    systimer3_init_profile = getattr(args, "systimer3_init_profile", None)
    if systimer3_init_profile not in (None, SYSTIMER3_INIT_PROFILE):
        raise ValueError("unsupported SYSTIMER3 initialization profile")
    interrupt_control_profile = getattr(args, "interrupt_control_profile", None)
    if interrupt_control_profile not in (None, INTERRUPT_CONTROL_PROFILE):
        raise ValueError("unsupported interrupt-control profile")
    status_im_profile = getattr(args, "status_im_profile", None)
    if status_im_profile not in (None, STATUS_IM_PROFILE):
        raise ValueError("unsupported Status IM profile")
    if status_im_profile is not None and args.interrupt_control != 0:
        raise ValueError("--status-im-profile requires --interrupt-control 0")

    if args.module_input == "personalized" and args.recipe != "reboot-producer":
        raise ValueError("--module-input personalized requires --recipe reboot-producer")
    if (getattr(args, "kirk_latency_cycles", None) is not None and
            not (args.recipe == "reboot-producer" and args.module_input == "personalized")):
        raise ValueError("--kirk-latency-cycles is only valid with --recipe reboot-producer --module-input personalized")
    config = None if args.config_seed is None else check_u32(args.config_seed, "config-seed")
    register24_arg = getattr(args, "cp0_register24_seed", None)
    register24 = None if register24_arg is None else check_u32(register24_arg, "cp0-register24-seed")
    ram_arg = getattr(args, "ram_configuration_seed", None)
    ram_configuration = None if ram_arg is None else check_u32(ram_arg, "ram-configuration-seed")
    if ram_configuration is not None and ram_configuration & 3 != 1:
        raise ValueError("RAM configuration requires explicit 01g mode 1")
    cache14_profile = getattr(args, "cache14_profile", None)
    if cache14_profile not in (None, "psp-1000-hw-cache14-20260906"):
        raise ValueError("unsupported CACHE14 hardware profile")
    cache18_profile = getattr(args, "cache18_profile", None)
    if cache18_profile not in (None, "psp-1000-hw-cache18-20260906"):
        raise ValueError("unsupported CACHE18 hardware profile")
    icache_index_profile = getattr(args, "icache_index_profile", None)
    if icache_index_profile not in (None, "psp-1000-hw-icache-index-20260906"):
        raise ValueError("unsupported I-cache index hardware profile")
    cache4_profile = getattr(args, "cache4_profile", None)
    if cache4_profile not in (None, "psp-1000-hw-cache4-20260907"):
        raise ValueError("unsupported CACHE4 hardware profile")
    cache8_profile = getattr(args, "cache8_profile", None)
    if cache8_profile not in (None, CACHE8_PROFILE, CACHE8_OFFSETS_PROFILE, CACHE8_ENABLED_LATCH_PROFILE):
        raise ValueError("unsupported CACHE8 hardware profile")
    cache1a_profile = getattr(args, "cache1a_profile", None)
    if cache1a_profile not in (None, "psp-1000-hw-cache1a-20260907"):
        raise ValueError("unsupported CACHE1A hardware profile")
    cache1b_profile = getattr(args, "cache1b_profile", None)
    if cache1b_profile not in (None, CACHE1B_PROFILE):
        raise ValueError("unsupported CACHE1B hardware profile")
    cache1b_bfc_profile = getattr(args, "cache1b_bfc_profile", None)
    if cache1b_bfc_profile not in (None, CACHE1B_BFC_PROFILE):
        raise ValueError("unsupported CACHE1B boot-data scratch miss profile")
    if cache1b_bfc_profile is not None and cache1b_profile is None:
        raise ValueError("--cache1b-bfc-profile requires --cache1b-profile")
    cache1b_memlmd_buffers_profile = getattr(args, "cache1b_memlmd_buffers_profile", None)
    if cache1b_memlmd_buffers_profile not in (
            None, CACHE1B_MEMLMD_BUFFERS_PROFILE, CACHE1B_MEMLMD_SCRATCH_TAIL_PROFILE):
        raise ValueError("unsupported memlmd CACHE1B BFC buffer checked-miss profile")
    if cache1b_memlmd_buffers_profile is not None and cache1b_profile is None:
        raise ValueError("--cache1b-memlmd-buffers-profile requires --cache1b-profile")
    if cache1b_memlmd_buffers_profile is not None and cache1b_bfc_profile is None:
        raise ValueError("--cache1b-memlmd-buffers-profile requires --cache1b-bfc-profile")
    if (cache1b_memlmd_buffers_profile == CACHE1B_MEMLMD_SCRATCH_TAIL_PROFILE and
            getattr(args, "boot_data_scratch_profile", None) is None):
        raise ValueError("--cache1b-memlmd-buffers-profile v2 requires --boot-data-scratch-profile")
    kirk_async_profile = getattr(args, "kirk_async_profile", None)
    if kirk_async_profile not in (None, KIRK_ASYNC_PROFILE):
        raise ValueError("unsupported KIRK async interface profile")
    if kirk_async_profile is not None and intc_init_profile is None:
        raise ValueError("--kirk-async-profile requires --intc-init-profile")
    kirk_cmd17_null_destination_profile = getattr(
        args, "kirk_cmd17_null_destination_profile", None)
    if kirk_cmd17_null_destination_profile not in (
            None, KIRK_CMD17_NULL_DESTINATION_PROFILE):
        raise ValueError("unsupported KIRK command17 null-destination profile")
    if kirk_cmd17_null_destination_profile is not None:
        if args.recipe != "reboot-producer" or args.module_input != "personalized":
            raise ValueError(
                "--kirk-cmd17-null-destination-profile requires "
                "--recipe reboot-producer --module-input personalized")
        if getattr(args, "kirk_latency_cycles", None) is None:
            raise ValueError(
                "--kirk-cmd17-null-destination-profile requires --kirk-latency-cycles")
        if kirk_async_profile is None:
            raise ValueError(
                "--kirk-cmd17-null-destination-profile requires --kirk-async-profile")
        if intc_init_profile is None:
            raise ValueError(
                "--kirk-cmd17-null-destination-profile requires --intc-init-profile")
    mtic_status_ie_profile = getattr(args, "mtic_status_ie_profile", None)
    if mtic_status_ie_profile not in (None, MTIC_STATUS_IE_PROFILE):
        raise ValueError("unsupported MTIC/Status.IE latch profile")
    if cache8_profile == CACHE8_ENABLED_LATCH_PROFILE and mtic_status_ie_profile is None:
        raise ValueError("--cache8-profile enabled-latch model requires --mtic-status-ie-profile")
    interrupt_dispatch_profile = getattr(args, "interrupt_dispatch_profile", None)
    if interrupt_dispatch_profile not in (None, INTERRUPT_DISPATCH_PROFILE):
        raise ValueError("unsupported interrupt dispatch profile")
    cp0_control23_arg = getattr(args, "cp0_control23_seed", None)
    cp0_control23 = (None if cp0_control23_arg is None else
                     check_u32(cp0_control23_arg, "cp0-control23-seed"))
    cp0_control23_evidence = getattr(args, "cp0_control23_seed_evidence", None)
    if any(value is not None for value in (
            interrupt_dispatch_profile, cp0_control23_arg, cp0_control23_evidence)):
        if interrupt_dispatch_profile is None:
            raise ValueError("COP0 control 23 seed and evidence require --interrupt-dispatch-profile")
    if any(value is not None for value in (cp0_control23_arg, cp0_control23_evidence)):
        if cp0_control23 is None or cp0_control23_evidence is None:
            raise ValueError("COP0 control 23 seed and seed evidence must be supplied together")
        if not cp0_control23_evidence.strip():
            raise ValueError("COP0 control 23 seed evidence must be nonempty")
        wire_string(cp0_control23_evidence)
    if interrupt_dispatch_profile is not None:
        if intc_init_profile is None:
            raise ValueError("--interrupt-dispatch-profile requires --intc-init-profile")
        if exception_control_profile is None:
            raise ValueError("--interrupt-dispatch-profile requires --exception-control-profile")
        if interrupt_control_profile is None:
            raise ValueError("--interrupt-dispatch-profile requires --interrupt-control-profile")
        if mtic_status_ie_profile is None:
            raise ValueError("--interrupt-dispatch-profile requires --mtic-status-ie-profile")
    if intc_init_profile is not None and (
            args.recipe != "reboot-producer" or args.module_input != "personalized" or
            ram_configuration is None):
        raise ValueError("--intc-init-profile requires personalized reboot-producer and --ram-configuration-seed")
    if system_time_init_profile is not None and (
            args.recipe != "reboot-producer" or args.module_input != "personalized" or
            ram_configuration is None or intc_init_profile is None):
        raise ValueError("--system-time-init-profile requires personalized reboot-producer, INTC init, and --ram-configuration-seed")
    if systimer0_init_profile is not None and (
            args.recipe != "reboot-producer" or args.module_input != "personalized" or
            ram_configuration is None):
        raise ValueError("--systimer0-init-profile requires personalized reboot-producer and --ram-configuration-seed")
    if systimer1_init_profile is not None and (
            args.recipe != "reboot-producer" or args.module_input != "personalized" or
            ram_configuration is None or systimer0_init_profile != SYSTIMER0_INIT_PROFILE):
        raise ValueError("--systimer1-init-profile requires personalized reboot-producer, --ram-configuration-seed, and SYSTIMER0 read profile")
    if systimer2_init_profile is not None and (
            args.recipe != "reboot-producer" or args.module_input != "personalized" or
            ram_configuration is None or systimer1_init_profile != SYSTIMER1_INIT_PROFILE):
        raise ValueError("--systimer2-init-profile requires personalized reboot-producer, --ram-configuration-seed, and SYSTIMER1 read profile")
    if systimer3_init_profile is not None and (
            args.recipe != "reboot-producer" or args.module_input != "personalized" or
            ram_configuration is None or systimer2_init_profile != SYSTIMER2_INIT_PROFILE):
        raise ValueError("--systimer3-init-profile requires personalized reboot-producer, --ram-configuration-seed, and SYSTIMER2 read profile")
    nmi_init_profile = getattr(args, "nmi_init_profile", None)
    if nmi_init_profile not in (None, NMI_INIT_PROFILE):
        raise ValueError("unsupported NMI initialization profile")
    if nmi_init_profile is not None and (
            args.recipe != "reboot-producer" or args.module_input != "personalized" or
            ram_configuration is None):
        raise ValueError("--nmi-init-profile requires personalized reboot-producer and --ram-configuration-seed")
    bus_clock_profile = getattr(args, "bus_clock_profile", None)
    if bus_clock_profile not in (None, BUS_CLOCK_PROFILE):
        raise ValueError("unsupported bus-clock profile")
    bus_clock_arg = getattr(args, "bus_clock_seed", None)
    bus_clock_seed = None if bus_clock_arg is None else check_u32(bus_clock_arg, "bus-clock-seed")
    bus_clock_evidence = getattr(args, "bus_clock_evidence", None)
    if any(item is not None for item in (bus_clock_profile, bus_clock_seed, bus_clock_evidence)) and (
            bus_clock_profile != BUS_CLOCK_PROFILE or bus_clock_seed is None or not bus_clock_evidence):
        raise ValueError("--bus-clock-profile, --bus-clock-seed, and --bus-clock-evidence must be supplied together")
    if bus_clock_profile is not None and (
            args.recipe != "reboot-producer" or args.module_input != "personalized" or
            ram_configuration is None or nmi_init_profile != NMI_INIT_PROFILE):
        raise ValueError("bus-clock profile requires personalized reboot-producer, --ram-configuration-seed, and NMI init")
    memory_protection_profile = getattr(args, "memory_protection_profile", None)
    if memory_protection_profile not in (None, MEMORY_PROTECTION_PROFILE):
        raise ValueError("unsupported memory protection profile")
    if memory_protection_profile is not None and ram_configuration is None:
        raise ValueError("--memory-protection-profile requires --ram-configuration-seed")
    memory_protection = None
    if memory_protection_profile is not None:
        memory_protection = validate_stage3_memory_protection_profile()
    memory_startup_profile = getattr(args, "memory_startup_profile", None)
    if memory_startup_profile not in (None, MEMORY_STARTUP_PROFILE):
        raise ValueError("unsupported memory startup profile")
    if memory_startup_profile is not None and memory_protection_profile is None:
        raise ValueError("--memory-startup-profile requires --memory-protection-profile")
    if args.recipe == "reboot-prefix":
        manifest = prepare_prefix(output, args.status_seed)
    elif args.recipe == "reboot-producer":
        manifest = prepare_producer(output, args)
    else:
        raise ValueError(f"unsupported recipe: {args.recipe}")
    if cache14_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"cache14_profile {wire_string(cache14_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["cache14_profile"] = cache14_profile
        record["cache14_raw_sha256"] = "056f4186f9cc09980b6a6e6623cd043a9ec8e87732b95ce49525b92f440e5e4a"
        record["cache14_evidence"] = (
            "PSP-1000 Main hardware: oldest valid resident; empty-set and selected-clean "
            "behavior are documented generalizations, not direct focused-probe observations")
        write_json(evidence_path, record)
    if cache18_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"cache18_profile {wire_string(cache18_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["cache18_profile"] = cache18_profile
        record["cache18_raw_sha256"] = "91d5d164c056add149dd2a81d861ce7c0e124fbf4ab9327302750490abc65002"
        record["cache18_evidence"] = (
            "PSP-1000 Main K0 hardware: retain selected bytes without fill; mark dirty; "
            "first invalid way else oldest valid with dirty victim writeback; other byte "
            "offsets and untouched reset-line bytes are documented generalizations")
        write_json(evidence_path, record)
    if icache_index_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"icache_index_profile {wire_string(icache_index_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["icache_index_profile"] = icache_index_profile
        record["icache_index_raw_sha256"] = "7b37fc73b985f958b0e02fc93f72115d030be8ff120ac1211291812a91e5af25"
        record["icache_index_evidence"] = (
            "PSP-1000 Main kernel zero-tag bare index: selector1 invalidates both resident "
            "I-cache ways; selector3 has no observed fetch-visible effect; off-index state "
            "preserved; unmeasured invalid-line/tag/lock operations remain unsupported")
        write_json(evidence_path, record)
    if cache4_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"cache4_profile {wire_string(cache4_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["cache4_profile"] = cache4_profile
        record["cache4_raw_sha256"] = "e749f102a372b06df2075b5c11c9b8b3197445bc5ed69f45c8677eb8a46eccc4"
        record["cache4_evidence"] = (
            "HW-ICACHE-CACHE4-001-20260907; PSP-1000 Main kernel zero-tag bare "
            "index with explicit disabled IRQ latch and Config I-cache span 0x4000: "
            "selector4 invalidates the least-recently-used valid resident I-cache line; "
            "repeated selector4 drains both resident ways; off-index state preserved; "
            "unmeasured tag/data/lock operations and K0/K1 operands remain unsupported")
        write_json(evidence_path, record)
    if cache8_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"cache8_profile {wire_string(cache8_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["cache8_profile"] = cache8_profile
        record["cache8_raw_sha256"] = (CACHE8_OFFSETS_RAW_SHA256
                                         if cache8_profile in (CACHE8_OFFSETS_PROFILE, CACHE8_ENABLED_LATCH_PROFILE)
                                         else CACHE8_RAW_SHA256)
        record["cache8_evidence"] = (CACHE8_ENABLED_LATCH_EVIDENCE
                                      if cache8_profile == CACHE8_ENABLED_LATCH_PROFILE
                                      else CACHE8_OFFSETS_EVIDENCE
                                      if cache8_profile == CACHE8_OFFSETS_PROFILE else CACHE8_EVIDENCE)
        write_json(evidence_path, record)
    if cache1a_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"cache1a_profile {wire_string(cache1a_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["cache1a_profile"] = cache1a_profile
        record["cache1a_raw_sha256"] = "432f3083ec08ba6aeb90d06f5a8aa677928e0ddc9fdb7556078596da72d030d5"
        record["cache1a_evidence"] = (
            "HW-CACHE-01A-20260907; Main kernel K0 containing-line writeback with "
            "disabled IRQ latch, Config D-cache span 0x4000 and zero TagLo/TagHi: dirty hit writes back, retains "
            "bytes and clears dirty; clean hit retains; miss does not fill; same-index "
            "and off-index controls unchanged; preserving replacement age and extending "
            "measured offsets 0/0x28/0x3c to other within-line offsets are unmeasured assumptions")
        write_json(evidence_path, record)
    if cache1b_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"cache1b_profile {wire_string(cache1b_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["cache1b_profile"] = cache1b_profile
        record["cache1b_raw_sha256"] = CACHE1B_RAW_SHA256
        record["cache1b_evidence"] = CACHE1B_EVIDENCE
        write_json(evidence_path, record)
    if cache1b_bfc_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"cache1b_bfc_profile {wire_string(cache1b_bfc_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["cache1b_bfc_profile"] = cache1b_bfc_profile
        record["cache1b_bfc_raw_sha256"] = CACHE1B_BFC_RAW_SHA256
        record["cache1b_bfc_prx_sha256"] = CACHE1B_BFC_PRX_SHA256
        record["cache1b_bfc_evidence"] = CACHE1B_BFC_EVIDENCE
        write_json(evidence_path, record)
    if cache1b_memlmd_buffers_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"cache1b_memlmd_buffers_profile {wire_string(cache1b_memlmd_buffers_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["cache1b_memlmd_buffers_profile"] = cache1b_memlmd_buffers_profile
        record["cache1b_memlmd_buffers_evidence"] = CACHE1B_MEMLMD_BUFFERS_EVIDENCE
        if cache1b_memlmd_buffers_profile == CACHE1B_MEMLMD_SCRATCH_TAIL_PROFILE:
            record["cache1b_memlmd_scratch_tail_evidence"] = CACHE1B_MEMLMD_SCRATCH_TAIL_EVIDENCE
        write_json(evidence_path, record)
    if kirk_async_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"kirk_async_profile {wire_string(kirk_async_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["kirk_async_profile"] = kirk_async_profile
        record["kirk_async_raw_sha256"] = KIRK_ASYNC_RAW_SHA256
        record["kirk_async_prx_sha256"] = KIRK_ASYNC_PRX_SHA256
        record["kirk_async_evidence"] = KIRK_ASYNC_EVIDENCE
        write_json(evidence_path, record)
    if kirk_cmd17_null_destination_profile is not None:
        manifest.write_bytes(
            manifest.read_bytes() +
            f"kirk_cmd17_null_destination_profile "
            f"{wire_string(kirk_cmd17_null_destination_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["kirk_cmd17_null_destination_profile"] = kirk_cmd17_null_destination_profile
        record["kirk_cmd17_null_destination_evidence"] = KIRK_CMD17_NULL_DESTINATION_EVIDENCE
        write_json(evidence_path, record)
    if mtic_status_ie_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"mtic_status_ie_profile {wire_string(mtic_status_ie_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["mtic_status_ie_profile"] = mtic_status_ie_profile
        record["mtic_status_ie_raw_sha256"] = MTIC_STATUS_IE_RAW_SHA256
        record["mtic_status_ie_prx_sha256"] = MTIC_STATUS_IE_PRX_SHA256
        record["mtic_status_ie_evidence"] = MTIC_STATUS_IE_EVIDENCE
        write_json(evidence_path, record)
    if nmi_init_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"nmi_init_profile {wire_string(nmi_init_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(nmi_init_profile=nmi_init_profile, nmi_init_evidence=NMI_INIT_EVIDENCE)
        write_json(evidence_path, record)
    if bus_clock_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             (f"bus_clock {hex32(bus_clock_seed)} "
                              f"{wire_string(bus_clock_evidence)}\n").encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(bus_clock_profile=bus_clock_profile,
                      bus_clock_seed=hex32(bus_clock_seed),
                      bus_clock_evidence=bus_clock_evidence)
        write_json(evidence_path, record)
    if count_seed is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             (f"count_clock {wire_string(COUNT_CLOCK_PROFILE)} {hex32(count_seed)} "
                              f"{wire_string(count_seed_evidence)}\n").encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(count_clock_profile=COUNT_CLOCK_PROFILE,
                      count_seed=hex32(count_seed),
                      count_seed_evidence=count_seed_evidence,
                      count_clock_input_epoch=0,
                      count_clock_rate=COUNT_CLOCK_RATE,
                      count_clock_frequency_observation=COUNT_CLOCK_FREQUENCY_OBSERVATION,
                      count_clock_raw_sha256=COUNT_CLOCK_RAW_SHA256,
                      count_clock_evidence=COUNT_CLOCK_PROFILE_EVIDENCE)
        if count_compare_profile is not None:
            manifest.write_bytes(manifest.read_bytes() +
                                 f"count_compare_profile {wire_string(count_compare_profile)}\n".encode("utf-8"))
            record["count_compare_profile"] = count_compare_profile
            record["count_compare_evidence"] = COUNT_COMPARE_EVIDENCE
        write_json(evidence_path, record)
    if exception_control_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"exception_control {wire_string(exception_control_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(exception_control_profile=exception_control_profile,
                      exception_control_evidence=EXCEPTION_CONTROL_EVIDENCE)
        write_json(evidence_path, record)
    if intc_init_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"intc_init_profile {wire_string(intc_init_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(intc_init_profile=intc_init_profile, intc_init_evidence=INTC_INIT_EVIDENCE)
        write_json(evidence_path, record)
    if system_time_init_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"system_time_init_profile {wire_string(system_time_init_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(system_time_init_profile=system_time_init_profile,
                      system_time_init_evidence="canonical/Jpcsp trace startup writes only; no clock, alarm, or interrupt semantics")
        write_json(evidence_path, record)
    if systimer0_init_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"systimer0_init_profile {wire_string(systimer0_init_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        systimer0_evidence = (
            "canonical replay reaches qualified Main/kernel SW 80000000 at BC500000 then SW ffffffff at BC500008 and BC50000C; "
            "profile records only the three-store prefix, not reads/counter/rate/prescale semantics/interrupt behavior")
        if systimer0_init_profile == SYSTIMER0_INIT_PROFILE:
            systimer0_evidence = (
                "canonical replay reaches qualified Main/kernel SYSTIMER0 timer0 initialization then LW BC500000; "
                "PSP-1000 psprecomp-systimer0-poststore-read-v1 observed the exact store sequence, zero readback, and verified restoration; "
                "profile admits one read only, not counter/rate/prescale semantics or interrupt behavior")
        record.update(systimer0_init_profile=systimer0_init_profile,
                      systimer0_init_evidence=systimer0_evidence)
        write_json(evidence_path, record)
    if systimer1_init_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"systimer1_init_profile {wire_string(systimer1_init_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(
            systimer1_init_profile=systimer1_init_profile,
            systimer1_init_evidence=(
                "canonical replay reaches qualified Main/kernel SYSTIMER1 timer1 initialization after timer0; "
                "PSP-1000 psprecomp-systimer1-poststore-read-v1 observed the exact store sequence, zero readback, and verified restoration; "
                "profile admits one read only, not counter/rate/prescale semantics or interrupt behavior"))
        write_json(evidence_path, record)
    if systimer2_init_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"systimer2_init_profile {wire_string(systimer2_init_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(
            systimer2_init_profile=systimer2_init_profile,
            systimer2_init_evidence=(
                "canonical replay reaches qualified Main/kernel SYSTIMER2 timer2 initialization after timer1; "
                "PSP-1000 psprecomp-systimer2-poststore-read-v1 observed the exact store sequence, zero readback, and verified restoration; "
                "profile admits one read only, not counter/rate/prescale semantics or interrupt behavior"))
        write_json(evidence_path, record)
    if systimer3_init_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"systimer3_init_profile {wire_string(systimer3_init_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(systimer3_init_profile=systimer3_init_profile,
                      systimer3_init_evidence="PSP-1000 psprecomp-systimer3-poststore-read-v1 observed the exact prefix, zero readback, and verified restoration; profile admits one read only, not counter/rate/prescale or interrupt behavior")
        write_json(evidence_path, record)
    if interrupt_control_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"interrupt_control_profile {wire_string(interrupt_control_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(interrupt_control_profile=interrupt_control_profile,
                      interrupt_control_profile_evidence=INTERRUPT_CONTROL_PROFILE_EVIDENCE)
        write_json(evidence_path, record)
    if status_im_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"status_im_profile {wire_string(status_im_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(status_im_profile=status_im_profile,
                      status_im_profile_evidence=STATUS_IM_PROFILE_EVIDENCE)
        write_json(evidence_path, record)
    if interrupt_dispatch_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"interrupt_dispatch_profile {wire_string(interrupt_dispatch_profile)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(interrupt_dispatch_profile=interrupt_dispatch_profile,
                      interrupt_dispatch_evidence=INTERRUPT_DISPATCH_EVIDENCE)
        write_json(evidence_path, record)
    if cp0_control23 is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"cp0_control23 {hex32(cp0_control23)} {wire_string(cp0_control23_evidence)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(cp0_control23_seed=hex32(cp0_control23),
                      cp0_control23_evidence=cp0_control23_evidence)
        write_json(evidence_path, record)
    if config is not None:
        evidence = "explicit CP0 Config experiment; not a reset-value or cache-geometry claim"
        if config == 0x480:
            evidence += "; Main identity agrees with PSP-1000-660ME-20260728.profile.json"
        manifest.write_bytes(manifest.read_bytes() +
                             f"config {hex32(config)} {wire_string(evidence)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(config_seed=config, config_evidence=evidence)
        write_json(evidence_path, record)
    if register24 is not None:
        evidence = "explicit Main CP0 register 24 input; not cold/reset state or a standard MIPS register-name claim"
        if register24 == 0xEC400000:
            evidence += (
                "; matches live PSP-1000/6.60ME PSPLink MXC0 read on 2026-09-06; "
                "HW-CP0-RD24-20260906.txt SHA256 "
                "0350b34e501fcc2541947cdd76a3aed49a1b2882b589b0d539f23ba122c526c4")
        manifest.write_bytes(manifest.read_bytes() +
                             f"cp0_register24 {hex32(register24)} {wire_string(evidence)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(cp0_register24_seed=hex32(register24), cp0_register24_evidence=evidence)
        write_json(evidence_path, record)
    if ram_configuration is not None:
        evidence = "explicit 01g RAM-configuration input; not measured cold/reset state"
        if ram_configuration == 0x30000001:
            evidence += (
                "; matches both live PSP-1000/6.60ME snapshots on 2026-09-06; "
                "HW-MEMCTL-001-20260906 raw SHA256 "
                "d7c63c4d7ec7f68ced47e850e51de7a3e319473eef05864675f3e7373850bdc8")
        manifest.write_bytes(manifest.read_bytes() +
                             f"ram_configuration {hex32(ram_configuration)} {wire_string(evidence)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(ram_configuration_seed=hex32(ram_configuration), ram_configuration_evidence=evidence)
        write_json(evidence_path, record)
    if memory_protection is not None:
        evidence = (
            "stage3 NAND IPL 01g/6.61 producer-compatible seed: "
            f"SHA256 {STAGE3_NANDIPL_SHA256}; four 0xCCCCCCCC writes to "
            "0xBC000000/4/8/C at offsets 0x27C8/0x27D8/0x27E8/0x27F8; "
            "entered stage3 routine evidence only, previous-stage transfer not proven, "
            "not reset/live table"
        )
        manifest.write_bytes(manifest.read_bytes() +
                             f"memory_protection_profile {wire_string(memory_protection_profile)} {wire_string(evidence)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(memory_protection_profile=memory_protection_profile,
                      memory_protection_evidence=evidence,
                      memory_protection_stage3=memory_protection)
        write_json(evidence_path, record)
    if memory_startup_profile is not None:
        manifest.write_bytes(manifest.read_bytes() +
                             f"memory_startup_profile {wire_string(memory_startup_profile)} {wire_string(MEMORY_STARTUP_EVIDENCE)}\n".encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record.update(memory_startup_profile=memory_startup_profile,
                      memory_startup_evidence=MEMORY_STARTUP_EVIDENCE)
        write_json(evidence_path, record)
    if command15_capture is not None:
        capture = command15_capture
        evidence = capture['evidence'] + '; capture-profile SHA256 ' + capture['capture_profile_sha256']
        line = (f"kirk_cmd15_capture {capture['latency_cycles']} {capture['source']} "
                f"{capture['destination']} {capture['tuple_sha256']} "
                f"{wire_string(capture['tuple_path'])} {wire_string(capture['profile_identity'])} "
                f"{wire_string(evidence)} {wire_string(capture['timing_evidence'])}\n")
        manifest.write_bytes(manifest.read_bytes() + line.encode('utf-8'))
        evidence_path = output / 'handoff-evidence.json'
        record = json.loads(evidence_path.read_text(encoding='utf-8'))
        record['kirk_cmd15_capture'] = capture
        write_json(evidence_path, record)
    if static is not None:
        line = (f"kirk_static_runtime {static['command7_latency_cycles']} "
                f"{static['command1_latency_cycles']} 32 {static['sha256']} "
                f"{wire_string(static['path'])} {wire_string(static['profile_identity'])} "
                f"{wire_string(static['evidence'])} {wire_string(static['timing_evidence'])}\n")
        manifest.write_bytes(manifest.read_bytes() + line.encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["kirk_static_runtime"] = static
        write_json(evidence_path, record)
    if window is not None:
        line = (f"boot_data_window {window['size']} {window['sha256']} "
                f"{wire_string(window['path'])} {wire_string(window['profile_identity'])} "
                f"{wire_string(window['evidence'])}\n")
        manifest.write_bytes(manifest.read_bytes() + line.encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["boot_data_window"] = window
        write_json(evidence_path, record)
    if scratch is not None:
        line = (f"boot_data_scratch {scratch['offset']} {scratch['size']} "
                f"{wire_string(scratch['profile_identity'])} {wire_string(scratch['evidence'])}\n")
        manifest.write_bytes(manifest.read_bytes() + line.encode("utf-8"))
        evidence_path = output / "handoff-evidence.json"
        record = json.loads(evidence_path.read_text(encoding="utf-8"))
        record["boot_data_scratch"] = scratch
        write_json(evidence_path, record)
    return manifest


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runtime", type=Path,
                        default=ROOT / "build-recovery" / "runtime" / "psp-runtime.exe")
    parser.add_argument("--output-dir", type=Path,
                        default=ROOT / "build-recovery" / "boot")
    parser.add_argument("--recipe", choices=["reboot-prefix", "reboot-producer"],
                        default="reboot-prefix")
    parser.add_argument("--module-input-root", type=Path,
                        help="Optional Flash0 root containing pre-decrypt ~PSP module buffers for reboot-producer")
    parser.add_argument("--module-input", choices=["decrypted", "encrypted", "personalized"], default="decrypted",
                        help="For reboot-producer: use decrypted out/F0 known-negative buffers, recovered encrypted wrapper buffers, or opt-in in-memory personalized wrappers")
    parser.add_argument("--predecrypt-profile", type=Path,
                        help="Pinned 01g/6.61 pre-decrypt module inventory used to admit encrypted/custom roots")
    parser.add_argument("--status-seed", type=parse_int, default=0)
    parser.add_argument("--config-seed", type=parse_int,
                        help="Explicit CP0 Config word; 0x480 matches reviewed Main identity, not reset state")
    parser.add_argument("--icache-index-profile", choices=["psp-1000-hw-icache-index-20260906"],
                        help="opt in to the measured zero-tag bare-index I-cache policy")
    parser.add_argument("--cache4-profile", choices=["psp-1000-hw-cache4-20260907"],
                        help="opt in to the measured zero-tag bare-index CACHE4 I-cache policy")
    parser.add_argument("--cache8-profile", choices=[CACHE8_PROFILE, CACHE8_OFFSETS_PROFILE, CACHE8_ENABLED_LATCH_PROFILE],
                        help="select measured CACHE8 behavior or its explicit source-backed enabled-latch extension")
    parser.add_argument("--cache1a-profile", choices=["psp-1000-hw-cache1a-20260907"],
                        help="opt in to measured Main K0 CACHE1A containing-line writeback")
    parser.add_argument("--cache1b-profile", choices=[CACHE1B_PROFILE],
                        help="opt in to measured Main K0 CACHE1B containing-line writeback-invalidate")
    parser.add_argument("--cache1b-bfc-profile", choices=[CACHE1B_BFC_PROFILE],
                        help="opt in to the measured CACHE1B checked-miss class for staged memlmd A00 boot-data scratch lines; requires --cache1b-profile")
    parser.add_argument("--cache1b-memlmd-buffers-profile",
                        choices=[CACHE1B_MEMLMD_BUFFERS_PROFILE, CACHE1B_MEMLMD_SCRATCH_TAIL_PROFILE],
                        help="Select the source-bounded memlmd BFC checked-miss model; v2 also requires the declared A00 scratch range")
    parser.add_argument("--kirk-async-profile", choices=[KIRK_ASYNC_PROFILE],
                        help="opt in to the measured memlmd asynchronous KIRK command interface and its IRQ 24 output; requires --intc-init-profile")
    parser.add_argument("--kirk-cmd17-null-destination-profile",
                        choices=[KIRK_CMD17_NULL_DESTINATION_PROFILE],
                        help="opt in to the measured command17 NULL/size-zero destination path; requires personalized KIRK runtime latency and --kirk-async-profile")
    parser.add_argument("--mtic-status-ie-profile", choices=[MTIC_STATUS_IE_PROFILE],
                        help="opt in to the measured MFIC/MTIC latch being CP0 Status bit 0 (HW-MTIC-STATUS-IE-001)")
    parser.add_argument("--nmi-init-profile", choices=[NMI_INIT_PROFILE],
                        help="opt in to source-compatible ExceptionMan NMI clear-all initialization")
    parser.add_argument("--bus-clock-profile", choices=[BUS_CLOCK_PROFILE],
                        help="Admit source-backed memlmd BC100050 retained-storage semantics")
    parser.add_argument("--bus-clock-seed", type=parse_int,
                        help="Explicit BC100050 seed; not a reset-state claim")
    parser.add_argument("--bus-clock-evidence",
                        help="Provenance for the explicit BC100050 seed")
    parser.add_argument("--cp0-register24-seed", type=parse_int,
                        help="Explicit Main CP0 register 24 word; 0xec400000 matches live PSPLink evidence, not reset state")
    parser.add_argument("--ram-configuration-seed", type=parse_int,
                        help="Explicit 01g RAM mode-1 word; 0x30000001 matches current PSP snapshots, not reset state")
    parser.add_argument("--memory-protection-profile", choices=[MEMORY_PROTECTION_PROFILE],
                        help="Admit the stage3-derived Main/kernel C/F memory-protection table profile")
    parser.add_argument("--memory-startup-profile", choices=[MEMORY_STARTUP_PROFILE],
                        help="Admit the explicit no-extended-partition controller startup profile")
    parser.add_argument("--count-clock-profile", choices=[COUNT_CLOCK_PROFILE],
                        help="Admit the explicit functional Main CP0 Count clock profile")
    parser.add_argument("--count-seed", type=parse_int,
                        help="Explicit CP0 Count seed word for the Count clock profile; 0 is valid")
    parser.add_argument("--count-seed-evidence",
                        help="Provenance for the explicit Count seed; required with --count-clock-profile")
    parser.add_argument("--count-compare-profile", choices=[COUNT_COMPARE_PROFILE],
                        help="Admit the explicit CP0 Count/Compare timer profile")
    parser.add_argument("--exception-control-profile", choices=[EXCEPTION_CONTROL_PROFILE],
                        help="Admit the ExceptionMan-owned Main COP0 control initialization profile")
    parser.add_argument("--intc-init-profile", choices=[INTC_INIT_PROFILE],
                        help="Admit firmware-owned InterruptMan INTC enable-bank disable initialization")
    parser.add_argument("--system-time-init-profile", choices=[SYSTEM_TIME_INIT_PROFILE],
                        help="Admit only the reached SystemTime startup writes")
    parser.add_argument("--systimer0-init-profile", choices=SYSTIMER0_INIT_PROFILES,
                        help="Admit the versioned canonical SYSTIMER0 initialization profile")
    parser.add_argument("--systimer1-init-profile", choices=[SYSTIMER1_INIT_PROFILE],
                        help="Admit the versioned canonical SYSTIMER1 initialization profile")
    parser.add_argument("--systimer2-init-profile", choices=[SYSTIMER2_INIT_PROFILE],
                        help="Admit the versioned canonical SYSTIMER2 initialization profile")
    parser.add_argument("--systimer3-init-profile", choices=[SYSTIMER3_INIT_PROFILE],
                        help="Admit the versioned canonical SYSTIMER3 initialization profile")
    parser.add_argument("--interrupt-control-profile", choices=[INTERRUPT_CONTROL_PROFILE],
                        help="Admit the InterruptMan-owned Main COP0 control14/control15 initialization profile")
    parser.add_argument("--status-im-profile", choices=[STATUS_IM_PROFILE],
                        help="Admit the InterruptMan-owned Main CP0 Status IM readback profile")
    parser.add_argument("--interrupt-dispatch-profile", choices=[INTERRUPT_DISPATCH_PROFILE],
                        help="Admit the source-backed InterruptMan IRQ entry/return profile; requires all four Group B prerequisite profiles")
    parser.add_argument("--cp0-control23-seed", type=parse_int,
                        help="Explicit COP0 control 23 seed for interrupt dispatch; not a measured reset value")
    parser.add_argument("--cp0-control23-seed-evidence",
                        help="Provenance for the explicit COP0 control 23 seed; required with --cp0-control23-seed")
    parser.add_argument("--cache14-profile", choices=["psp-1000-hw-cache14-20260906"],
                        help="Admit Main indexed CACHE14 using the reviewed physical selection profile")
    parser.add_argument("--cache18-profile", choices=["psp-1000-hw-cache18-20260906"],
                        help="Admit Main K0 CACHE18 using the reviewed physical retention profile")
    parser.add_argument("--kirk-latency-cycles", type=parse_int,
                        help="Required positive explicit synthetic KIRK latency for --module-input personalized")
    parser.add_argument("--kirk-static-keys", type=Path,
                        help="Explicit 32-byte CMD7 seed43 / CMD1 keyslot2 bundle")
    parser.add_argument("--kirk-static-profile", help="Identity of the supplied KIRK key profile")
    parser.add_argument("--kirk-static-evidence", help="Provenance and assumptions of the KIRK keys")
    parser.add_argument("--kirk-cmd15-profile", type=Path,
                        help="Explicit single-use captured command-15 tuple profile; no general RNG model")
    parser.add_argument("--boot-data-window", type=Path,
                        help="Explicit post-IPL BFC data bytes; requires profile identity and evidence")
    parser.add_argument("--boot-data-profile", help="Identity of the supplied post-IPL data profile")
    parser.add_argument("--boot-data-evidence", help="Provenance and assumptions of the supplied data")
    parser.add_argument("--boot-data-scratch-profile", choices=["memlmd-01g-a00-guest-written-scratch-v1"],
                        help="Optional BFC00A00..BFC00B63 writable scratch; initially unknown bytes")
    parser.add_argument("--boot-data-scratch-evidence", help="Source and limitations for the writable scratch extent")
    parser.add_argument("--budget", type=int, default=1000000)
    parser.add_argument("--prepare-only", action="store_true")
    parser.add_argument("--dips-lo", type=parse_int, default=0)
    parser.add_argument("--dips-hi", type=parse_int, default=0)
    parser.add_argument("--dips-mask-lo", type=parse_int, default=0)
    parser.add_argument("--dips-mask-hi", type=parse_int, default=0)
    parser.add_argument("--build-version", type=parse_int, default=0x06060110)
    parser.add_argument("--cp-time", type=parse_int, default=0)
    parser.add_argument("--reboot-a3", type=parse_int, default=0)
    parser.add_argument("--cp0-count", type=parse_int, default=0)
    parser.add_argument("--stack-pointer", type=parse_int, default=0x887FFFC0)
    parser.add_argument("--interrupt-control", type=parse_int, choices=[0, 1], default=0,
                        help="Explicit native interrupt controller seed for reboot-producer; default 0 is exploratory disabled")
    parser.add_argument("--stop-before", type=parse_int, default=None)
    args = parser.parse_args()
    output = args.output_dir.resolve()
    try:
        manifest = prepare(output, args)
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
        evidence_path = output / "handoff-evidence.json"
        evidence = json.loads(evidence_path.read_text(encoding="utf-8"))
        run_identity = {
            "schema": "psprecomp.boot-run-identity.v1", "argv": command,
            "source_revision": revision, "source_dirty": bool(changes),
            "runtime_sha256": hashlib.sha256(runtime.read_bytes()).hexdigest(),
            "handoff_sha256": hashlib.sha256(manifest.read_bytes()).hexdigest(),
            "public_module_input": evidence.get("public_module_input"),
            "personalization": evidence.get("personalization"),
            "kirk_runtime": evidence.get("kirk_runtime"),
            "kirk_cmd15_capture": evidence.get("kirk_cmd15_capture"),
            "boot_data_window": evidence.get("boot_data_window"),
            "boot_data_scratch": evidence.get("boot_data_scratch"),
            "kirk_static_runtime": evidence.get("kirk_static_runtime"),
        }
        if "cache14_profile" in evidence:
            for key in ("cache14_profile", "cache14_raw_sha256", "cache14_evidence"):
                run_identity[key] = evidence[key]
        if "cache18_profile" in evidence:
            for key in ("cache18_profile", "cache18_raw_sha256", "cache18_evidence"):
                run_identity[key] = evidence[key]
        if "icache_index_profile" in evidence:
            for key in ("icache_index_profile", "icache_index_raw_sha256", "icache_index_evidence"):
                run_identity[key] = evidence[key]
        if "cache4_profile" in evidence:
            for key in ("cache4_profile", "cache4_raw_sha256", "cache4_evidence"):
                run_identity[key] = evidence[key]
        if "cache8_profile" in evidence:
            for key in ("cache8_profile", "cache8_raw_sha256", "cache8_evidence"):
                run_identity[key] = evidence[key]
        if "cache1a_profile" in evidence:
            for key in ("cache1a_profile", "cache1a_raw_sha256", "cache1a_evidence"):
                run_identity[key] = evidence[key]
        if "cache1b_profile" in evidence:
            for key in ("cache1b_profile", "cache1b_raw_sha256", "cache1b_evidence"):
                run_identity[key] = evidence[key]
        if "cache1b_bfc_profile" in evidence:
            for key in ("cache1b_bfc_profile", "cache1b_bfc_raw_sha256",
                        "cache1b_bfc_prx_sha256", "cache1b_bfc_evidence"):
                run_identity[key] = evidence[key]
        if "cache1b_memlmd_buffers_profile" in evidence:
            for key in ("cache1b_memlmd_buffers_profile",
                        "cache1b_memlmd_buffers_evidence"):
                run_identity[key] = evidence[key]
            if "cache1b_memlmd_scratch_tail_evidence" in evidence:
                run_identity["cache1b_memlmd_scratch_tail_evidence"] = evidence["cache1b_memlmd_scratch_tail_evidence"]
        if "kirk_async_profile" in evidence:
            for key in ("kirk_async_profile", "kirk_async_raw_sha256",
                        "kirk_async_prx_sha256", "kirk_async_evidence"):
                run_identity[key] = evidence[key]
        if "kirk_cmd17_null_destination_profile" in evidence:
            for key in ("kirk_cmd17_null_destination_profile",
                        "kirk_cmd17_null_destination_evidence"):
                run_identity[key] = evidence[key]
        if "mtic_status_ie_profile" in evidence:
            for key in ("mtic_status_ie_profile", "mtic_status_ie_raw_sha256",
                        "mtic_status_ie_prx_sha256", "mtic_status_ie_evidence"):
                run_identity[key] = evidence[key]
        if "nmi_init_profile" in evidence:
            for key in ("nmi_init_profile", "nmi_init_evidence"):
                run_identity[key] = evidence[key]
        if "bus_clock_profile" in evidence:
            for key in ("bus_clock_profile", "bus_clock_seed", "bus_clock_evidence"):
                run_identity[key] = evidence[key]
        if "cp0_register24_seed" in evidence:
            for key in ("cp0_register24_seed", "cp0_register24_evidence"):
                run_identity[key] = evidence[key]
        if "ram_configuration_seed" in evidence:
            for key in ("ram_configuration_seed", "ram_configuration_evidence"):
                run_identity[key] = evidence[key]
        if "memory_protection_profile" in evidence:
            for key in ("memory_protection_profile", "memory_protection_evidence",
                        "memory_protection_stage3"):
                run_identity[key] = evidence[key]
        if "memory_startup_profile" in evidence:
            for key in ("memory_startup_profile", "memory_startup_evidence"):
                run_identity[key] = evidence[key]
        if "count_clock_profile" in evidence:
            for key in ("count_clock_profile", "count_seed", "count_seed_evidence",
                        "count_clock_input_epoch", "count_clock_rate",
                        "count_clock_frequency_observation", "count_clock_raw_sha256",
                        "count_clock_evidence"):
                run_identity[key] = evidence[key]
        if "count_compare_profile" in evidence:
            for key in ("count_compare_profile", "count_compare_evidence"):
                run_identity[key] = evidence[key]
        if "exception_control_profile" in evidence:
            for key in ("exception_control_profile", "exception_control_evidence"):
                run_identity[key] = evidence[key]
        if "intc_init_profile" in evidence:
            for key in ("intc_init_profile", "intc_init_evidence"):
                run_identity[key] = evidence[key]
        if "interrupt_control_profile" in evidence:
            for key in ("interrupt_control_profile", "interrupt_control_profile_evidence"):
                run_identity[key] = evidence[key]
        if "status_im_profile" in evidence:
            for key in ("status_im_profile", "status_im_profile_evidence"):
                run_identity[key] = evidence[key]
        if "interrupt_dispatch_profile" in evidence:
            for key in ("interrupt_dispatch_profile", "interrupt_dispatch_evidence"):
                run_identity[key] = evidence[key]
        if "cp0_control23_seed" in evidence:
            for key in ("cp0_control23_seed", "cp0_control23_evidence"):
                run_identity[key] = evidence[key]
        write_json(output / "run-identity.json", run_identity)
        result = subprocess.run(command, check=False)
        return result.returncode
    except (OSError, ValueError, subprocess.SubprocessError, derive_boot_layout.LayoutError) as error:
        print(json.dumps({"error": str(error)}), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
