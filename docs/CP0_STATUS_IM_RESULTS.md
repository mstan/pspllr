# CP0 Status IM readback results

`HW-CP0-STATUS-IM-20260908` captures the narrow InterruptMan Status IM-byte
data path reached after the CACHE8 tranche. The lossless record and review
metadata are in
[HW-CP0-STATUS-IM-20260908.json](hardware-results/HW-CP0-STATUS-IM-20260908.json).

The captured binary record is
`../psp-probe-host/cp0-status-im-20260908-01/capture-01/psprecomp_cp0_status_im_v1.bin`,
size `704`, SHA-256
`da837e824be02fa5024befefc8eb0390d7c012863041482059d34260c5654b3a`.
The reviewed PRX loaded as UID `0x04083F23`; `module_start`, `module_stop`, and
unload all returned status `0`.

Root rebuilt the frozen source snapshot with the pinned WSL PSPDEV toolchain.
The accepted artifacts are:

| Artifact | Size | SHA-256 |
| --- | ---: | --- |
| `psprecomp_cp0_status_im.elf` | `7524` | `0e4ed37dbfb242931efb29d8cfdb11e38b314e9a55820f3b9d50fdafad61753c` |
| `psprecomp_cp0_status_im.prx` | `4362` | `aabb94bb24f968a62054c368a56eaa0848a8da87ae9ed3853c26f0fb7d2d4b96` |
| `psprecomp_cp0_status_im.manifest.json` | `780` | `53a832d4e37a178244e8892752cbc3a04e5f7960635606b0c82ac449f93bd74a` |
| `static-inspection.json` | `1557` | `073321dea7792d8961be5bfd2c419c5e9b602aa468acb15af2739f29bda42499` |

Static review pinned the critical leaf at `0x00000284`, size `1328` bytes,
SHA-256 `c9495731dda1da2fbf8f9f3367b12a3a4ca50f13d3bb9dfdc0aaa9dcfaee8373`.
It contains `42` `mfc0 Status`, `16` `mtc0 Status`, `30` `mfc0 Cause`,
`18` `mfic`, and `2` `mtic` instructions. The linked text contains no `CACHE`,
`LL`, `SC`, `SYSCALL`, `BREAK`, or `ERET`, and no unreviewed privileged
instruction outside the leaf.

All four rows entered with Status `0x00088600`, Cause `0x90000020`, and IRQ
latch `1`. The probe disabled the IRQ latch for each measurement row. The
prepare write requested and immediately read back `0x00080000`; the init write
requested and immediately read back `0x00080400`; the enable write requested
and immediately read back `0x00088400`. The two zero-NOP rows and the two
four-NOP rows produced the same values. Each row restored Status to
`0x00088600` before the saved IRQ latch was restored; final Status, Cause, and
IRQ were `0x00088600`, `0x90000020`, and `1`.

This qualifies only the measured Main-core CP0 Status IM-byte readback data path
for these forms:

- prepare: `Status & 0xffff00ff`
- init: `(Status & 0xffff00ff) | 0x00000400`
- enable: `Status | 0x00008000` after the explicit init transform

It does not qualify interrupt delivery, acknowledgement ordering, arbitrary
Status masks, generalized CP0 hazard behavior, Count/Compare behavior, cache
operations, LL/SC behavior, user mode, or Media Engine behavior.

The transport cleanup has one unresolved limit. The before and after module
lists are byte-identical after stop/unload, and PSPLink version logs are
byte-identical. Kernel partition total free changed from `333824` to `333568`
bytes and remained `333568` on recheck, while max free stayed `302080`. The
frozen probe source shows no owned heap allocation and closes a successfully
opened host0 descriptor, so this result records a stable unresolved `256` byte
cleanup delta rather than claiming a full memory-baseline restore.

## Runtime integration

The opt-in `interruptman-main-cp0-status-im-v1` profile executes the two reached
firmware IM transforms without creating a Status data-readback hazard. It
preserves the existing reboot-mask behavior and refuses a prior unresolved
hazard, pending interrupts/exceptions, live LL, delay slots and unqualified
core/privilege/latch contexts. Compiled entry remains refused for this profile.

Astra independently reproduced the normal build, nine focused/regression
CTests, both Status frontier CTests, and two byte-identical public runs.
The canonical path passes both Status writes, then stops at `MTC0 zero,Count`
(`0x88023f00`, word `0x40804800`) after 13,780,433 instructions. Profile-off
preserves the old report byte-for-byte. See the
[integration record](reference-results/STATUS-IM-INTEGRATION-20260908.json)
and [canonical command](BOOT_RECOVERY.md). Step 6 remains unfinished;
`beads-tud.29` owns the reached Count write and required Compare/timer state.
