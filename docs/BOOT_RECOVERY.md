# Interpreter-first firmware bring-up

This document supplies canonical commands, input contracts and checkpoint
evidence. **[PLAN.md](../PLAN.md) is the sole authoritative execution plan and
burndown**; central Beads mirrors its queue. Earlier checkpoints below preserve
regression evidence and do not define current priorities.

## Route boundary

The commands and checkpoints in this document belong to the strict firmware
research route. They preserve real guest firmware ownership, structured
unsupported errors and fail-closed device behavior; they do not claim a native
VSH or XMB frame. The native product route is launched separately and is being
staged around explicit VSH and AOT/HLE service contracts. It must preserve
guest pointer, allocation, caller-observable memory ordering and memory-range
ownership. Implemented NID dispatcher services are allowed in the product route;
fabricated success and hidden fallback to unsupported strict behavior are not.
Route selection is compile/link-time; separate built executables may be launched,
with no live HLE/LLE switching.

The qualified Jpcsp run remains an external compatibility floor and developer
oracle. It does not change the strict checkpoints or establish native product
completion. GPL oracle code is excluded from shipping targets; compliant LGPL
dependencies require a license review and applicable relinking/replacement
obligations.

## Last reviewed strict checkpoint (2026-09-21)

The last reviewed strict handoff is
`build-step7-review/boot-memlmd-buffers-20260921-01/handoff.txt`.
[PLAN.md](../PLAN.md) records its command-17 destination rejection and exact
report identity. The complete pre-pivot work is preserved at commit `69e9d47`
and tag `checkpoint/pre-native-pivot-20261020`; that unfinished KIRK admission
is explicitly unvalidated. Tag `checkpoint/pre-native-pivot-reviewed-20261020`
identifies the reviewed base `8747fc4` used by the native strategy branch.

The October 20 strict replay attempt could not load the handoff's now-missing
`dumps/firmware661/out/PSARDUMPER/reboot_01g.bin`. It is an unavailable input,
not a passing regression. Native caller-service instructions and their current
limits are in [NATIVE_SERVICES.md](NATIVE_SERVICES.md).

## Historical canonical command (2026-09-11)

From the repository root, the independently repeated scratch-enabled run is:

```powershell
& 'C:\msys64\mingw64\bin\ninja.exe' -C build-step7-review psp-runtime
& '.\build-step7-review\runtime\psp-runtime.exe' --handoff build-step7-review/boot-memlmd-scratch-01/handoff.txt --output-dir build-step7-review/boot-memlmd-scratch-replay --budget 30000000
```

This executes real firmware through 73 completed KIRK jobs, then rejects the
firmware cache helper's `CACHE 0x1b` at PC `0x88000960`, targeting `0xbfc00a00`:
20,647,417 instructions and 21,206,019 cycles. The two accepted reports and input
hashes are recorded in [the integration record](reference-results/MEMLMD-SCRATCH-INTEGRATION-20260911.json).
Exit code 1 at this canonical execution boundary is expected. There is no PSPRecomp XMB frame.

The handoff adds one explicit, single-use hardware-captured command-15 tuple
and the source-bounded A00..B63 writable scratch range. Its bytes begin unknown
and become readable only after guest or device writes; the gap from 400..9ff
stays unmapped. The public launcher accepts this through
`-BootDataScratchProfile memlmd-01g-a00-guest-written-scratch-v1` and explicit
`-BootDataScratchEvidence`, alongside the existing staged boot-data input.

The command-15 [capture record](hardware-results/HW-KIRK-CMD15-CANONICAL-INPUT-20260911.md)
documents physical input, output and opaque RNG-state limits. Recreating that
profile uses `tools/psp/kirk_cmd15_seed_probe/prepare_captured_profile.py`; the
public launcher accepts it through `-KirkCmd15Profile` / `--kirk-cmd15-profile`.
Without this opt-in input the original command-15 start still rejects.

For a fresh native build, use the foundation runtime configuration in
`build-step7-review`, with native compiler/CMake/Ninja executables under
`C:\msys64\mingw64\bin`. Preserve `build-recovery` as historical evidence; its
stale build state is not the current validation build.

The following sections are historical checkpoints, not the current frontier.

## Historical root: enabled-latch CACHE1B reaches LoadCore CACHE4 (2026-09-08)

The current replay admits the hardware-qualified CACHE1B form while the
interrupt-control latch is valid and enabled. It stops at LoadCore
`CACHE 0x04,0(v1)` (`0xbc640000`) at `0x8801e4ac`, with `v1=0`, after
**18,261,208 retired instructions / 18,733,744 cycles**. The cache access is
rejected before effects because selector 4 is still qualified only with a
disabled latch. This is a Step 7 dependency; Step 7 remains 1/4 gates and no
XMB frame exists.

Reproduce the current checkpoint from the recorded handoff:

```powershell
.\build-recovery\runtime\psp-runtime.exe --handoff build-recovery\boot-count-timer-root-12\handoff.txt --output-dir build-recovery\boot-cache1b-enabled-root-13 --budget 30000000
```

The recorded handoff SHA-256 is
`a876c0a07637719dd7102594901efeaa5b4a1d3674399a4f89a2adc969af1f90`; the
report SHA-256 is
`0003101f6df99bf77c6e90c834a6a8e6b141ba7ac753fc4319d4628d919b8252`.
The hardware basis and limits are in
[HW-CACHE1B-ENABLED-LATCH-20260908.md](hardware-results/HW-CACHE1B-ENABLED-LATCH-20260908.md).

## Historical checkpoint: InterruptMan Status IM profile reaches Count write (2026-09-08)

The opt-in `interruptman-main-cp0-status-im-v1` profile is now the current
Status checkpoint. It is bound to the accepted Status IM hardware evidence in
[CP0_STATUS_IM_RESULTS.md](CP0_STATUS_IM_RESULTS.md) and
[HW-CP0-STATUS-IM-20260908.json](hardware-results/HW-CP0-STATUS-IM-20260908.json):
raw size 704, SHA-256
`da837e824be02fa5024befefc8eb0390d7c012863041482059d34260c5654b3a`. The
capture qualifies only Main-kernel IM-byte data-path readback for the two
InterruptMan forms, with no live LL, no pending exception/IP, and an explicit
disabled IRQ latch. It does not claim IRQ delivery, arbitrary Status behavior,
Count, Compare, user mode, or Media Engine behavior.

Root independently ran the public Status-on command twice from source revision
`fbbb4142d0157f2ea1ff8811b0913d35a08bf40b` with dirty working-tree state. Both
runs produced identical report and identity bytes using native runtime SHA-256
`3d0b56d13f5e9171d5663fe9548fd8c3391e0fa7c536bed6571a602faca916de`. The two
real 6.61 Status writes and readbacks pass: the caller reaches
`MTC0 a3,Status` at `0x88023ef4`, word `0x40876000`, for
`(old & 0xffff00ff) | 0x400`, then `sceKernelEnableIntr(67)` reaches the
`old | 0x8000` write. Execution now stops at `MTC0 zero,Count` at `0x88023f00`,
word `0x40804800`, after **13,780,433 retired instructions / 14,084,801 Main
active cycles**. Final Main Status is `0x00008400`, Cause is `0x00000000`, the
Status readback hazard marker is clear, LL is invalid, the interrupt-control
latch is valid and disabled, and all 32 KIRK transactions complete. No XMB frame
exists.

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -Cp0Register24Seed 0xec400000 -Cache14Profile psp-1000-hw-cache14-20260906 -Cache18Profile psp-1000-hw-cache18-20260906 -IcacheIndexProfile psp-1000-hw-icache-index-20260906 -Cache4Profile psp-1000-hw-cache4-20260907 -RamConfigurationSeed 0x30000001 -MemoryProtectionProfile stage3-01g-661-main-kernel-cf-v1 -MemoryStartupProfile sysmem-01g-no-extended-partitions-v1 -CountClockProfile psp-1000-main-active-count-functional-v1 -CountSeed 0x4b1e58f0 -CountSeedEvidence 'first live HW-CP0-COUNT-001-20260907 sample projected onto handoff active-cycle epoch0; arbitrary compatibility seed; not cold reset or upstream boot Count' -ExceptionControlProfile exceptionman-main-cop0-init-v1 -Budget 30000000 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys' -StatusImProfile interruptman-main-cp0-status-im-v1 -OutputDirectory build-recovery/boot-status-final-root-v2 -Cache1aProfile psp-1000-hw-cache1a-20260907 -NmiInitProfile exceptionman-01g-nmi-init-ack-v1 -Cache8Profile psp-1000-hw-cache8-unaligned-20260907 -Cache1bProfile psp-1000-hw-cache1b-20260907 -InterruptControlProfile interruptman-main-cop0-init-v1 -IntcInitProfile interruptman-01g-intc-init-v1
```

Root's repeated Status-on artifacts in `build-recovery/boot-status-final-root-v2`:

| Artifact | SHA-256 |
|---|---|
| Report | `87f1f1dd0ec5326b9d58622b3cc7987d36300eb3c336e1f6791100bc79eb83b0` |
| Execution identity | `e3e086d2e91d7f877c3d9960ecc221cb704e394c179af9da5e33e9e70313946a` |
| Native runtime | `3d0b56d13f5e9171d5663fe9548fd8c3391e0fa7c536bed6571a602faca916de` |

Runtime integration is committed in `888dc66`. The recorded identity describes
the validation checkout; source revision metadata changes after commits.
The [runtime integration record](reference-results/STATUS-IM-INTEGRATION-20260908.json)
pins the final binary and evidence. Root reproduced the normal build, nine
focused/regression CTests and both Status frontier CTests; no broader new
full-suite run is claimed. The next reached runtime issue is `beads-tud.29`: Count writes and
the required Compare/timer behavior. Full step 6 remains unfinished.

## Preserved Status-IM-profile-off checkpoint: InterruptMan Status rejection (2026-09-07)

Omitting `-StatusImProfile` and using
`-OutputDirectory build-recovery/boot-status-final-off-root-v2` preserves the
historical/profile-off boundary. That run reproduces report SHA-256
`377dabdeb41dbeb078dc3a7ba70f52d50fdd3d9ef5316df4ac6a6b894ce4c33a` and stops
at `MTC0 a3,Status` at `0x88023ef4`, word `0x40876000`, after **13,780,365
retired instructions / 14,084,733 Main active cycles**. It remains useful as a
regression for the default-off profile and no longer defines the current
frontier.

## Preserved measured-offset-off checkpoint: InterruptMan containing-line CACHE8 (2026-09-07)

The separate `interruptman-01g-intc-init-v1` device profile admits the three
source-pinned startup INTC writes. Each bank starts unknown and becomes known
only when the guest writes it; the literal write values are reported separately
from the functional disabled-enable state. Firmware retains ownership of
initialization. Reads, other masks/registers, interrupt delivery and reset state
remain unqualified. See [INTC evidence and limits](INTC_INIT_RESULTS.md).

Two public runs have identical report and identity bytes after **13,777,735
instructions / 14,081,917 Main active cycles**, advancing 33 instructions.
All three banks are valid, with last writes `0x2000000f`, zero, zero and logical
enabled masks zero. All 32 KIRK transactions complete. The next rejected
instruction is `CACHE 8,0(a0)` at `0x88024948`, word `0xbc880000`, operating
on `0x88023168` (line offset `0x28`). The existing aligned-only CACHE8 policy
rejects this operand before effects. No XMB frame exists.

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -Cp0Register24Seed 0xec400000 -Cache14Profile psp-1000-hw-cache14-20260906 -Cache18Profile psp-1000-hw-cache18-20260906 -IcacheIndexProfile psp-1000-hw-icache-index-20260906 -Cache4Profile psp-1000-hw-cache4-20260907 -RamConfigurationSeed 0x30000001 -MemoryProtectionProfile stage3-01g-661-main-kernel-cf-v1 -MemoryStartupProfile sysmem-01g-no-extended-partitions-v1 -CountClockProfile psp-1000-main-active-count-functional-v1 -CountSeed 0x4b1e58f0 -CountSeedEvidence 'first live HW-CP0-COUNT-001-20260907 sample projected onto handoff active-cycle epoch0; arbitrary compatibility seed; not cold reset or upstream boot Count' -ExceptionControlProfile exceptionman-main-cop0-init-v1 -Budget 30000000 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys' -OutputDirectory build-recovery/boot-intc-root -Cache1aProfile psp-1000-hw-cache1a-20260907 -NmiInitProfile exceptionman-01g-nmi-init-ack-v1 -Cache8Profile psp-1000-hw-cache8-20260907 -Cache1bProfile psp-1000-hw-cache1b-20260907 -InterruptControlProfile interruptman-main-cop0-init-v1 -IntcInitProfile interruptman-01g-intc-init-v1
```

Root's repeated artifacts in `build-recovery/boot-intc-root`:

| Artifact | SHA-256 |
|---|---|
| Report | `f308f382fb555ee7c72cca850cb9d40d5023aef4477c85fe34a18b526c5e999e` |
| Execution identity | `9cddcd9d4c0a92e9289f5d933c7bcd478ea988b5e9ad07641e8141a674061913` |
| Runtime | `e94bf3166e53cf5c02c467f8a677aaa84cdac0290c4532ba636726226af8113e` |
| Handoff | `8cdb4aa992e76e2245a7bc26cd9087117bb3ab747764aea3f0ed61f3433dc409` |
| Handoff evidence | `2c10e8d2b2dcc3c41b3e0d43c89f396121edd6723786408890adf4fe43b791e8` |

Source revision during these runs was `9d2946a`, dirty while the reviewed
INTC integration was under test. Native boot (14.78 seconds), public derivation
(11.55 seconds), and corrected memory rejection/route checks (13.54 seconds)
pass. The full RuntimeOnly suite passes 87 active CTests in 612.44 seconds
(629.27 seconds including build). Root corrected the new frontier draft's
missing mode admission and two shared cycle expectations; that test passes
in 28.77 seconds. The preserved INTC-off frontier passes again in 29.79
seconds. All 88 current active registrations are covered; one manual evidence
matrix remains disabled. The native hash is unchanged. Validation records:
`build-recovery/intc-root-full-build.log` and `intc-root-validation.json`.

Omitting only `-IntcInitProfile`, with a separate output directory, reproduces
the prior INTC-store report `ebcf3a04...` below byte for byte. Root's off run is
`build-recovery/boot-intc-off-root`, identity
`31578025ec2323b734ee1666a20aced16eae116a928545b2d40e7890da0692b4`.

The connected PSP has now supplied the missing CACHE8 offset evidence:
48 physical rows at offsets `0/0x28/0x3c` support containing-line hit
invalidation and miss/no-fill, preserving same-index/off-index I controls and
dirty D controls. Raw SHA-256:
`00634e246a5adef9c7ae8639001ee93f2d1ec970e284f3d383e184879af2ba56`.
Probe source is committed in `f544344`; hardware is unloaded with baseline
module/free-memory state restored. Capture documentation is committed in `43d2c68`;
`beads-tud.20` owns a separate measured-offset runtime policy. The existing
aligned policy remains unchanged while that extension is reviewed.

## Preserved INTC-off checkpoint: control14/control15 initialization (2026-09-07)

The separate `interruptman-main-cop0-init-v1` profile lets firmware initialize
its own control14 kernel-stack pointer and control15 zero user-stack state.
Both begin invalid; guest CTC0 writes establish their values. This is a
source-compatible storage inference, with live PSP evidence used only for
consistency. See [the control-register evidence](INTERRUPT_CONTROL_RESULTS.md).

Two public runs advance by **18,200 instructions**, stopping identically after
**13,777,702 instructions / 14,081,884 Main active cycles**. The first rejected
access is InterruptMan `SW v0,8(at)` at `0x88023d3c`, word `0xac220008`, writing
`0x2000000f` to `0xbc300008`. The final PC is the architectural bus-exception
vector `0x88021440`; EPC retains the rejected instruction. All 32 KIRK
transactions complete. No XMB frame exists. `beads-tud.19` owns the reached
[INTC initialization](INTC_INIT_RESULTS.md).

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -Cp0Register24Seed 0xec400000 -Cache14Profile psp-1000-hw-cache14-20260906 -Cache18Profile psp-1000-hw-cache18-20260906 -IcacheIndexProfile psp-1000-hw-icache-index-20260906 -Cache4Profile psp-1000-hw-cache4-20260907 -RamConfigurationSeed 0x30000001 -MemoryProtectionProfile stage3-01g-661-main-kernel-cf-v1 -MemoryStartupProfile sysmem-01g-no-extended-partitions-v1 -CountClockProfile psp-1000-main-active-count-functional-v1 -CountSeed 0x4b1e58f0 -CountSeedEvidence 'first live HW-CP0-COUNT-001-20260907 sample projected onto handoff active-cycle epoch0; arbitrary compatibility seed; not cold reset or upstream boot Count' -ExceptionControlProfile exceptionman-main-cop0-init-v1 -Budget 30000000 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys' -OutputDirectory build-recovery/boot-control14-root -Cache1aProfile psp-1000-hw-cache1a-20260907 -NmiInitProfile exceptionman-01g-nmi-init-ack-v1 -Cache8Profile psp-1000-hw-cache8-20260907 -Cache1bProfile psp-1000-hw-cache1b-20260907 -InterruptControlProfile interruptman-main-cop0-init-v1
```

Root's repeated artifacts in `build-recovery/boot-control14-root`:

| Artifact | SHA-256 |
|---|---|
| Report | `ebcf3a04bc424f0b68d47d76b221bee2bf44dbdaeeb2259aeb7835dd0bd27579` |
| Execution identity | `e3fd1a9ef71b216107f6d6e2df5488925da35feeb574a8a8653b56557b9223e1` |
| Runtime | `edb7fbc5d594328b35136ceb3104b498062673ab71ed78e8be3c17acc019728b` |
| Handoff | `aed75ae96a2ce3eb5ddd9107780564800c96c7e01bc2d5adaf29772367773a5f` |
| Handoff evidence | `30bfba1e73d20ddf7e479c7dd554775b9b2c213fb6fa3934966e8b9bf3984cde` |

Source revision during validation was `0694852c52a00e8977f7ce5d440fa55831d37ce3`,
dirty while the reviewed integration was under test. Root built the runtime
and passed five focused CPU, dispatcher, checkpoint, native boot and public
derivation CTests in 30.65 seconds. The full RuntimeOnly suite passes 86
active tests in 580.58 seconds (615.97 seconds including build). Root then
regenerated CMake and passed the new internally repeated INTC-frontier test in
27.86 seconds. All 87 current active registrations are covered; the manual
evidence matrix remains disabled. Logs: `build-recovery/control14-root-full-build.log`
and `control14-root-final-frontier.log`; validation manifest:
`build-recovery/control14-root-validation.json`.

Omitting only `-InterruptControlProfile` and using a separate output directory
preserves report `db2b067f...` below byte for byte. Root's off run is in
`build-recovery/boot-control14-off-root`, with identity
`6d838620c02153b96a5536f50083060817e1c7db6e7eaf9105b172bbb416ea14`.
The new profile's evidence is `interrupt_control_profile_evidence`; the existing
`interrupt_control_evidence` field continues to describe the IRQ latch seed.

## Preserved control14-off checkpoint: after measured CACHE1B (2026-09-07)

The measured `psp-1000-hw-cache1b-20260907` profile advances real firmware by
12,314 instructions to `CTC0 v1,14` at PC `0x88023e0c`, word `0x40c37000`,
with `v1=0x88028400`. Both public runs stop identically after **13,759,502
instructions / 14,063,684 Main active cycles**. The instruction is outside a
delay slot. Main remains kernel, IRQ latch valid and disabled, no live LL,
no pending architectural exception, Config `0x480`, and zero valid Tags.
All 32 KIRK transactions still complete. `beads-tud.17` owns the next control14
evidence and runtime work. No XMB frame exists.

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -Cp0Register24Seed 0xec400000 -Cache14Profile psp-1000-hw-cache14-20260906 -Cache18Profile psp-1000-hw-cache18-20260906 -IcacheIndexProfile psp-1000-hw-icache-index-20260906 -Cache4Profile psp-1000-hw-cache4-20260907 -RamConfigurationSeed 0x30000001 -MemoryProtectionProfile stage3-01g-661-main-kernel-cf-v1 -MemoryStartupProfile sysmem-01g-no-extended-partitions-v1 -CountClockProfile psp-1000-main-active-count-functional-v1 -CountSeed 0x4b1e58f0 -CountSeedEvidence 'first live HW-CP0-COUNT-001-20260907 sample projected onto handoff active-cycle epoch0; arbitrary compatibility seed; not cold reset or upstream boot Count' -ExceptionControlProfile exceptionman-main-cop0-init-v1 -Budget 30000000 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys' -OutputDirectory build-recovery/boot-cache1b-root -Cache1aProfile psp-1000-hw-cache1a-20260907 -NmiInitProfile exceptionman-01g-nmi-init-ack-v1 -Cache8Profile psp-1000-hw-cache8-20260907 -Cache1bProfile psp-1000-hw-cache1b-20260907
```

Root reproduced two identical reports and execution identities under
`build-recovery/boot-cache1b-root`:

| Artifact | SHA-256 |
|---|---|
| Report | `db2b067f3594082ca0daad5c9a606c6ee24fa63a22174a3c7ac4771a08bd4f51` |
| Execution identity | `2f46a4104bd3f91f51fce3c1bf15b8ceaf657de2612e2ebae8d3eaf733033e8f` |
| Runtime | `3783e479768d34655c4cee7e2fb281a0876be47d953ee728b36f679f680aa848` |
| Handoff | `956b60bcd6c3eff14d8ac09f11cdeabe8cd66fc99a52dc895ae8723cc3697334` |

Recorded source revision: `f98b0b97c34a4d1ba73a90a8b8df52ef97641b3e`, dirty
while runtime integration was under review. Probe/evidence commit `f98b0b9`
preserves the [accepted CACHE1B capture](CACHE1B_RESULTS.md). Root's independent
C++ replay matches all 18 rows, 36 CACHE1B operations, and 3,744 observed words.
Focused native/runtime, memory, and public derivation CTests pass in 38.03 seconds.
The full RuntimeOnly suite passes 85 active CTests in 550.86 seconds (566.36
seconds including build). The frontier registration was corrected afterward
to retain the old CACHE1B-off test and add a distinct control14 test; root ran
both final registrations successfully in 57.40 seconds (28.65 / 28.74). All
86 current active tests are covered across these runs; the manual evidence
matrix stays disabled. Logs: `build-recovery/cache1b-root-full-build.log` and
`build-recovery/cache1b-root-final-frontiers.log`. Validation manifest:
`build-recovery/cache1b-root-validation.json`.

Omitting only `-Cache1bProfile` and using `build-recovery/boot-cache1b-off-root`
preserves the previous report `53193199...` byte for byte at PC `0x88000960`,
13,747,188 retired / 14,049,894 cycles. The profile-off identity is
`b77bedef5a61792a5d60308fd1fbda4964cf148c49754823c8bcd727aaa5c2d8`.
The original CACHE1B rejection remains a separately registered regression.

## Preserved CACHE1B-off checkpoint: SysMem after measured CACHE8 (2026-09-07)

The measured `psp-1000-hw-cache8-20260907` profile advances real firmware to
**13,747,188 instructions / 14,049,894 Main active and elapsed cycles**.
The next first failure is `CACHE 0x1B,-64(a0)` at PC `0x88000960`, word
`0xbc9bffc0`, effective address `0x8801e72c`, in the delay slot owned by
`0x8800095c`. At that boundary `a0 == a2 == 0x8801e76c`. Main remains kernel,
IRQ-disabled, Config `0x480`, zero TagLo/TagHi, and no live LL reservation.
There is no pending architectural exception. All 32 KIRK transactions finish.
No XMB frame exists. `beads-tud.16` owns the next CACHE1B evidence and runtime work.

CACHE8 integration is committed as `53a366a`. The focused
[CACHE1B hardware capture](CACHE1B_RESULTS.md) is now accepted: 18 physical rows,
3,744 independently checked observation words, full-line dirty writeback and
invalidation, clean-hit invalidation, miss/no-fill, and preserved neighboring
dirty cached controls. Runtime integration is in progress; the command below
still records the CACHE1B-off boundary. The PSP probe is unloaded and its
module/free-memory state matches baseline.

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -Cp0Register24Seed 0xec400000 -Cache14Profile psp-1000-hw-cache14-20260906 -Cache18Profile psp-1000-hw-cache18-20260906 -IcacheIndexProfile psp-1000-hw-icache-index-20260906 -Cache4Profile psp-1000-hw-cache4-20260907 -RamConfigurationSeed 0x30000001 -MemoryProtectionProfile stage3-01g-661-main-kernel-cf-v1 -MemoryStartupProfile sysmem-01g-no-extended-partitions-v1 -CountClockProfile psp-1000-main-active-count-functional-v1 -CountSeed 0x4b1e58f0 -CountSeedEvidence 'first live HW-CP0-COUNT-001-20260907 sample projected onto handoff active-cycle epoch0; arbitrary compatibility seed; not cold reset or upstream boot Count' -ExceptionControlProfile exceptionman-main-cop0-init-v1 -Budget 30000000 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys' -OutputDirectory build-recovery/boot-cache8-root -Cache1aProfile psp-1000-hw-cache1a-20260907 -NmiInitProfile exceptionman-01g-nmi-init-ack-v1 -Cache8Profile psp-1000-hw-cache8-20260907
```

Two public runs have byte-identical reports and execution identities under
`build-recovery/boot-cache8-root`:

- Report SHA-256: `53193199d95f53832fa1f341bf1c377bbdd56e155ed6dd1cb7fdc7c2169e0097`.
- Native executable SHA-256: `232232e4688cd62fa17432e7e25582fd2db05a56b9463f737bac78e4a8b876aa`.
- Execution identity SHA-256: `b6286e6e12a79cfc2ba56ef9e550b880f2d5e5452b9435d3960789a598910178`.
- Recorded source revision: `ca0b583f1f8a89dfad54dc0f8d7d74b185dc2442`, dirty during reviewed runtime integration.
- Dispatch report: interpreter, compiled dispatch inactive, no dispatch misses.

Probe/evidence commit `ca0b583` records the [16 physical CACHE8 rows](CACHE8_RESULTS.md).
Root rebuilt the runtime normally, reproduced the memory test (10.38 seconds)
and four focused native/public/CPU/cosim checks (27.17 seconds), and independently
replayed all 936 observed hardware values through the runtime. The native test
executes the reached CACHE8 word in a not-taken branch delay slot and observes
stale code become visible only with the policy enabled.
`build.ps1 -BuildDirectory build-recovery -RuntimeOnly` passes all 85 active
CTests in 548.82 seconds, including the preserved CACHE8 failure (28.80 seconds)
and new internally repeated CACHE1B frontier (28.75 seconds). The manual evidence
matrix remains disabled. Full log: `build-recovery/cache8-root-full-build.log`.

Omitting only `-Cache8Profile` and using `build-recovery/boot-cache8-off-root`
preserves the earlier CACHE8 failure report `d44bef5b...` below byte for byte.
The policy admits only aligned K0 Main RAM under the measured predicate and
qualifies the full line through RAM protection before effects. A physical-tag
hit invalidates only its resident I-cache line; miss does not fill. Retained
invalid-line bytes and replacement age are representation choices, not hardware
measurements. Default-off checkpoint/report bytes remain unchanged.

## Preserved CACHE8-off checkpoint: kernel maintenance after NMI initialization (2026-09-07)

The explicit `exceptionman-01g-nmi-init-ack-v1` profile advances real firmware
through NMI initialization to **13,747,168 instructions / 14,049,874 Main active
and elapsed cycles**. The guest's all-ones acknowledgement makes the modeled
NMI latch known zero; it begins unknown. Firmware installs control18
`0x88022c48` itself. This is a source-compatible inference documented in
[NMI_INIT_RESULTS.md](NMI_INIT_RESULTS.md), not a new hardware measurement.
Readback, other masks, asynchronous NMI sources, delivery and reset state
remain unqualified.

The new first failure is `CACHE 8,-64(a0)` at PC `0x88000f60`, word
`0xbc88ffc0`, effective address `0x8801e700`. It is the delay slot of the branch
at `0x88000f5c`, with `a0 = 0x8801e740`. Main remains kernel, IRQ-disabled,
Config `0x480`, zero TagLo/TagHi, and no live LL reservation. This unsupported
cache operation stops before architectural exception entry. All **32 KIRK
transactions** complete; the final CMD1 emits 9,041 bytes with SHA-256
`9668ed70b408a98fe22d1961567a419782643757f1eb8d089b9ed8ff99082662`.
There is still no XMB frame.

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -Cp0Register24Seed 0xec400000 -Cache14Profile psp-1000-hw-cache14-20260906 -Cache18Profile psp-1000-hw-cache18-20260906 -IcacheIndexProfile psp-1000-hw-icache-index-20260906 -Cache4Profile psp-1000-hw-cache4-20260907 -RamConfigurationSeed 0x30000001 -MemoryProtectionProfile stage3-01g-661-main-kernel-cf-v1 -MemoryStartupProfile sysmem-01g-no-extended-partitions-v1 -CountClockProfile psp-1000-main-active-count-functional-v1 -CountSeed 0x4b1e58f0 -CountSeedEvidence 'first live HW-CP0-COUNT-001-20260907 sample projected onto handoff active-cycle epoch0; arbitrary compatibility seed; not cold reset or upstream boot Count' -ExceptionControlProfile exceptionman-main-cop0-init-v1 -Budget 30000000 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys' -OutputDirectory build-recovery/boot-nmi-init-root -Cache1aProfile psp-1000-hw-cache1a-20260907 -NmiInitProfile exceptionman-01g-nmi-init-ack-v1
```

Two independent public-command runs produced byte-identical reports and
execution identities under `build-recovery/boot-nmi-init-root`:

- Report SHA-256: `d44bef5bb4660296f7c83af498d541418f70555eefa89f97127fd339319806a0`.
- Native executable SHA-256: `cf3f99d81be126bc4b78915fa560cb746fa8885e8b3d823780c438ca9f386cb1`.
- Execution identity SHA-256: `da689661574133bf771e5f1be482f88bdb4afdfe49825d274b49fa99fc1b2e8b`.
- Recorded source revision: `5e99e0a757eed29a32714eb932f0ab73ed86545e`, dirty during reviewed integration.

Root independently reviewed endpoint, router, native/public profile binding
and tests. `build.ps1 -BuildDirectory build-recovery -RuntimeOnly` passes all
84 active CTests in 512.03 seconds (the manual evidence matrix stays disabled),
including the new internally repeated CACHE8 frontier regression. The earlier
eight focused CTests passed in 36.35 seconds. Full build/test log:
`build-recovery/nmi-root-full-build.log`.
The tests exercise unknown-to-cleared latch state, rejected masks/readback/
contexts, absent-endpoint checkpoint preservation, and the original NMI-store
frontier. Omitting only `-NmiInitProfile` and using `boot-cache1a-root` reproduces
the original report `a4987c3f...` below byte for byte. `beads-k72a` owns NMI
integration. `beads-tud.15` tracks qualification of the reached CACHE8 operation using
actual firmware and physical evidence before runtime admission.

## Preserved NMI-profile-off checkpoint: ExceptionManager NMI initialization (2026-09-07)

The measured `psp-1000-hw-cache1a-20260907` policy advances firmware to
**13,046,480 instructions / 13,318,410 Main active and elapsed cycles**.
The current first failure is `SW v1,4(v0)` at `0x8802158c`, word `0xac430004`,
writing `0xffffffff` to `0xbc100004` during `nmiInit`. The requested value is
verified from the pre-instruction GPRs; the rejected-access observer's value
field is zero and is not the requested store value. The rejected bus access
enters the real installed exception vector at `0x88021440` (Status `2`, Cause
`0x1c`, EPC `0x8802158c`). The observer stops execution there. Control18 has now
been explicitly cleared by firmware and is valid. All 24 KIRK transactions
still complete. No XMB frame exists.

Root reviewed the bounded memory implementation, normal-built the runtime,
and passed eight focused CTests in 29.42 seconds, including the original
CACHE1A-off frontier. Independent runtime replay matched all 3,168 observed
words in the 18 physical rows / 36 CACHE1A operations. The synthetic native
boot test executes real guest stores, CACHE1A and an uncached load to verify
writeback through the public manifest binding. Probe/source/evidence is
committed in `5359856`; see [physical results](CACHE1A_RESULTS.md).

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -Cp0Register24Seed 0xec400000 -Cache14Profile psp-1000-hw-cache14-20260906 -Cache18Profile psp-1000-hw-cache18-20260906 -IcacheIndexProfile psp-1000-hw-icache-index-20260906 -Cache4Profile psp-1000-hw-cache4-20260907 -RamConfigurationSeed 0x30000001 -MemoryProtectionProfile stage3-01g-661-main-kernel-cf-v1 -MemoryStartupProfile sysmem-01g-no-extended-partitions-v1 -CountClockProfile psp-1000-main-active-count-functional-v1 -CountSeed 0x4b1e58f0 -CountSeedEvidence 'first live HW-CP0-COUNT-001-20260907 sample projected onto handoff active-cycle epoch0; arbitrary compatibility seed; not cold reset or upstream boot Count' -ExceptionControlProfile exceptionman-main-cop0-init-v1 -Budget 30000000 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys' -OutputDirectory build-recovery/boot-cache1a-root -Cache1aProfile psp-1000-hw-cache1a-20260907
```

Two runs produced identical reports and execution identities under
`build-recovery/boot-cache1a-root`:

- Report SHA-256: `a4987c3feccf5195878bd8ebdedf9cdb491df495bc2e967d2c2031598fac34f8`.
- Native executable SHA-256: `6fccd1d0be27a68a4201ed9f911d7ab5c781b77b1140fd7f2b7344f2b8b13b47`.
- Execution identity SHA-256: `c92f243070a410d2a0ea40d6ddb078af6fb6ee9c439e399621ae39a93d97415b`.
- Recorded source revision: `5359856919ecf5db4c5026bb2ed1bdee4a1cc2a0`, dirty during the reviewed integration.

Removing only `-Cache1aProfile` and using the preceding output directory
reproduces report `d985ef8e...` below byte for byte. The policy defaults off,
requires Main/kernel K0 RAM, no live LL reservation, disabled IRQ, explicit
Config D-cache span `0x4000`, zero TagLo/TagHi and the pinned cache geometry.
It qualifies the full containing line through RAM protection before effects.
Preserving replacement age and extending offsets `0/0x28/0x3c` to other
within-line offsets remain explicit unmeasured assumptions. Kernel services
remain guest firmware operations. `beads-igge.1.1` records runtime integration;
`beads-k72a` owns the system-control acknowledgement now qualified above.
This preserved command keeps that profile off.

## Preserved CACHE1A-off checkpoint: ExceptionManager handler cache maintenance (2026-09-07)

The opt-in `exceptionman-main-cop0-init-v1` profile advances real firmware to
**13,046,131 instructions / 13,318,015 Main active and elapsed cycles**. Firmware
has installed control9 `0x880214f8`, data25 `0x88021440`, and zero control25.
Control18 remains invalid: NMI initialization has not executed yet. These are
firmware writes, not supplied register seeds. The two register banks remain
distinct, including the data25 write in a return delay slot.

The actual next stop is `CACHE 0x1a, 0(a3)` at PC `0x88021d88`, word
`0xbcfa0000`, effective address `0x88021468`, in ExceptionMan `build_exectbl`.
The word matches file offset `0xa48` of the same verified 6.61 ExceptionMan ELF.
All 24 KIRK transactions still complete. The NMI acknowledgement store is a
later potential boundary, not the current stop. No XMB image exists.

[CP0 source and live consistency evidence](EXCEPTION_CONTROL_RESULTS.md)
qualifies the bounded initialization profile. Root independently reviewed the
CPU, scheduler, native launcher and checkpoint changes and reproduced all ten
focused CTests in 47.10 seconds, including the new CACHE26 regression and the
preserved profile-off control25 stop. Invalid non-BEV entry preserves CP0 state;
failed initial and post-retirement interrupt entry stays a CPU fault. New user
control writes reject before the generic CU0 exception path. Twelve data25
instruction metadata counts were updated. An additional raw compiled-API
rejection test caught missing data25 replay gating; root fixed it and passed
the compiled runtime, dispatcher and emitter tests (3/3, 0.38 seconds).

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -Cp0Register24Seed 0xec400000 -Cache14Profile psp-1000-hw-cache14-20260906 -Cache18Profile psp-1000-hw-cache18-20260906 -IcacheIndexProfile psp-1000-hw-icache-index-20260906 -Cache4Profile psp-1000-hw-cache4-20260907 -RamConfigurationSeed 0x30000001 -MemoryProtectionProfile stage3-01g-661-main-kernel-cf-v1 -MemoryStartupProfile sysmem-01g-no-extended-partitions-v1 -CountClockProfile psp-1000-main-active-count-functional-v1 -CountSeed 0x4b1e58f0 -CountSeedEvidence 'first live HW-CP0-COUNT-001-20260907 sample projected onto handoff active-cycle epoch0; arbitrary compatibility seed; not cold reset or upstream boot Count' -ExceptionControlProfile exceptionman-main-cop0-init-v1 -Budget 30000000 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys' -OutputDirectory build-recovery/boot-exception-control-root
```

Two public-command runs produced byte-identical reports and execution
identities under `build-recovery/boot-exception-control-root`. Report SHA-256:
`d985ef8ebc68b8eb75c2876a982840c36982c3e2ea0c79021c698c4bc57eb1c8`.
Native executable SHA-256:
`9b7575ab97dfc78ef690a255ff58f9f573cc34d95a7e6a046cb2d63b91d010c9`.
Both identities record source `6f99afd` with working changes. The command
returns a cache rejection and does not display a frame. Omitting only
`-ExceptionControlProfile` reproduces the original Count-on report
`0f5cf30e...` byte for byte.
The existing six physical CACHE1A calibration rows show dirty data reaching
backing memory. They do not distinguish retained cache data from invalidation,
because both observations read the same newly written value. A focused owned
buffer probe must resolve that distinction before the selector is admitted.

## Preserved control-profile-off checkpoint (2026-09-07)

The interpreter executes **13,045,718 firmware instructions**, then stops at
`CTC0 zero, control25`, PC `0x88021924`, word `0x40c0c800`. Main active and
elapsed cycles both equal `13,317,556` at this frontier. The word matches file
offset `0x5e4` of `exceptionman.prx` (4,006 bytes, SHA-256
`0565eb11300b53f2c75c92bb5dc76f5e9a398605bcacd5652ca779ca530adf83`),
loaded at `0x88021400`. uOFW `exceptions.c:ExcepManInit` clears control25 after
building the exception-handler pool. This is actual guest kernel execution;
no XMB frame exists yet.

The opt-in `psp-1000-main-active-count-functional-v1` profile advances Count
from Main active CPU cycles across guest threads. The [two physical captures](CP0_COUNT_RESULTS.md)
support distinguishing that domain from elapsed idle time. Count/NOP spacing
and the bounded busy-loop `5*N+1` timing are reproduced. Taken backward BNE
cost3/base1 elsewhere remains a functional extrapolation; other instruction
costs, exact halt gating and clock changes are uncalibrated. The seed below is
explicit compatibility input at handoff active-cycle epoch zero, not a boot
or reset measurement. Compare, Count writes, timer IRQs and ME remain open.

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -Cp0Register24Seed 0xec400000 -Cache14Profile psp-1000-hw-cache14-20260906 -Cache18Profile psp-1000-hw-cache18-20260906 -IcacheIndexProfile psp-1000-hw-icache-index-20260906 -Cache4Profile psp-1000-hw-cache4-20260907 -RamConfigurationSeed 0x30000001 -MemoryProtectionProfile stage3-01g-661-main-kernel-cf-v1 -MemoryStartupProfile sysmem-01g-no-extended-partitions-v1 -CountClockProfile psp-1000-main-active-count-functional-v1 -CountSeed 0x4b1e58f0 -CountSeedEvidence 'first live HW-CP0-COUNT-001-20260907 sample projected onto handoff active-cycle epoch0; arbitrary compatibility seed; not cold reset or upstream boot Count' -Budget 30000000 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys' -OutputDirectory build-recovery/boot-count-root
```

Two runs produced byte-identical `last_run_report.json` and `run-identity.json`.
Report SHA-256 is
`0f5cf30ea8786e39164622eab7e427dbab840a3062db1e09d32caf2aaaedd39a`;
native executable SHA-256 is
`8d0d5cee1dcb683d73abe30b072734250508dbb5ef09b68880703b58cb631e24`.
Both identities record source revision `376bc9c` with working changes.
The command returns a fault status and saves the report and input/evidence
records; it does not display a frame.

KIRK has completed 24 scheduled transactions. The last CMD1 reads physical
`0x0880f200` and writes `0x0880f1c0`: input 2,656 bytes, SHA-256
`0c5d1f48d5d85b3c932c2c0d57c8246bceec8ddb713a8ec8dbf692956ec68d6f`;
output 2,379 bytes, SHA-256
`72b39eff176cc0093fcba4b9c11e381eec54a8c36e70a517b0db2edc505a4169`.
This identifies the compressed CMD1 result, not the whole loaded ELF.

Root reproduced the focused runtime tests and original Count-off canonical
report. The broad run passed 77/80 active tests in 163.47 seconds; three stale
Count metadata expectations were corrected and independently rerun successfully.
The new `psprecomp-boot-loadcore-count-on-ctc0-frontier` regression also passed
(40.75 seconds), pinning this stop and the repeated report/identity. All 81
active checks pass across those runs; the manual hardware matrix stays disabled.
No emitter implementation changed, and both compiled Count reads and Count
writes retain explicit rejection coverage.
`beads-tud.9.3` tracks the next control-bank boundary. Control25 (profiler base)
and data25 (exception entry) are distinct registers and must remain distinct.

## Preserved Count-off checkpoint: LoadCore reads Count (2026-09-07)

The actual firmware reaches **12,794,644 steps** and stops at `MFC0 a0, Count`,
word `0x40044800`, PC `0x8801d8cc`. This is `sceKernelCreateModule`: firmware has
created a SysMem UID, initializes module fields, and reads Count for module
metadata. The word matches file offset `0x698c` in the user's LoadCore ELF
(SHA-256 `a5604fdbf3e744e6c8e01bb647d513a6c80ec021e58f788e353ea93c082a809f`).
uOFW's `src/kd/loadcore/module.c` identifies the purpose; the actual instruction
and runtime trace establish execution. No XMB frame exists yet.

Commit `de049c9` adds opt-in `psp-1000-hw-cache4-20260907` behavior based on the
[64 physical CACHE4 trials](ALLEGREX_CACHE_RESULTS.md#loadcore-cache4-capture-2026-09-07).
One selector4 invalidates the oldest valid I-cache resident at the selected
index; the second invalidates the remaining resident. Admission requires the
measured Main/kernel, interrupts-disabled, zero-tag, Config I-span and bare
aligned operand setup. It preserves D-cache and physical backing.

The additional `sysmem-01g-no-extended-partitions-v1` profile admits the reached
SysMem startup sequence. Register48 starts unknown, becomes one only after a
guest write, and accepts subsequent read/reassertion. This is source-compatible
partial modeling of the `extSize == 0` path, not a measured reset or a complete
hardware interpretation. Registers30/34/38/3c/40 use the entered-stage3 zero
seeds; register44 uses the live `0x01ff009f` snapshot as an explicit seed. Their
writes admit only same-value reassertions. Unknown neighbors and other values
still reject. The locked 32 MiB map exposes no extended RAM; cache contents and
physical backing are preserved by controller writes.

Reboot completes 16 KIRK transactions. The last is LoadCore CMD1, physical
source `0x0880a6c0`, destination `0x0880a680`, output 18,915 bytes, SHA-256
`5c1bfef6a74e7343e61a8d0bdaa053d7de1aff046e56310048741e1d54c2123b`.
This identifies the compressed output, not a byte-identity proof for the entire
loaded/decompressed module. The separate OpenSSL oracle review reproduced this
compressed CMD1 input/output pair.

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -Cp0Register24Seed 0xec400000 -Cache14Profile psp-1000-hw-cache14-20260906 -Cache18Profile psp-1000-hw-cache18-20260906 -IcacheIndexProfile psp-1000-hw-icache-index-20260906 -Cache4Profile psp-1000-hw-cache4-20260907 -RamConfigurationSeed 0x30000001 -MemoryProtectionProfile stage3-01g-661-main-kernel-cf-v1 -MemoryStartupProfile sysmem-01g-no-extended-partitions-v1 -Budget 30000000 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys' -OutputDirectory build-recovery/boot-cache4-root
```

Both runs produced report SHA-256
`a53db9809d69f572981af2e24f93789e6ac0c7d24a2144fa5e32ef1fb97493cb`.
The second run records commit `de049c9`; native executable SHA-256 is
`359c36e7e82dcc91580e12f169dcdd1e40a0200962f72951514d6c15755a57a3`.
The command returns a fault status at the documented boundary; it does not
display a frame. Its output directory contains `last_run_report.json`,
`run-identity.json`, and the handoff input/evidence records.

Root independently inspected the implementation, replayed all 64 physical
rows against runtime memory (`build-recovery/cache4-hardware-replay-root.cpp`),
and passed the normal build and **78 active CTests** in 131.53 seconds
(`build-recovery/cache4-root-fullsuite.log`; manual matrix disabled). These
include all earlier boot rejection regressions and the original LoadCore
CACHE4 rejection with this new profile absent.

The next issue is `beads-tud.9.2`. The
[physical Count capture](CP0_COUNT_RESULTS.md) now rejects the initial
always-advancing elapsed-clock design: busy loops produce `5*N+1` Count ticks,
while 1/10 ms thread delays produce far fewer ticks than elapsed 222 MHz time.
Adjacent Count/NOP samples support the measured read-spacing subset. Exact
idle gating, complete instruction costs, boot Count seed, writes, Compare and
timer IRQs are still unqualified.

Commit `c50b2c8` adds unbound arithmetic over an explicitly supplied clock
domain and CTest `psprecomp-boot-loadcore-count-frontier`. Root independently
reproduced both new registered tests (25.48 seconds) and compared the arithmetic
with 20,324 Python big-integer oracle cases. That Count-off regression remains intact. The current opt-in active-clock
profile and across-thread evidence are documented above.

### Preserved CACHE4-off checkpoint

Omitting `-Cache4Profile` from the command above reproduces the previous
12,786,760-instruction stop at `0x8801e4ac`, word `0xbc640000`, bare index zero.
CTest `psprecomp-boot-loadcore-cache4-frontier` pins that rejection, its 16 KIRK
transactions, and repeated report/identity. The historical report at
`build-recovery/boot-memory-startup-root/last_run_report.json` has SHA-256
`54dacc3db78538ee9e6b5a2f9d1f535e12cc0766967917a62e04bdc79914ec1d`.
The new regression may have a different report hash because its manifest path
and provenance differ; it checks the execution boundary and repeatability.

## Earlier protection-controller checkpoint (2026-09-07)

The command below extends the earlier checkpoint with
`-MemoryProtectionProfile stage3-01g-661-main-kernel-cf-v1` and uses output
`build-recovery/boot-ddr-protection-root`. The real firmware executes
**8,769,396 steps**, programs protection words C,C,F,F, and stops at
`0x8800a4b4 / 0xac310048`: SysMem attempts `SW 1` to `0xbc000048`.
The source register is `s1`; the legacy trace value for a rejected store is
zero and must not be mistaken for the attempted value. Eight KIRK transactions
still complete with the same independent CMD1 oracle below. No frame exists.

The optional profile seeds four C words from the
[entered stage3 routine](MEMORY_CONTROLLER_STAGE3_RESEARCH.md). It checks Main
kernel C/F accesses and identifies KIRK DMA separately. The owned-buffer KIRK
probe now validates a firmware KIRK CMD11 service operating on input
`0x08073080` and output `0x08072fc0`, both in slot 1 with C nibbles, and
supports the runtime's explicit KIRK bus-master distinction. User, ME, GE,
generic DMA, F-nibble DMA and cache-coherence effects remain unqualified; the
new capture evidence records those limitations separately from older boot
reports.

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -Cp0Register24Seed 0xec400000 -Cache14Profile psp-1000-hw-cache14-20260906 -Cache18Profile psp-1000-hw-cache18-20260906 -IcacheIndexProfile psp-1000-hw-icache-index-20260906 -RamConfigurationSeed 0x30000001 -MemoryProtectionProfile stage3-01g-661-main-kernel-cf-v1 -Budget 10000000 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys' -OutputDirectory build-recovery/boot-ddr-protection-root
```

Root independently reviewed the GPT-5.5/high changes, repaired span validation
and the host-installation/DMA distinction, and added cache-visibility, stale
lease, rejected-state and native device-integration checks. The normal build
and all **76 active tests** passed (`build-recovery/ddr-root-fullsuite.log`,
101.92 seconds; manual matrix disabled). Report SHA-256 is
`82f02cefd2d0d0454576c9c1cded509a2d3301854ae38d732f79afdc77d3f673`;
native executable SHA-256 is
`914e4e5a41e035fc07ad64468000865f3127a4d6dc340aa98d6ccdddc42cc0a0`.
The report repeats byte for byte. Omitting the new profile reproduces the
previous report and SHA-256 below exactly.

## Earlier RAM-configuration checkpoint

The SHIPPING `psp-runtime` executable composes the shared interpreter,
scheduler, locked 01g/6.61 profile and functional `MachineMemory`. It does not
link the DEV_ORACLE VSH/import-service harness. The recompiler tools remain
absent; runtime-only builds do not advertise them as complete.

The most advanced canonical producer now executes **8,769,366 instructions**
and enters the real SysMem module. It reads and reasserts `0x30000001` at
`0xbc100040`, preserving the full word from the [live hardware snapshot](MEMORY_CONTROLLER_RESULTS.md)
as an explicit experimental input. Its first failed access is `SW`
(word `0xaca40000`) at **`0x8800a33c`**, writing **`0xcccccccc` to `0xbc000000`**. Exception entry
then leaves the reported current PC at zero; `first_failure` identifies the
original access. The preceding register-24 read consumes an explicit Main/kernel
seed from the [live PSPLink read](CP0_CONFIG.md), with no cold/reset-value claim.
Firmware writes zero TagLo/TagHi and executes the indexed I-cache sequence under
the opt-in `psp-1000-hw-icache-index-20260906` profile. The 192-trial physical
capture separates selectors 1/3 and includes an off-index control. Root replayed
all 96 bare-index trials applicable to the bounded runtime policy.

Eight real KIRK transactions complete. Final CMD1 returns zero and produces
42,242 bytes with SHA-256
`978e40e10179c855fde109bb735e6a4fe30901b81715b4ab29a7c1cad0925c36`, matching
the independent OpenSSL derivation. CACHE14 (`a29833a`) and CACHE18 (`03718ce`)
are backed by [physical captures](ALLEGREX_CACHE_RESULTS.md). Root replayed all
216 CACHE14 trials and every captured word/phase of all 48 CACHE18 trials
against the runtime. All 73 active regression tests passed after the register-24
change: the full run passed 72 and exposed one stale instruction-census total;
root independently counted the 41 newly recognized encodings, corrected the
pin and reproduced that test. Logs are `build-recovery/register24-root-fullsuite.log`
and `build-recovery/register24-root-census-rerun.log`.
The subsequent zero-tag-write change passed 12 focused tests after an independent
normal build, including native boot/report checks and all original firmware
rejection frontiers (`tag-zero-root-tests.log` and
`tag-zero-root-negative-frontiers.log` in the same build directory).
The I-cache integration passed an independent normal build and eight focused
CPU/memory/cosim/boot tests, including those original rejection frontiers
(`icache-root-build.log`, `icache-root-tests.log`).
The subsequent KIRK/RAM bus composition passed ten focused tests, including
a native guest that completes scheduled CMD8 DMA and then reads/reasserts
the full RAM word (`boot-peripherals-root-build.log`,
`boot-peripherals-root-tests.log`). Original standalone configurations preserve
their behavior and checkpoint identities.
Root then passed all **74 active tests** in 103.54 seconds; the manual hardware
matrix is disabled (`boot-peripherals-root-fullsuite.log`). The final native
build still reproduces the canonical report byte for byte.
The additive `psprecomp-boot-sysmem-frontier` regression derives fresh inputs,
checks the successful RAM read/reassertion and KIRK oracle, and reproduces the
protection-write boundary twice with identical reports and run identities
(`sysmem-frontier-root.log`). It supplies no protection profile, retaining this
negative boundary as later opt-in controller work proceeds.

With the existing explicit [BFC input](KIRK_BOOT_SEED_RESEARCH.md) and static-key
bundle generated below, reproduce this checkpoint from the repository root:

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -Cp0Register24Seed 0xec400000 -Cache14Profile psp-1000-hw-cache14-20260906 -Cache18Profile psp-1000-hw-cache18-20260906 -IcacheIndexProfile psp-1000-hw-icache-index-20260906 -RamConfigurationSeed 0x30000001 -Budget 10000000 -KirkLatencyCycles 7 -BootDataWindow build-recovery/postipl-seed-input/boot-data.bin -BootDataProfile synthetic-bfc00200-for-01g-sysmem-k1-from-public-tag-key -BootDataEvidence 'algebraic compatibility input; unknown upstream writer; other bytes explicitly zero; not hardware reset state' -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; seed43 table row43 hardware slot47 and CMD1 slot2; not measured reset keys' -OutputDirectory build-recovery/boot-ram-controller-root
```

The repeated `last_run_report.json` is byte-identical, SHA-256
`7abdb02ce940b5cc1618d4fd24107371fdc0116548fe4ba5974d641c15de29c9`.
The verified native binary SHA-256 is
`90ae7220d22971b58977b98a67214b6eb8a254114a321ccca0aeb2995320e253`.
The report and run identity explicitly bind all three hardware-cache profiles and
their assumptions. The one-million-instruction default budget stops during
KL4E; the ten-million budget is required to reproduce this later frontier.
Omitting the RAM input retains the 8,769,345-instruction `0xbc100040` boundary.
Default cache policy remains unsupported. Omitting the I-cache profile retains
the 8,767,581-instruction CACHE1 boundary. Omitting the register-24 seed stops
at `0x88600880` after 8,767,567 instructions with an explicit unseeded-register
fault; the CACHE18 regression pins this boundary. Omitting CACHE18 retains the earlier
32,359-instruction CACHE14-only regression; other negative commands below
retain their stops. No firmware instruction is patched or bypassed.
SysMem execution has begun; LoadCore and full kernel initialization have not
completed. No XMB frame exists yet. Next work implements the
[reached memory-protection path](SYSMEM_MEMORY_PROTECTION_RESEARCH.md).

### Earlier checkpoints and rejection regressions

The bounded default recipe remains runnable:

```powershell
.\build.ps1 -RuntimeOnly -BuildDirectory build-recovery
.\tools\boot\run_boot.ps1
```

The launcher uses the native Python executable recorded by CMake, verifies the
entire local Flash0 inventory against the committed profile, verifies the
77,320-byte `reboot_01g.bin` SHA-256, generates the handoff/evidence records in
the build tree, and invokes the native executable by absolute path. It never
copies firmware into the repository or patches its code.

Current result: 634,299 instructions retire from `0x88600000` and stop before
`0x886029a8`, the first caller boot-descriptor read. The original firmware
establishes its stack and clears BSS `[0x88612e40, 0x886399a1)` through its
own memset routine. The two unchanged `MTC0 Status` writes retire under the
bounded semantics in [CP0_STATUS.md](CP0_STATUS.md). The Status seed remains
an explicit exploratory sample (default zero), not a measured hardware reset
value. No kernel services or kernel object state have been synthesized.

The declared boundary prevents consuming unspecified boot arguments. The
next integration is the audited pre-kernel input layout and real reboot
SysMem/LoadCore producer; [BOOT_LAYOUT_DERIVATION.md](BOOT_LAYOUT_DERIVATION.md)
records its derivations and unresolved seeds. This is real firmware execution,
not completed boot or hardware-validated M1.5 handoff. No frame exists yet.

The explicit `-Recipe reboot-producer` experiment currently supplies decrypted
ELF module files to a pre-decrypt consumer that requires `~PSP` wrappers.
Its 468 scheduler steps end on the reset path: SysMem magic `0x464c457f` is
rejected with `0x80020148`, the branch at `0x886055b8` enters reset, and the
load at `0x886056d0` reaches `0xbc100040`. This is an input-contract rejection,
not evidence that canonical boot reached SysMem. This remains a rejection
regression; do not accept reset MMIO to disguise it.

A valid PSAR container was recovered from the existing `DATA.PSAR` at offset
`0x200`. Independent extraction reproduced all 404 wrapped files, and independent
full decryption rebuilt the exact locked Flash0 profile. The explicit
`-Recipe reboot-producer -ModuleInput encrypted` recipe passes wrapper-format
validation. With no Config seed it stops at `0x88600b10` after 4,120 steps;
with explicit Main Config `0x480`, it reaches `CACHE 0x14` at `0x88600b30`
after 4,128 steps. Reproduce that negative checkpoint with:

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput encrypted -ConfigSeed 0x480
```

This loop precedes KIRK command 8, which removes per-console module
personalization. The original update-package wrappers need the forward
personalization transform before that command. All 61 native transforms were
independently checked against OpenSSL, and the inverse restored every original
wrapper byte. The opt-in device experiment now has a public command:

```powershell
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -KirkLatencyCycles 7 -OutputDirectory build-recovery/boot-personalized
```

The two meshes derive from explicitly named synthetic seeds; the value 7 is
an explicit functional scheduling assumption, not measured KIRK timing. This
command still stops at the same CACHE instruction after 4,128 steps: **no KIRK
command has executed in the real firmware run and no image exists**. The native
device is independently exercised by a synthetic guest that copies a
personalized header, starts in-place DMA, polls completion, acknowledges it,
and reads the decrypted bytes. That mechanism check does not establish firmware
boot progress. The later hardware capture and admitted CACHE14 profile above
advance the canonical command beyond this retained negative experiment.

An isolated original-SysMem diagnostic, with native in-memory relocation and
explicit callback options, reaches `MemoryProtectInit`: 206 scheduler steps
without an endpoint, or 227 with an explicitly assumed existing RAM mode 1.
The latter rejects the protection write of `0xcccccccc` to `0xbc000000` at
`0x8800a33c`. This establishes a real firmware consumer for bounded device
work; the isolated callback does not establish canonical handoff success.

## Reports and input interface

`build-recovery/boot/last_run_report.json` contains CPU state, the faulting
word/address, initial-state evidence, input identities, physical-memory and
cache hashes, and the last 128 instruction attempts with their actual fetch,
load and store observations. Sequence numbers and dropped-record counts make
retention explicit. The legacy `retired_instructions` field counts scheduler
instruction steps, including architectural exception entry; the report states
this through `instruction_count_semantics`. Observation does not fetch again or flush caches.
`dispatch_misses.log` explicitly records that compiled dispatch is inactive;
an empty list is not a compiled-coverage claim. `run-identity.json` records
the executable hash, source revision/dirty flag, manifest hash and exact argv.

Native interface:

```text
psp-runtime --handoff PATH --output-dir PATH --budget INSTRUCTIONS
```

Exit 1 means an input/runtime invocation was rejected; exit 2 means an
architectural stop or declared handoff boundary; exit 3 means instruction
budget exhaustion. No exit code currently claims successful firmware boot.
The two report filenames are owned diagnostic outputs. Image/manifest aliases,
including hard links, must be rejected without modifying the inputs.

The UTF-8 `psprecomp.boot-handoff.v1` line protocol accepts one `profile`
SHA-256, one quoted `recipe`, one `entry` address and one `status` word with
quoted evidence. Each `image` record gives virtual address, byte size, SHA-256,
quoted path and quoted evidence. An isolated-debug `prx` record has the same
fields followed by `reboot` and a flat relocated-segment SHA-256; the native
loader verifies raw bytes, relocates in memory, verifies that digest, and
records the canonical relocated image identity. It binds no imports.
Optional `gpr` records supply index, value and
evidence; optional `stop_before` supplies an aligned PC and evidence. Optional
`interrupt_control 0|1 "evidence"` seeds the separate interrupt-admission latch;
without it, the latch remains invalid until guest MTIC. Optional
`config VALUE "evidence"` seeds an explicit CP0 Config word; otherwise Config
reads remain unqualified. `ram_configuration VALUE "evidence"` attaches the
bounded RAM-mode endpoint described in [MMIO.md](MMIO.md); it requires low bits
`01`, permits only reasserting the complete seeded word, and leaves every
other register or mode transition unsupported. Neither is a reset-value claim.
`seed32 ADDRESS VALUE
"evidence"` initializes aligned pre-kernel RAM words only when their installed
value is zero, with physical duplicates rejected and every seed recorded. Seeds
are not a post-boot mutation or kernel-service seam. Strings
use C++ `std::quoted` escaping. Unknown, duplicate and trailing fields reject.
Images are verified from the bytes actually installed; physical-alias overlaps
reject. Unspecified CPU storage is exposed as such, not hardware provenance.
The registered firmware recipe only qualifies its entry prefix. Arbitrary
manifests are developer-supplied experiments, not validated boot profiles.

The optional `personalization MESH1_HEX MESH2_HEX XOR_IMAGE_SHA256
XOR0_OFFSET XOR1_OFFSET "evidence"` record defines an explicit pre-kernel
wrapper transform. Each mesh is 16 bytes written as lowercase hex. XOR material
is read from the named, hash-verified raw image at the two byte offsets; a
transformed image cannot supply those constants. `personalized_image` uses the
same fields as `image`, retaining the original file size and SHA-256. The native
loader forward-personalizes only its in-memory header and records both source
and installed hashes. Such buffers cannot qualify as the boot entry image.
The transform identity hashes its v1 domain including the terminating NUL,
followed by mesh1, mesh2, XOR0 and XOR1 in that order. Missing/unused seeds,
ambiguous sources and out-of-bounds constant spans reject.

`kirk_runtime LATENCY "timing evidence" "initialized-interface evidence"`
attaches the bounded [KIRK device](KIRK_DEVICE.md), using the same explicit
personalization meshes. It requires positive latency and both evidence strings.
The report records device state, pending DMA, completed transaction hashes,
and timing/initialization assumptions. Combining it with `ram_configuration`
currently rejects explicitly; a composed bus remains necessary when canonical
boot reaches both devices.

`kirk_sha1_runtime LATENCY "timing evidence"` additionally enables command 11
on that initialized device. Its latency has no implicit default. The public
personalized launcher explicitly supplies the same user-selected functional
latency to both commands. Reports distinguish command/result and pending state;
zero-size command 11 completes with result 16 and no output write.

Root's `build-recovery/boot-personalized-config-root` diagnostic independently
matches OpenSSL for all 61 installed wrappers, reverses them to the original
bytes, and reproduces two identical reports at the same 4,128-step CACHE
frontier. It is a precursor validation; real firmware command 8 execution still
requires the cache behavior. The scheduled device is integrated in `403e0bf`.
Original module files are intact.

## Execution priorities

See [PLAN.md](../PLAN.md) for the current sequence and acceptance gates.
The former recovery sequence is superseded by that single queue.

## Reviewed work beyond the cache frontier

Pure command 17 signature verification is integrated in `7501234`, with independent native/OpenSSL checks of the original SysMem signature and mutation rejections. The scheduled command 17 device path and native guest request/poll/readback tests are also validated. All 68 active tests pass after this integration; the manual hardware matrix remains disabled. KIRK physical access to the explicit BFC scratch window is also tested with span and alias rejection. The reached command 7 and CMAC-form command 1 primitives are integrated in `4c433ec`, following the AES-CMAC and explicit key-profile generator in `33d29ba`. Root reproduced all four crypto tests and independently checked all three original SysMem CMD7 inputs against OpenSSL. Native CMD1 produced the exact 42,242-byte KL4E payload with SHA-256 `978e40e10179c855fde109bb735e6a4fe30901b81715b4ab29a7c1cad0925c36`; three authentication mutations were rejected. These are isolated primitive checks, not canonical firmware execution. Scheduled CMD7/CMD1 integration and explicit native/public key provenance now pass the targeted device, native CLI, firmware-frontier, and launcher regression checks. Root rebuilt the shared tree and passed all 71 active CTest tests after `76e0f64` (266.60 seconds); the manual hardware matrix was disabled. The expanded CACHE18 package passed separate host and linked-binary inspection gates and independent root rebuild/review in `7a04a13`; physical capture remains pending.

The key-profile review corrected a consequential indexing error: firmware seed `0x43` selects hardware slot `0x47`, but the public compatibility key table is indexed directly by seed, row `0x43`. [KIRK_CMD7_CMD1_RESEARCH.md](KIRK_CMD7_CMD1_RESEARCH.md) records primary firmware evidence and the version-specific CMAC flags. The derivation tool emits explicit compatibility inputs; it does not identify measured console reset keys.

Root also invoked the unchanged original KL4E function at `0x88601e54` in isolation with this payload. At 2,354 scheduler steps it reaches `CACHE 0x18,63(t3)` at `0x886023d8` (word `0xbd78003f`). The diagnostic uses explicit uncached input/output aliases and does not establish full decompression. Its report is `build-recovery/kl4e-original-guest-root/run/last_run_report.json`. The expanded staged v2 probe covers `0x18` as well as the earlier `0x14` and `0x19/0x1a/0x1b` cases. Its independent review and capture runbook are linked below. The historical reviewed v1 payload remains intact. No behavior is admitted from an instruction name or an emulator's implementation alone.

An explicit post-IPL BFC data-window profile supplies the bytes consumed by the original reboot seed callback. Root has executed that isolated firmware callback and checked its complete output through guest reads; [KIRK_BOOT_SEED_RESEARCH.md](KIRK_BOOT_SEED_RESEARCH.md) documents the derivation, reproduction commands, and unresolved upstream writer. The full producer continues to stop at the same cache instruction. The prepared hardware cache capture remains necessary before admitting that operation, and no XMB frame has been produced.

## Explicit CMD7/CMD1 experiment

The native handoff accepts one optional record:

```text
kirk_static_runtime CMD7_LATENCY CMD1_LATENCY 32 SHA256 "key-bundle-path" "profile" "key evidence" "timing evidence"
```

Both latencies must be positive. The 32-byte file contains the seed-`0x43` CMD7 key followed by the CMD1 keyslot-2 key. Its exact file length and SHA-256 are verified before device construction. The record requires the initialized `kirk_runtime` profile. Input aliases of diagnostic output paths are rejected, including hard links and manifests with an earlier malformed record. Device checkpoints and transaction reports bind the actual key hashes and profile evidence.

Generate the reviewed compatibility bundle locally, then enable it explicitly:

```powershell
python tools/boot/derive_kirk_key_profile.py --output-dir build-recovery/kirk-static-key-profile
.\tools\boot\run_boot.ps1 -Recipe reboot-producer -ModuleInput personalized -ConfigSeed 0x480 -KirkLatencyCycles 7 -KirkStaticKeys build-recovery/kirk-static-key-profile/kirk-static-keys.bin -KirkStaticProfile public-compatibility-kirk-cmd7-seed43-cmd1-slot2-v1 -KirkStaticEvidence 'pinned public compatibility data; not measured reset keys' -OutputDirectory build-recovery/boot-static-keys
```

Add the explicit BFC window from [KIRK_BOOT_SEED_RESEARCH.md](KIRK_BOOT_SEED_RESEARCH.md) for the seed/scratch input needed by the subsequent firmware path. Key bytes are device inputs, never a substitute for firmware loading or authentication calls. The public launcher records the same chosen functional latency for CMD7 and CMD1; this is not measured timing.

Root's isolated original-SysMem DMA checks are in `build-recovery/kirk-original-dma-root/verification.json`: CMD7 performs 144-byte BFC DMA, and CMD1 performs the exact 42,242-byte overlapping RAM write. Independent guest request/poll/ack/readback code observes result zero and the first/last output bytes. Complete output hashes match the independent OpenSSL derivation, and both execution reports repeat byte-for-byte. The canonical producer with both explicit input profiles still stops after 4,128 steps at `CACHE 0x14`, with zero KIRK events and no framebuffer; `build-recovery/boot-cmd7-cmd1-root/root-repeat-verification.json` records that repeated result. These commands remain bring-up diagnostics and do not satisfy the XMB frame gate.

## Verification gates

`psprecomp-boot-runtime` exercises native CLI arithmetic/control/memory,
watchdog/fault behavior, bounded traces, malformed input and alias rejection.
`psprecomp-boot-firmware-frontier` requires the actual local firmware and
reproduces the current failure twice with identical reports; absent firmware
is a CTest skip, never a successful boot result. When a correction advances
firmware, independently review its new first failure before updating this
regression. Keep execution, independent fidelity, rendering and speed separate.

The bounded `HW-CP0-001` payload and host parser live in
[`tools/psp/cp0_status`](../tools/psp/cp0_status/README.md). Its local build and
post-link inspection qualify the probe package, not CPU semantics. The probe
only applies the reboot mask to its entry Status and restores that entry.
An unchanged readback cannot prove writability of bits it did not exercise.
No live PSP capture has been obtained for this package; the production
broader `MTC0 Status` write/hazard qualification remains open.

The next isolated SysMem dependency is documented in [SYSMEM_MEMORY_PROTECTION_RESEARCH.md](SYSMEM_MEMORY_PROTECTION_RESEARCH.md). Root reproduced its 206-step unconfigured and 227-step mode-1 stops. Four protection words have a source-backed indexing and permission interpretation; later register side effects, denied-access exceptions, cache transitions, and other bus masters remain unresolved. This is research for the real kernel continuation, not completed kernel boot.

## Historical capture preparation and transport recovery (2026-09-06)

The entries below preserve the sequence of load and connection failures. Current
capture and runtime status is at the top of this document.

The expanded CACHE14/CACHE18 payload is staged with a [capture runbook](ALLEGREX_CACHE18_CAPTURE.md). Root independently rebuilt it and obtained identical PRX, ELF, manifest and inspection bytes, reproduced all seven positive instruction contracts and the original plus additive rejection tests, and reviewed the C record layout and assembly. The PRX is 9,046 bytes, SHA-256 `bdd8a91616475416a9ea56b996f4d83276f4d6796e4e8bef99499cf82ac77c37`; its expected hardware record is 100,592 bytes. The historical v1 artifact and its archived normalizer remain available.

No hardware capture has occurred. The smallest outstanding device action is connecting the PSP-1000 over USB and launching its existing PSPLink 3.2.1 clean session. Canonical boot still stops at CACHE14 after 4,128 steps, with no KIRK transaction and no framebuffer. The runtime regression result remains 71 active tests passed; the manual hardware matrix is disabled. Probe structural fixtures establish no runtime cache semantics.

## PSP connected; v2 load footprint rejected

The physical PSP Type B connection and PSPLink 3.2.1 responsiveness are verified.
The v2 probe load failed with `0x800200d9`: its 379,120-byte linked image exceeds
the measured 302,080-byte largest free kernel block. No module was added, the
PSP remains responsive, and no CACHE record was produced.
[Preserved evidence](hardware-results/ALLEGREX-CACHE18-20260906.load-failure.json)
replaces the earlier disconnected-device blocker. A bounded revision will move
the same 256 KiB data buffer to an owned, aligned user-partition allocation,
keeping the cache sequences and observations intact. That revision requires
independent build/review before another capture.

The allocation correction is now built and independently reviewed as
[v3](ALLEGREX_CACHE18_V3_CAPTURE.md). Two clean builds produced identical
artifacts. Kernel image extent is 116,988 bytes; the same data-buffer capacity,
cache instruction sequences and raw record layout are preserved. The host
transport has been restarted with the separate v3 served directory. Its
read-only PSPLink version check is pending a USB reconnect; no v3 payload has
been sent.

## Physical cache capture completed

The reconnect succeeded and the exact reviewed v3 payload completed on the
PSP-1000. All 378 rows and interrupt-control records passed root integrity
review. The 100,592-byte raw record and review are committed in `88f717e`;
[observations and limits](ALLEGREX_CACHE_RESULTS.md) distinguish demonstrated
effects from unresolved policy. The loaded UID `0x04064a2f` stopped and unloaded
successfully; before/after module lists and free-memory reports match.

CACHE14 operates on one resident line per instruction. The current capture
does not distinguish oldest-access selection from allocation/physical-way
order, or establish selection when an invalid way exists. The next bounded
probe varies fill order, last touch, indexed operand and one/two-resident state.
No runtime cache semantics have been admitted yet. Canonical boot remains at
4,128 steps, CACHE14 at `0x88600b30`, with no framebuffer. PSPLink remains
connected; no further device action is currently needed.
