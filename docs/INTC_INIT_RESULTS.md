# InterruptMan INTC initialization, 2026-09-07

Status: the reviewed initialization endpoint has passed final validation (`beads-tud.19`).
The interpreter now executes all three firmware INTC initialization writes.
Two public runs repeat exactly and INTC-off preserves the original rejection.
Focused tests, the full suite, and new/preserved frontier checks pass.

## Demonstrated boundary

Two root runs in `build-recovery/boot-control14-root` produce identical report
and execution-identity bytes. The report SHA-256 is
`ebcf3a04bc424f0b68d47d76b221bee2bf44dbdaeeb2259aeb7835dd0bd27579`.
It stops with `memory_access_rejected` after 13,777,702 instructions and
14,081,884 Main active cycles. The first rejected access is:

| Field | Value |
|---|---|
| Instruction PC | `0x88023d3c` |
| Word | `0xac220008`, `SW v0,8(at)` |
| Virtual / physical address | `0xbc300008` / `0x1c300008` |
| Store value | `0x2000000f` |
| Rejected-access cycle | `14,081,883` |
| Diagnostic | `unsupported boot peripheral register` |

The attempted value comes from the decoded SW source and the trace's pre-step
`gpr[2]`. The existing rejected-access record contains a zero value placeholder;
it is not evidence that firmware attempted to store zero.

The final CPU state reflects architectural data-bus exception entry: PC and
EBase `0x88021440`, EPC `0x88023d3c`, Cause `0x1c`, Status `0x2`, pending
exception true. This differs from the first rejected instruction's location.
Control14 is valid `0x88028400`; control15 is valid zero. IRQ remains valid and
disabled, with no live LL. The initialization did not switch the guest stack.

## Primary firmware evidence

The actual 15,884-byte `../dumps/firmware661/out/F0/kd/interruptman.prx` has
SHA-256 `0b715829dc182a473375be2f8fe2a0e1120aaf037a1b13fcf653aa18d9ff2c5f`.
File offset `0xc0` maps to loaded text base `0x88022d00`. Root independently
decoded the eight words at file `0x10f0..0x110c`:

```text
3c01bc30  lui at,0xbc30
3c022000  lui v0,0x2000
3442000f  ori v0,v0,0x000f
ac220008  sw v0,8(at)
ac200018  sw zero,24(at)
ac200028  sw zero,40(at)
03e00008  jr ra
0000000f  sync
```

This is uOFW's `sub_1030`, called by `IntrManInit` before
`ReleaseContextHooks`. Matching source at revision
`5e192e75a83d043d5a65db21128d62758e5741f5`:

- `../refs/uofw/src/kd/interruptman/start.S`, SHA-256
  `fcecdeed77189d428da6314622a4f36119bafb69ee73ca2bf155f8feaf80bfcb`.
- `../refs/uofw/src/kd/interruptman/interruptman.c`, SHA-256
  `1332c73f52042fcfeb5cc7a753e63f143c84614a7637713307b6bc639614ca88`.

The nearby save/restore helpers identify offsets `8/0x18/0x28` as enable-state
banks. Restore forces `0x2000000f` into bank 1. Treating the initialization
tuple as disabling the represented interrupt enables is a functional inference
from firmware, not a measured hardware reset or reserved-bit readback claim.

There is a concrete reference-emulator discrepancy. JPCSP's
`MMIOHandlerInterruptMan.java` (SHA-256
`a71d042bea855d7ef609357a8de72a91ef809fc959ecebec4b5ca4b8fb2bf48f`)
uses bank-3 bits `6:7` and `16:17`. Actual firmware words at file
`0x1184..0x119c`, matching uOFW assembly, instead extract packed bits `7:6`
and `15:14`, combine them into the low nibble, and store that nibble at
`+0x28`. The emulator mapping must not override this binary evidence.
General nonzero bank-3 writes remain outside this initialization task.

## Bounded device decision

Implement a separate opt-in `interruptman-01g-intc-init-v1` endpoint. Admit
only 32-bit writes `+8=0x2000000f`, `+0x18=0`, and `+0x28=0` from Main kernel
with an explicitly valid disabled IRQ latch, no LL, no pending exception,
and no EXL/ERL. Qualify at the instruction, without restricting guest PC,
source register, or write order. Each bank starts unknown and gains validity
only from its guest write. Preserve the written value separately from any
functional disabled-enable state; the literal `0x2000000f` is not an enabled
interrupt mask.

Reads, other values/offsets/widths, ME access, pending/acknowledgement state,
interrupt delivery, priority, timing and reset state remain unqualified.
Checkpoint identity must retain the profile and each bank's validity/value;
default-off routing and report bytes must remain unchanged. Repeated admitted
writes are idempotent. The next actual firmware run will determine which
later behavior needs work. No XMB frame exists.

## Demonstrated initialization result

With `-IntcInitProfile interruptman-01g-intc-init-v1`, both public runs in
`build-recovery/boot-intc-root` produce report SHA-256
`f308f382fb555ee7c72cca850cb9d40d5023aef4477c85fe34a18b526c5e999e`.
All three bank writes execute, establishing valid literal values
`0x2000000f`, zero and zero, with separate valid logical enabled masks zero.
No host seed or guest PC restriction performs the initialization.

The next rejection is CACHE8 at PC `0x88024948`, word `0xbc880000`, EA
`0x88023168`, after 13,777,735 instructions / 14,081,917 cycles. This is
the actual first `ReleaseContextHooks` operand, offset `0x28` in its line.
The aligned-only CACHE8 policy rejects before effects. All 32 KIRK operations
still complete. See [the command and artifact hashes](BOOT_RECOVERY.md).

Root corrected one delegated test assumption: the first runtime access marks
the installation phase closed even when the access rejects. Establishing that
phase before the rejection checkpoint allows the test to verify unchanged
memory/cache/device state and the exact original BusError. The corrected
memory CTest passes in 13.54 seconds; native boot and launcher tests pass in
14.78 and 11.55 seconds. The full RuntimeOnly suite passes 87 active CTests
in 612.44 seconds (629.27 seconds including build). The new frontier passes
in 28.77 seconds after root corrected mode admission and both shared cycle
branches; the preserved off frontier passes in 29.79 seconds. All 88 current
active registrations are covered. The single manual evidence matrix remains
disabled. Source policy checks pass and the tested native hash is unchanged.
See `build-recovery/intc-root-validation.json` and `intc-root-full-build.log`.

## Reached follow-on enable chain

The post-CACHE4 root reproduces these literal Main-kernel, disabled-latch writes
to `+0x08`: `0x2000000f` (initial state), `0x2008000f` (first enable and one
idempotent reassertion), then `0x2048000f` (follow-on enable). The endpoint
records only these observed transitions and their exact reassertions. Root 18
then stops at the next distinct value `0x20c8000f` at `0x88023dc0`, after
18,271,593 instructions / 18,745,219 cycles. This trace is firmware-path
evidence, not a general INTC bitmask or interrupt-delivery claim.
