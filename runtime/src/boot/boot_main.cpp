#include "../runtime/path_report.h"
#include "boot_memory_controller.hpp"
#include "boot_peripherals.hpp"
#include "boot_system_control.hpp"
#include "boot_systimer0.hpp"
#include "boot_system_time.hpp"
#include "boot_interrupt_controller.hpp"
#include "cpu_state.hpp"
#include "guest_clock.hpp"
#include "interpreter.hpp"
#include "kirk_device.hpp"
#include "machine_memory.hpp"
#include "profile.hpp"
#include "prx_image_identity.hpp"
#include "prx_loader.hpp"
#include "psp_personalization.hpp"
#include "scheduler.hpp"
#include "sha1.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace cpu = psprecomp::cpu;
namespace mem = psprecomp::memory;
namespace crypto = psprecomp::crypto;
namespace prx = psprecomp::baremetal;
namespace fs = std::filesystem;

constexpr const char* kExceptionControlProfile = "exceptionman-main-cop0-init-v1";
constexpr const char* kExceptionControlEvidence =
    "source-backed firmware-written Main control8 exception-table clear, control25 profiler-disable, control9 "
    "NMI-handler, control18 NMI-table and data25 exception-entry storage; "
    "actual 6.61 ExceptionMan SHA256 "
    "0565eb11300b53f2c75c92bb5dc76f5e9a398605bcacd5652ca779ca530adf83 "
    "and uOFW ExceptionMan ownership; live PSPLink bank-separation consistency "
    "snapshot SHA256 a23c5679de1976b41586f02308329389c2ec913bea5bc511bc4dbcdeeb0d340c; "
    "validity established by guest writes, no reset seeds; write hazards, full "
    "profiler and NMI behavior remain unqualified";
constexpr const char* kInterruptControlProfile = "interruptman-main-cop0-init-v1";
  constexpr const char* kInterruptControlEvidence =
      "source-compatible firmware-written Main COP0 control12 syscall table, control14 SP_KERNEL, "
      "control15 zero user-stack, and control16 TCB storage; actual 6.61 InterruptMan PRX SHA256 "
      "0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f; "
      "actual 6.61 ThreadMan PRX SHA256 "
      "0efde0b4fb4ba52e3efc997c5d4d60922e324abe412148620e7b06917d447ddd; "
      "docs/INTERRUPT_CONTROL_RESULTS.md; profile is qualified for Main kernel "
      "execution, no live LL, valid disabled interrupt-control latch at instruction time, "
      "and no pending exception or EXL/ERL; live CP0 read consistency is evidence only, not reset "
    "state; no write-hazard, write-mask, readback, interrupt delivery or full "
    "interrupt-controller claim";
constexpr const char* kStatusImProfile = "interruptman-main-cp0-status-im-v1";
constexpr const char* kCountCompareProfile =
    "interruptman-main-count-compare-functional-v1";
constexpr const char* kCountCompareEvidence =
    "Actual 6.61 InterruptMan reaches MTC0 Count after Status IM setup at PC "
    "0x88023f00 word 0x40804800; MIPS PRA rev2.50 specifies Count writable "
    "and Compare write clears timer interrupt; staged reboot_01g.bin has no "
    "pre-kernel Count/Compare seed, so profile entry marks timer pending "
    "unknown until a guest Compare write; equal/write-crossing timing remains "
    "unqualified";
constexpr const char* kStatusImEvidence =
    "HW-CP0-STATUS-IM-20260908; raw binary size 704 SHA256 "
    "da837e824be02fa5024befefc8eb0390d7c012863041482059d34260c5654b3a; "
    "docs/CP0_STATUS_IM_RESULTS.md and docs/hardware-results/HW-CP0-STATUS-IM-20260908.json; "
    "HW-CP0-STATUS-IM2-TRANSITION-20260908; raw binary size 264 SHA256 "
    "faeadd3b9e69709a047d062f6d2fc51675a8338bf7613af5bd4cc80f61cb24ad; "
    "docs/hardware-results/HW-CP0-STATUS-IM2-TRANSITION-20260908.md; "
    "actual 6.61 InterruptMan-owned source path, with PSP-1000 6.60ME hardware Status IM rows under MTIC0: entry Status "
    "0x00088600, Cause 0x90000020, IRQ latch 1; disabled-latch rows observed prep "
    "0x00080000, init 0x00080400 and enable 0x00088400 with immediate and 4NOP "
    "MFC0 readback; final Status/Cause/IRQ restored; qualifies only Main kernel IM-byte "
    "data transitions (old & 0xffff00ff) | 0x400 and old | 0x8000 with no live LL, "
    "no pending exception/IP and an explicit disabled IRQ latch; no IRQ delivery, "
    "general Status hazard, Count/Compare, user or ME claim";

constexpr const char* kKirkAsyncProfile = "psp-1000-hw-kirk-async-irq-20260912";
constexpr const char* kKirkAsyncEvidence = "HW-KIRK-ASYNC-IRQ-001; record docs/hardware-results/HW-KIRK-ASYNC-IRQ-20260912.md; raw SHA256 6e2b898322595e9b8f6e837f2fc0c6bcf96c266b52d32011904f0a951298a4ec; probe PRX SHA256 abc49d99aa2f80a016e6349a538e957b518dac33af4f7504f1a59215189d891c; PSP-1000 6.60 ME Main kernel, interrupt latch suspended, KIRK bus clock enabled through 0xBC100050 |= 0x80, 12 rows, zero anomalies, unambiguous completion timing, all 17 hypotheses true, clean unload with identical preflight/postflight meminfo and modlist. Measured: writing 1 to 0xBDE0000C clears 0xBDE0001C to 0 until completion, which publishes status 0x01 (PHASE1_FINISH) and result 0; INTC bank-0 raw and masked pending bit 24 with Cause.IP2 (Cause 0x90000420) assert at completion exactly when (status & 0xBDE00020 arm pattern) != 0 (arm 0x33 asserts, arm 0x01 asserts, arm 0x00 does not, and the polled shape that never writes 0x20 does not); 0xBDE00028 is a bitwise clear (status &= ~written) with the line following the same predicate - writing 0x10 while the status is 0x01 left status 0x01 and the pending bit set, then writing 0x01 cleared both, and writing the superset 0x33 cleared both; 0xBDE00024 after the acknowledgement was inert for 0x33, 0 and 1. This disproves the exact-match acknowledgement reading and resolves BOOT-GAP-ENUMERATION-20260912.md Q1, Q7 and Q8: the polled InitSys self-test raises no interrupt, so the earlier polled KIRK jobs did not silently diverge. Register names are refs/uofw/src/kd/memlmd/memlmd_02.c:16-26, the 01g control flow is memlmd.c:2206-2333 (async) and memlmd.c:2082-2204 (polling, which acknowledges on every exit path), status bits are refs/uofw/include/common/hardware.h:88-90 and the interrupt source is memlmd_02.c:34 KIRK_INTERRUPT 0x18. Limits: the capture used SHA-1 command 0x0B with a 64-byte input and verified digest; applying the same semantics to command 8 is an explicit same-interface generalization, inferred from memlmd driving every command through one register sequence (memlmd.c:2206-2333 takes the command only as an argument), not measured per command. Phase-2 computation, the 0x1C error bits 0x20/0x22 and the 0x08 readback remain unmodelled. The same session measured that the whole KIRK block is clock-gated by 0xBC100050 bit 7 (with the clock off, writes are inert and reads return latched values; the register read 0x0000DE1D at idle and 0x0000DE9D with the KIRK bit set, restored exactly), but this model still treats the block as ungated because the reboot-era clock state is unmeasured - HW-KIRK-BUSCLOCK-001";
constexpr const char* kKirkCmd17NullDestinationProfile =
    "psp-1000-hw-kirk-cmd17-null-destination-20260922";
constexpr const char* kKirkCmd17NullDestinationEvidence =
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
    "destination DMA behavior is claimed";
constexpr const char* kMticStatusIeProfile = "psp-1000-hw-mtic-status-ie-20260912";
constexpr const char* kMticStatusIeEvidence = "HW-MTIC-STATUS-IE-001; record docs/hardware-results/HW-MTIC-STATUS-IE-20260912.md; raw SHA256 219f696a7be4fecfaeec832cc3881f57d5d17911472e2a745e1ef9b1728156dc; probe PRX SHA256 8a121b12ab160c97b042dd7d8a44783e7692ee0d989cfbf151c57e1116763db9; PSP-1000 6.60 ME Main kernel at a PSPLink idle prompt, Config 0x480, entry Status 0x00088601, Cause 0x90000020, latch 1, 12 rows (three operation classes x two sample orders x two repetitions), zero anomalies, all gating hypotheses true, clean unload with identical preflight/postflight modlist and meminfo. Measured: mtic $zero moved Status to 0x00088600 and mtic 1 back to 0x00088601, with mfic 0/1 agreeing; with the latch never written by mtic, mtc0 Status 0x00088600 made mfic read 0 and mtc0 Status 0x00088601 made it read 1; under a suspended latch, mtc0 Status setting bit 0 made mfic read 1 and clearing it made mfic read 0; every value was identical in the read immediately after the operation word and eight NOPs later, in both Status-first and MFIC-first read orders, in both reads of each sample and in both repetitions (108/108 Status.IE == MFIC pairs). This disproves the separate interrupt-control latch model: MFIC/MTIC rd=0 is CP0 Status bit 0. Model: mtic rt,$0 writes Status bit 0 with rt & 1, mfic reads Status bit 0, an admitted MTC0 Status keeps the latch mirror equal to bit 0, and no readback hazard applies to these three paths. Limits: mtic inputs 0/1 and Status writes differing from the read value in bit 0 only; EXL = ERL = 0 and Cause.IP = 0 throughout; delivery, dispatcher, EBase entry, eret, pending-IP interaction with an mtc0 enable, user mode, the Media Engine and reset state remain unmeasured; PSP-1000 6.60 vs guest 6.61 boundary open";
constexpr const char* kCache1bMemlmdBuffersProfile =
    "memlmd-01g-bfc-buffers-checked-miss-v1";
constexpr const char* kCache8EnabledLatchProfile =
    "psp-1000-src-cache8-enabled-latch-20261029";
constexpr const char* kCache8EnabledLatchEvidence =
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
    "unqualified. No new hardware capture is claimed";
constexpr const char* kCache1bMemlmdScratchTailProfile =
    "memlmd-01g-bfc-buffers-and-scratch-tail-checked-miss-v2";
constexpr const char* kCache1bMemlmdScratchTailEvidence =
    "Source/geometry inference, not a new hardware measurement: uOFW "
    "memlmd_02.c:164,711 declares A00 scratch through offset 0xb63; "
    "sysmem/start.S:690-700 rounds CACHE1B range operations to containing "
    "lines. The reached operand 0xbfc00b40 names the partial final line. "
    "HW-CACHE1B-BFC-001 measured only 0xbfc00a00; its checked-miss result "
    "is generalized to the scratch tail, requiring no matching resident "
    "tag and all existing Main/kernel/Config/tag/LL/latch guards. Only "
    "operands within the declared scratch are admitted. No line suffix "
    "translation, mapping expansion, backing access or byte-knownness change; "
    "resident BFC behavior and guest 6.61 hardware correspondence remain open";
constexpr const char* kCache1bMemlmdBuffersEvidence =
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
    "seed-change claim is made";
constexpr const char* kInterruptDispatchProfile = "interruptman-01g-interrupt-dispatch-v1";
constexpr const char* kInterruptDispatchSoftwareCauseProfile =
    "interruptman-01g-software-cause-rmw-v2";
constexpr const char* kInterruptDispatchSoftwareCauseEvidence =
    "Source-backed extension of interruptman-01g-interrupt-dispatch-v1. "
    "Owned original 6.61 ThreadMan SHA256 "
    "0efde0b4fb4ba52e3efc997c5d4d60922e324abe412148620e7b06917d447ddd "
    "at ELF VA 0x10d0/0x10d4/0x10d8 executes MFC0 Cause, ORI 0x200, "
    "MTC0 Cause; the maintained reference reaches this at 0x8802f8d0 with "
    "Status 0x8600 and a valid suspended latch. uOFW interruptman/start.S:154-162 "
    "acknowledges a selected software IP by Cause read-modify-write. Admit only "
    "software-IP0/IP1 RMW, preserving every other raw Cause field and the "
    "independent timer/device pending domains; require Main kernel Config "
    "0x480, suspended matching Status.IE latch, known effective Cause and no "
    "delay, exception, LL or Status hazard. Original v1 remains unchanged. "
    "No new hardware result: generic Cause write masks, active-latch writes, "
    "retirement/resampling timing, reset, ME/user and HW-IRQ-001 remain open.";
constexpr const char* kInterruptDispatchEvidence = "Group B (beads-tud.23.3), source-backed 01g ExceptionMan/InterruptMan interrupt dispatch model; no hardware capture of delivery exists. INTC bank layout established twice independently: refs/uofw/src/kd/interruptman/start.S:106,120-122 (dispatcher reads masked pending at +0x00/+0x10/+0x20), :1278-1290 (raw pending at +0x04/+0x14/+0x24), :1293-1305 (enable at +0x08/+0x18/+0x28) and the recorded external reference INTC handler (+0x00/10/20 = triggered AND enabled, +0x04/14/24 = triggered, +0x08/18/28 = enabled; docs/reference-results/BOOT-GAP-ENUMERATION-20260912.md section 3.2); the CPU interrupt request line is any bank with (pending & enable) != 0 (same reference handler), mirrored into CP0 Cause.IP2 at every scheduler boundary; the pending content is produced by this runtime's own device models (KIRK IRQ 24 under HW-KIRK-ASYNC-IRQ-001), so no reset or foreign-device pending value is claimed and unknown latches fail closed. Entry: CP0 exception entry at EBase with ExcCode 0 (interrupt) into refs/uofw/src/kd/exceptionman/excep.S:40-58, which stores v0/v1/Cause/Status/EPC into COP0 control 4/5/3/2/0 and dispatches through ExcepManCB; refs/uofw/src/kd/interruptman/start.S:34-120 (intrExcepHandler) reads control 13/14/4/5/2/3/0/23, issues CACHE 0x18 on the kernel interrupt stack, writes Status := old | 0x20000000 then Status := old & 0x0FFFFFE0 (start.S:70-80), stores the context frame in control 8 (:81), reads the INTC enable and masked pending banks and calls the registered handler with the latch re-enabled (:299-306); return at start.S:719-780 restores INTC enables, control 3/0/23/2/4/5 and Status := old | 0x20000000, and intrExcepHandler2 (:706-725) restores EPC and Status from control 0/2 before eret. Admitted under this profile: control 0/2/3/4/5/23 as plain firmware-owned storage valid after a guest write or explicit seed, control 8 as the interrupt context frame pointer, CFC0 control 14, the Status forms above and the context-restore family Status := merge(control2, old) optionally | 0x20000000 and | EXL, where merge keeps the exception-entry word saved in control 2 except that the IM byte and bit 19 may come from the current Status (start.S:400-409 and :455-456 in InterruptManagerForKernel_551097F2, :751-754 at the dispatcher return), all without a readback hazard (bit 0 and the IM byte are measured immediately readable by HW-MTIC-STATUS-IE-001 and HW-CP0-STATUS-IM-20260908; the remaining fields are a stated same-path inference), INTC masked pending reads for banks 0-2 and raw pending for bank 0 while interrupts are undeliverable (latch disabled or EXL/ERL), and register jump targets with bits 1:0 set fetching from the word-aligned address (InterruptMan stores each handler as func | flags, interruptman.c:220-224, and JALRs it unmasked at start.S:299-306; the recorded external reference emulator masks the same bits; the PC value the low bits would leave in EPC or a link register is unmeasured, HW-CPU-JR-LOWBITS-001). Requires the INTC init, ExceptionMan, InterruptMan and MTIC/Status.IE profiles. Limits: ExcCode 0 only; nested interrupts, the syscall path, software and timer IP bits, INTC pending acknowledgement writes at +0x00, banks 1/2 raw pending, reset values of every control register, priority and edge/level semantics remain unqualified";
constexpr const char* kIntcInitProfile = "interruptman-01g-intc-init-v1";
constexpr const char* kIntcInitEvidence = "source-compatible InterruptMan enable-bank disable initialization; actual 6.61 PRX SHA256 0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f; docs/INTC_INIT_RESULTS.md; guest writes BC300008=2000000f, BC300018=0, BC300028=0 establish per-bank validity and functional disabled enables; initial state unknown; Main kernel, no LL, valid disabled IRQ latch, no pending exception or EXL/ERL at access; no reset, reserved-bit readback, other values, pending/acknowledgement or interrupt delivery claim";
constexpr const char* kSystemTimeInitProfile = "interruptman-01g-systemtime-init-v1";
constexpr const char* kSystemTimeReadProfile =
    "psp-1000-main-systemtime-functional-v1";
constexpr const char* kSystemTimeReadEvidence =
    "Explicit exploratory SystemTime epoch and nominal 222-cycle microsecond "
    "inputs on the Main scheduler retired timeline, including idle/event "
    "advancement; separate from active-only CP0 Count. Original ThreadMan "
    "observes the low counter and wrap carry. Retained read/rate captures "
    "support live progression, not cold-reset epoch or exact cycle timing. "
    "The source-backed startup-zero interpretation records the write "
    "without rebasing this declared clock. HW-SYSTEMTIME-EPOCH-001 remains "
    "unresolved; alarm/control/deadline/interrupt behavior stays unsupported.";
constexpr const char* kSystemTimeInitEvidence = "canonical firmware and recorded external MMIO trace agree on startup writes BC60000C=1, BC600008=30, BC600010=0, BC600004=f0000000, BC600000=0; a reviewed PSP-1000 read-only capture establishes a live non-decreasing BC600000 read (docs/hardware-results/HW-SYSTEMTIME-READ-20260908.md), but records no reset epoch, scheduler-cycle rate, alarm, interrupt, acknowledgement, or delivery behavior; the startup profile therefore records literal guest writes only";
constexpr const char* kSystimer0InitProfileV2 = "systimer0-01g-timer0-init-prefix-v2";
constexpr const char* kSystimer0InitProfileV3 = "systimer0-01g-timer0-init-prefix-read-v3";
constexpr const char* kSystimer0InitEvidence = "the canonical 01g/6.61 replay reaches SW s3,0(t1) at PC 0x8804e634 with s3=0x80000000 and t1=0xbc500000, then SW s2,8(t1) at PC 0x8804e640 and SW s2,12(t1) at PC 0x8804e648 with s2=0xffffffff. uOFW names BC500000 HW_TIMER_0 and its initialization writes TIMER_MODE_UNKNOWN | 0 followed by prsclNumerator=-1 and prsclDenominator=-1. Reviewed PSP-1000 probe psprecomp-systimer0-poststore-read-v1 records those exact three stores, a zero data readback, and verified restoration of the original +0/+8/+c words with unchanged Status/Cause/latch (raw SHA256 d0c10ae8a1706e0c9406996c9dc0c98875b08ec8d80c1844b494f12ef95ccc46c; docs/hardware-results/HW-SYSTIMER0-POSTSTORE-READ-20260908.md). V3 admits that one zero read only after the exact qualified Main-kernel prefix. Counter, rate, prescale semantics, source, acknowledgement, and interrupt delivery remain unsupported";
constexpr const char* kSystimer1InitProfileV1 = "systimer1-01g-timer1-init-prefix-read-v1";
constexpr const char* kSystimer1InitEvidence = "the canonical 01g/6.61 replay reaches the next timer instance at BC500010 after timer0, using the same source-backed timer register layout: data word 0x80000000, then prescale numerator and denominator 0xffffffff. Reviewed PSP-1000 probe psprecomp-systimer1-poststore-read-v1 records that exact timer1 sequence, a zero data readback, and verified restoration of the original +0/+8/+c words with unchanged Status/Cause/latch (raw SHA256 1ea6b52ba4967dac1069d5450142730ad26523f5337b7b35ae0e51a658d4fda6; docs/hardware-results/HW-SYSTIMER1-POSTSTORE-READ-20260908.md). V1 admits that one zero read only after the exact qualified Main-kernel prefix. Counter, rate, prescale semantics, source, acknowledgement, and interrupt delivery remain unsupported";
constexpr const char* kSystimer2InitProfileV1 = "systimer2-01g-timer2-init-prefix-read-v1";
constexpr const char* kSystimer3InitProfileV1 = "systimer3-01g-timer3-init-prefix-read-v1";
constexpr const char* kSystimer2InitEvidence = "the canonical 01g/6.61 replay reaches SYSTIMER2 at BC500020 after timer0/1, using the source-backed shared timer layout: data word 0x80000000, then prescale numerator and denominator 0xffffffff. Reviewed PSP-1000 probe psprecomp-systimer2-poststore-read-v1 records that exact timer2 sequence, a zero data readback, and verified restoration of the original +0/+8/+c words with unchanged Status/Cause/latch (raw SHA256 ada942612df1f665176a2ee6a0684a0fdfd232c1fe94718b66ea8ecfa229c0e2; docs/hardware-results/HW-SYSTIMER2-POSTSTORE-READ-20260908.md). V1 admits one data read only after the exact qualified Main-kernel prefix. Counter, rate, prescale semantics, source, acknowledgement, and interrupt delivery remain unsupported";
constexpr const char* kSystimer3InitEvidence = "the canonical 01g/6.61 replay reaches SYSTIMER3 at BC500030 after timer0/1/2, using the source-backed shared timer layout: data word 0x80000000, then prescale numerator and denominator 0xffffffff. Reviewed PSP-1000 probe psprecomp-systimer3-poststore-read-v1 records that exact timer3 sequence, a zero data readback, and verified restoration of the original +0/+8/+c words with unchanged Status/Cause/latch (raw SHA256 87f435b7ef4f809f1f605f83dc66bb61534931f3f37287e96d29294645b0ea21; docs/hardware-results/HW-SYSTIMER3-POSTSTORE-READ-20260908.md). The capture has no version/module/memory lifecycle baseline. V1 admits one data read only after the exact qualified Main-kernel prefix. Counter, rate, prescale semantics, source, acknowledgement, and interrupt delivery remain unsupported";

std::string json_string(const std::string& value) {
  std::ostringstream out;
  out << '"';
  for (const unsigned char ch : value) {
    if (ch == '"' || ch == '\\') out << '\\' << ch;
    else if (ch < 32U) out << "\\u" << std::hex << std::setw(4)
                           << std::setfill('0') << static_cast<unsigned int>(ch);
    else out << ch;
  }
  out << '"';
  return out.str();
}

std::string plain_hex32(const std::uint32_t value) {
  std::ostringstream out;
  out << "0x" << std::hex << std::setw(8) << std::setfill('0') << value;
  return out.str();
}

std::string hex32(const std::uint32_t value) {
  return json_string(plain_hex32(value));
}

std::uint64_t number(const std::string& value, const std::uint64_t maximum) {
  std::uint64_t result{};
  const bool hex = value.rfind("0x", 0U) == 0U;
  const auto* first = value.data() + (hex ? 2U : 0U);
  const auto* end = value.data() + value.size();
  const auto parsed = std::from_chars(first, end, result, hex ? 16 : 10);
  if (parsed.ec != std::errc{} || parsed.ptr != end || result > maximum) {
    throw std::runtime_error("invalid bounded unsigned number: " + value);
  }
  return result;
}

std::uint32_t word(const std::string& value) {
  return static_cast<std::uint32_t>(number(value, UINT32_MAX));
}

void require_digest(const std::string& value) {
  if (value.size() != 64U || value.find_first_not_of("0123456789abcdef") !=
                                 std::string::npos) {
    throw std::runtime_error("expected lowercase SHA-256 digest");
  }
}

crypto::AesBlock hex_block(const std::string& value) {
  if (value.size() != 32U || value.find_first_not_of("0123456789abcdef") !=
                                 std::string::npos) {
    throw std::runtime_error("expected explicit 16-byte lowercase hex material");
  }
  crypto::AesBlock result{};
  for (std::size_t i = 0U; i < result.size(); ++i) {
    result[i] = static_cast<std::uint8_t>(number("0x" + value.substr(i * 2U, 2U), 255U));
  }
  return result;
}

std::vector<std::uint8_t> read_bytes(const fs::path& path,
                                      const std::size_t maximum) {
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  if (!input) throw std::runtime_error("cannot open input: " + path.u8string());
  const auto size = input.tellg();
  if (size <= 0 || static_cast<std::uint64_t>(size) > maximum) {
    throw std::runtime_error("input size outside allowed range: " + path.u8string());
  }
  std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
  input.seekg(0);
  input.read(reinterpret_cast<char*>(bytes.data()),
             static_cast<std::streamsize>(bytes.size()));
  if (!input || input.peek() != std::char_traits<char>::eof()) {
    throw std::runtime_error("input changed size or could not be read");
  }
  return bytes;
}

struct Image final {
  fs::path path;
  std::string digest;
  std::uint32_t address{};
  std::uint32_t size{};
  std::string evidence;
  std::vector<std::uint8_t> bytes;
  bool reboot_prx{};
  bool personalized{};
  std::string installed_digest;
  std::string relocated_flat_digest;
  std::string relocated_identity;
  std::vector<prx::LoadedSegment> segments;
};

struct SeedWord final {
  std::uint32_t address{};
  std::uint32_t value{};
  std::string evidence;
};

struct Personalization final {
  crypto::PspWrapperPersonalizationParams parameters;
  std::string xor_image_digest;
  std::uint32_t xor0_offset{};
  std::uint32_t xor1_offset{};
  std::string evidence;
  std::string identity;
};

struct KirkRuntime final {
  std::uint64_t latency{};
  std::string timing_evidence;
  std::string initialization_evidence;
};

struct BootDataWindowInput final {
  fs::path path;
  std::uint32_t size{};
  std::string digest;
  std::string profile_identity;
  std::string evidence;
};

struct KirkStaticRuntime final {
  fs::path path;
  std::string digest;
  std::string profile_identity;
  std::string evidence;
  std::string timing_evidence;
  std::uint64_t command7_latency{};
  std::uint64_t command1_latency{};
};

struct KirkCapturedInput final {
  fs::path path;
  std::string digest;
  psprecomp::devices::KirkCommand15CapturedProfile profile;
};

struct Handoff final {
  std::string profile;
  std::string recipe;
  std::string digest;
  std::uint32_t entry{};
  std::uint32_t status{};
  std::string status_evidence;
  std::optional<std::uint32_t> config;
  std::string config_evidence;
  std::optional<std::uint32_t> cp0_register24;
  std::string cp0_register24_evidence;
  std::optional<std::uint32_t> count_seed;
  std::string count_clock_profile;
  std::string count_compare_profile;
  std::string exception_control_profile;
  std::string interrupt_control_profile;
  std::string status_im_profile;
  std::string count_seed_evidence;
  std::optional<std::uint32_t> ram_configuration;
  std::string ram_configuration_evidence;
  std::optional<bool> interrupt_control;
  std::string interrupt_evidence;
  std::optional<std::uint32_t> stop_before;
  std::string stop_evidence;
  std::array<std::uint32_t, 32> gpr{};
  std::array<bool, 32> gpr_defined{};
  std::array<std::string, 32> gpr_evidence{};
  std::vector<Image> images;
  std::vector<fs::path> declared_image_paths;
  std::vector<SeedWord> seed_words;
  std::optional<Personalization> personalization;
  std::optional<KirkRuntime> kirk_runtime;
  std::optional<std::uint64_t> kirk_sha1_latency;
  std::string kirk_sha1_timing_evidence;
  std::optional<std::uint64_t> kirk_ecdsa_latency;
  std::string kirk_ecdsa_timing_evidence;
  std::optional<BootDataWindowInput> boot_data_window;
  std::optional<mem::PostIplBootDataScratchRangeConfig> boot_data_scratch;
  std::optional<KirkStaticRuntime> kirk_static_runtime;
  std::optional<KirkCapturedInput> kirk_command15_capture;
  std::string cache14_profile;
  std::string cache18_profile;
  std::string icache_index_profile;
  std::string cache4_profile;
  std::string cache8_profile;
  std::string cache1a_profile;
  std::string cache1b_profile;
  std::string cache1b_bfc_profile;
  std::string cache1b_memlmd_buffers_profile;
  std::string kirk_async_profile;
  std::string kirk_cmd17_null_destination_profile;
  std::string mtic_status_ie_profile;
  std::string interrupt_dispatch_profile;
  std::optional<std::uint32_t> cp0_control23;
  std::string cp0_control23_evidence;
  std::string nmi_init_profile;
  std::optional<std::uint32_t> bus_clock_seed;
  std::string bus_clock_evidence;
  std::string intc_init_profile;
  std::string system_time_init_profile;
  std::string system_time_read_profile;
  std::optional<mem::BootSystemTimeClockSeed> system_time_clock;
  std::string scalar_cop1_profile;
  std::string scalar_cop1_evidence;
  std::string systimer0_init_profile;
  std::string systimer1_init_profile;
  std::string systimer2_init_profile;
  std::string systimer3_init_profile;
  std::string memory_protection_profile;
  std::string memory_protection_evidence;
  std::string memory_startup_profile;
  std::string memory_startup_evidence;
};

// A small line protocol keeps the native boot input independent of a host
// language runtime. Every field is consumed exactly once; quoted strings use
// std::quoted escaping, not JSON. The producer also writes a JSON evidence file.
void read_handoff(const fs::path& path, Handoff& result) {
  const auto bytes = read_bytes(path, 1024U * 1024U);
  if (std::find(bytes.begin(), bytes.end(), 0U) != bytes.end()) {
    throw std::runtime_error("NUL in boot manifest");
  }
  result.digest = crypto::sha256(bytes).lower_hex();
  // Collect input paths from the same manifest bytes before validating other
  // fields. An early malformed seed must not allow an error report to overwrite
  // an image declared later in the document, including a hard-link alias.
  std::istringstream declarations(std::string(bytes.begin(), bytes.end()));
  std::string declaration;
  while (std::getline(declarations, declaration)) {
    std::istringstream fields(declaration);
    std::string key, address, size, digest, name;
    fields >> key;
    if (key == "kirk_cmd15_capture") {
      std::string latency, destination;
      fields >> latency >> address >> destination >> digest >> std::quoted(name);
    } else if (key == "kirk_static_runtime") {
      std::string latency7, latency1;
      fields >> latency7 >> latency1 >> size >> digest >> std::quoted(name);
    } else if (key == "boot_data_window") {
      fields >> size >> digest >> std::quoted(name);
    } else {
      if (key != "image" && key != "prx" && key != "personalized_image") continue;
      fields >> address >> size >> digest >> std::quoted(name);
    }
    if (name.empty()) continue;
    auto image_path = fs::u8path(name);
    if (image_path.is_relative()) image_path = path.parent_path() / image_path;
    result.declared_image_paths.push_back(std::move(image_path));
  }
  result.gpr_defined[0] = true;
  result.gpr_evidence[0] = "architectural zero register";
  std::istringstream input(std::string(bytes.begin(), bytes.end()));
  std::string line;
  if (!std::getline(input, line) || line != "psprecomp.boot-handoff.v1") {
    throw std::runtime_error("unsupported boot manifest schema");
  }
  bool have_entry = false;
  bool have_status = false;
  while (std::getline(input, line)) {
    if (line.empty()) throw std::runtime_error("empty boot manifest record");
    std::istringstream fields(line);
    std::string key;
    fields >> key;
    if (key == "profile" && result.profile.empty()) {
      fields >> result.profile;
      require_digest(result.profile);
    } else if (key == "recipe" && result.recipe.empty()) {
      fields >> std::quoted(result.recipe);
      if (result.recipe.empty()) throw std::runtime_error("missing recipe");
    } else if (key == "entry" && !have_entry) {
      std::string value;
      fields >> value;
      result.entry = word(value);
      have_entry = true;
    } else if (key == "status" && !have_status) {
      std::string value;
      fields >> value >> std::quoted(result.status_evidence);
      result.status = word(value);
      have_status = true;
      if (result.status_evidence.empty()) throw std::runtime_error("missing Status evidence");
    } else if (key == "ram_configuration" && !result.ram_configuration.has_value()) {
      std::string value;
      fields >> value >> std::quoted(result.ram_configuration_evidence);
      result.ram_configuration = word(value);
      if ((*result.ram_configuration & 3U) != 1U || result.ram_configuration_evidence.empty()) {
        throw std::runtime_error("RAM configuration requires explicit 01g mode 1 and evidence");
      }
    } else if (key == "config" && !result.config.has_value()) {
      std::string value;
      fields >> value >> std::quoted(result.config_evidence);
      result.config = word(value);
      if (result.config_evidence.empty()) throw std::runtime_error("missing Config seed evidence");
    } else if (key == "cp0_register24" && !result.cp0_register24.has_value()) {
      std::string value;
      fields >> value >> std::quoted(result.cp0_register24_evidence);
      result.cp0_register24 = word(value);
      if (result.cp0_register24_evidence.empty()) {
        throw std::runtime_error("missing CP0 register 24 seed evidence");
      }
    } else if (key == "exception_control" && result.exception_control_profile.empty()) {
      fields >> std::quoted(result.exception_control_profile);
      if (result.exception_control_profile != kExceptionControlProfile) {
        throw std::runtime_error("unsupported ExceptionMan COP0 control profile");
      }
    } else if (key == "interrupt_control_profile" && result.interrupt_control_profile.empty()) {
      fields >> std::quoted(result.interrupt_control_profile);
      if (result.interrupt_control_profile != kInterruptControlProfile) {
        throw std::runtime_error("unsupported InterruptMan COP0 interrupt-control profile");
      }
    } else if (key == "status_im_profile" && result.status_im_profile.empty()) {
      fields >> std::quoted(result.status_im_profile);
      if (result.status_im_profile != kStatusImProfile) {
        throw std::runtime_error("unsupported InterruptMan CP0 Status IM profile");
      }
    } else if (key == "count_clock" && !result.count_seed.has_value()) {
      std::string value;
      fields >> std::quoted(result.count_clock_profile) >> value
             >> std::quoted(result.count_seed_evidence);
      result.count_seed = word(value);
      if (result.count_clock_profile !=
              "psp-1000-main-active-count-functional-v1" ||
          result.count_seed_evidence.find_first_not_of(" \t\r\n") ==
              std::string::npos) {
        throw std::runtime_error("unsupported Count clock profile or missing seed evidence");
      }
    } else if (key == "count_compare_profile" &&
               result.count_compare_profile.empty()) {
      fields >> std::quoted(result.count_compare_profile);
      if (result.count_compare_profile != kCountCompareProfile) {
        throw std::runtime_error("unsupported CP0 Count/Compare profile");
      }
    } else if (key == "cache14_profile" && result.cache14_profile.empty()) {
      fields >> std::quoted(result.cache14_profile);
      if (result.cache14_profile != "psp-1000-hw-cache14-20260906") {
        throw std::runtime_error("unsupported CACHE14 hardware profile");
      }
    } else if (key == "cache18_profile" && result.cache18_profile.empty()) {
      fields >> std::quoted(result.cache18_profile);
      if (result.cache18_profile != "psp-1000-hw-cache18-20260906" &&
          result.cache18_profile != "main-cache18-cached-alias-v2") {
        throw std::runtime_error("unsupported CACHE18 hardware profile");
      }
    } else if (key == "icache_index_profile" && result.icache_index_profile.empty()) {
      fields >> std::quoted(result.icache_index_profile);
      if (result.icache_index_profile != "psp-1000-hw-icache-index-20260906") {
        throw std::runtime_error("unsupported I-cache index hardware profile");
      }
    } else if (key == "cache4_profile" && result.cache4_profile.empty()) {
      fields >> std::quoted(result.cache4_profile);
      if (result.cache4_profile != "psp-1000-hw-cache4-20260907") {
        throw std::runtime_error("unsupported CACHE4 hardware profile");
      }
    } else if (key == "cache8_profile" && result.cache8_profile.empty()) {
      fields >> std::quoted(result.cache8_profile);
      if (result.cache8_profile != "psp-1000-hw-cache8-20260907" &&
          result.cache8_profile != "psp-1000-hw-cache8-unaligned-20260907" &&
          result.cache8_profile != kCache8EnabledLatchProfile) {
        throw std::runtime_error("unsupported CACHE8 hardware profile");
      }
    } else if (key == "cache1a_profile" && result.cache1a_profile.empty()) {
      fields >> std::quoted(result.cache1a_profile);
      if (result.cache1a_profile != "psp-1000-hw-cache1a-20260907") {
        throw std::runtime_error("unsupported CACHE1A hardware profile");
      }
    } else if (key == "cache1b_profile" && result.cache1b_profile.empty()) {
      fields >> std::quoted(result.cache1b_profile);
      if (result.cache1b_profile != "psp-1000-hw-cache1b-20260907") {
        throw std::runtime_error("unsupported CACHE1B hardware profile");
      }
    } else if (key == "cache1b_bfc_profile" && result.cache1b_bfc_profile.empty()) {
      fields >> std::quoted(result.cache1b_bfc_profile);
      if (result.cache1b_bfc_profile != "psp-1000-hw-cache1b-bfc-miss-20260912") {
        throw std::runtime_error("unsupported CACHE1B boot-data scratch miss profile");
      }
    } else if (key == "cache1b_memlmd_buffers_profile" &&
               result.cache1b_memlmd_buffers_profile.empty()) {
      fields >> std::quoted(result.cache1b_memlmd_buffers_profile);
      if (result.cache1b_memlmd_buffers_profile != kCache1bMemlmdBuffersProfile &&
          result.cache1b_memlmd_buffers_profile != kCache1bMemlmdScratchTailProfile) {
        throw std::runtime_error(
            "unsupported memlmd CACHE1B BFC buffer checked-miss profile");
      }
    } else if (key == "kirk_async_profile" && result.kirk_async_profile.empty()) {
      fields >> std::quoted(result.kirk_async_profile);
      if (result.kirk_async_profile != kKirkAsyncProfile) {
        throw std::runtime_error("unsupported KIRK async interface profile");
      }
    } else if (key == "kirk_cmd17_null_destination_profile" &&
               result.kirk_cmd17_null_destination_profile.empty()) {
      fields >> std::quoted(result.kirk_cmd17_null_destination_profile);
      if (result.kirk_cmd17_null_destination_profile !=
          kKirkCmd17NullDestinationProfile) {
        throw std::runtime_error(
            "unsupported KIRK command17 null-destination profile");
      }
    } else if (key == "mtic_status_ie_profile" && result.mtic_status_ie_profile.empty()) {
      fields >> std::quoted(result.mtic_status_ie_profile);
      if (result.mtic_status_ie_profile != kMticStatusIeProfile) {
        throw std::runtime_error("unsupported MTIC/Status.IE latch profile");
      }
    } else if (key == "interrupt_dispatch_profile" && result.interrupt_dispatch_profile.empty()) {
      fields >> std::quoted(result.interrupt_dispatch_profile);
      if (result.interrupt_dispatch_profile != kInterruptDispatchProfile &&
          result.interrupt_dispatch_profile != kInterruptDispatchSoftwareCauseProfile) {
        throw std::runtime_error("unsupported interrupt dispatch profile");
      }
    } else if (key == "cp0_control23" && !result.cp0_control23.has_value()) {
      std::string value;
      fields >> value >> std::quoted(result.cp0_control23_evidence);
      result.cp0_control23 = word(value);
      if (result.cp0_control23_evidence.empty()) {
        throw std::runtime_error("missing COP0 control 23 seed evidence");
      }
    } else if (key == "intc_init_profile" && result.intc_init_profile.empty()) {
      fields >> std::quoted(result.intc_init_profile);
      if (result.intc_init_profile != kIntcInitProfile) {
        throw std::runtime_error("unsupported InterruptMan INTC init profile");
      }
    } else if (key == "system_time_init_profile" && result.system_time_init_profile.empty()) {
      fields >> std::quoted(result.system_time_init_profile);
      if (result.system_time_init_profile != kSystemTimeInitProfile) {
        throw std::runtime_error("unsupported SystemTime initialization profile");
      }
    } else if (key == "scalar_cop1_profile" && result.scalar_cop1_profile.empty()) {
      fields >> std::quoted(result.scalar_cop1_profile)
             >> std::quoted(result.scalar_cop1_evidence);
      if (result.scalar_cop1_profile != "main-control-transport-v1" ||
          result.scalar_cop1_evidence.find_first_not_of(" \t\r\n") == std::string::npos ||
          result.scalar_cop1_evidence.size() > 65536U) {
        throw std::runtime_error("unsupported scalar COP1 profile or evidence");
      }
    } else if (key == "system_time_clock" && !result.system_time_clock.has_value()) {
      std::string counter, epoch, rate;
      mem::BootSystemTimeClockSeed seed;
      fields >> std::quoted(result.system_time_read_profile) >> counter >> epoch
             >> rate >> std::quoted(seed.evidence);
      seed.counter = word(counter);
      seed.epoch_cycle = number(epoch, UINT64_MAX);
      seed.cycles_per_microsecond = word(rate);
      if (result.system_time_read_profile != kSystemTimeReadProfile ||
          seed.cycles_per_microsecond != 222U ||
          seed.evidence.find_first_not_of(" \t\r\n") == std::string::npos ||
          seed.evidence.size() > 65536U) {
        throw std::runtime_error("unsupported functional SystemTime profile, rate or seed evidence");
      }
      result.system_time_clock = std::move(seed);
    } else if (key == "systimer0_init_profile" && result.systimer0_init_profile.empty()) {
      fields >> std::quoted(result.systimer0_init_profile);
      if (result.systimer0_init_profile != kSystimer0InitProfileV2 &&
          result.systimer0_init_profile != kSystimer0InitProfileV3) {
        throw std::runtime_error("unsupported SYSTIMER0 initialization profile");
      }
    } else if (key == "systimer1_init_profile" && result.systimer1_init_profile.empty()) {
      fields >> std::quoted(result.systimer1_init_profile);
      if (result.systimer1_init_profile != kSystimer1InitProfileV1) {
        throw std::runtime_error("unsupported SYSTIMER1 initialization profile");
      }
    } else if (key == "systimer2_init_profile" && result.systimer2_init_profile.empty()) {
      fields >> std::quoted(result.systimer2_init_profile);
      if (result.systimer2_init_profile != kSystimer2InitProfileV1) {
        throw std::runtime_error("unsupported SYSTIMER2 initialization profile");
      }
    } else if (key == "systimer3_init_profile" && result.systimer3_init_profile.empty()) {
      fields >> std::quoted(result.systimer3_init_profile);
      if (result.systimer3_init_profile != kSystimer3InitProfileV1) throw std::runtime_error("unsupported SYSTIMER3 initialization profile");
    } else if (key == "nmi_init_profile" && result.nmi_init_profile.empty()) {
      fields >> std::quoted(result.nmi_init_profile);
      if (result.nmi_init_profile != "exceptionman-01g-nmi-init-ack-v1") {
        throw std::runtime_error("unsupported NMI initialization profile");
      }
    } else if (key == "bus_clock" && !result.bus_clock_seed.has_value()) {
      std::string value;
      fields >> value >> std::quoted(result.bus_clock_evidence);
      result.bus_clock_seed = word(value);
      if (result.bus_clock_evidence.empty()) throw std::runtime_error("missing bus-clock seed evidence");
    } else if (key == "memory_startup_profile" && result.memory_startup_profile.empty()) {
      fields >> std::quoted(result.memory_startup_profile)
             >> std::quoted(result.memory_startup_evidence);
      if (result.memory_startup_profile != "sysmem-01g-no-extended-partitions-v1" ||
          result.memory_startup_evidence.empty()) {
        throw std::runtime_error("unsupported memory startup profile or missing evidence");
      }
    } else if (key == "memory_protection_profile" && result.memory_protection_profile.empty()) {
      fields >> std::quoted(result.memory_protection_profile)
             >> std::quoted(result.memory_protection_evidence);
      if (result.memory_protection_profile != "stage3-01g-661-main-kernel-cf-v1" ||
          result.memory_protection_evidence.empty()) {
        throw std::runtime_error("unsupported or unidentified memory protection profile");
      }
    } else if (key == "interrupt_control" && !result.interrupt_control.has_value()) {
      std::string value;
      fields >> value >> std::quoted(result.interrupt_evidence);
      result.interrupt_control = number(value, 1U) != 0U;
      if (result.interrupt_evidence.empty()) throw std::runtime_error("missing interrupt seed evidence");
    } else if (key == "stop_before" && !result.stop_before.has_value()) {
      std::string value;
      fields >> value >> std::quoted(result.stop_evidence);
      result.stop_before = word(value);
      if ((*result.stop_before & 3U) != 0U || result.stop_evidence.empty()) {
        throw std::runtime_error("unaligned stop boundary or missing evidence");
      }
    } else if (key == "gpr") {
      std::string index_text, value;
      std::string evidence;
      fields >> index_text >> value >> std::quoted(evidence);
      const auto index = static_cast<std::size_t>(number(index_text, 31U));
      if (result.gpr_defined[index] || evidence.empty()) {
        throw std::runtime_error("duplicate GPR or missing evidence");
      }
      result.gpr[index] = word(value);
      result.gpr_defined[index] = true;
      result.gpr_evidence[index] = evidence;
    } else if (key == "seed32") {
      if (result.seed_words.size() >= 4096U) throw std::runtime_error("too many seed words");
      SeedWord seed;
      std::string address, value;
      fields >> address >> value >> std::quoted(seed.evidence);
      seed.address = word(address);
      seed.value = word(value);
      if ((seed.address & 3U) != 0U || seed.evidence.empty()) {
        throw std::runtime_error("unaligned seed or missing seed evidence");
      }
      result.seed_words.push_back(std::move(seed));
    } else if (key == "boot_data_window" && !result.boot_data_window.has_value()) {
      BootDataWindowInput window;
      std::string size, name;
      fields >> size >> window.digest >> std::quoted(name)
             >> std::quoted(window.profile_identity) >> std::quoted(window.evidence);
      window.size = word(size);
      require_digest(window.digest);
      if (window.size < mem::kPostIplBootDataWindowMinimumReachedExtent ||
          window.size > mem::kPostIplBootDataWindowMaximumExtent ||
          name.empty() || window.profile_identity.empty() || window.evidence.empty()) {
        throw std::runtime_error("boot data window requires bounded bytes and explicit profile/evidence");
      }
      window.path = fs::u8path(name);
      if (window.path.is_relative()) window.path = path.parent_path() / window.path;
      result.boot_data_window = std::move(window);
    } else if (key == "boot_data_scratch" && !result.boot_data_scratch.has_value()) {
      mem::PostIplBootDataScratchRangeConfig scratch;
      std::string offset, size;
      fields >> offset >> size >> std::quoted(scratch.profile_identity)
             >> std::quoted(scratch.evidence_identity);
      scratch.offset = word(offset);
      scratch.size = word(size);
      if (scratch.offset != mem::kPostIplMemlmdA00ScratchOffset ||
          scratch.size != mem::kPostIplMemlmdA00ScratchSize ||
          scratch.profile_identity != "memlmd-01g-a00-guest-written-scratch-v1" ||
          scratch.evidence_identity.empty()) {
        throw std::runtime_error("boot data scratch requires the source-bounded memlmd A00 extent and explicit evidence");
      }
      result.boot_data_scratch = std::move(scratch);
    } else if (key == "kirk_cmd15_capture" && !result.kirk_command15_capture.has_value()) {
      KirkCapturedInput capture;
      std::string latency, source, destination, name;
      fields >> latency >> source >> destination >> capture.digest >> std::quoted(name)
             >> std::quoted(capture.profile.profile_identity)
             >> std::quoted(capture.profile.evidence_identity)
             >> std::quoted(capture.profile.timing_evidence);
      capture.profile.latency_cycles = number(latency, UINT64_MAX);
      capture.profile.source = word(source);
      capture.profile.destination = word(destination);
      require_digest(capture.digest);
      if (name.empty() || capture.profile.latency_cycles == 0U ||
          capture.profile.profile_identity.empty() ||
          capture.profile.evidence_identity.empty() || capture.profile.timing_evidence.empty()) {
        throw std::runtime_error("KIRK captured command 15 requires exact input/output bytes, positive latency and explicit profile/evidence");
      }
      capture.path = fs::u8path(name);
      if (capture.path.is_relative()) capture.path = path.parent_path() / capture.path;
      result.kirk_command15_capture = std::move(capture);
    } else if (key == "kirk_static_runtime" && !result.kirk_static_runtime.has_value()) {
      KirkStaticRuntime config;
      std::string latency7, latency1, size, name;
      fields >> latency7 >> latency1 >> size >> config.digest >> std::quoted(name)
             >> std::quoted(config.profile_identity) >> std::quoted(config.evidence)
             >> std::quoted(config.timing_evidence);
      config.command7_latency = number(latency7, UINT64_MAX);
      config.command1_latency = number(latency1, UINT64_MAX);
      require_digest(config.digest);
      if (word(size) != 32U || config.command7_latency == 0U ||
          config.command1_latency == 0U || name.empty() ||
          config.profile_identity.empty() || config.evidence.empty() ||
          config.timing_evidence.empty()) {
        throw std::runtime_error("KIRK static runtime requires 32 key bytes, positive latencies and profile/evidence");
      }
      config.path = fs::u8path(name);
      if (config.path.is_relative()) config.path = path.parent_path() / config.path;
      result.kirk_static_runtime = std::move(config);
    } else if (key == "kirk_ecdsa_runtime" && !result.kirk_ecdsa_latency.has_value()) {
      std::string latency;
      fields >> latency >> std::quoted(result.kirk_ecdsa_timing_evidence);
      result.kirk_ecdsa_latency = number(latency, UINT64_MAX);
      if (*result.kirk_ecdsa_latency == 0U || result.kirk_ecdsa_timing_evidence.empty()) {
        throw std::runtime_error("KIRK ECDSA runtime requires positive latency and timing evidence");
      }
    } else if (key == "kirk_sha1_runtime" && !result.kirk_sha1_latency.has_value()) {
      std::string latency;
      fields >> latency >> std::quoted(result.kirk_sha1_timing_evidence);
      result.kirk_sha1_latency = number(latency, UINT64_MAX);
      if (*result.kirk_sha1_latency == 0U || result.kirk_sha1_timing_evidence.empty()) {
        throw std::runtime_error("KIRK SHA-1 runtime requires positive latency and explicit timing evidence");
      }
    } else if (key == "kirk_runtime" && !result.kirk_runtime.has_value()) {
      KirkRuntime config;
      std::string latency;
      fields >> latency >> std::quoted(config.timing_evidence)
             >> std::quoted(config.initialization_evidence);
      config.latency = number(latency, UINT64_MAX);
      if (config.latency == 0U || config.timing_evidence.empty() ||
          config.initialization_evidence.empty()) {
        throw std::runtime_error("KIRK runtime requires positive latency and explicit timing/initialization evidence");
      }
      result.kirk_runtime = std::move(config);
    } else if (key == "personalization" && !result.personalization.has_value()) {
      Personalization seed;
      std::string mesh1, mesh2, offset0, offset1;
      fields >> mesh1 >> mesh2 >> seed.xor_image_digest >> offset0 >> offset1
             >> std::quoted(seed.evidence);
      seed.parameters.mesh1 = hex_block(mesh1);
      seed.parameters.mesh2 = hex_block(mesh2);
      require_digest(seed.xor_image_digest);
      seed.xor0_offset = word(offset0);
      seed.xor1_offset = word(offset1);
      if (seed.evidence.empty()) throw std::runtime_error("missing personalization evidence");
      result.personalization = seed;
    } else if (key == "image" || key == "prx" || key == "personalized_image") {
      if (result.images.size() >= 256U) throw std::runtime_error("too many boot images");
      result.images.emplace_back();
      auto& image = result.images.back();
      std::string address, size, name;
      fields >> address >> size >> image.digest >> std::quoted(name)
             >> std::quoted(image.evidence);
      image.reboot_prx = key == "prx";
      image.personalized = key == "personalized_image";
      // Preserve even a partially parsed input path for output-alias rejection
      // if a later field or record is malformed.
      if (!name.empty()) {
        image.path = fs::u8path(name);
        if (image.path.is_relative()) image.path = path.parent_path() / image.path;
      }
      image.address = word(address);
      image.size = word(size);
      require_digest(image.digest);
      if (image.reboot_prx) {
        std::string dialect;
        fields >> dialect >> image.relocated_flat_digest;
        if (dialect != "reboot") throw std::runtime_error("unsupported boot PRX dialect");
        require_digest(image.relocated_flat_digest);
      }
      if (image.size == 0U || name.empty() || image.evidence.empty() ||
          result.images.size() > 256U) {
        throw std::runtime_error("invalid image record");
      }
    } else {
      throw std::runtime_error("unknown or duplicate boot record: " + key);
    }
    if (fields.fail()) throw std::runtime_error("incomplete boot record: " + key);
    fields >> std::ws;
    if (!fields.eof()) throw std::runtime_error("trailing boot record fields: " + key);
  }
  if (result.profile.empty() || result.recipe.empty() || !have_entry ||
      !have_status || result.images.empty() || (result.entry & 3U) != 0U) {
    throw std::runtime_error("incomplete boot handoff or unaligned entry");
  }
  if (!result.cache1b_bfc_profile.empty() && result.cache1b_profile.empty()) {
    throw std::runtime_error(
        "CACHE1B boot-data scratch miss profile requires the base CACHE1B hardware profile");
  }
  if (result.cache8_profile == kCache8EnabledLatchProfile &&
      result.mtic_status_ie_profile.empty()) {
    throw std::runtime_error(
        "CACHE8 enabled-latch source profile requires the measured MTIC/Status.IE profile");
  }
  if (!result.cache1b_memlmd_buffers_profile.empty() &&
      result.cache1b_profile.empty()) {
    throw std::runtime_error(
        "memlmd CACHE1B BFC buffer profile requires the base CACHE1B hardware profile");
  }
  if (!result.cache1b_memlmd_buffers_profile.empty() &&
      result.cache1b_bfc_profile.empty()) {
    throw std::runtime_error(
        "memlmd CACHE1B BFC buffer profile requires the CACHE1B boot-data scratch miss profile");
  }
  if (result.cache1b_memlmd_buffers_profile == kCache1bMemlmdScratchTailProfile &&
      !result.boot_data_scratch.has_value()) {
    throw std::runtime_error(
        "memlmd CACHE1B scratch-tail profile requires the explicit A00 scratch range");
  }
  if (!result.kirk_async_profile.empty() && result.intc_init_profile.empty()) {
    throw std::runtime_error(
        "KIRK async interface profile requires the InterruptMan INTC init profile");
  }
  if (!result.kirk_cmd17_null_destination_profile.empty()) {
    if (!result.kirk_runtime.has_value()) {
      throw std::runtime_error(
          "KIRK command17 null-destination profile requires the initialized KIRK runtime");
    }
    if (!result.personalization.has_value()) {
      throw std::runtime_error(
          "KIRK command17 null-destination profile requires the explicit wrapper personalization identity");
    }
    if (!result.kirk_ecdsa_latency.has_value() ||
        result.kirk_ecdsa_timing_evidence.empty()) {
      throw std::runtime_error(
          "KIRK command17 null-destination profile requires command17 runtime latency and evidence");
    }
    if (result.kirk_async_profile.empty()) {
      throw std::runtime_error(
          "KIRK command17 null-destination profile requires the KIRK async interface profile");
    }
  }
  if (!result.mtic_status_ie_profile.empty()) {
    // Under HW-MTIC-STATUS-IE-001 the latch is Status bit 0, so the handoff
    // may not seed the two to different values: that would be an inconsistent
    // machine state invented at the boundary rather than measured.
    if (!result.interrupt_control.has_value()) {
      throw std::runtime_error(
          "MTIC/Status.IE latch profile requires an explicit interrupt_control seed");
    }
    if (*result.interrupt_control != ((result.status & 1U) != 0U)) {
      throw std::runtime_error(
          "MTIC/Status.IE latch profile requires the interrupt_control seed to equal Status bit 0");
    }
  }
  if (!result.interrupt_dispatch_profile.empty()) {
    if (result.intc_init_profile.empty()) {
      throw std::runtime_error(
          "interrupt dispatch profile requires the InterruptMan INTC init profile");
    }
    if (result.exception_control_profile.empty()) {
      throw std::runtime_error(
          "interrupt dispatch profile requires the ExceptionMan COP0 init profile");
    }
    if (result.interrupt_control_profile.empty()) {
      throw std::runtime_error(
          "interrupt dispatch profile requires the InterruptMan COP0 init profile");
    }
    if (result.mtic_status_ie_profile.empty()) {
      throw std::runtime_error(
          "interrupt dispatch profile requires the MTIC/Status.IE latch profile for its delivery predicate");
    }
  }
  if (result.cp0_control23.has_value() && result.interrupt_dispatch_profile.empty()) {
    throw std::runtime_error(
        "COP0 control 23 seed is consumed only by the interrupt dispatch profile");
  }
}

struct Access final {
  std::string kind;
  std::uint32_t address{};
  std::uint32_t size{};
  std::uint32_t value{};
  bool accepted{};
  std::string detail;
};

// Interpreter accesses still use MachineMemory's functional caches. Observation
// records actual accesses; it never performs an extra fetch/load or drains caches.
class ObservedMemory final : public cpu::Memory {
 public:
  explicit ObservedMemory(mem::MachineMemory& memory) : memory_(memory) {}
  std::vector<Access> accesses;
  bool rejected{};
  bool preflight_local_llsc(const cpu::CpuState& state, std::uint32_t address,
                            cpu::MemoryFault& fault) override {
    return memory_.preflight_local_llsc(state, address, fault);
  }
  bool fetch_u32(const cpu::CpuState& state, std::uint32_t address,
                 std::uint32_t& value, cpu::MemoryFault& fault) override {
    const bool ok = memory_.fetch_u32(state, address, value, fault);
    record("fetch", address, 4U, value, ok, fault);
    return ok;
  }
  bool load(const cpu::CpuState& state, std::uint32_t address,
            std::uint32_t size, std::uint32_t& value,
            cpu::MemoryFault& fault) override {
    const bool ok = memory_.load(state, address, size, value, fault);
    record("load", address, size, value, ok, fault);
    return ok;
  }
  bool store(const cpu::CpuState& state, std::uint32_t address,
             std::uint32_t value, std::uint32_t size,
             cpu::MemoryFault& fault) override {
    const bool ok = memory_.store(state, address, value, size, fault);
    record("store", address, size, value, ok, fault, true);
    return ok;
  }
  bool load_u32x4(const cpu::CpuState& state, std::uint32_t address,
                  std::array<std::uint32_t, 4>& values,
                  cpu::MemoryFault& fault) override {
    const bool ok = memory_.load_u32x4(state, address, values, fault);
    record("load_quad", address, 16U, 0U, ok, fault);
    return ok;
  }
  bool store_u32x4(const cpu::CpuState& state, std::uint32_t address,
                   const std::array<std::uint32_t, 4>& values,
                   cpu::MemoryFault& fault) override {
    const bool ok = memory_.store_u32x4(state, address, values, fault);
    record("store_quad", address, 16U, 0U, ok, fault);
    return ok;
  }
  bool load_u32x4_masked(const cpu::CpuState& state, std::uint32_t address,
                         std::uint8_t mask, std::array<std::uint32_t, 4>& values,
                         cpu::MemoryFault& fault) override {
    const bool ok = memory_.load_u32x4_masked(state, address, mask, values, fault);
    record("load_quad_masked", address, 16U, mask, ok, fault);
    return ok;
  }
  bool store_u32x4_masked(const cpu::CpuState& state, std::uint32_t address,
                          std::uint8_t mask,
                          const std::array<std::uint32_t, 4>& values,
                          cpu::MemoryFault& fault) override {
    const bool ok = memory_.store_u32x4_masked(state, address, mask, values, fault);
    record("store_quad_masked", address, 16U, mask, ok, fault);
    return ok;
  }
  cpu::MemoryCapabilityStatus dispatch_barrier(cpu::MemoryBarrierReason reason)
      noexcept override {
    return memory_.dispatch_barrier(reason);
  }
  cpu::MemoryCapabilityStatus execute_cache_instruction(
      const cpu::CpuState& state, std::uint32_t selector,
      std::uint32_t address, cpu::MemoryFault& fault) override {
    const auto status = memory_.execute_cache_instruction(state, selector, address, fault);
    if (status != cpu::MemoryCapabilityStatus::Unsupported) {
      record("cache", address, 0U, selector,
             status == cpu::MemoryCapabilityStatus::Success, fault);
    }
    return status;
  }
 private:
  void record(const char* kind, std::uint32_t address, std::uint32_t size,
              std::uint32_t value, bool ok, const cpu::MemoryFault& fault,
              const bool input_value = false) {
    accesses.push_back({kind, address, size, ok || input_value ? value : 0U, ok,
                       ok ? std::string{} : fault.message});
    rejected = rejected || !ok;
  }
  mem::MachineMemory& memory_;
};

void cpu_json(std::ostream& out, const cpu::CpuState& state) {
  out << "{\"pc\":" << hex32(state.pc) << ",\"next_pc\":" << hex32(state.next_pc)
      << ",\"cycle\":" << state.retired_cycles
      << ",\"delay\":" << (state.in_delay_slot ? "true" : "false")
      << ",\"delay_owner\":" << hex32(state.delay_slot_owner_pc)
      << ",\"gpr\":[";
  for (std::size_t i = 0; i < state.gpr.size(); ++i) {
    if (i != 0U) out << ',';
    out << hex32(state.gpr[i]);
  }
  out << "],\"hi\":" << hex32(state.hi) << ",\"lo\":" << hex32(state.lo)
      << ",\"ll_valid\":" << (state.ll_valid ? "true" : "false")
      << ",\"ll_address\":" << hex32(state.ll_address)
      << ",\"cp0_status_readback_hazard\":"
      << (state.cp0_status_readback_hazard ? "true" : "false")
      << ",\"cop0\":{\"status\":" << hex32(state.cop0.status)
      << ",\"config\":" << hex32(state.cop0.config)
      << ",\"config_valid\":" << (state.cop0.config_valid ? "true" : "false")
      << ",\"cause_external\":" << hex32(state.cop0.cause);
  const auto effective_cause = cpu::cop0_effective_cause(state.cop0);
  out << ",\"cause_effective_known\":"
      << (effective_cause.has_value() ? "true" : "false")
      << ",\"cause\":";
  if (effective_cause.has_value()) {
    out << hex32(*effective_cause);
  } else {
    out << "null";
  }
  out << ",\"epc\":" << hex32(state.cop0.epc)
      << ",\"error_epc\":" << hex32(state.cop0.error_epc)
      << ",\"ebase\":" << hex32(state.cop0.exception_base)
      << ",\"badvaddr\":" << hex32(state.cop0.bad_virtual_address)
      << ",\"interrupt_context\":" << hex32(state.cop0.interrupt_context);
  if (state.cop0.register24_valid) {
    out << ",\"register24\":" << hex32(state.cop0.register24)
        << ",\"register24_valid\":true";
  }
  if (state.cop0.tag_lo_valid) {
    out << ",\"tag_lo\":" << hex32(state.cop0.tag_lo)
        << ",\"tag_lo_valid\":true";
  }
  if (state.cop0.tag_hi_valid) {
    out << ",\"tag_hi\":" << hex32(state.cop0.tag_hi)
        << ",\"tag_hi_valid\":true";
  }
  if (state.cop0.status_profile == cpu::Cop0StatusProfile::InterruptManImInit) {
    out << ",\"status_im_profile\":" << json_string(kStatusImProfile);
  }
  if (state.cop0.interrupt_latch_profile ==
      cpu::Cop0InterruptLatchProfile::StatusIeIsLatch) {
    out << ",\"interrupt_latch_profile\":" << json_string(kMticStatusIeProfile)
        << ",\"status_ie\":" << ((state.cop0.status & 1U) != 0U ? "true" : "false");
  }
  if (state.cop0.interrupt_dispatch_profile ==
          cpu::Cop0InterruptDispatchProfile::InterruptMan01g ||
      state.cop0.interrupt_dispatch_profile ==
          cpu::Cop0InterruptDispatchProfile::InterruptMan01gSoftwareCauseRmw) {
    out << ",\"interrupt_dispatch_profile\":" << json_string(
               state.cop0.interrupt_dispatch_profile ==
                       cpu::Cop0InterruptDispatchProfile::InterruptMan01g
                   ? kInterruptDispatchProfile : kInterruptDispatchSoftwareCauseProfile)
        << ",\"control0\":" << hex32(state.cop0.control0)
        << ",\"control0_valid\":" << (state.cop0.control0_valid ? "true" : "false")
        << ",\"control2\":" << hex32(state.cop0.control2)
        << ",\"control2_valid\":" << (state.cop0.control2_valid ? "true" : "false")
        << ",\"control3\":" << hex32(state.cop0.control3)
        << ",\"control3_valid\":" << (state.cop0.control3_valid ? "true" : "false")
        << ",\"control4\":" << hex32(state.cop0.control4)
        << ",\"control4_valid\":" << (state.cop0.control4_valid ? "true" : "false")
        << ",\"control5\":" << hex32(state.cop0.control5)
        << ",\"control5_valid\":" << (state.cop0.control5_valid ? "true" : "false")
        << ",\"control23\":" << hex32(state.cop0.control23)
        << ",\"control23_valid\":" << (state.cop0.control23_valid ? "true" : "false");
  }
  if (state.cop0.exception_control_profile == cpu::Cop0ExceptionControlProfile::ExceptionManInit) {
    out << ",\"exception_control_profile\":" << json_string(kExceptionControlProfile)
        << ",\"exception_base_valid\":" << (state.cop0.exception_base_valid ? "true" : "false")
        << ",\"control8\":" << hex32(state.cop0.control8)
        << ",\"control8_valid\":" << (state.cop0.control8_valid ? "true" : "false")
        << ",\"control9\":" << hex32(state.cop0.control9)
        << ",\"control9_valid\":" << (state.cop0.control9_valid ? "true" : "false")
        << ",\"control18\":" << hex32(state.cop0.control18)
        << ",\"control18_valid\":" << (state.cop0.control18_valid ? "true" : "false")
        << ",\"control25\":" << hex32(state.cop0.control25)
        << ",\"control25_valid\":" << (state.cop0.control25_valid ? "true" : "false");
  }
  if (state.cop0.interrupt_control_profile == cpu::Cop0InterruptControlProfile::InterruptManInit) {
    out << ",\"interrupt_control_profile\":" << json_string(kInterruptControlProfile)
        << ",\"control12\":" << hex32(state.cop0.control12)
        << ",\"control12_valid\":" << (state.cop0.control12_valid ? "true" : "false")
        << ",\"control14\":" << hex32(state.cop0.control14)
        << ",\"control14_valid\":" << (state.cop0.control14_valid ? "true" : "false")
        << ",\"control15\":" << hex32(state.cop0.control15)
        << ",\"control15_valid\":" << (state.cop0.control15_valid ? "true" : "false")
        << ",\"control16\":" << hex32(state.cop0.control16)
        << ",\"control16_valid\":" << (state.cop0.control16_valid ? "true" : "false");
  }
  if (state.cop0.count_compare_profile ==
      cpu::Cop0CountCompareProfile::InterruptManInit) {
    out << ",\"count_compare_profile\":" << json_string(kCountCompareProfile)
        << ",\"count_epoch_valid\":"
        << (state.cop0.count_epoch_valid ? "true" : "false")
        << ",\"count_epoch\":" << hex32(state.cop0.count_epoch_value)
        << ",\"count_epoch_active_cycle\":"
        << state.cop0.count_epoch_active_cycle
        << ",\"count_epoch_phase_numerator\":"
        << state.cop0.count_epoch_phase_numerator
        << ",\"compare_valid\":"
        << (state.cop0.compare_valid ? "true" : "false")
        << ",\"compare\":" << hex32(state.cop0.compare)
        << ",\"timer_pending_valid\":"
        << (state.cop0.timer_pending_valid ? "true" : "false")
        << ",\"timer_pending\":"
        << (state.cop0.timer_pending ? "true" : "false")
        << ",\"timer_deadline_valid\":"
        << (state.cop0.timer_deadline_valid ? "true" : "false")
        << ",\"timer_deadline_active_cycle\":"
        << state.cop0.timer_deadline_active_cycle;
  }
  out << "},\"pending_exception\":" << (state.pending_exception ? "true" : "false")
      << ",\"interrupt_control_valid\":" << (state.interrupt_control_valid ? "true" : "false")
      << ",\"interrupt_control_enabled\":" << (state.interrupt_control_enabled ? "true" : "false")
      << ",\"runnable\":" << (state.runnable ? "true" : "false")
      << ",\"next_event_deadline\":" << state.next_event_deadline
      << ",\"sccode\":" << hex32(state.cop0.sccode)
      << ",\"fcr31\":" << hex32(state.cop1.fcr31) << ",\"fpr\":[";
  for (std::size_t i = 0; i < state.cop1.fpr.size(); ++i) {
    if (i != 0U) out << ',';
    out << hex32(state.cop1.fpr[i]);
  }
  out << "],\"vfpu\":{\"vpr\":[";
  for (std::size_t i = 0; i < state.vfpu.vpr.size(); ++i) {
    if (i != 0U) out << ',';
    out << hex32(state.vfpu.vpr[i]);
  }
  out << "],\"valid\":[";
  for (std::size_t i = 0; i < state.vfpu.valid.size(); ++i) {
    if (i != 0U) out << ',';
    out << (state.vfpu.valid[i] ? "true" : "false");
  }
  out << "],\"prefixes\":[";
  bool first_prefix = true;
  for (const auto& prefix : {state.vfpu.source_prefix, state.vfpu.target_prefix,
                            state.vfpu.destination_prefix}) {
    if (!first_prefix) out << ',';
    first_prefix = false;
    out << "{\"raw\":" << hex32(prefix.raw)
        << ",\"valid\":" << (prefix.valid ? "true" : "false")
        << ",\"pending\":" << (prefix.pending ? "true" : "false") << '}';
  }
  out << "]}";
  if (state.count_active_cycles_valid) {
    out << ",\"count_active_cycles_valid\":true,\"count_active_cycles\":"
        << state.count_active_cycles;
  }
  out << ",\"provenance\":{\"module\":" << json_string(state.provenance.module)
      << ",\"segment\":" << json_string(state.provenance.segment)
      << ",\"edge\":" << json_string(state.provenance.edge)
      << ",\"image_sha256\":" << json_string(state.provenance.post_relocation_digest)
      << ",\"last_executable_writer\":" << json_string(state.provenance.last_executable_writer)
      << ",\"visibility_epoch\":" << state.provenance.instruction_visibility_epoch << '}'
      << ",\"fault\":{\"kind\":" << static_cast<unsigned int>(state.fault.kind)
      << ",\"pc\":" << hex32(state.fault.pc)
      << ",\"word\":" << hex32(state.fault.raw_word)
      << ",\"address\":" << hex32(state.fault.address)
      << ",\"message\":" << json_string(state.fault.message) << "}}";
}

struct Trace final {
  std::uint64_t sequence{};
  cpu::CpuState before{cpu::CoreId::Main};
  std::vector<Access> accesses;
};

// Composite scheduler hooks for the boot run. Device event hooks forward to
// the KIRK device exactly as before; under the interrupt dispatch profile the
// INTC request line is additionally mirrored into Cause.IP2 at every service
// boundary and interrupt admission barriers on the Main core are accepted.
// With the profile off this behaves byte for byte like passing the KIRK
// device itself.
class BootDispatchHooks final : public cpu::SchedulerHooks {
 public:
  BootDispatchHooks(cpu::SchedulerHooks* const device,
                    mem::BootInterruptController* const interrupt_controller,
                    const bool mirror_request_line) noexcept
      : device_(device),
        interrupt_controller_(interrupt_controller),
        mirror_request_line_(mirror_request_line) {}

  [[nodiscard]] bool before_barrier(const cpu::BarrierReason reason,
                                    const cpu::CoreId from, const cpu::CoreId to,
                                    const std::uint64_t cycle) noexcept override {
    if (reason == cpu::BarrierReason::InterruptAdmission) {
      return mirror_request_line_ && from == cpu::CoreId::Main &&
             to == cpu::CoreId::Main;
    }
    return device_ != nullptr && device_->before_barrier(reason, from, to, cycle);
  }

  [[nodiscard]] bool before_event_delivery(
      const cpu::ScheduledEvent& event) noexcept override {
    return device_ != nullptr && device_->before_event_delivery(event);
  }

  void deliver_event(const cpu::ScheduledEvent& event, cpu::CpuState& main,
                     cpu::CpuState& media_engine) noexcept override {
    if (device_ != nullptr) device_->deliver_event(event, main, media_engine);
  }

  void observe_boundary(cpu::CpuState& main, cpu::CpuState&) noexcept override {
    if (!mirror_request_line_ || interrupt_controller_ == nullptr) return;
    constexpr std::uint32_t kCauseIp2 = 1U << 10U;
    if (interrupt_controller_->any_masked_pending()) {
      main.cop0.cause |= kCauseIp2;
    } else {
      main.cop0.cause &= ~kCauseIp2;
    }
  }

 private:
  cpu::SchedulerHooks* device_{};
  mem::BootInterruptController* interrupt_controller_{};
  bool mirror_request_line_{};
};

void write_text(const fs::path& path, const std::string& text) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) throw std::runtime_error("cannot create report: " + path.u8string());
  out << text;
  out.close();
  if (!out) throw std::runtime_error("could not finish report: " + path.u8string());
}

int run(Handoff handoff, const fs::path& output,
        const std::size_t budget) {
  auto boot_extent = handoff.boot_data_window.has_value() ? handoff.boot_data_window->size : 0U;
  if (handoff.boot_data_scratch.has_value()) {
    boot_extent = std::max(boot_extent, handoff.boot_data_scratch->offset + handoff.boot_data_scratch->size);
  }
  const auto profile = psprecomp::machine::MachineProfile::locked_01g_661(boot_extent);
  if (handoff.profile != profile.identity().machine_profile_digest.lower_hex()) {
    throw std::runtime_error("boot manifest does not match runtime machine profile");
  }
  if (handoff.kirk_runtime.has_value() && !handoff.personalization.has_value()) {
    throw std::runtime_error("KIRK runtime requires the explicit wrapper personalization identity");
  }
  if (handoff.kirk_sha1_latency.has_value() && !handoff.kirk_runtime.has_value()) {
    throw std::runtime_error("KIRK SHA-1 runtime requires an initialized KIRK runtime profile");
  }
  if (handoff.kirk_ecdsa_latency.has_value() && !handoff.kirk_runtime.has_value()) {
    throw std::runtime_error("KIRK ECDSA runtime requires the initialized KIRK runtime");
  }
  if (handoff.kirk_static_runtime.has_value() && !handoff.kirk_runtime.has_value()) {
    throw std::runtime_error("KIRK static runtime requires the initialized KIRK runtime");
  }
  if (handoff.kirk_command15_capture.has_value() && !handoff.kirk_runtime.has_value()) {
    throw std::runtime_error("KIRK captured command 15 requires the initialized KIRK runtime");
  }
  if (!handoff.kirk_async_profile.empty() && !handoff.kirk_runtime.has_value()) {
    throw std::runtime_error("KIRK async interface profile requires the initialized KIRK runtime");
  }
  if (!handoff.kirk_cmd17_null_destination_profile.empty()) {
    if (!handoff.personalization.has_value()) {
      throw std::runtime_error(
          "KIRK command17 null-destination profile requires the explicit wrapper personalization identity");
    }
    if (!handoff.kirk_ecdsa_latency.has_value() ||
        handoff.kirk_ecdsa_timing_evidence.empty()) {
      throw std::runtime_error(
          "KIRK command17 null-destination profile requires command17 runtime latency and evidence");
    }
    if (handoff.kirk_async_profile.empty()) {
      throw std::runtime_error(
          "KIRK command17 null-destination profile requires the KIRK async interface profile");
    }
  }
  cpu::CooperativeScheduler scheduler;
  if (!handoff.memory_protection_profile.empty() && !handoff.ram_configuration.has_value()) {
    throw std::runtime_error("memory protection profile requires explicit RAM configuration");
  }
  if (!handoff.memory_startup_profile.empty() && handoff.memory_protection_profile.empty()) {
    throw std::runtime_error("memory startup profile requires an explicit protection profile");
  }
  if (!handoff.status_im_profile.empty() &&
      (!handoff.interrupt_control.has_value() || *handoff.interrupt_control)) {
    throw std::runtime_error("Status IM profile requires an explicit disabled interrupt-control latch");
  }
  cpu::CpuState main(cpu::CoreId::Main, handoff.entry, cpu::EntryContext::Reset);
  cpu::CpuState me(cpu::CoreId::MediaEngine);
  me.runnable = false;
  main.cop0.status = handoff.status;
  if (!handoff.exception_control_profile.empty()) {
    main.cop0.exception_control_profile = cpu::Cop0ExceptionControlProfile::ExceptionManInit;
  }
  if (!handoff.interrupt_control_profile.empty()) {
    main.cop0.interrupt_control_profile = cpu::Cop0InterruptControlProfile::InterruptManInit;
  }
  if (!handoff.status_im_profile.empty()) {
    main.cop0.status_profile = cpu::Cop0StatusProfile::InterruptManImInit;
  }
  if (!handoff.mtic_status_ie_profile.empty()) {
    main.cop0.interrupt_latch_profile =
        cpu::Cop0InterruptLatchProfile::StatusIeIsLatch;
  }
  if (!handoff.interrupt_dispatch_profile.empty()) {
    main.cop0.interrupt_dispatch_profile =
        handoff.interrupt_dispatch_profile == kInterruptDispatchProfile
            ? cpu::Cop0InterruptDispatchProfile::InterruptMan01g
            : cpu::Cop0InterruptDispatchProfile::InterruptMan01gSoftwareCauseRmw;
  }
  if (handoff.cp0_control23.has_value()) {
    main.cop0.control23 = *handoff.cp0_control23;
    main.cop0.control23_valid = true;
  }
  if (handoff.config.has_value()) {
    main.cop0.config = *handoff.config;
    main.cop0.config_valid = true;
  }
  if (handoff.cp0_register24.has_value()) {
    main.cop0.register24 = *handoff.cp0_register24;
    main.cop0.register24_valid = true;
  }
  if (handoff.interrupt_control.has_value()) {
    main.interrupt_control_valid = true;
    main.interrupt_control_enabled = *handoff.interrupt_control;
  }
  main.gpr = handoff.gpr;
  if (main.effective_privilege() != cpu::PrivilegeMode::Kernel) {
    throw std::runtime_error("boot handoff must select a supported kernel privilege");
  }
  const psprecomp::machine::AddressMap address_map(profile);
  const auto entry_translation = address_map.translate(
      handoff.entry, psprecomp::machine::PrivilegeMode::Kernel);
  if (entry_translation.region != psprecomp::machine::PhysicalRegion::MainRam) {
    throw std::runtime_error("firmware boot entry must map to Main RAM");
  }
  std::vector<std::pair<std::uint32_t, std::uint64_t>> ranges;
  bool entry_covered = false;
  for (auto& image : handoff.images) {
    image.bytes = read_bytes(image.path, 32U * 1024U * 1024U);
    if (image.bytes.size() != image.size || crypto::sha256(image.bytes).lower_hex() != image.digest) {
      throw std::runtime_error("image identity mismatch: " + image.path.u8string());
    }
  }
  const bool has_personalized = std::any_of(handoff.images.begin(), handoff.images.end(),
      [](const Image& image) { return image.personalized; });
  if (has_personalized != handoff.personalization.has_value()) {
    throw std::runtime_error("personalized images require exactly one used personalization seed");
  }
  if (handoff.personalization.has_value()) {
    auto& seed = *handoff.personalization;
    const Image* source = nullptr;
    for (const auto& image : handoff.images) {
      if (image.digest != seed.xor_image_digest) continue;
      if (source != nullptr || image.reboot_prx || image.personalized) {
        throw std::runtime_error("ambiguous or transformed personalization constant source");
      }
      source = &image;
    }
    if (source == nullptr) throw std::runtime_error("missing personalization constant source");
    const auto copy_material = [&](std::uint32_t offset, crypto::AesBlock& destination) {
      if (static_cast<std::uint64_t>(offset) + destination.size() > source->bytes.size()) {
        throw std::runtime_error("personalization constant span outside verified image");
      }
      std::copy_n(source->bytes.begin() + offset, destination.size(), destination.begin());
    };
    copy_material(seed.xor0_offset, seed.parameters.xor0);
    copy_material(seed.xor1_offset, seed.parameters.xor1);
    crypto::Sha256 identity;
    constexpr char domain[] = "psprecomp.wrapper-personalization.v1";
    identity.update(reinterpret_cast<const std::uint8_t*>(domain), sizeof(domain));
    for (const auto* block : {&seed.parameters.mesh1, &seed.parameters.mesh2,
                              &seed.parameters.xor0, &seed.parameters.xor1}) {
      identity.update(block->data(), block->size());
    }
    seed.identity = identity.finish().lower_hex();
  }
  std::unique_ptr<mem::MmioDevice> peripherals;
  psprecomp::devices::KirkDevice* kirk = nullptr;
  mem::BootMemoryController* ram_controller = nullptr;
  mem::BootSystemControl* system_control = nullptr;
  std::unique_ptr<mem::BootSystemControl> system_control_owner;
  if (!handoff.nmi_init_profile.empty() || handoff.bus_clock_seed.has_value()) {
    if (!handoff.kirk_runtime.has_value() ||
        !handoff.ram_configuration.has_value()) {
      throw std::runtime_error("NMI initialization profile requires composed KIRK and RAM controller endpoints");
    }
    if (handoff.bus_clock_seed.has_value() && handoff.nmi_init_profile.empty()) {
      throw std::runtime_error("bus-clock profile requires NMI profile and explicit seed");
    }
    system_control_owner = handoff.bus_clock_seed.has_value()
        ? std::make_unique<mem::BootSystemControl>(
              mem::BootSystemControlProfile::ExceptionManNmiInitAckAndMemlmdBusClock01g,
              *handoff.bus_clock_seed)
        : std::make_unique<mem::BootSystemControl>(
              mem::BootSystemControlProfile::ExceptionManNmiInitAck01g);
    system_control = system_control_owner.get();
  }
  mem::BootInterruptController* interrupt_controller = nullptr;
  std::unique_ptr<mem::BootInterruptController> interrupt_controller_owner;
  if (!handoff.intc_init_profile.empty()) {
    if (!handoff.kirk_runtime.has_value() || !handoff.ram_configuration.has_value()) {
      throw std::runtime_error("INTC initialization profile requires composed KIRK and RAM controller endpoints");
    }
    interrupt_controller_owner = std::make_unique<mem::BootInterruptController>(
        mem::BootInterruptControllerProfile::InterruptManInit01g,
        !handoff.interrupt_dispatch_profile.empty());
    interrupt_controller = interrupt_controller_owner.get();
  }
  mem::BootSystemTime* system_time = nullptr;
  std::unique_ptr<mem::BootSystemTime> system_time_owner;
  if (handoff.system_time_clock.has_value() && handoff.system_time_init_profile.empty()) {
    throw std::runtime_error("functional SystemTime clock requires the explicit startup profile");
  }
  if (!handoff.system_time_init_profile.empty()) {
    if (!handoff.kirk_runtime.has_value() || !handoff.ram_configuration.has_value()) {
      throw std::runtime_error("SystemTime initialization profile requires composed KIRK and RAM controller endpoints");
    }
    system_time_owner = handoff.system_time_clock.has_value()
        ? std::make_unique<mem::BootSystemTime>(*handoff.system_time_clock)
        : std::make_unique<mem::BootSystemTime>(
              mem::BootSystemTimeProfile::InterruptManInit01g);
    system_time = system_time_owner.get();
  }
  mem::BootSystimer0* systimer0 = nullptr;
  std::unique_ptr<mem::BootSystimer0> systimer0_owner;
  if (!handoff.systimer0_init_profile.empty()) {
    if (!handoff.kirk_runtime.has_value() || !handoff.ram_configuration.has_value()) {
      throw std::runtime_error("SYSTIMER0 initialization profile requires composed KIRK and RAM controller endpoints");
    }
    systimer0_owner = std::make_unique<mem::BootSystimer0>(
        handoff.systimer0_init_profile == kSystimer0InitProfileV3
            ? mem::BootSystimer0Profile::CanonicalInitPrefixAndDataRead01g
            : mem::BootSystimer0Profile::CanonicalInitPrefix01g);
    systimer0 = systimer0_owner.get();
  }
  mem::BootSystimer1* systimer1 = nullptr;
  std::unique_ptr<mem::BootSystimer1> systimer1_owner;
  if (!handoff.systimer1_init_profile.empty()) {
    if (!handoff.kirk_runtime.has_value() || !handoff.ram_configuration.has_value()) {
      throw std::runtime_error("SYSTIMER1 initialization profile requires composed KIRK and RAM controller endpoints");
    }
    systimer1_owner = std::make_unique<mem::BootSystimer1>(
        mem::BootSystimer1Profile::CanonicalInitPrefixAndDataRead01g);
    systimer1 = systimer1_owner.get();
  }
  mem::BootSystimer2* systimer2 = nullptr;
  std::unique_ptr<mem::BootSystimer2> systimer2_owner;
  if (!handoff.systimer2_init_profile.empty()) {
    if (!handoff.kirk_runtime.has_value() || !handoff.ram_configuration.has_value()) {
      throw std::runtime_error("SYSTIMER2 initialization profile requires composed KIRK and RAM controller endpoints");
    }
    systimer2_owner = std::make_unique<mem::BootSystimer2>(
        mem::BootSystimer2Profile::CanonicalInitPrefixAndDataRead01g);
    systimer2 = systimer2_owner.get();
  }
  mem::BootSystimer3* systimer3 = nullptr;
  std::unique_ptr<mem::BootSystimer3> systimer3_owner;
  if (!handoff.systimer3_init_profile.empty()) {
    if (!handoff.kirk_runtime.has_value() || !handoff.ram_configuration.has_value()) {
      throw std::runtime_error("SYSTIMER3 initialization profile requires composed KIRK and RAM controller endpoints");
    }
    systimer3_owner = std::make_unique<mem::BootSystimer3>(
        mem::BootSystimer3Profile::CanonicalInitPrefixAndDataRead01g);
    systimer3 = systimer3_owner.get();
  }
  if (handoff.kirk_runtime.has_value()) {
    const auto& seed = *handoff.personalization;
    const auto& runtime = *handoff.kirk_runtime;
    psprecomp::devices::KirkDeviceConfig config;
    config.mesh1 = seed.parameters.mesh1;
    config.mesh2 = seed.parameters.mesh2;
    config.mesh_identity = seed.identity;
    config.command8_latency_cycles = runtime.latency;
    config.timing_evidence = runtime.timing_evidence;
    config.cpu_interface_initialized = true;
    config.initialization_evidence = runtime.initialization_evidence;
    config.command11_latency_cycles = handoff.kirk_sha1_latency;
    config.command11_timing_evidence = handoff.kirk_sha1_timing_evidence;
    config.command17_latency_cycles = handoff.kirk_ecdsa_latency;
    config.command17_timing_evidence = handoff.kirk_ecdsa_timing_evidence;
    if (handoff.kirk_command15_capture.has_value()) {
      const auto& capture = *handoff.kirk_command15_capture;
      const auto bytes = read_bytes(capture.path, 56U);
      if (bytes.size() != 56U || crypto::sha256(bytes).lower_hex() != capture.digest) {
        throw std::runtime_error("KIRK captured command-15 tuple identity mismatch");
      }
      auto captured_profile = capture.profile;
      std::copy_n(bytes.begin(), 28U, captured_profile.input.begin());
      std::copy_n(bytes.begin() + 28U, 28U, captured_profile.output.begin());
      config.command15_captured_profile = std::move(captured_profile);
    }
    if (handoff.kirk_static_runtime.has_value()) {
      const auto& input = *handoff.kirk_static_runtime;
      const auto keys = read_bytes(input.path, 32U);
      if (keys.size() != 32U || crypto::sha256(keys).lower_hex() != input.digest) {
        throw std::runtime_error("KIRK static key identity mismatch: " + input.path.u8string());
      }
      psprecomp::devices::KirkStaticKeyProfile static_keys;
      std::copy_n(keys.begin(), 16U, static_keys.command7_seed43_key.begin());
      std::copy_n(keys.begin() + 16U, 16U, static_keys.command1_keyslot2_key.begin());
      static_keys.profile_identity = input.profile_identity;
      static_keys.evidence_identity = input.evidence;
      config.static_keys = std::move(static_keys);
      config.command7_latency_cycles = input.command7_latency;
      config.command1_latency_cycles = input.command1_latency;
      config.command7_timing_evidence = input.timing_evidence;
      config.command1_timing_evidence = input.timing_evidence;
    }
    if (!handoff.kirk_async_profile.empty()) {
      psprecomp::devices::KirkAsyncInterfaceProfile async;
      async.profile_identity = handoff.kirk_async_profile;
      async.evidence_identity = kKirkAsyncEvidence;
      config.async_interface = std::move(async);
    }
    if (!handoff.kirk_cmd17_null_destination_profile.empty()) {
      psprecomp::devices::KirkCommand17NullDestinationProfile profile;
      profile.profile_identity = handoff.kirk_cmd17_null_destination_profile;
      profile.evidence_identity = kKirkCmd17NullDestinationEvidence;
      config.command17_null_destination_profile = std::move(profile);
    }
    auto device = std::make_unique<psprecomp::devices::KirkDevice>(std::move(config), scheduler);
    kirk = device.get();
    if (!handoff.kirk_async_profile.empty()) {
      if (interrupt_controller == nullptr) {
        throw std::runtime_error(
            "KIRK async interface profile requires the INTC endpoint for its interrupt output");
      }
      device->bind_interrupt_sink(*interrupt_controller);
    }
    peripherals = std::move(device);
  }
  if (handoff.ram_configuration.has_value()) {
    auto controller = std::make_unique<mem::BootMemoryController>(
        *handoff.ram_configuration,
        handoff.memory_protection_profile.empty()
            ? mem::BootMemoryProtectionProfile::Unsupported
            : mem::BootMemoryProtectionProfile::MainKernelCf01g,
        handoff.memory_startup_profile.empty()
            ? mem::BootMemoryStartupProfile::Unsupported
            : mem::BootMemoryStartupProfile::NoExtendedPartitions01g);
    ram_controller = controller.get();
    if (peripherals) {
      peripherals = std::make_unique<mem::BootPeripherals>(
          std::move(peripherals), std::move(controller),
          !handoff.memory_protection_profile.empty(),
          !handoff.memory_startup_profile.empty(), std::move(system_control_owner),
          std::move(interrupt_controller_owner), std::move(system_time_owner),
          std::move(systimer0_owner), std::move(systimer1_owner),
          std::move(systimer2_owner), std::move(systimer3_owner),
          !handoff.interrupt_dispatch_profile.empty());
    } else {
      peripherals = std::move(controller);
    }
  }
  mem::CacheProfile cache_profile;
  if (!handoff.cache14_profile.empty()) {
    cache_profile.main_index_writeback_invalidate_policy =
        mem::CacheIndexWritebackInvalidatePolicy::OldestValidResident01g;
  }
  if (!handoff.cache18_profile.empty()) {
    cache_profile.main_create_dirty_policy =
        handoff.cache18_profile == "main-cache18-cached-alias-v2"
            ? mem::CacheCreateDirtyPolicy::RetainSelectedLineCachedAliases01g
            : mem::CacheCreateDirtyPolicy::RetainSelectedLine01g;
  }
  if (!handoff.icache_index_profile.empty()) {
    cache_profile.main_instruction_index_policy =
        mem::CacheInstructionIndexPolicy::ZeroTagIndex01g;
  }
  if (!handoff.cache4_profile.empty()) {
    cache_profile.main_instruction_lru_invalidate_policy =
        mem::CacheInstructionLruInvalidatePolicy::OldestValidResident01g;
  }
  if (!handoff.cache8_profile.empty()) {
    cache_profile.main_instruction_hit_invalidate_policy =
        handoff.cache8_profile == kCache8EnabledLatchProfile
            ? mem::CacheInstructionHitInvalidatePolicy::SourceEnabledLatchContainingOffsets01g
            : (handoff.cache8_profile == "psp-1000-hw-cache8-unaligned-20260907"
                   ? mem::CacheInstructionHitInvalidatePolicy::MeasuredContainingOffsets01g
                   : mem::CacheInstructionHitInvalidatePolicy::ContainingLine01g);
  }
  if (!handoff.cache1a_profile.empty()) {
    cache_profile.main_data_writeback =
        mem::CacheDataWritebackPolicy::ContainingLine01g;
  }
  if (!handoff.cache1b_profile.empty()) {
    cache_profile.main_data_writeback_invalidate =
        handoff.cache1b_memlmd_buffers_profile.empty()
            ? (handoff.cache1b_bfc_profile.empty()
                   ? mem::CacheDataWritebackInvalidatePolicy::ContainingLine01g
                   : mem::CacheDataWritebackInvalidatePolicy::
                         ContainingLine01gWithBootDataScratchMiss)
            : (handoff.cache1b_memlmd_buffers_profile == kCache1bMemlmdScratchTailProfile
                   ? mem::CacheDataWritebackInvalidatePolicy::
                         ContainingLine01gWithMemlmdScratchTailMiss
                   : mem::CacheDataWritebackInvalidatePolicy::
                         ContainingLine01gWithMemlmdBuffersMiss);
  }
  std::unique_ptr<mem::MachineMemory> memory_owner;
  if (handoff.boot_data_scratch.has_value() && !handoff.boot_data_window.has_value()) {
    throw std::runtime_error("boot data scratch requires a staged boot data window");
  }
  if (handoff.boot_data_window.has_value()) {
    const auto& input = *handoff.boot_data_window;
    auto bytes = read_bytes(input.path, mem::kPostIplBootDataWindowMaximumExtent);
    if (bytes.size() != input.size || crypto::sha256(bytes).lower_hex() != input.digest) {
      throw std::runtime_error("boot data window identity mismatch: " + input.path.u8string());
    }
    mem::PostIplBootDataWindowConfig config;
    config.initial_bytes = std::move(bytes);
    config.profile_identity = input.profile_identity;
    config.evidence_identity = input.evidence;
    config.writable_scratch = handoff.boot_data_scratch;
    memory_owner = std::make_unique<mem::MachineMemory>(
        profile, cache_profile, std::move(config), std::move(peripherals));
  } else {
    memory_owner = std::make_unique<mem::MachineMemory>(
        profile, cache_profile, std::move(peripherals));
  }
  auto& memory = *memory_owner;
  const void* owner = &handoff;
  if (!memory.claim_installation(owner)) throw std::runtime_error("installation ownership rejected");
  for (auto& image : handoff.images) {
    if (image.personalized) {
      auto transformed = crypto::personalize_psp_wrapper_for_kirk_command8(
          image.bytes, handoff.personalization->parameters);
      if (transformed.status != crypto::PspWrapperPersonalizationStatus::Success) {
        throw std::runtime_error("unsupported wrapper personalization input: " + image.path.u8string());
      }
      image.bytes = std::move(transformed.output);
      image.installed_digest = crypto::sha256(image.bytes).lower_hex();
    }
    if (image.reboot_prx) {
      const auto source = prx::PrxImage::parse(std::move(image.bytes),
                                              prx::RelocationDialect::reboot);
      std::uint64_t total_size = 0U;
      for (const auto& segment : source.segments()) total_size += segment.memory_size;
      if (total_size > 32U * 1024U * 1024U) {
        throw std::runtime_error("boot PRX exceeds machine RAM capacity");
      }
      auto relocated = source.load(image.address);
      const auto identity = prx::relocated_prx_image_identity(relocated);
      if (!identity.succeeded()) throw std::runtime_error(identity.diagnostic);
      crypto::Sha256 flat;
      for (const auto& segment : relocated.segments) flat.update(segment.bytes);
      if (flat.finish().lower_hex() != image.relocated_flat_digest) {
        throw std::runtime_error("relocated boot PRX identity mismatch");
      }
      image.relocated_identity = identity.digest;
      image.segments = std::move(relocated.segments);
    } else {
      image.segments.emplace_back(image.address, std::move(image.bytes), 0U,
                                   image.size, image.personalized ? 0U : prx::kElfProgramFlagExecutable,
                                   std::nullopt);
    }
    for (const auto& segment : image.segments) {
      if (segment.bytes.empty()) continue;
      std::uint32_t physical{};
      cpu::MemoryFault fault;
      if (!memory.resolve_install_range(owner, segment.runtime_address,
                                        segment.bytes.size(), physical, fault)) {
        throw std::runtime_error("image mapping rejected: " + fault.message);
      }
      const std::uint64_t end = static_cast<std::uint64_t>(physical) + segment.bytes.size();
      for (const auto& range : ranges) {
        if (physical < range.second && range.first < end) {
          throw std::runtime_error("overlapping physical boot images");
        }
      }
      ranges.emplace_back(physical, end);
      const auto entry_physical = entry_translation.physical_address;
      if ((segment.flags & prx::kElfProgramFlagExecutable) != 0U &&
          entry_physical >= physical &&
          static_cast<std::uint64_t>(entry_physical) + 4U <=
              static_cast<std::uint64_t>(physical) + segment.file_size) {
        entry_covered = true;
        main.provenance = {image.path.filename().u8string(),
                           image.reboot_prx ? "reboot-relocated PT_LOAD" : "raw firmware input",
                           image.evidence,
                           image.reboot_prx ? image.relocated_identity : image.digest,
                           "manifest-backed initial installation", 1U};
      }
    }
  }
  if (!entry_covered) throw std::runtime_error("entry is outside boot image bytes");
  for (const auto& image : handoff.images) {
    for (const auto& segment : image.segments) {
      if (segment.bytes.empty()) continue;
      cpu::MemoryFault fault;
      if (!memory.install_bytes(owner, segment.runtime_address, segment.bytes, fault)) {
        throw std::runtime_error("image installation failed: " + fault.message);
      }
    }
  }
  // Only explicit pre-kernel data initialization is permitted here. Refuse to
  // replace any nonzero source word, including through a virtual alias. The
  // original firmware inputs remain immutable; every seed is reported.
  std::vector<std::uint32_t> seed_physical;
  for (const auto& seed : handoff.seed_words) {
    cpu::MemoryFault fault;
    std::uint32_t physical{}, previous{};
    if (!memory.resolve_install_range(owner, seed.address, 4U, physical, fault)) {
      throw std::runtime_error("seed mapping rejected: " + fault.message);
    }
    if (!handoff.memory_protection_profile.empty()) {
      // This is inspection under the still-open host installation authority,
      // not a guest DMA transaction. resolve_install_range proved RAM bounds.
      const auto& backing = memory.physical_ram();
      const auto offset = static_cast<std::size_t>(physical - mem::kMainRamPhysicalBase);
      for (std::size_t i = 0; i < 4U; ++i) {
        previous |= static_cast<std::uint32_t>(backing[offset + i]) << (i * 8U);
      }
    } else if (!memory.device_read(physical, 4U, previous, fault)) {
      // Preserve the legacy unprofiled handoff's checkpoint identity.
      throw std::runtime_error("seed mapping rejected: " + fault.message);
    }
    if (std::find(seed_physical.begin(), seed_physical.end(), physical) != seed_physical.end()) {
      throw std::runtime_error("duplicate physical seed word");
    }
    seed_physical.push_back(physical);
    if (previous != 0U) throw std::runtime_error("seed would replace a nonzero image word");
  }
  for (const auto& seed : handoff.seed_words) {
    std::vector<std::uint8_t> bytes(4U);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
      bytes[i] = static_cast<std::uint8_t>(seed.value >> (i * 8U));
    }
    cpu::MemoryFault fault;
    if (!memory.install_bytes(owner, seed.address, bytes, fault)) {
      throw std::runtime_error("seed installation rejected: " + fault.message);
    }
  }
  if (!memory.seal_installation(owner)) throw std::runtime_error("could not seal boot installation");
  ObservedMemory observed(memory);
  const cpu::Interpreter interpreter(
      handoff.scalar_cop1_profile.empty()
          ? cpu::ScalarCop1Profile::CorpusPartial
          : cpu::ScalarCop1Profile::ControlTransport);
  constexpr const char* count_clock_evidence =
      "HW-CP0-COUNT-001-20260907; raw SHA256 "
      "509c6bb9bccef5e123d3a5c90c36d72b9b5c7a88951517c84ab5b0b19a3a44c8; "
      "HW-CP0-COUNT-ACTIVITY-001-20260907 raw SHA256 "
      "5329208d05e10245e8530bfa35fee36fac8c07473d8d404c3839fe21d0f92888; "
      "Main CPU activity across guest threads; elapsed idle time is not charged; "
      "measured Count/NOP "
      "spacing and busy-loop 5*N+1; taken backward BNE cost3/base1 is a "
      "functional extrapolation from that loop, other instruction costs remain "
      "uncalibrated; queried CPU222/bus111 MHz; no reset, clock-change, "
      "Count-write, Compare, timer-IRQ, user or ME qualification";
  std::optional<cpu::CountClock> count_clock;
  if (handoff.count_seed.has_value()) {
    count_clock.emplace(cpu::CountClockProfile{
        *handoff.count_seed, 0U, 1U, 1U, handoff.count_clock_profile,
        std::string(count_clock_evidence) + "; explicit seed: " +
            handoff.count_seed_evidence});
    main.count_active_cycles_valid = true;
    main.count_active_cycles = 0U;
    main.cop0.count_epoch_valid = true;
    main.cop0.count_epoch_value = *handoff.count_seed;
    main.cop0.count_epoch_active_cycle = 0U;
    main.cop0.count_epoch_phase_numerator = 0U;
    if (!handoff.count_compare_profile.empty()) {
      main.cop0.count_compare_profile =
          cpu::Cop0CountCompareProfile::InterruptManInit;
      main.cop0.timer_pending_valid = false;
      main.cop0.timer_pending = false;
      main.cop0.timer_deadline_valid = false;
    }
  }
  if (!handoff.count_compare_profile.empty() && !count_clock.has_value()) {
    throw std::runtime_error(
        "CP0 Count/Compare profile requires a Count clock seed");
  }
  const auto timing = count_clock.has_value()
                          ? cpu::InstructionTiming::main_active_count_leaf_loop()
                          : cpu::InstructionTiming::fixed_one();
  std::deque<Trace> trace;
  BootDispatchHooks dispatch_hooks(kirk, interrupt_controller,
                                   !handoff.interrupt_dispatch_profile.empty());
  cpu::SchedulerHooks* const scheduler_hooks =
      (kirk != nullptr || !handoff.interrupt_dispatch_profile.empty())
          ? static_cast<cpu::SchedulerHooks*>(&dispatch_hooks)
          : nullptr;
  std::size_t retired = 0U;
  std::uint64_t attempts = 0U;
  std::size_t delivered_events = 0U;
  std::string reason = "instruction_budget";
  std::string detail = "instruction watchdog reached; no boot milestone claimed";
  while (retired < budget) {
    if (handoff.stop_before == main.pc && !main.in_delay_slot) {
      reason = "stop_before";
      detail = handoff.stop_evidence;
      break;
    }
    Trace record;
    record.sequence = attempts++;
    record.before = main;
    observed.accesses.clear();
    const auto summary = scheduler.run(main, me, observed, interpreter, 1U,
                                       timing, scheduler_hooks, nullptr,
                                       count_clock ? &*count_clock : nullptr);
    retired += summary.instructions;
    delivered_events += summary.events;
    record.accesses = std::move(observed.accesses);
    trace.push_back(std::move(record));
    if (trace.size() > 128U) trace.pop_front();
    if (observed.rejected) {
      reason = "memory_access_rejected";
      detail = "first unsupported memory access; guest exception state preserved";
      break;
    }
    if (summary.reason == cpu::StopReason::CpuFault) {
      reason = "cpu_fault";
      detail = main.fault.message;
      break;
    }
    if (summary.reason != cpu::StopReason::InstructionBudget || summary.instructions == 0U) {
      reason = "scheduler_stopped";
      detail = "scheduler could not retire the next instruction";
      break;
    }
    // A device has raised its interrupt line into a bank whose guest enable is
    // set, and the guest interrupt latch is restored. Hardware would take the
    // interrupt at this instruction boundary. Delivery from INTC through
    // Cause.IP2 is not modelled, so stop here instead of retiring past it.
    if (handoff.interrupt_dispatch_profile.empty() && kirk != nullptr &&
        interrupt_controller != nullptr &&
        kirk->interrupt_line_asserted() && main.interrupt_control_valid &&
        main.interrupt_control_enabled) {
      const auto pending = interrupt_controller->pending_mask(0U);
      const auto enable = interrupt_controller->enabled_mask(0U);
      const auto masked = interrupt_controller->masked_pending(0U);
      if (masked != 0U) {
        reason = "guest_interrupt_delivery_required";
        detail = "guest interrupt delivery required: INTC bank0 pending " +
                 plain_hex32(pending) + " & enable " + plain_hex32(enable) +
                 " = " + plain_hex32(masked) +
                 "; delivery unsupported (beads-tud.23.3)";
        break;
      }
    }
  }
  const auto checkpoint = memory.cosim_checkpoint();
  std::ostringstream report;
  report << "{\"schema\":\"psprecomp.boot-report.v1\",\"engine\":\"interpreter\","
         << "\"boot_complete\":false,\"recipe\":" << json_string(handoff.recipe)
         << ",\"manifest_sha256\":" << json_string(handoff.digest)
         << ",\"profile_sha256\":" << json_string(handoff.profile)
         << ",\"stop_reason\":" << json_string(reason) << ",\"detail\":" << json_string(detail)
         << ",\"instruction_count_semantics\":\"scheduler steps including architectural exception entry\""
         << ",\"retired_instructions\":" << retired << ",\"cycle\":" << scheduler.cycle()
         << ",\"status_seed_evidence\":" << json_string(handoff.status_evidence)
         << ",\"interrupt_control_seed\":"
         << (handoff.interrupt_control.has_value() ? (*handoff.interrupt_control ? "1" : "0") : "null")
         << ",\"interrupt_control_evidence\":" << json_string(handoff.interrupt_evidence)
         << ",\"ram_configuration_seed\":"
         << (handoff.ram_configuration.has_value() ? hex32(*handoff.ram_configuration) : "null")
         << ",\"ram_configuration_evidence\":" << json_string(handoff.ram_configuration_evidence)
         << ",\"config_seed\":" << (handoff.config.has_value() ? hex32(*handoff.config) : "null")
         << ",\"config_evidence\":" << json_string(handoff.config_evidence);
  if (handoff.cp0_register24.has_value()) {
    report << ",\"cp0_register24_seed\":" << hex32(*handoff.cp0_register24)
           << ",\"cp0_register24_evidence\":" << json_string(handoff.cp0_register24_evidence);
  }
  if (!handoff.exception_control_profile.empty()) {
    report << ",\"exception_control_profile\":"
           << json_string(handoff.exception_control_profile)
           << ",\"exception_control_evidence\":"
           << json_string(kExceptionControlEvidence);
  }
  if (!handoff.interrupt_control_profile.empty()) {
    report << ",\"interrupt_control_profile\":"
           << json_string(handoff.interrupt_control_profile)
           << ",\"interrupt_control_profile_evidence\":"
           << json_string(kInterruptControlEvidence);
  }
  if (!handoff.status_im_profile.empty()) {
    report << ",\"status_im_profile\":"
           << json_string(handoff.status_im_profile)
           << ",\"status_im_profile_evidence\":"
           << json_string(kStatusImEvidence);
  }
  if (count_clock.has_value()) {
    report << ",\"count_clock_profile\":" << json_string(handoff.count_clock_profile)
           << ",\"count_seed\":" << hex32(*handoff.count_seed)
           << ",\"count_seed_evidence\":" << json_string(handoff.count_seed_evidence)
           << ",\"count_seed_active_cycle\":0"
           << ",\"count_ticks_per_active_cycle_numerator\":1"
           << ",\"count_ticks_per_active_cycle_denominator\":1"
           << ",\"count_clock_evidence\":" << json_string(count_clock_evidence)
           << ",\"count_active_cycles\":" << main.count_active_cycles;
    if (!handoff.count_compare_profile.empty()) {
      report << ",\"count_compare_profile\":"
             << json_string(handoff.count_compare_profile)
             << ",\"count_compare_evidence\":"
             << json_string(kCountCompareEvidence);
    }
  }
  if (!handoff.cache14_profile.empty()) {
    report << ",\"cache14_profile\":" << json_string(handoff.cache14_profile)
           << ",\"cache14_evidence\":\"HW-CACHE-001-ORDER-20260906; raw SHA256 "
              "056f4186f9cc09980b6a6e6623cd043a9ec8e87732b95ce49525b92f440e5e4a; "
              "oldest valid resident; empty-set and selected-clean behavior are "
              "documented generalizations, not direct focused-probe observations\"";
  }
  if (!handoff.cache18_profile.empty()) {
    report << ",\"cache18_profile\":" << json_string(handoff.cache18_profile)
           << ",\"cache18_evidence\":\"HW-CACHE-018-20260906; raw SHA256 "
              "91d5d164c056add149dd2a81d861ce7c0e124fbf4ab9327302750490abc65002; "
              "retain selected line without fill; hit marks dirty; first invalid way "
              "else oldest valid with dirty victim writeback; other byte offsets "
              "and untouched reset-line bytes are documented generalizations\"";
    if (handoff.cache18_profile == "main-cache18-cached-alias-v2") {
      report << ",\"cache18_alias_evidence\":\"Source-backed functional KU0/K0 "
                "cached Main RAM alias model with exact Config480; shared physical "
                "tags/retained bytes/dirty victim writeback, no backing fill or "
                "scalar/DMA mapping change; hardware CACHE18 KU0 behavior unmeasured\"";
    }
  }
  if (!handoff.icache_index_profile.empty()) {
    report << ",\"icache_index_profile\":" << json_string(handoff.icache_index_profile)
           << ",\"icache_index_evidence\":\"HW-ICACHE-002-20260906; raw SHA256 "
              "7b37fc73b985f958b0e02fc93f72115d030be8ff120ac1211291812a91e5af25; "
              "zero-tag bare index: selector1 invalidates both resident I-cache ways; "
              "selector3 has no observed fetch-visible effect; off-index state preserved; "
              "unmeasured invalid-line/tag/lock operations remain unsupported\"";
  }
  if (!handoff.cache4_profile.empty()) {
    report << ",\"cache4_profile\":" << json_string(handoff.cache4_profile)
           << ",\"cache4_evidence\":\"HW-ICACHE-CACHE4-001-20260907; raw SHA256 "
              "e749f102a372b06df2075b5c11c9b8b3197445bc5ed69f45c8677eb8a46eccc4; "
              "zero-tag bare index with explicit disabled IRQ latch and Config I-cache span 0x4000: "
              "selector4 invalidates the least-recently-used valid resident I-cache line; repeated "
              "selector4 drains both resident ways; off-index state preserved; unmeasured tag/data/lock "
              "operations and K0/K1 operands remain unsupported\"";
  }
  if (handoff.cache8_profile == kCache8EnabledLatchProfile) {
    report << ",\"cache8_profile\":" << json_string(handoff.cache8_profile)
           << ",\"cache8_raw_sha256\":" << json_string("00634e246a5adef9c7ae8639001ee93f2d1ec970e284f3d383e184879af2ba56")
           << ",\"cache8_evidence\":" << json_string(kCache8EnabledLatchEvidence);
  } else if (handoff.cache8_profile == "psp-1000-hw-cache8-unaligned-20260907") {
    report << ",\"cache8_profile\":" << json_string(handoff.cache8_profile)
           << ",\"cache8_raw_sha256\":" << json_string("00634e246a5adef9c7ae8639001ee93f2d1ec970e284f3d383e184879af2ba56")
           << ",\"cache8_evidence\":"
           << json_string("raw SHA256 00634e246a5adef9c7ae8639001ee93f2d1ec970e284f3d383e184879af2ba56; HW-CACHE8-UNALIGNED-20260907; Main kernel K0 measured offsets0/0x28/0x3c containing-line hit invalidate; docs/CACHE8_UNALIGNED_RESULTS.md; explicit disabled IRQ latch, exact Config0x480 I-cache span0x4000 and zero TagLo/TagHi: resident A changes stale16 to new32; cold M miss does not fill; same-index B, off-index C and dirty D/backing controls unchanged; other offsets, non-K0 operands, replacement-age changes, invalid-line tag/data, lock state and timing remain unqualified");
  } else if (!handoff.cache8_profile.empty()) {
    report << ",\"cache8_profile\":" << json_string(handoff.cache8_profile)
           << ",\"cache8_evidence\":\"HW-CACHE-008-20260907; raw SHA256 "
              "a54b30badea5baf9f0bc6666c628ee770ebad86597200c2e05acd6c937846b73; "
              "Main kernel aligned K0 containing-line hit invalidate; docs/CACHE8_RESULTS.md; "
              "explicit disabled IRQ latch, exact Config0x480 I-cache span0x4000 and zero TagLo/TagHi: hit A observes stale16 before CACHE8 "
              "and new32 after CACHE8; cold M miss remains non-filled until later fetch; off-index I and D "
              "controls unchanged; unmeasured tag/data/lock state and non-K0 operand forms remain unsupported\"";
  }
  if (!handoff.cache1a_profile.empty()) {
    report << ",\"cache1a_profile\":" << json_string(handoff.cache1a_profile)
           << ",\"cache1a_evidence\":\"HW-CACHE-01A-20260907; raw SHA256 "
              "432f3083ec08ba6aeb90d06f5a8aa677928e0ddc9fdb7556078596da72d030d5; "
              "Main kernel K0 containing-line writeback with disabled IRQ latch, Config D-cache span 0x4000 and zero TagLo/TagHi: "
              "dirty hit writes back, retains bytes and clears dirty; clean hit retains; miss does not fill; "
              "same-index and off-index controls unchanged; preserving replacement age and extending "
              "measured offsets 0/0x28/0x3c to other within-line offsets are unmeasured assumptions\"";
  }
  if (!handoff.cache1b_profile.empty()) {
    report << ",\"cache1b_profile\":" << json_string(handoff.cache1b_profile)
           << ",\"cache1b_evidence\":\"HW-CACHE-01B-20260907; raw SHA256 "
              "b59cfa9e2000f7cebf02eb033dd33d5342eac973498b882a16b568ce49f0fbe2; "
              "Main kernel K0 containing-line writeback-invalidate with disabled IRQ latch, no live LL, exact Config0x480 D-cache span0x4000, "
              "zero TagLo/TagHi and pinned 01g 64-byte/128-set/2-way D-cache geometry: dirty hit writes back and invalidates so a later K0 read refills K1-poisoned backing; "
              "clean hit invalidates while preserving backing; miss does not fill; same-index and off-index cached final controls remain retained dirty; "
              "measured offsets 0/0x2c/0x3c, with containing-line behavior for other byte offsets as the explicit runtime generalization; replacement age, tag/data/lock state "
              "and operand forms outside K0 Main RAM and the qualified BootRom memlmd A00 scratch class remain unsupported; docs/CACHE1B_RESULTS.md\"";
  }
  if (!handoff.kirk_async_profile.empty()) {
    report << ",\"kirk_async_profile\":" << json_string(handoff.kirk_async_profile)
           << ",\"kirk_async_evidence\":" << json_string(kKirkAsyncEvidence);
  }
  if (!handoff.kirk_cmd17_null_destination_profile.empty()) {
    report << ",\"kirk_cmd17_null_destination_profile\":"
           << json_string(handoff.kirk_cmd17_null_destination_profile)
           << ",\"kirk_cmd17_null_destination_evidence\":"
           << json_string(kKirkCmd17NullDestinationEvidence);
  }
  if (!handoff.mtic_status_ie_profile.empty()) {
    report << ",\"mtic_status_ie_profile\":" << json_string(handoff.mtic_status_ie_profile)
           << ",\"mtic_status_ie_evidence\":" << json_string(kMticStatusIeEvidence);
  }
  if (!handoff.interrupt_dispatch_profile.empty()) {
    report << ",\"interrupt_dispatch_profile\":" << json_string(handoff.interrupt_dispatch_profile)
           << ",\"interrupt_dispatch_evidence\":" << json_string(kInterruptDispatchEvidence);
    if (handoff.interrupt_dispatch_profile == kInterruptDispatchSoftwareCauseProfile) {
      report << ",\"software_cause_rmw_evidence\":"
             << json_string(kInterruptDispatchSoftwareCauseEvidence);
    }
  }
  if (handoff.cp0_control23.has_value()) {
    report << ",\"cp0_control23_seed\":" << hex32(*handoff.cp0_control23)
           << ",\"cp0_control23_evidence\":" << json_string(handoff.cp0_control23_evidence);
  }
  if (!handoff.cache1b_bfc_profile.empty()) {
    report << ",\"cache1b_bfc_profile\":" << json_string(handoff.cache1b_bfc_profile)
           << ",\"cache1b_bfc_evidence\":\"HW-CACHE1B-BFC-001; raw SHA256 "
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
              "or for boot-data scratch byte knownness\"";
  }
  if (!handoff.cache1b_memlmd_buffers_profile.empty()) {
    report << ",\"cache1b_memlmd_buffers_profile\":"
           << json_string(handoff.cache1b_memlmd_buffers_profile)
           << ",\"cache1b_memlmd_buffers_evidence\":"
           << json_string(kCache1bMemlmdBuffersEvidence);
    if (handoff.cache1b_memlmd_buffers_profile == kCache1bMemlmdScratchTailProfile) {
      report << ",\"cache1b_memlmd_scratch_tail_evidence\":"
             << json_string(kCache1bMemlmdScratchTailEvidence);
    }
  }
  if (interrupt_controller != nullptr) {
    report << ",\"intc_init_profile\":" << json_string(handoff.intc_init_profile)
           << ",\"intc_init_evidence\":" << json_string(kIntcInitEvidence)
           << ",\"intc_init_banks\":[";
    for (std::size_t index = 0; index < 3U; ++index) {
      if (index != 0U) report << ',';
      const bool valid = interrupt_controller->bank_valid(index);
      report << "{\"physical_address\":"
             << hex32(0x1c300008U + static_cast<std::uint32_t>(index) * 0x10U)
             << ",\"valid\":" << (valid ? "true" : "false")
             << ",\"last_write\":"
             << (valid ? hex32(interrupt_controller->last_write(index)) : "null")
             << ",\"enabled_mask\":"
             << (interrupt_controller->enabled_mask_valid(index)
                     ? hex32(interrupt_controller->enabled_mask(index)) : "null");
      // The raw-pending latch and its masked projection exist so a device
      // interrupt output has somewhere to land. Reading them back through
      // 0xBC300000/04/10/14/20/24 is a separate admission and is still
      // rejected. Reported only under the opt-in profile that can raise a
      // source, so a run without it is byte-identical.
      if (!handoff.kirk_async_profile.empty()) {
        report << ",\"pending_mask\":"
               << (interrupt_controller->pending_mask_valid(index)
                       ? hex32(interrupt_controller->pending_mask(index)) : "null")
               << ",\"masked_pending\":"
               << hex32(interrupt_controller->masked_pending(index));
      }
      report << '}';
    }
    report << ']';
  }
  if (!handoff.scalar_cop1_profile.empty()) {
    report << ",\"scalar_cop1_profile\":" << json_string(handoff.scalar_cop1_profile)
           << ",\"scalar_cop1_evidence\":" << json_string(handoff.scalar_cop1_evidence)
           << ",\"scalar_cop1_contract\":{\"cause_clear_writes_only\":true,"
              "\"scalar_computation_supported\":false,\"floating_exception_delivery_supported\":false}";
  }
  if (system_time != nullptr) {
    if (handoff.system_time_clock.has_value()) {
      const auto& seed = *handoff.system_time_clock;
      report << ",\"system_time_read_profile\":" << json_string(handoff.system_time_read_profile)
             << ",\"system_time_read_evidence\":" << json_string(kSystemTimeReadEvidence)
             << ",\"system_time_clock\":{\"counter_seed\":" << hex32(seed.counter)
             << ",\"epoch_cycle\":" << seed.epoch_cycle
             << ",\"cycles_per_microsecond\":" << seed.cycles_per_microsecond
             << ",\"fractional_phase_at_epoch\":0,\"seed_evidence\":" << json_string(seed.evidence)
             << ",\"time_domain\":\"Main scheduler retired timeline including idle/event advancement\""
             << ",\"startup_zero_write\":\"record-only; does not rebase declared clock\""
             << ",\"hardware_epoch_qualified\":false}";
    }
    report << ",\"system_time_init_profile\":"
           << json_string(handoff.system_time_init_profile)
           << ",\"system_time_init_evidence\":"
           << json_string(kSystemTimeInitEvidence)
           << ",\"system_time_init_registers\":[";
    constexpr std::array<std::uint32_t, 5U> offsets{0x0cU, 0x08U, 0x10U, 0x04U, 0x00U};
    for (std::size_t index = 0U; index < offsets.size(); ++index) {
      if (index != 0U) report << ',';
      report << "{\"physical_address\":" << json_string(hex32(0x1c600000U + offsets[index]))
             << ",\"valid\":" << (system_time->valid(index) ? "true" : "false")
             << ",\"last_write\":" << json_string(hex32(system_time->value(index))) << '}';
    }
    report << ']';
  }
  if (systimer0 != nullptr) {
    report << ",\"systimer0_init_profile\":"
           << json_string(handoff.systimer0_init_profile)
           << ",\"systimer0_init_evidence\":"
           << json_string(kSystimer0InitEvidence)
           << ",\"systimer0_unknown_mode_store_valid\":"
           << (systimer0->unknown_mode_store_valid() ? "true" : "false")
           << ",\"systimer0_prescale_numerator_store_valid\":"
           << (systimer0->prescale_numerator_store_valid() ? "true" : "false")
           << ",\"systimer0_prescale_denominator_store_valid\":"
           << (systimer0->prescale_denominator_store_valid() ? "true" : "false")
           << ",\"systimer0_data_read_consumed\":"
           << (systimer0->data_read_consumed() ? "true" : "false");
  }
  if (systimer1 != nullptr) {
    report << ",\"systimer1_init_profile\":"
           << json_string(handoff.systimer1_init_profile)
           << ",\"systimer1_init_evidence\":"
           << json_string(kSystimer1InitEvidence)
           << ",\"systimer1_unknown_mode_store_valid\":"
           << (systimer1->unknown_mode_store_valid() ? "true" : "false")
           << ",\"systimer1_prescale_numerator_store_valid\":"
           << (systimer1->prescale_numerator_store_valid() ? "true" : "false")
           << ",\"systimer1_prescale_denominator_store_valid\":"
           << (systimer1->prescale_denominator_store_valid() ? "true" : "false")
           << ",\"systimer1_data_read_consumed\":"
           << (systimer1->data_read_consumed() ? "true" : "false");
  }
  if (systimer2 != nullptr) {
    report << ",\"systimer2_init_profile\":"
           << json_string(handoff.systimer2_init_profile)
           << ",\"systimer2_init_evidence\":"
           << json_string(kSystimer2InitEvidence)
           << ",\"systimer2_unknown_mode_store_valid\":"
           << (systimer2->unknown_mode_store_valid() ? "true" : "false")
           << ",\"systimer2_prescale_numerator_store_valid\":"
           << (systimer2->prescale_numerator_store_valid() ? "true" : "false")
           << ",\"systimer2_prescale_denominator_store_valid\":"
           << (systimer2->prescale_denominator_store_valid() ? "true" : "false")
           << ",\"systimer2_data_read_consumed\":"
           << (systimer2->data_read_consumed() ? "true" : "false");
  }
  if (systimer3 != nullptr) {
    report << ",\"systimer3_init_profile\":"
           << json_string(handoff.systimer3_init_profile)
           << ",\"systimer3_init_evidence\":"
           << json_string(kSystimer3InitEvidence)
           << ",\"systimer3_unknown_mode_store_valid\":"
           << (systimer3->unknown_mode_store_valid() ? "true" : "false")
           << ",\"systimer3_prescale_numerator_store_valid\":"
           << (systimer3->prescale_numerator_store_valid() ? "true" : "false")
           << ",\"systimer3_prescale_denominator_store_valid\":"
           << (systimer3->prescale_denominator_store_valid() ? "true" : "false")
           << ",\"systimer3_data_read_consumed\":"
           << (systimer3->data_read_consumed() ? "true" : "false");
  }
  if (system_control != nullptr) {
    report << ",\"nmi_init_profile\":" << json_string(handoff.nmi_init_profile)
           << ",\"nmi_init_evidence\":\"Actual 6.61 ExceptionMan PRX SHA256 "
              "0565eb11300b53f2c75c92bb5dc76f5e9a398605bcacd5652ca779ca530adf83; "
              "nmiInit writes FFFFFFFF to BC100004; uOFW handler acknowledges observed causes; "
              "Primary register documentation and compatibility evidence in docs/NMI_INIT_RESULTS.md support a source-compatible "
              "clear-all inference: unknown initial NMI latch becomes known zero after guest acknowledgement; "
              "not measured reset state; BC100000/004 readback, other masks, asynchronous sources and NMI delivery remain unqualified\""
           << ",\"nmi_pending_valid\":" << (system_control->pending_valid() ? "true" : "false")
           << ",\"nmi_pending_mask\":"
           << (system_control->pending_valid() ? hex32(system_control->pending_mask()) : "null")
           << ",\"nmi_ack_count\":" << system_control->nmi_ack_count();
    if (handoff.bus_clock_seed.has_value()) {
      report << ",\"bus_clock_profile\":\"memlmd-01g-bus-clock-storage-v1\""
             << ",\"bus_clock_seed\":" << json_string(hex32(*handoff.bus_clock_seed))
             << ",\"bus_clock_evidence\":"
             << json_string(handoff.bus_clock_evidence)
             << ",\"bus_clock_mask\":"
             << json_string(hex32(system_control->bus_clock_mask()));
    }
  }
  if (!handoff.memory_protection_profile.empty()) {
    report << ",\"memory_protection_profile\":" << json_string(handoff.memory_protection_profile)
           << ",\"memory_protection_evidence\":" << json_string(handoff.memory_protection_evidence)
           << ",\"memory_protection_access_evidence\":\"Main kernel C/F permissions from SysMem source; "
              "KIRK DMA through C/F slots is a source-compatible inference from reboot's "
              "protected scratch-buffer use after the explicit stage3 seed; "
              "User, ME and other device DMA in the covered 8 MiB remain unqualified\""
           << ",\"memory_protection_initial_words\":[\"0xcccccccc\",\"0xcccccccc\",\"0xcccccccc\",\"0xcccccccc\"]"
           << ",\"memory_protection_words\":[";
    for (std::size_t index = 0; index < 4U; ++index) {
      if (index != 0U) report << ',';
      report << (ram_controller->protection_validity()[index]
                     ? hex32(ram_controller->current_protection_words()[index])
                     : "null");
    }
    report << ']';
  }
  if (!handoff.memory_startup_profile.empty()) {
    report << ",\"memory_startup_profile\":" << json_string(handoff.memory_startup_profile)
           << ",\"memory_startup_evidence\":" << json_string(handoff.memory_startup_evidence)
           << ",\"memory_startup_addresses\":[\"0xbc000030\",\"0xbc000034\",\"0xbc000038\",\"0xbc00003c\",\"0xbc000040\",\"0xbc000044\",\"0xbc000048\"]"
           << ",\"memory_startup_initial_words\":[\"0x00000000\",\"0x00000000\",\"0x00000000\",\"0x00000000\",\"0x00000000\",\"0x01ff009f\",null]"
           << ",\"memory_startup_words\":[";
    for (std::size_t index = 0; index < 7U; ++index) {
      if (index != 0U) report << ',';
      report << (ram_controller->startup_validity()[index]
                     ? hex32(ram_controller->current_startup_words()[index])
                     : "null");
    }
    report << ']';
  }
  report << ",\"initial_gprs\":[";
  for (std::size_t i = 0; i < handoff.gpr.size(); ++i) {
    if (i != 0U) report << ',';
    report << "{\"register\":" << i << ",\"value\":" << hex32(handoff.gpr[i])
           << ",\"supplied\":" << (handoff.gpr_defined[i] ? "true" : "false")
           << ",\"evidence\":" << json_string(handoff.gpr_evidence[i]) << '}';
  }
  report << "],\"initial_unspecified_state\":\"zero storage is not measured reset state; "
         << "only the recipe-qualified prefix may rely on this handoff\",\"first_failure\":";
  if ((reason == "cpu_fault" || reason == "memory_access_rejected") && !trace.empty()) {
    const auto& last = trace.back();
    report << "{\"pc\":" << hex32(last.before.pc)
           << ",\"cycle\":" << last.before.retired_cycles;
    for (const auto& access : last.accesses) {
      if (access.kind == "fetch" && access.accepted) {
        report << ",\"word\":" << hex32(access.value);
      }
      if (!access.accepted) {
        report << ",\"access\":" << json_string(access.kind)
               << ",\"address\":" << hex32(access.address)
               << ",\"detail\":" << json_string(access.detail);
        break;
      }
    }
    report << '}';
  } else if (reason == "guest_interrupt_delivery_required") {
    // No access was rejected: the model stopped at the instruction boundary
    // where hardware would have vectored. Report the boundary PC and the INTC
    // bank-0 masked-pending register the guest dispatcher would have read.
    report << "{\"pc\":" << hex32(main.pc) << ",\"cycle\":" << scheduler.cycle()
           << ",\"access\":\"interrupt\",\"address\":" << hex32(0xbc300000U)
           << ",\"detail\":" << json_string(detail) << '}';
  } else {
    report << "null";
  }
  report << ",\"main\":";
  cpu_json(report, main);
  report << ",\"media_engine\":";
  cpu_json(report, me);
  report << ",\"memory_sha256\":" << json_string(checkpoint.aggregate_digest.lower_hex())
         << ",\"ram_sha256\":" << json_string(checkpoint.physical_ram_digest.lower_hex())
         << ",\"vram_sha256\":" << json_string(checkpoint.physical_vram_digest.lower_hex())
         << ",\"icache_sha256\":" << json_string(checkpoint.main_instruction_cache_digest.lower_hex())
         << ",\"dcache_sha256\":" << json_string(checkpoint.main_data_cache_digest.lower_hex())
         << ",\"inputs\":[";
  for (std::size_t i = 0; i < handoff.images.size(); ++i) {
    if (i != 0U) report << ',';
    const auto& image = handoff.images[i];
    report << "{\"path\":" << json_string(image.path.u8string())
           << ",\"sha256\":" << json_string(image.digest)
           << ",\"address\":" << hex32(image.address)
           << ",\"size\":" << image.size << ",\"evidence\":" << json_string(image.evidence)
           << ",\"kind\":" << json_string(image.reboot_prx ? "reboot_prx" :
                (image.personalized ? "personalized_image" : "image"))
           << ",\"personalized_sha256\":" << json_string(image.installed_digest)
           << ",\"relocated_identity\":" << json_string(image.relocated_identity)
           << ",\"segments\":[";
    for (std::size_t index = 0; index < image.segments.size(); ++index) {
      if (index != 0U) report << ',';
      const auto& segment = image.segments[index];
      report << "{\"address\":" << hex32(segment.runtime_address)
             << ",\"size\":" << segment.bytes.size()
             << ",\"file_size\":" << segment.file_size
             << ",\"sha256\":" << json_string(crypto::sha256(segment.bytes).lower_hex()) << '}';
    }
    report << "]}";
  }
  report << "],\"personalization\":";
  if (handoff.personalization.has_value()) {
    const auto& seed = *handoff.personalization;
    report << "{\"identity\":" << json_string(seed.identity)
           << ",\"xor_source_sha256\":" << json_string(seed.xor_image_digest)
           << ",\"xor0_offset\":" << seed.xor0_offset
           << ",\"xor1_offset\":" << seed.xor1_offset
           << ",\"evidence\":" << json_string(seed.evidence)
           << ",\"transform\":\"forward signcheck in memory before kernel boot\"}";
  } else {
    report << "null";
  }
  report << ",\"kirk_runtime\":";
  if (kirk != nullptr) {
    const auto& config = kirk->config();
    report << "{\"command8_latency_cycles\":" << config.command8_latency_cycles
           << ",\"timing_evidence\":" << json_string(config.timing_evidence)
           << ",\"command11_latency_cycles\":"
           << (config.command11_latency_cycles.has_value() ? std::to_string(*config.command11_latency_cycles) : "null")
           << ",\"command11_timing_evidence\":" << json_string(config.command11_timing_evidence)
           << ",\"command17_latency_cycles\":"
           << (config.command17_latency_cycles.has_value() ? std::to_string(*config.command17_latency_cycles) : "null")
           << ",\"command17_timing_evidence\":" << json_string(config.command17_timing_evidence)
           << ",\"initialization_evidence\":" << json_string(config.initialization_evidence)
           << ",\"mesh_identity\":" << json_string(config.mesh_identity)
           << ",\"mesh_sha256\":" << json_string(kirk->mesh_digest())
           << ",\"checkpoint_sha256\":" << json_string(crypto::sha256(kirk->checkpoint()).lower_hex())
           << ",\"delivered_events\":" << delivered_events;
    report << ",\"command7_latency_cycles\":"
           << (config.command7_latency_cycles.has_value() ? std::to_string(*config.command7_latency_cycles) : "null")
           << ",\"command1_latency_cycles\":"
           << (config.command1_latency_cycles.has_value() ? std::to_string(*config.command1_latency_cycles) : "null")
           << ",\"static_key_profile\":";
    if (handoff.kirk_static_runtime.has_value()) {
      const auto& input = *handoff.kirk_static_runtime;
      report << "{\"path\":" << json_string(input.path.u8string())
             << ",\"size\":32,\"sha256\":" << json_string(input.digest)
             << ",\"profile_identity\":" << json_string(input.profile_identity)
             << ",\"evidence\":" << json_string(input.evidence)
             << ",\"timing_evidence\":" << json_string(input.timing_evidence) << '}';
    } else {
      report << "null";
    }
    const auto state = kirk->diagnostic_state();
    if (handoff.kirk_command15_capture.has_value()) {
      const auto& capture = *handoff.kirk_command15_capture;
      report << ",\"command15_capture\":{\"path\":" << json_string(capture.path.u8string())
             << ",\"size\":56,\"sha256\":" << json_string(capture.digest)
             << ",\"profile_identity\":" << json_string(capture.profile.profile_identity)
             << ",\"evidence\":" << json_string(capture.profile.evidence_identity)
             << ",\"latency_cycles\":" << capture.profile.latency_cycles
             << ",\"timing_evidence\":" << json_string(capture.profile.timing_evidence)
             << ",\"consumed\":" << (state.command15_captured_profile_consumed ? "true" : "false")
             << ",\"seeded_state_identity\":" << json_string(state.command15_captured_seeded_state_identity)
             << ",\"limitation\":\"one captured transaction; opaque RNG state; no general PRNG model\"}";
    }
    report << ",\"programmed\":{\"command\":"
           << (state.command_valid ? std::to_string(state.programmed_command) : "null")
           << ",\"source\":"
           << (state.source_valid ? hex32(state.programmed_source) : "null")
           << ",\"destination\":"
           << (state.destination_valid ? hex32(state.programmed_destination) : "null")
           << "},\"rejected_command15_input\":";
    // Diagnostic host inspection only: never perform a guest load or DMA read,
    // which could change cache state or require a device-side admission. This
    // captures the physical backing, not a potentially dirty CPU cache alias.
    const auto& backing = memory.physical_ram();
    constexpr std::size_t command15_input_size = 0x1cU;
    const auto input_offset = static_cast<std::uint64_t>(state.programmed_source) -
                              mem::kMainRamPhysicalBase;
    const bool command15_start_rejected =
        reason == "memory_access_rejected" && !trace.empty() &&
        state.command_valid && state.programmed_command == 15U &&
        state.source_valid && state.destination_valid && !state.pending &&
        std::any_of(trace.back().accesses.begin(), trace.back().accesses.end(),
                    [](const auto& access) {
                      return !access.accepted && access.kind == "store" &&
                             access.address == 0xbde0000cU && access.size == 4U &&
                             access.value == 1U && access.detail ==
                                 "exact captured command-15 trace profile required";
                    });
    if (command15_start_rejected &&
        input_offset <= backing.size() &&
        command15_input_size <= backing.size() - input_offset) {
      const auto* input = backing.data() + static_cast<std::size_t>(input_offset);
      std::string input_hex;
      constexpr char digits[] = "0123456789abcdef";
      for (std::size_t i = 0; i < command15_input_size; ++i) {
        input_hex.push_back(digits[input[i] >> 4U]);
        input_hex.push_back(digits[input[i] & 15U]);
      }
      report << "{\"view\":\"physical Main RAM backing; diagnostic only, no DMA admitted\""
             << ",\"physical_address\":" << hex32(state.programmed_source)
             << ",\"size\":" << command15_input_size
             << ",\"sha256\":"
             << json_string(crypto::sha256(input, command15_input_size).lower_hex())
             << ",\"hex\":" << json_string(input_hex) << '}';
    } else {
      report << "null";
    }
    report << ",\"state\":{\"bound\":" << (state.bound ? "true" : "false")
           << ",\"fatal_model_error\":" << (state.fatal_model_error ? "true" : "false")
           << ",\"fatal_model_error_code\":" << state.fatal_model_error_code
           << ",\"status_pattern\":" << state.status_pattern
           << ",\"result_valid\":" << (state.result_valid ? "true" : "false")
           << ",\"result\":" << (state.result_valid ? std::to_string(state.result) : "null")
           << ",\"pending\":";
    if (state.pending) {
      report << "{\"transaction_id\":" << state.pending_transaction_id
             << ",\"deadline\":" << state.pending_deadline
             << ",\"command\":" << state.pending_command
             << ",\"source\":" << hex32(state.pending_source)
             << ",\"destination\":" << hex32(state.pending_destination) << '}';
    } else {
      report << "null";
    }
    report << '}';
    if (state.async_interface_configured) {
      static const auto stage_name = [](const psprecomp::devices::KirkAsyncStage stage) {
        switch (stage) {
          case psprecomp::devices::KirkAsyncStage::Armed: return "armed";
          case psprecomp::devices::KirkAsyncStage::Started: return "started";
          case psprecomp::devices::KirkAsyncStage::Completed: return "completed";
          case psprecomp::devices::KirkAsyncStage::Acknowledged: return "acknowledged";
          case psprecomp::devices::KirkAsyncStage::Idle: break;
        }
        return "idle";
      };
      report << ",\"async_interface\":{\"profile_identity\":"
             << json_string(state.async_profile_identity)
             << ",\"irq_assert_predicate\":"
             << "\"(status & init_async_processing_pattern) != 0\""
             << ",\"acknowledge_semantics\":\"bitwise clear; status &= ~written\""
             << ",\"stage\":" << json_string(stage_name(state.async_stage))
             << ",\"arm_pattern\":"
             << (state.arm_pattern_valid ? hex32(state.arm_pattern) : "null")
             << ",\"last_completion_status\":" << state.last_completion_status
             << ",\"interrupt_source_bit\":"
             << hex32(psprecomp::devices::kKirkInterruptSourceBit)
             << ",\"interrupt_line_asserted\":"
             << (state.interrupt_line_asserted ? "true" : "false")
             << ",\"interrupt_sink_bound\":"
             << (state.interrupt_sink_bound ? "true" : "false")
             << ",\"error_signal\":"
             << (state.error_signal_valid ? std::to_string(state.error_signal) : "null")
             << '}';
    }
    report << ",\"last_completed_command8\":";
    const auto transaction = kirk->last_completed_command8();
    if (transaction.has_value()) {
      report << "{\"transaction_id\":" << transaction->transaction_id
             << ",\"deadline\":" << transaction->deadline
             << ",\"source\":" << hex32(transaction->source)
             << ",\"destination\":" << hex32(transaction->destination)
             << ",\"input_size\":" << transaction->input_size
             << ",\"output_size\":" << transaction->output_size
             << ",\"input_sha256\":" << json_string(transaction->input_sha256)
             << ",\"output_sha256\":" << json_string(transaction->output_sha256) << '}';
    } else {
      report << "null";
    }
    report << ",\"last_completed_transaction\":";
    const auto completed = kirk->last_completed_transaction();
    if (completed.has_value()) {
      report << "{\"transaction_id\":" << completed->transaction_id
             << ",\"deadline\":" << completed->deadline
             << ",\"command\":" << completed->command
             << ",\"result\":" << completed->result
             << ",\"source\":" << hex32(completed->source)
             << ",\"destination\":" << hex32(completed->destination)
             << ",\"input_size\":" << completed->input_size
             << ",\"output_size\":" << completed->output_size
             << ",\"input_sha256\":" << json_string(completed->input_sha256)
             << ",\"output_sha256\":" << json_string(completed->output_sha256)
             << ",\"curve_parameter_sha256\":" << json_string(completed->curve_parameter_sha256)
             << ",\"public_key_sha256\":" << json_string(completed->public_key_sha256)
             << ",\"static_key_profile_identity\":" << json_string(completed->static_key_profile_identity)
             << ",\"static_key_evidence_identity\":" << json_string(completed->static_key_evidence_identity)
             << ",\"command7_key_sha256\":" << json_string(completed->command7_key_sha256)
             << ",\"command1_key_sha256\":" << json_string(completed->command1_key_sha256)
             << ",\"captured_profile_identity\":" << json_string(completed->captured_profile_identity)
             << ",\"captured_evidence_identity\":" << json_string(completed->captured_evidence_identity)
             << ",\"captured_seeded_state_identity\":" << json_string(completed->captured_seeded_state_identity)
             << '}';
    } else {
      report << "null";
    }
    report << '}';
  } else {
    report << "null";
  }
  report << ",\"boot_data_window\":";
  if (handoff.boot_data_window.has_value()) {
    const auto& window = *handoff.boot_data_window;
    report << "{\"physical_base\":" << hex32(mem::kPostIplBootDataWindowPhysicalBase)
           << ",\"size\":" << window.size
           << ",\"initial_sha256\":" << json_string(window.digest)
           << ",\"path\":" << json_string(window.path.u8string())
           << ",\"profile_identity\":" << json_string(window.profile_identity)
           << ",\"evidence\":" << json_string(window.evidence) << '}';
  } else {
    report << "null";
  }
  report << ",\"boot_data_scratch\":";
  if (handoff.boot_data_scratch.has_value()) {
    const auto& scratch = *handoff.boot_data_scratch;
    report << "{\"physical_base\":" << hex32(mem::kPostIplBootDataWindowPhysicalBase + scratch.offset)
           << ",\"size\":" << scratch.size
           << ",\"profile_identity\":" << json_string(scratch.profile_identity)
           << ",\"evidence\":" << json_string(scratch.evidence_identity)
           << ",\"initial_bytes_known\":false,\"initialization\":\"guest or device writes only; unknown reads reject\"}";
  } else {
    report << "null";
  }
  report << ",\"initial_seed_words\":[";
  for (std::size_t i = 0; i < handoff.seed_words.size(); ++i) {
    if (i != 0U) report << ',';
    const auto& seed = handoff.seed_words[i];
    report << "{\"address\":" << hex32(seed.address)
           << ",\"value\":" << hex32(seed.value)
           << ",\"previous\":\"0x00000000\",\"evidence\":" << json_string(seed.evidence) << '}';
  }
  report << "],\"trace_total\":" << attempts << ",\"trace_dropped\":"
         << (attempts - trace.size()) << ",\"trace\":[";
  bool first = true;
  for (const auto& record : trace) {
    if (!first) report << ',';
    first = false;
    report << "{\"sequence\":" << record.sequence << ",\"before\":";
    cpu_json(report, record.before);
    report << ",\"accesses\":[";
    for (std::size_t i = 0; i < record.accesses.size(); ++i) {
      if (i != 0U) report << ',';
      const auto& access = record.accesses[i];
      report << "{\"kind\":" << json_string(access.kind) << ",\"address\":" << hex32(access.address)
             << ",\"size\":" << access.size << ",\"value\":" << hex32(access.value)
             << ",\"accepted\":" << (access.accepted ? "true" : "false")
             << ",\"detail\":" << json_string(access.detail) << '}';
    }
    report << "]}";
  }
  report << "]}\n";
  fs::create_directories(output);
  write_text(output / "last_run_report.json", report.str());
  write_text(output / "dispatch_misses.log",
             "{\"schema\":\"psprecomp.dispatch-misses.v1\",\"engine\":\"interpreter\","
             "\"compiled_dispatch_active\":false,\"records\":[]}\n");
  std::cout << "{\"report\":" << json_string((output / "last_run_report.json").u8string())
            << ",\"stop_reason\":" << json_string(reason) << ",\"pc\":" << hex32(main.pc)
            << ",\"retired_instructions\":" << retired << "}\n";
  PspllrPathReport::interpretedInstructions = retired;
  return reason == "instruction_budget" ? 3 : 2;
}
}  // namespace

int main(int argc, char** argv) {
  struct PathReport {
    PathReport() { Write("startup"); }
    ~PathReport() { Write("exit"); }
    static void Write(const char *phase) {
      std::cerr << "{\"schema\":\"pspllr.lle-path.v1\",\"phase\":\"" << phase
        << "\",\"cpuPolicy\":\"lle\",\"nativeInstructions\":0,\"interpreterInstructions\":"
        << PspllrPathReport::interpretedInstructions
        << ",\"frameStages\":" << PspllrPathReport::frameRecord.JSON()
        << ",\"frameSupport\":\"strict boot has no displayed-frame harness\"}\n";
    }
  } pathReport;
  std::optional<fs::path> output;
  Handoff handoff;
  const auto reject_image_output_aliases = [&]() {
    if (!output.has_value()) return;
    for (const auto& image_path : handoff.declared_image_paths) {
      for (const auto* name : {"last_run_report.json", "dispatch_misses.log"}) {
        const auto target = *output / name;
        if (fs::exists(target) && fs::exists(image_path) &&
            fs::equivalent(target, image_path)) {
          output.reset();
          throw std::runtime_error("diagnostic output aliases a boot image");
        }
      }
    }
  };
  try {
    if (argc == 2 && std::string(argv[1]) == "--help") {
      std::cout << "psp-runtime --handoff PATH --output-dir PATH --budget INSTRUCTIONS\n";
      return 0;
    }
    if (argc != 7 || std::string(argv[1]) != "--handoff" ||
        std::string(argv[3]) != "--output-dir" || std::string(argv[5]) != "--budget") {
      throw std::runtime_error("usage: psp-runtime --handoff PATH --output-dir PATH --budget INSTRUCTIONS");
    }
    output = fs::absolute(fs::u8path(argv[4]));
    fs::create_directories(*output);
    const auto manifest = fs::absolute(fs::u8path(argv[2]));
    for (const auto* name : {"last_run_report.json", "dispatch_misses.log"}) {
      const auto target = *output / name;
      if (fs::exists(target) && (fs::is_symlink(target) || fs::equivalent(target, manifest))) {
        output.reset();
        throw std::runtime_error("diagnostic output aliases an input or symbolic link");
      }
    }
    read_handoff(manifest, handoff);
    // Inspect every resolved image before opening an output, including aliases
    // through hard links and parent-directory junctions. Refusal must preserve
    // the input, so this failure must not publish even an error to that target.
    reject_image_output_aliases();
    write_text(*output / "last_run_report.json",
               "{\"schema\":\"psprecomp.boot-report.v1\",\"boot_complete\":false,"
               "\"stop_reason\":\"starting\"}\n");
    write_text(*output / "dispatch_misses.log",
               "{\"schema\":\"psprecomp.dispatch-misses.v1\",\"engine\":\"interpreter\","
               "\"compiled_dispatch_active\":false,\"records\":[]}\n");
    const auto budget = static_cast<std::size_t>(number(argv[6], 1000000000U));
    if (budget == 0U) throw std::runtime_error("instruction budget must be nonzero");
    return run(std::move(handoff), *output, budget);
  } catch (const std::exception& error) {
    try {
      reject_image_output_aliases();
    } catch (const std::exception& alias_error) {
      std::cerr << "{\"error\":" << json_string(alias_error.what()) << "}\n";
      return 1;
    }
    if (output.has_value()) {
      try {
        write_text(*output / "last_run_report.json",
                   "{\"schema\":\"psprecomp.boot-report.v1\",\"boot_complete\":false,"
                   "\"stop_reason\":\"input_rejected\",\"detail\":" + json_string(error.what()) + "}\n");
      } catch (const std::exception& report_error) {
        std::cerr << "{\"report_error\":" << json_string(report_error.what()) << "}\n";
      }
    }
    std::cerr << "{\"error\":" << json_string(error.what()) << "}\n";
    return 1;
  }
}
