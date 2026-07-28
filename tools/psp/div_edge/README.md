# PSP DIV edge probe

`HW-CPU-001` remains `SPECIFIED`. This directory prepares one bounded H0
user-mode payload for later independent review; it does not authorize a PSP
run or change the queue state.

The probe captures raw HI/LO results for exact `DIV` and `DIVU` leaves. The
build explicitly pins `-mabi=eabi`, under which the fifth argument arrives in
`t0`. Each divide leaf therefore starts with `MTHI a3; MTLO t0`, with no stack
argument load, executes one literal instruction word, waits one reviewed
`NOP`, then reads LO followed by HI and copies the explicitly ordered
`{HI, LO}` result. A separately pinned no-DIV leaf uses two `NOP` operation
slots and round-trips the seeds. Using `.word` prevents the assembler from
inserting divide-by-zero or signed-overflow helper sequences.

The twenty cases are:

| Case | Operation | Numerator | Denominator |
|---|---|---:|---:|
| HI/LO seed round trip | no DIV | `0x13579bdf` | `0x2468ace0` |
| signed zero divide by zero | `DIV` | `0` | `0` |
| signed one divide by zero | `DIV` | `1` | `0` |
| signed `0x1234` divide by zero | `DIV` | `0x00001234` | `0` |
| signed negative 16 divide by zero | `DIV` | `0xfffffff0` | `0` |
| signed minimum divide by zero | `DIV` | `0x80000000` | `0` |
| unsigned zero divide by zero | `DIVU` | `0` | `0` |
| unsigned one divide by zero | `DIVU` | `1` | `0` |
| unsigned `0xffff` divide by zero | `DIVU` | `0x0000ffff` | `0` |
| unsigned `0x10000` divide by zero | `DIVU` | `0x00010000` | `0` |
| unsigned high-bit divide by zero | `DIVU` | `0x80000000` | `0` |
| unsigned maximum divide by zero | `DIVU` | `0xffffffff` | `0` |
| signed overflow | `DIV` | `0x80000000` | `0xffffffff` |
| disputed signed `DIV(1,-1)` | `DIV` | `1` | `0xffffffff` |
| normal signed positive/positive | `DIV` | `100` | `3` |
| normal signed positive/negative | `DIV` | `100` | `-3` |
| normal signed negative/positive | `DIV` | `-100` | `3` |
| normal signed negative/negative | `DIV` | `-100` | `-3` |
| normal unsigned | `DIVU` | `0xf0000001` | `0x11` |
| existing runtime unsigned control | `DIVU` | `0x80000000` | `0xffffffff` |

Each case has 32 trials with distinct recorded HI/LO seeds. Execution order
rotates by trial so no case owns one contiguous timing phase. The normalizer
checks record structure, identities, raw inputs, seeds, and the no-DIV and
defined arithmetic controls. It deliberately does not treat any HI/LO result
from the disputed cases as an anomaly or as accepted semantics.

## Safety boundary

The PRX is a bare `PSP_MODULE_USER` single-load module. It creates no thread,
callback, alarm, semaphore, or persistent kernel object; executes no CP0,
`CACHE`, `SYSCALL`, or `BREAK` instruction; touches no PSP storage, MMIO,
firmware data, cache API, reset, power, or self-unload API; and has no unbounded
loop. It exclusively creates `host0:/psprecomp_div_edge_v1.bin`, performs one
fixed 25840-byte write, closes it, and returns. `module_stop` is an exact
return-zero export and PSPLink owns any later stop/unload.

The only imports are `sceKernelGetModuleIdByAddress`, `sceIoOpen`,
`sceIoWrite`, and `sceIoClose`.

## Build and static inspection

```sh
make clean all
python inspect_div_probe.py \
  --elf psprecomp_div_edge.elf \
  --prx psprecomp_div_edge.prx \
  --manifest psprecomp_div_edge.manifest.json \
  --profile ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json \
  --output static-inspection.json \
  main.c div_sequences.S exports.exp Makefile generate_build_id.py \
  inspect_div_probe.py normalize_div_probe.py aggregate_div_runs.py README.md \
  ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json \
  ../metadata_handshake/inspect_metadata_handshake.py \
  ../llsc_local/inspect_llsc_probe.py ../llsc_local/generate_build_id.py
```

The inspector binds the PRX, source bundle, exact instruction words, and trace
profile; checks the bare lifecycle, import NIDs/call counts, record object,
exclusive output arguments, and PSP-storage exclusion; and compares each exact
leaf byte-for-byte in the ELF and PRX.

## Preservation-first future run

Live use requires a separate adversarial acceptance of the exact clean build,
inspection, parser rejection tests, and this runbook. If accepted later:

Use `pspsh -p 10000` for every PSPLink client. Immediately after a fresh
`usbhostfs` connection, the first read-only `ver` may time out while transport
settles. In that one case only, terminate the host `pspsh` client (never
PSPLink or the PSP) and retry one read-only `ver`; do not reset or relaunch
anything. To verify the served root, use `pwd` and require `host0:/`, then use
plain `ls`. Do not use `ls host0:/`.

1. Create a new empty host-only run directory and serve exactly one
   independently hash-verified PRX.
2. Require the result path to be absent; preserve preflight `ver` and
   `modlist`.
3. Invoke the PRX once and preserve the raw 25840-byte result outside the served
   directory.
4. Before cleanup, normalize a copy with the exact manifest hashes and require
   both `capture.control_gate_passed` and `capture.capture_gate_passed` to be
   true. If either gate fails, preserve all evidence and stop for expert review;
   do not unload, reset, or relaunch anything.
5. Stop/unload only the exact UID returned by that invocation.
6. Preserve module-absence `modlist` and responsive `ver` postflight.
7. Normalize the preserved result again with the exact manifest hashes and the
   real launch/cleanup logs.
8. Repeat only as authorized with three fresh loads and distinct raw hashes,
   then aggregate without voting:

```sh
python aggregate_div_runs.py run-1.json run-2.json run-3.json \
  --output aggregate.json
```

On any transport, execution, capture, or cleanup failure, preserve evidence and
stop. Do not relaunch PSPLink, reboot, reset, exit, power off, or attempt
recovery commands as part of this runbook.

An eventual result is scoped only to these exact user-mode leaves and reviewed
trace profile. It does not settle interrupts, exceptions, delay slots, HI/LO
interlocks, thread scheduling, aliases, cache behavior, ME/GE/DMA agents, or
other numerator/denominator values.
