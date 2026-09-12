# CP0 Status IM2 transition probe

This is the narrowly scoped follow-up for the Step 7 frontier at firmware PC
`0x8802466c`. It temporarily clears IM2 from the saved Main-kernel Status,
captures that state, then applies the exact firmware set operation
`clear_status | 0x200`; the latter is the original saved value. It records
zero-NOP and four-NOP readbacks for both writes, restores saved Status, and
restores the latch last.

It never writes Count, Compare, SystemTime, INTC, or another device register.
An invalid latch or entry Cause IP-pending state records a non-mutating exit.
The normalizer is lossless: a failed restoration or an unexpected observation
is evidence in the raw record, not something it repairs.

Build and inspect with the PSP SDK environment used by the existing probes:

```sh
make -B all test PYTHON=python3 PSP_CONFIG="$PSPDEV/bin/psp-config"
```

Do not load this PRX until its linked disassembly, manifest, normalizer test,
and an explicit capture procedure have been reviewed.
