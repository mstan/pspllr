# InterruptMan control-register initialization, 2026-09-07

Status: source-compatible control12/control14/control15/control16 storage is
implemented and replayed in the canonical firmware path. No XMB exists.

## Actual firmware boundary

`build-recovery/boot-cache1b-root/last_run_report.json` has SHA-256
`db2b067f3594082ca0daad5c9a606c6ee24fa63a22174a3c7ac4771a08bd4f51`.
Two public runs produce identical report and execution-identity bytes.
After 13,759,502 retired instructions and 14,063,684 Main active cycles,
`CTC0 v1,14` (`0x40c37000`) at `0x88023e0c` rejects with
`CTC0 control index is outside the ExceptionMan init profile`.
The value is `v1=0x88028400`; no delay slot or architectural exception is pending.
Main is kernel, IRQ latch valid and disabled, no LL reservation, Status zero,
Config `0x480`, and valid zero TagLo/TagHi.

The owning file is `../dumps/firmware661/out/F0/kd/interruptman.prx`, 15,884 bytes,
SHA-256 `0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f`.
Its first ELF program header has file offset `0xc0`, virtual address zero,
file/memory size `0x36d0`, RX flags, and alignment `0x40`. At loaded text base
`0x88022d00`, file offset `0x11cc` maps to PC `0x88023e0c`. Root checked the
raw word and the loaded instruction trace independently.

| PC | Loaded word | Firmware action |
|---|---|---|
| `0x88023e00` | `0x40c06800` | Clear control13, the existing interrupt-context latch |
| `0x88023e04` | `0x3c048803` | Form high part of the kernel stack address |
| `0x88023e08` | `0x24838400` | Form `v1=0x88028400` using signed low immediate |
| `0x88023e0c` | `0x40c37000` | Write kernel stack address to control14 |
| `0x88023e10` | `0x40c07800` | Next static instruction: clear control15 |

The final row is statically present at file offset `0x11d0`; it has not yet
executed in the accepted control14-off run. The stack address is within the
module's writable data/BSS segment, which starts at loaded `0x88026400` and
has memory size `0x3300`.

## Primary source ownership

Local uOFW revision `5e192e75a83d043d5a65db21128d62758e5741f5` documents the
matching source sequence:

| Source | SHA-256 | Relevant content |
|---|---|---|
| `../refs/uofw/include/common/cop0.h` | `cf0e204c434eb12ea0c1d23b2cb9b5a9720fadea0371b64ecfa20624501b3f60` | Controls 13/14/15 are interrupt context, kernel stack, user stack; control16 is TCB |
| `../refs/uofw/src/kd/interruptman/interruptman.c` | `1332c73f52042fcfeb5cc7a753e63f143c84614a7637713307b6bc639614ca88` | `IntrManInit`, lines 120–128, suspends IRQs and writes control13 zero, control14 `g_stackTop`, control15 zero |
| `../refs/uofw/src/kd/interruptman/start.S` | `fcecdeed77189d428da6314622a4f36119bafb69ee73ca2bf155f8feaf80bfcb` | Interrupt entry reads control14 into `sp`; later context paths update stack controls |

These sources explain firmware ownership. Writing control14 does not justify
having the host switch stacks or implement an interrupt handler. The guest
handler contains the instructions that read the saved pointer and operate on
guest memory when that later path is qualified.

## Read-only physical consistency evidence

Root ran only `ver`, `cop0`, and `modinfo 0x002AD15B` on the connected PSP-1000
running 6.60 ME-1.6. No control-register writes or probe modules were used.
The raw logs are in
`../psp-probe-host/interruptman-control14-20260907-01/`.
Their original bytes are preserved as escaped ASCII in
[HW-COP0-INTERRUPTMAN-INIT-20260907.json](hardware-results/HW-COP0-INTERRUPTMAN-INIT-20260907.json).

| Log | SHA-256 |
|---|---|
| `cop0.log`, 1,210 bytes | `2045e1d33338e636b474750216846284e9fb47e5a268ae7e523b1d7c4b6653af` |
| `interruptman-module.log`, 274 bytes | `9f0fec2c2231eaf401fd0cdae0e2abdea033b7f0d9d01dc5d1cfda249657d87b` |
| `version.log`, 16 bytes | `ed8fd70b2fe07b3b8c8bf695b742c8b6d853514419eb984c474b56e03af56484` |

| Index | CXC0 control bank | MXC0 data bank |
|---|---|---|
| 14 | `0x8809ae00` | `0x8821e29c` |
| 15 | `0x00000000` | `0x31040125` |

The live InterruptMan has text base `0x88022d00`, entry `0x88023de8`, text size
`0x36d0`, and writable segment base/size `0x88026400/0x3300`, matching the guest
mapping. This is consistency evidence across the live 6.60 and guest 6.61
firmware environments. The live control14 value is later firmware context;
it must not be used as a guest reset seed or substituted for the guest's own
initialization value.

## Bounded implementation decision

The proposed separate profile is `interruptman-main-cop0-init-v1`, with explicit
control14/control15 values and validity. Both remain invalid until firmware
writes them. Admit source-compatible value storage for CTC0 control14 with a
nonzero word-aligned pointer and control15 with zero, only for Main kernel,
explicitly disabled IRQ latch, no LL, and no pending exception or EXL/ERL.
This is a value-form qualification, independent of guest PC or source GPR.
The broader aligned-pointer form is a functional storage inference from the
firmware, not a measured hardware write-mask claim.

Keep this profile separate from the ExceptionMan profile. Preserve default-off
reports and diagnostics, COP0 data/control bank separation, CPU/checkpoint
identity, and refusal of compiled execution while the new profile is bound.
No host kernel-service implementation, stack allocation, register seed, or
automatic stack switch is introduced.

CFC0 control14/15, nonzero control15, user/ME/LL forms, reset state, write
masks, hazard timing, interrupt/NMI delivery, and complete context switching
remain unqualified. A writable hardware experiment is not needed for these
first guest-owned storage writes; any later behavior that depends on unknown
readback or delivery semantics requires another evidence pass. The first-XMB
goal remains open.

## Control12 and control16 follow-on, 2026-09-08

The canonical replay first reaches `CTC0 v1,control12` at `0x88025cbc` and
then `CTC0 t9,control16` (`0x40d98000`) at `0x88040c54`. The latter stores
`0x8804b7dc`; the source names control16 `COP0_CTRL_TCB`. The runtime keeps
both as guest-written raw values with explicit validity and admits CFC0 only
after its corresponding guest write. It does not infer a reset value, stack
switch, interrupt delivery, or TCB layout.

Native executor and checkpoint tests pass. The independently reproduced
canonical report is `build-recovery/boot-count-timer-root-07/last_run_report.json`,
SHA-256 `1811cebc84362738cce0d8fcaffff17c4b21bb42475a87d28f768dbe8f71f202`.
It advances to the SystemTime MMIO frontier at `0x8803ce74`; the next access is
outside this control-register result.

## Runtime validation checkpoint

Root corrected execution-handler placement and restored the unchanged
ExceptionMan guard before accepting the CPU draft. Main and ME compiled
dispatch preflight rejects the new profile. Equality/checkpoint comparison
includes the profile, both values and their validity. Native trace/report
fields are conditional, preserving the default-off bytes.

The exact firmware CTC0 words execute in the native synthetic test. Both CFC0
reads still reject, including after writes. Guard tests cover privilege, IRQ
validity/state, LL, pending exception, EXL/ERL and invalid values; ME rejects
at the earlier decoder profile gate. Delay-slot retirement and data-bank EPC
separation pass. The focused native/public/CPU/dispatcher/checkpoint suite
passes five CTests in 30.65 seconds. Root's two canonical report and identity
files are byte-identical; disabling only this profile preserves the prior
control14 rejection report. Current command and hashes are in
[BOOT_RECOVERY.md](BOOT_RECOVERY.md). The full RuntimeOnly suite passes 86
active tests in 580.58 seconds, followed by the newly registered INTC-frontier
check in 27.86 seconds. All 87 current active tests are covered. The runtime
binary remains byte-identical to the one used in the public runs.
