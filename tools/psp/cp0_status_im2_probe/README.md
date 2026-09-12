# CP0 Status IM2 probe

This is the sole proposed hardware action for the Step 7 frontier at firmware
PC `0x8802466c`: measure the exact Main-kernel request `entry Status | 0x200`.
It saves Status, Cause, Count, and the MFIC latch; writes Status once; captures
zero-NOP and four-NOP readbacks; restores Status; and restores the latch last.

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
