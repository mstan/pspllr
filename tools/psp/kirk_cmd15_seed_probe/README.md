# KIRK command-15 seed probe

This kernel PRX measures one bounded fact: the official `semaphore`
`sceUtilsBufferCopyWithRange` service accepts command 15 with an owned,
aligned 28-byte source and destination span, and returns its command-15 output
without touching surrounding lines.

It calls only:

```c
sceUtilsBufferCopyWithRange(output, 0x1c, input, 0x1c, 15)
```

By default the source buffer has a fixed nonzero 64-bit counter and fixed
20-byte seed suffix. `make INPUT=/absolute/path/input.bin` instead binds an
exact 28-byte file into the source manifest and linked payload. The canonical
2026-09-11 capture used the runtime's actual all-zero physical input.
Both buffers have 64-byte prefix and suffix guards. The raw record
contains before/after buffers for root review; the normalizer emits only their
SHA-256 hashes, so it does not print the console-specific RNG result.

The package never writes raw KIRK MMIO, memory-controller registers, flash, or
storage other than its one exclusive output record:
`host0:/psprecomp_kirk_cmd15_seed_v1.bin`. It performs normal cache maintenance
for the owned service buffers. It deliberately does not attempt to restore KIRK
RNG state: command 15 is itself a seed/reseed operation, so a pre/post restore
would be a second unqualified reseed.

uOFW anchors are `src/kd/memlmd/memlmd_02.c` for the official semaphore
transport and `src/kirk/kirk-rom.c:kirk_cmd15_init` for the 28-byte DMA,
TRNG/SHA1 mix, per-console keyseed 6 reseed, output, result and phase behavior.

Build and inspect locally:

```powershell
& 'C:\Windows\System32\wsl.exe' --cd /mnt/f/Projects/psprecomp/psprecomp/tools/psp/kirk_cmd15_seed_probe --exec /usr/bin/env PSPDEV=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev PATH=/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/bin:/mnt/f/Projects/psprecomp/psp-probe-host/toolchains/pspdev-v20260701/root/pspdev/psp/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin /usr/bin/make -B all inspect test
```

Only after independent review of the linked PRX, static inspection, and host
tests may the PRX be copied to the existing PSPLink served directory and loaded
once. Preserve the raw record locally; run the normalizer to create the
shareable result. A success proves the bounded service transport and span only.
It does not disclose per-console keys, establish a hardware reset seed, prove
raw register sequencing, or qualify a deterministic entropy model.

`prepare_captured_profile.py --raw RAW --manifest FROZEN_MANIFEST --boot-report
REJECTED_BOOT_REPORT --latency-cycles 7 --output-dir NEW_DIRECTORY` validates
the complete successful raw record and matches its exact input to the runtime's
failed command-15 start. It creates a 56-byte input/output tuple and explicit
single-use runtime profile. Pass the resulting `profile.json` to the public
boot launcher with `--kirk-cmd15-profile` / `-KirkCmd15Profile`.

The latency is an explicit functional input, not measured device timing. The
profile records completed opaque RNG state and permits no later RNG command.
Keep the original raw record, frozen sources, binaries, manifest and PSPLink
module-start/cleanup logs together; later source edits change future build
identities and do not replace the captured artifact identity.
