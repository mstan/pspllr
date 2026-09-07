# ExceptionMan NMI init acknowledgement evidence

This note records the bounded source-compatible contract for the current `ExceptionMan` startup frontier. It is not a new physical measurement and it does not claim reset-state, NMI delivery, partial-mask, or readback semantics.

The reached runtime write is `SW v1,4(v0)` at guest PC `0x8802158c`, word `0xac430004`. At that point the guest has `v0 = 0xbc100000` and `v1 = 0xffffffff`, so the access is a 32-bit Main-kernel store of `0xffffffff` to `0xbc100004`. The owned 6.61 `exceptionman.prx` is 4,006 bytes, SHA-256 `0565eb11300b53f2c75c92bb5dc76f5e9a398605bcacd5652ca779ca530adf83`. Its text PT_LOAD starts at file offset `0xc0`; the reached store maps to file offset `0x24c`, with raw words:

| file offset | word | meaning |
|---:|---:|---|
| `0x240` | `0x3c02bc10` | `lui v0,0xbc10` |
| `0x244` | `0x3c03ffff` | `lui v1,0xffff` |
| `0x248` | `0x3463ffff` | `ori v1,v1,0xffff` |
| `0x24c` | `0xac430004` | `sw v1,4(v0)` -> `0xbc100004 = 0xffffffff` |

The matching uOFW source pattern is in `../refs/uofw/src/kd/exceptionman/excep.S` (SHA-256 `0a14c08221d72f93374054457c8246fa58f3f6b867b1ac24bb12cff4fde3bbcf`). Lines 143-153 implement `nmiInit`: build base `0xbc100000`, build `0xffffffff`, store it at offset `+4`, then clear two local ExceptionMan variables. The same file later reads offset `+0` and acknowledges through offset `+4`: raw 6.61 file offsets `0x318..0x31c` are `lui v0,0xbc10; lw s0,0(v0)`, and offsets `0x460..0x464` are `lui k0,0xbc10; sw s0,4(k0)`. uOFW lines 203-214 decode the value read from `0xbc100000` as an NMI cause/mask, and lines 294-297 write that mask back to `0xbc100004` before dispatching a handler. This supports an acknowledgement/clear command, not a plain write sink.

Local uOFW `../refs/uofw/include/common/hardware.h` (SHA-256 `eef014adb932aff78148809c51a431288d22713c60dea175038a34fd08ad9826`) names `0xbc100000` as `HW_SYS_NMI_ENABLE_MASK`. `../refs/uofw/src/ipl/ipl.c` (SHA-256 `f3894beaf6261ebcfe2374fb8ec361ffcbb741e1d2e9c4aaa11a7d625b13d69d`) also writes `0xffffffff` to `0xbc100004`, but its comment says “set all NMI flags”. That comment is ambiguous: the later ExceptionMan handler uses the register as an ACK target, and the independent references below describe acknowledgement/clear behavior.

The pinned JPCSP source snapshot is `../psp-probe-host/nmi-init-source-20260907/MMIOHandlerSystemControl.java`, 26,602 bytes, SHA-256 `acd0285301b996245bac25b5e59909d715a26e40fc5968734920ea43a2b47316`, from commit [`072c4de703738a44caf6ca8105dcf4a4293bf80e`](https://raw.githubusercontent.com/jpcsp/jpcsp/072c4de703738a44caf6ca8105dcf4a4293bf80e/src/jpcsp/memory/mmio/MMIOHandlerSystemControl.java). JPCSP routes write offset `+0x004` to `clearInterrupts(value)`, which updates its internal latch as `interrupts &= ~mask`. JPCSP separately reads offset `+0x000` from `unknown00`, so it is compatibility evidence for a write-one-clear command at `+4`, but not proof that the modeled internal latch is identical to the full `+0` readback register.

YAPSPD is consistent with the ACK interpretation. The captured source identities are:

| source | URL | bytes | SHA-256 |
|---|---|---:|---|
| YAPSPD chapter 8 | <https://hitmen.c02.at/files/yapspd/psp_doc/chap8.html> | 126,186 | `821c407c18e7086e04cdf5cecebda6c675da695e800e4b85968f119cb534f498` |
| YAPSPD chapter 9 | <https://hitmen.c02.at/files/yapspd/psp_doc/chap9.html> | 125,922 | `0af87ae874dc6c4c0616113a019e3082564e09776bc0c1ae00174ca290893d5a` |

Chapter 8 describes `0xbc100004` as NMI-related IRQ latches written to acknowledge. Chapter 9 describes a `0xffffffff` write to `0xbc100004` as acknowledging or clearing all interrupts.

The bounded runtime profile is `exceptionman-01g-nmi-init-ack-v1`, exposed publicly as `--nmi-init-profile` / `-NmiInitProfile`. It is meaningful only when composed with the already required KIRK and RAM-controller profiles for the same boot path. The source-compatible state transition for the reached write is:

- accept only 32-bit Main-kernel store `0xffffffff` to `0xbc100004`;
- require no live LL reservation;
- treat the prior NMI pending/cause latch as unknown but cleared by the all-ones write;
- set the modeled NMI pending/cause latch valid with value `0`;
- optionally record the last acknowledged mask `0xffffffff` and an acknowledgement count for checkpoint identity;
- do not seed any reset value;
- do not generate, deliver, or clear scheduler interrupts;
- do not expose a readback for `0xbc100004`;
- do not expose `0xbc100000` read semantics from this evidence alone;
- reject partial masks, other values, other widths, other cores, user privilege, live LL, and unrelated system-control offsets before device side effects.

This is enough for the current startup instruction because a write-one-clear with mask `0xffffffff` maps every unknown initial pending value to known zero. It is not enough to model NMI delivery, partial ACK masks, `0xbc100000` enable/cause readback, reset state, ME behavior, or other system-control behavior.