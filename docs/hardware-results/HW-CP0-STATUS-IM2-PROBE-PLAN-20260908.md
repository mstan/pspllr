# CP0 Status IM2 write probe plan, 2026-09-08

The canonical Step 7 replay reaches `MTC0 t6,Status` at `0x8802466c` with
old Status `0x00008400` and requested Status `0x00008600`. This is an
additional IM-bit write, distinct from the previously measured IM-init and
`old | 0x8000` forms. It remains fail-closed pending this observation.

The smallest required action is a dedicated kernel PRX with one output record.
It must:

1. Save entry Status, Cause, CP0 Count, and the `MFIC rd=0` latch.
2. Set the latch to disabled only when its saved value is valid 0 or 1.
3. Compute `requested = entry_status | 0x00000200`, execute `MTC0 requested,$12`,
   and retain the exact zero-NOP and four-NOP Status/Cause/Count readbacks.
4. Restore the exact saved Status, read it after four NOPs, restore the saved
   latch last, then record final Status/Cause/Count/latch.

It must not write Count, Compare, SystemTime, INTC, or any other device
register. A preflight IP-pending result is a recorded non-mutating exit. The
raw record must retain all observed fields and validation failures; it must not
repair tail bytes or overwrite the first failure during cleanup. After saving
the record, unload only the returned module UID and verify PSPLink remains
responsive.

This measures only the literal `old | 0x200` Main-kernel Status form under the
captured entry conditions. It does not establish generic Status write masks,
reset state, interrupt delivery, a source assertion, or handler return.
