# Lightweight mutex lifecycle comparison

Two fresh original-firmware runs match the native Kernel for 15 calls and 14
complete 32-byte workarea observations each. Each original run interprets
5,354 instructions, including the real user-library fast paths. Both native
fault-injection runs reject the deliberately wrong `plain.unlock` result.
The 35-call allocator regression also passes with the same rebuilt host
closure. Ten workarea/ABI/identity comparison tests and the existing twelve
allocator comparison tests pass.

The initial export lookup rejected ambiguous NIDs before executing any fixture
call. The corrected lookup selects `ThreadManForUser` or `Kernel_Library` by
its live registered name as well as NID. No tested host syscall or emulator
opcode is admitted. The original kernel and user-library code remain in the
separately qualified reference; no firmware bytes are committed.

The native extension reuses the retained MIT Kernel's dispatcher, UID counter,
guest memory and scheduled thread. Workarea count and owner are authoritative
guest bytes. All original host translation units are rebuilt against the same
derived header to preserve class-layout consistency. The existing player and
frozen candidate are preserved; this closure is not yet the XMB consumer.

Supported cases are creation with zero count or recursive initial count two,
uncontended try-lock, recursive lock/unlock, nonrecursive try-lock rejection,
excessive nonrecursive unlock count, unlock while unlocked, deletion and
operations after deletion. Positive mutex and caller thread identities may
differ. All other observed words, results and continuations compare exactly.
The delete sentinels and the fast path's actual error codes are retained.

This is partial synchronization coverage. Contention, waiter handoff,
timeouts/callback order, cross-thread ownership, interrupt context and malformed
inputs remain unqualified. Unsupported contended cases stop explicitly. The
broader synchronization issue stays open; no native XMB, gameplay acceptance
or performance pass follows from this result.

The pinned exact-game GoW thread layer and Yakumo's reviewed thread layer were
checked for this reached API; neither supplies it. The current MIT Kernel
object boundary was therefore adapted using the measured original behavior.
Other donor components remain eligible as their behavior becomes relevant.

See the [structured receipt](reference-results/LWMUTEX-NATIVE-CONTRACT-20261022.json)
and [reproduction commands](../tools/pspref/threadman/README.md). Private raw
evidence is under
`G:/Temp/Codex/psprecomp/synchronization-contract-20261022/`.
