# Runtime

This directory owns the C99/C++17 `psp-runtime` target. The runtime holds the
locked machine profile, physical memory, independent main/ME cache state, CPU
contexts, interpreter floor, compiled dispatch, event scheduler, devices, and
the always-on debug surface.

Kernel behavior comes from recompiled guest firmware. Syscalls remain COP0
exceptions. Device agents access physical memory through the cache-visibility
contract rather than a coherent host view. Both CPUs run on one guest-cycle
ruler and synchronize at every cross-CPU boundary.

Shipping dependency graphs exclude developer oracle implementations. Every
first-party compiled target links `psprecomp::warnings`.

The currently buildable M0 CPU library is deliberately narrower than the
future `psp-runtime`: it provides CPU state, a fail-closed interpreter for 13
generated execution bindings, and a deterministic two-timeline scheduled-event
loop. Its initial shipping memory target provides one 32 MiB Main-RAM backing,
AddressMap-driven cached/uncached aliases, physical device access, and separate
functional I/D caches. The default refuses ME access because ME geometry and
replacement evidence are not pinned; tests opt into a visibly provisional ME
profile only to prove structural independence. Scratchpad, VRAM, MMIO, boot
ROM, devices, complete CPU state/ISA, dispatch, and all other resynchronization
barriers are still outstanding.
