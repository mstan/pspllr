# InterruptMan dispatch and `eret`: 2026-09-21

Accepted: `interruptman-01g-interrupt-dispatch-v1`. Root independently
rebuilt the final runtime, passed 35/35 focused tests (including 55 boot-runtime
cases), and verified seven canonical/checkpoint/control reports. Step 7 gates
2 and 4 pass for the reached KIRK path; Step 7 is **3/4 (75%)**. Gate 3 remains
open for guest-time timer deadlines and reached clock controls.

## Model admitted by the profile

The profile is only admitted together with the measured/source-backed
`intc_init`, ExceptionMan COP0, InterruptMan COP0, and MTIC/Status.IE
profiles. It models the path reached by the 01g firmware after the first
external interrupt request:

* COP0 controls 0, 2, 3, 4, 5, and 23 are plain storage after a guest write or
  an explicit seed. Control 8 accepts the startup zero clear or a word-aligned
  interrupt-context pointer; unaligned writes reject before changing state.
* The admitted Status writes are the firmwareâ€™s CU1-enable form (`old | 0x20000000`),
  interrupt-context clear (`old & 0x0fffffe0`), and restore-family merge of
  `control2` with the old Status, including the source-derived CU1 and EXL
  additions. The model intentionally uses this source-backed value class and
  does not whitelist individual PCs. `start.S:417` freely assigns CU1 with
  `ins $k1,$k0,29,1`; CU1 is therefore not documented as a fixed literal.
  These writes have no MFC0 readback hazard and do not reject pending IP.
* Interrupt-controller reads expose the masked pending words at offsets
  `+0x00`, `+0x10`, and `+0x20`, and bank-0 raw pending at `+0x04`, while the
  profileâ€™s delivery preconditions make the request undeliverable. Scheduler
  boundaries mirror the admitted pending request into Cause.IP2. Raw pending for banks 1/2 and guest pending-acknowledgement writes remain
  fail-closed; the existing enable-register admissions are unchanged.
* On the admitted Main effective-kernel path, JR/JALR targets clear bits 1:0.
  The firmware stores the handler as `func | 2` (`interruptman.c:220-224`),
  which is the source reason for the admission. User mode and the Media Engine
  are outside this scope. The broader PC/EPC/link consequences remain an
  inference; `HW-CPU-JR-LOWBITS-001` is open and no hardware measurement is
  claimed.
* Control 23 is seeded as `0x00000000` with an explicit exploratory evidence
  string. No syscall executes before the first interrupt in this replay, and
  `intrExcepHandler` saves and restores the register (`start.S:66,749`). The
  seed is carried through guest state and the report; this replay does not
  prove semantics for arbitrary seeds, and it is not a measured reset value.

The source anchors are `refs/uofw/src/kd/exceptionman/excep.S:40-58`,
`refs/uofw/src/kd/interruptman/start.S:34-120, 299-306, 400-417, 719-780`,
and `refs/uofw/src/kd/interruptman/interruptman.c:220-224`. The complete
machine-readable identity and replay list are in
[INTERRUPT-DISPATCH-INTEGRATION-20260921.json](reference-results/INTERRUPT-DISPATCH-INTEGRATION-20260921.json).

## Replay evidence

The canonical handoff is `build-step7-review/boot-dispatch-01/handoff.txt`
(SHA-256 `7a0bb3708117e58eb374eeee39c6b4b6027153179c27fb60817ba089e0dec19a`).
The root verifier ran both new output directories from this same handoff;
`boot-dispatch-02/handoff.txt` is byte-identical but was not the source for
those outputs. Both reports are SHA-256
`4e202e7fb2fd839e324cef2a811d452f9b3df1dfd629636d3ce5c86cb9422345`, retire
20,663,773 instructions, and stop at the same checked miss:

* `memory_access_rejected` at PC `0x88000960`, the
  `sceKernelDcacheWritebackInvalidateRange` operation on `0xbfc00340`
  (selector `0x1b`).
* Status is `0x00008601`, Cause is `0x80000000`, EPC is `0x88025e78`, and
  the first admitted exception base is `0x88021440`.
* The reportâ€™s `dispatch_misses.log` has SHA-256
  `10066ef08962a0ef4a71723ca2fedbf3b16a1fedf097c386d83b36dcf6783758` and
  contains zero miss records in both runs.

The focused checkpoints provide the delivery path before the later BFC
scratch miss:

| checkpoint | report SHA-256 | stop / PC | retired instructions |
| --- | --- | --- | ---: |
| entry | `80e4e601e0026b3ace8135d2802f323f335bfc4298d51d3612de2122a972935e` | `stop_before` at `0x88021440` | 20,647,468 |
| return | `6e15665d65036218c600575e78c065803a074ef4c6539c69fbe040103a6b8a6f` | `stop_before` at `0x880596b0` | 20,648,254 |
| resume | `4807b94fe202b995820d42fa3f4f19a40a763c34a978685314ad400689332c92` | `stop_before` at `0x88059688` | 20,647,970 |

The resume trace contains the architectural ERET at sequence `20647961`, PC
`0x8802334c`, word `0x42000018`. Before ERET, Status is `0x00008603`, Cause
`0x80000000`, and EPC `0x88025e78`; the next captured instruction is at
`0x88025e78` with Status `0x00008601`. All 32 GPRs match the entry
checkpointâ€™s final pre-vector state. The entire `r0`-`r31` array plus HI, LO,
FPRs, FCR31, VFPU, SCCODE, LL validity, and interrupt-control validity/enabled
state were compared directly and had no differences. Only the expected top CPU
keys (PC, next PC, cycle counters, COP0, and pending-exception state) changed.
This demonstrates the save/restore path for this replay without claiming
general interrupt-handler equivalence.

The MTIC and KIRK controls preserve the prior stop and are retained as
negative controls. Their report identities are respectively
`a3ffc41c2004dc1cc4e17677b2610ad836dfd1817bfffd1d448db79b85eb1b09` and
`7bd90d1688908add5bfe6349110cb6ab5a0ef33b3230bd4cea0615a2d3e1fc11`; both
stop at PC `0x88025e7c` with `guest_interrupt_delivery_required`.

## Validation and limits

Final runtime SHA-256: `b131a6cfbfbe494c788200745ed9b187efc6b660c3f1fcaa89225c993679be6f`. Root's final focused CTest suite passed
35/35 in 138.40 seconds with four jobs. The independently run replay verifier
passed all seven cases, including both unchanged profile-off controls. The
record lists exact paths, hashes and the ERET/register comparison. Re-run it
with a fresh output directory:

```powershell
$env:PATH = 'C:\msys64\mingw64\bin;' + $env:PATH
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' tools/boot/verify_replays.py --manifest docs/reference-results/INTERRUPT-DISPATCH-INTEGRATION-20260921.json --runtime build-step7-review/runtime/psp-runtime.exe --output-dir build-step7-review/dispatch-verify-NEW --jobs 3
```

The replay does not qualify user mode, the Media Engine, reset values,
general Status hazards, nested interrupt ordering, timer deadlines or the
complete JR/JALR PC/EPC/link contract. The compiled tier's jump behavior is
unchanged. No new hardware probe was run. The next demonstrated dependency
is the BFC 0x340 buffer's checked cache miss (`beads-tud.25.10`).
