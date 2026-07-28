# Local PSP LL/SC probe

`HW-CPU-002-LLSC-001` asks one bounded question: what raw `SC` result and
owned-word state follow five exact, finite local sequences in an aligned
PSPLink user module on the reviewed trace-profile seed?

It does not probe CP0, exceptions, delay slots, privilege, threads, callbacks,
interrupts, cache instructions/APIs, aliases, DMA, ME, GE, MMIO, PSP storage,
or firmware data. It cannot resolve the composite `HW-CPU-002` question.

## Payload boundary

The probe is a bare `PSP_MODULE_USER` PRX. It has no CRT, `main`, main thread,
self-unload, exit-game call, or unbounded loop. `module_start`:

1. exclusively creates `host0:/psprecomp_llsc_local_v1.bin`;
2. runs five cases with 32 finite trials each in an 8192-byte, page-aligned,
   module-owned BSS buffer;
3. records its read-only PSP module UID, performs one fixed 2792-byte result
   write, and closes the descriptor;
4. returns.

`module_stop` is an exact return-zero export. PSPLink owns the later
`modstun` cleanup. The only imports are
`sceKernelGetModuleIdByAddress`, `sceIoOpen`, `sceIoWrite`, and `sceIoClose`.
The module UID is embedded in the raw record and must match the launch/cleanup
transcripts, distinctly binding each fresh load within the preserved capture
evidence even when all semantic outcomes agree. Loss of the USB transport can
still block host0 I/O;
no payload can remove that physical failure mode. If execution, result
capture, or cleanup fails, preserve logs and stop. Do not relaunch PSPLink,
reboot, reset, exit, power off, or attempt recovery commands as part of this
runbook.

## Exact sequences

Every assembly leaf receives a result pointer, target pointer, ordinary-store
value, and proposed SC value. The +4 and +4096 offsets are immediate fields in
the audited leaf instructions, not C-selected pointers. There is no call,
branch, or stack access between `LL` and `SC`.

| Case | Intervening operation |
|---|---|
| `baseline` | none |
| `load_control` | ordinary load from target +4 |
| `same_store` | ordinary store to the reserved word |
| `near_store_plus_4` | ordinary store to target +4 |
| `far_store_plus_4096` | ordinary store to target +4096 |

The near/far cases are observations at those exact offsets, not claims about
cache-line or reservation geometry. All input words are restored by module
unload because they exist only in the probe's BSS. Trial order rotates through
the five cases so one case cannot occupy one contiguous time/preemption phase.

## Build and static inspection

The Makefile uses the reviewed metadata payload's direct bare-PRX link:
`-nostartfiles`, `linkfile.prx`, `psp-fixup-imports`, and `psp-prxgen`.
The exact trace-profile artifact is a source input and its exact-byte SHA-256
is embedded in the PRX and output.

```sh
make clean all
python inspect_llsc_probe.py \
  --elf psprecomp_llsc_local.elf \
  --prx psprecomp_llsc_local.prx \
  --manifest psprecomp_llsc_local.manifest.json \
  --profile ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json \
  --output static-inspection.json \
  main.c llsc_sequences.S exports.exp Makefile generate_build_id.py \
  inspect_llsc_probe.py normalize_llsc_probe.py aggregate_llsc_runs.py \
  README.md \
  ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json \
  ../metadata_handshake/inspect_metadata_handshake.py
```

The inspector rejects import drift, CRT/data lifecycle drift, non-user module
identity, profile/source/manifest drift, missing embedded identities,
unexpected sequence words, ELF/PRX sequence differences, and any COP0,
`CACHE`, `SYSCALL`, or `BREAK` instruction in the payload text.

The strict normalizer requires the exact 2792-byte shape, hashes, counts,
terminator, and optional expected hash arguments. For an aggregatable live
capture it also reads the real launch and cleanup log files, requires the same
payload name and UID plus zero stop/unload status, and hashes those bytes into
the normalized record. Structurally valid anomalous hardware outcomes are
retained for review; malformed evidence is rejected.

## Preservation-first live runbook

No live execution is authorized merely because this directory builds. A
separate adversarial review must accept the exact clean-build PRX, manifest,
inspection, parser fixtures, and this runbook before the queue becomes
`READY`.

For an authorized attempt:

1. Create a new empty host-only directory and serve exactly one independently
   hash-verified PRX. Keep logs outside it.
2. Require `psprecomp_llsc_local_v1.bin` to be absent and record preflight
   `ver` plus `modlist`.
3. Invoke the PRX once. Never invoke this single-load payload twice.
4. Preserve the raw result and copy it outside the served directory.
5. Use only the UID returned by that invocation with `modstun`.
6. Prove module absence with `modlist`, then prove PSPLink responsiveness with
   `ver`.
7. Normalize the preserved result with all three manifest hashes, the run ID
   (`1`, `2`, or `3`), and the real launch/cleanup log paths:

```sh
python normalize_llsc_probe.py result.raw.bin \
  --expect-source-sha256 SOURCE_SHA \
  --expect-sequence-sha256 SEQUENCE_SHA \
  --expect-profile-sha256 PROFILE_SHA \
  --run-id 1 --launch-log run-1-launch.stdout.log \
  --cleanup-log run-1-cleanup.stdout.log \
  --output run-1.normalized.json
```

Run three fresh, cleanly unloaded attempts. A case is stable only if all 96
observations agree on the case-level `SC` outcome and every trial has zero
record-consistency anomalies. Any disagreement remains unresolved; there is
no majority vote.

After normalizing each run, use `aggregate_llsc_runs.py` with exactly the
three normalized JSON paths. It rejects identity or shape drift, preserves
anomalies, and requires three distinct run IDs, module UIDs, normalized files,
raw-capture hashes, and exact launch/cleanup transcript pairs. It reports a
semantic claim as
eligible only when all 96 baseline and all 96 load-control attempts succeed
with zero anomalies and every store case is also unanimous. Stable failed
controls remain unresolved rather than becoming evidence by majority or
unanimity. Its `--output` path is also exclusive-create.

An accepted result is scoped only to aligned module-owned user RAM, model code
`0`, devkit API `0x06060010`, trace-profile SHA-256
`f267dca871e45756a9579d7054b5df15f0215f3ba63ce2e5aee215bd5feeff1b`,
and the exact inspected instruction windows. Exact motherboard identity,
interrupt/exception behavior, scheduler effects, aliases, cache semantics,
DMA/ME/GE, and cross-thread invalidation remain excluded.
