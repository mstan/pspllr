# ExceptionManager CP0 initialization evidence

The Count-on firmware boot reaches real `ExcepManInit` at PC `0x88021924`,
word `0x40c0c800` (`CTC0 zero, control25`). The actual user-owned 6.61
`exceptionman.prx` is 4,006 bytes, SHA-256
`0565eb11300b53f2c75c92bb5dc76f5e9a398605bcacd5652ca779ca530adf83`.
Its first executable segment maps file offset `0xc0` to relative address zero;
the stopped word at file `0x5e4` maps to relative `0x524`, establishing module
base `0x88021400` for this trace.

The CP0 control bank and state/data bank are distinct. Local primary sources
under `../refs/uofw` identify the software ownership: `include/common/cop0.h`
names control25 as profiler base; `src/kd/exceptionman/exceptions.c:ExcepManInit`
clears it after allocating the exception pool. `excep.S:sub_0000` installs the
NMI handler through control9, then writes data25 in the return delay slot to
install the exception entry. `nmi.c:NmiManInit` clears and then installs the
handler-table pointer through control18. The actual 6.61 words and loaded
addresses establish execution; uOFW's added debug framebuffer fill is excluded.

## Read-only live consistency snapshot

The connected PSP-1000 / 6.60 ME device was read with the existing PSPLink
`cop0` command. No register write or new module load was performed. The
lossless [snapshot export](hardware-results/HW-COP0-EXCEPMAN-SNAPSHOT-20260907.raw.json)
round-trips all 1,210 bytes of `../psp-probe-host/cp0-control-exceptionman-20260907-01/cop0-live.log`,
SHA-256 `a23c5679de1976b41586f02308329389c2ec913bea5bc511bc4dbcdeeb0d340c`.

| Bank/register | Live value | Firmware use |
| --- | --- | --- |
| CXC0 control25 | `0` | Disabled profiler pointer |
| CXC0 control9 | `0x880214f8` | ExceptionMan `execNmiHandler` |
| MXC0 data25 | `0x88021440` | ExceptionMan regular exception entry |
| CXC0 control18 | `0x88022c48` | ExceptionMan NMI handler table |

These values agree with the identified module's offsets and distinguish the
two register banks. They are live firmware state, not reset seeds. This
snapshot does not measure write latency, hazards, nonzero profiler behavior,
NMI delivery, or other privilege/core contexts.

## Bounded integration contract

`exceptionman-main-cop0-init-v1` is an opt-in source-backed initialization
profile. Firmware's first accepted writes establish valid state; no guessed
startup pointers are supplied. Its intended scope is Main/kernel control25
zero initialization, aligned control9/control18 handler/table storage, and the
word-aligned data25 exception entry. The data25 write preserves the actual
return delay slot and uses the existing direct exception-entry field, without
a generic MIPS page mask. CPU operations do not recognize special guest PCs
or invoke host kernel services. Nonzero profiler behavior, unsupported control
indices, and unqualified execution contexts remain rejected.

Implementation and independent validation are recorded under `beads-tud.9.3`.
The repeated canonical run passes control25/control9/data25 initialization and
stops at CACHE26 in `build_exectbl`, PC `0x88021d88`, word `0xbcfa0000`,
operand `0x88021468`, after 13,046,131 instructions / 13,318,015 cycles. Control18
has not yet been written. Root reproduced all ten focused CTests, checked the
original profile-off rejection, and repeated the public command with identical
report and execution identity. After commit `530223e`, the normal full build
and all 82 active CTests passed in 137.88 seconds; one manual hardware matrix
test was disabled. Full-suite log: `build-recovery/exception-control-root-fullsuite.log`.
See [BOOT_RECOVERY.md](BOOT_RECOVERY.md).

## Existing boot-vector memory window

The following Main path copies module `+0x120..+0x15f` (16 words / 64 bytes)
to `BFC00000..BFC0003f`. The already-configured post-IPL window admits Main
kernel uncached K1 scalar data access to those bytes. The copy does not overlap
the existing seed/scratch data at offsets `0x200`, `0x220`, `0x280`, and `0x340`.
No new data-store semantics are needed for that copy. BFC instruction fetch,
cached aliases, vector access, LL/SC and cache operations remain unsupported;
this is not a claim that all reset-ROM/vector behavior is implemented.
