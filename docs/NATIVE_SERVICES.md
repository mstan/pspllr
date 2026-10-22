# Native caller services

`psp-native` is a separate executable with host service selection fixed at link
time. `psp-runtime` retains guest firmware syscall execution and does not link
the service dispatcher. The present native executable uses the shared Allegrex
interpreter as an explicit bring-up bridge. It is not yet an AOT game
runner or a complete VSH loader. Reports record that distinction.

The separate [generated-AOT smoke](../tools/native_aot/README.md) now executes
real output from the pinned MIT generator against the same service class.
The coordinator reproduced its guest-memory write/read, restored heap and
explicit invalid-call/memory stops. It is an experimental ABI proof, not a game
runner or a replacement for the donor's working runtime.

The GoW native player uses a different live implementation: the frozen donor's
`PSPRecomp/profiles/web/host/kernel.cpp` registers the real `Kernel` methods for
SysMem allocation, free, head-address and accounting. Its allocator, thread
stacks, UID objects and guest memory remain authoritative in that process.
The first paired reference comparison must exercise those registered methods;
qualifying only the standalone class below would not qualify the game pilot.
Do not attach both allocators to the same live memory. The October 22
[assessment](NATIVE_CONTRACT_REASSESSMENT_20261022.md) records candidate reuse
and the many-to-one LLE/native contract; [PLAN.md](../PLAN.md) owns the queue.

The first implemented family is `SysMemUserForUser`:

| NID | Behavior |
|---|---|
| `237DBD4F` | Allocate a user-partition block, returning a positive UID |
| `9D9A5BA1` | Obtain the block address; unknown/freed UID returns NULL |
| `B6D61D02` | Free a block; unknown UID returns its kernel error |
| `F919F628` | Query total free bytes in the configured heap |
| `A291F107` | Query the largest contiguous free extent |
| `ACBD88CA` | Query the locked 24 MiB primary-user partition size |

Allocation implements low, high, fixed-address, low-aligned and high-aligned
placements. Blocks occupy complete 256-byte segments; unaligned fixed requests
reserve the containing segments. The fifth argument comes from `t0`, following
the PSP ABI. Names are bounded to the UID interface's 31-byte name limit.
Freeing makes the actual extent reusable; free-space queries distinguish total
space from the largest gap across live allocations. UID values are not claimed
to reproduce firmware's private UID encoding.

The fixed-pool family implements default-attribute/default-option creation in
partition 2, deletion, free, try-allocate and allocation when a block is already
available. A pool reserves real backing from the same heap; its UID cannot be
freed as a SysMem block. Blocks have a modeled four-byte stride and a rotating
allocation cursor; the cursor sequence is checked against recorded PSP FPL
tests. Deletion releases the backing, while a free block remains owned by its
pool until deletion. Full-pool blocking allocation stops explicitly without
changing the caller or allocator. Wait queues, callback dispatch, timeout
expiry, other partitions, attributes and alignment options remain outside this
family. These calls do not claim to implement ThreadMan scheduling.

The dispatcher owns only an explicit heap inside PSP-1000 user RAM
`[0x08800000,0x0a000000)`. The loader excludes code/data images and its reserved
stack from that heap. Allocations do not zero or manufacture guest bytes.
Guest code accesses returned pointers through the same memory implementation
used for instruction execution. Other partitions and UID object families are
outside this implementation.

A completed scalar service changes `v0`, `pc` and `next_pc`; continuation comes from
the caller's aligned `ra`. Other CPU state remains owned by the caller.
Unsupported library/NID calls and invalid execution boundaries preserve CPU
and allocator state. Guest argument errors complete with the documented PSP
error behavior. The executable records unimplemented imports and unresolved
data exports as explicit stops; it never supplies a configurable success value.

The behavioral basis is the SDK import table and public firmware source:
`refs/pspsdk/src/user/SysMemUserForUser.S`,
`refs/uofw/src/kd/sysmem/{partition,memory,uid}.c` and
`refs/uofw/include/common/memory.h`. These are source-backed contracts. The
separate `NativeServices` family has not yet received a paired runnable original-firmware/reference
comparison with the same native caller cases, so it does not close milestone P1.
That comparison does not require the complete pilot or OS to boot: a runnable
bounded reference and the same native caller cases can qualify the reached
allocation/lifetime contract. Source-backed behavior and native-only tests
remain distinct from that qualification. `beads-tud.30.11` tracks the first
shared case in [PLAN.md](../PLAN.md). That first case now passes for the
[actual GoW Kernel dispatcher](SYSMEM_NATIVE_CONTRACT_RESULTS.md), including
its corrected allocator. It does not qualify this separate class or its FPL
implementation.

Build and exercise the caller boundary:

```powershell
& 'C:\msys64\mingw64\bin\cmake.exe' -S . -B build-native-services -G Ninja -DCMAKE_BUILD_TYPE=Release
& 'C:\msys64\mingw64\bin\ninja.exe' -C build-native-services psp-native psprecomp-native-services-test
& 'C:\msys64\mingw64\bin\ctest.exe' --test-dir build-native-services -R 'native-services|native-runner' --output-on-failure
```

`psp-native --prx <local-ELF-or-PRX> --output-dir <new-directory>` loads and
relocates an input, inventories imports and attempts its ELF entry with an
explicit stack, return sentinel and configured heap. Optional `--load-address`,
`--heap-base`, `--heap-size` and `--budget` describe that staged invocation;
they do not restore an original boot snapshot. Existing output directories
are rejected so earlier evidence survives. The guest-PRX regression executes
allocation, pointer writes/reads, release and queries through actual JAL import
calls. That verifies a service boundary, not recognizable menu or game pixels.

The three `ThreadManForUser` system-clock getters are also implemented:
`369ED59D` (low), `82BC5777` (wide, returning `v0/v1`) and `DB738F35`
(two-word output pointer). The equivalent kernel imports require kernel
privilege. The process-relative epoch starts at zero. The interpreter bridge
advances one microsecond per 222 retired instructions as an explicit functional
estimate. It does not model physical boot epoch, exact instruction timing,
interrupts, waits or timer deadlines. The pointer form currently accepts only
an aligned eight-byte destination in primary user RAM. SDK declarations define
the ABI; invalid-pointer fidelity has not been measured on hardware.

Additional guest providers are supplied with repeated
`--module <path>@<load-address>`. The offline linker uses actual export tables,
checks privilege/version/ambiguity and executable or mapped target ownership,
and patches function and variable imports before attaching images. All data
imports must resolve before entry; unresolved functions stop when called. The
runtime initializes providers in supplied order and rejects a nonzero provider
entry result. This is an explicit staged load, not reconstruction of the PSP
module manager or its dependency ordering.

With the private PAF and common-util providers, VSH's seven data imports and
292 total symbols link. PAF executes seven clock, partition and fixed-pool
calls, then reaches unsupported lightweight-mutex creation after 170 retired
instructions. This demonstrates
linking and initial execution only; VSH entry and XMB acceptance remain open.

The [genuine-provider consumer](NATIVE_VSH_KERNEL_RESULTS.md) now selects that
same rebuilt Kernel closure instead of attaching the detached prototype.
PAF, common-util and VSH initializers return zero; a VSH thread then reaches
an explicit registry stop. Six additional PSP-1000 profile calls match the
original-firmware reference twice, with a detected wrong-model injection.
This is partial subsystem evidence, without a native XMB frame or a claim
that the other donor imports already match their reached contracts.
