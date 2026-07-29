# PSP interrupt-control instruction probe

This bounded kernel PRX answers the reached `HW-IRQ-002` question for exact
`MFIC rt,$0` and `MTIC rt,$0` words on the reviewed PSP-1000/6.60 ME profile.
It records entry, disable, restore, and settled reads at fixed spacings of
0, 1, 2, 4, 8, 12, 16, and 20 NOPs.

Each assembly leaf keeps observations in registers while interrupts are
disabled. It writes no memory until it has issued `MTIC` with the exact entry
state, waited 20 NOPs, re-read the settled state, and issued the same restore
again. Every disabled interval is fixed and comparable to the PSPSDK's
reviewed interrupt suspend sequence. The payload touches no flash, idstorage, Memory
Stick, MMIO, firmware data, cache operation, power/reset API, or persistent
configuration. Its only output is an exclusive
`host0:/psprecomp_irq_control_v1.bin`.

Build with `make clean all`, then run:

```
python inspect_irq_probe.py \
  --elf psprecomp_irq_control.elf \
  --prx psprecomp_irq_control.prx \
  --manifest psprecomp_irq_control.manifest.json \
  --profile ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json \
  --output static-inspection.json \
  main.c irq_sequences.S exports.exp Makefile generate_build_id.py \
  inspect_irq_probe.py normalize_irq_probe.py test_irq_tools.py README.md \
  ../llsc_local/inspect_llsc_probe.py \
  ../metadata_handshake/inspect_metadata_handshake.py \
  ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json
```

Run `python test_irq_tools.py` as the independent normalizer rejection check.
The inspector pins the manifest, ELF/PRX module attributes and imports,
literal instruction sequences, exclusive output path, fixed record size, and
I/O call surface. Exercise the normalizer's rejection behavior independently
before changing the oracle row from `SPECIFIED` to `READY`.

Live execution uses the preservation-first PSPLink procedure in
`docs/HARDWARE_ORACLE.md`: read-only `ver`, `pwd`, plain `ls`, and `modlist`
preflight; one invocation; copy and normalize the result before cleanup; stop
and unload only the returned UID; then confirm module absence and responsive
`ver`. Never reset, reboot, relaunch PSPLink, or attempt recovery on failure.
