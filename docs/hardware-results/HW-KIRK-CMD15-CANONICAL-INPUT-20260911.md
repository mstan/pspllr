# KIRK command 15 with canonical firmware input, 2026-09-11

The diagnostic boot report at
`build-step7-review/boot-cmd15-input-01/last_run_report.json` reproduces the
rejected start at PC `0x880594e8`, after 20,641,173 instructions and
21,198,785 cycles. Programmed source and destination are `0x0805a300`.
Read-only inspection of physical Main RAM records the complete 28-byte input:
all zero, SHA-256
`3addfb141cd7c9c4c6543a82191a3707ac29c7a041217782e61d4d91c691aee8`.
This inspection neither loads through the CPU cache nor admits a DMA transaction.

The independently reviewed PRX
`cb4a81ceb3722b6f182f0dfb8c427cbb6703445bb064790620f8bce856e044ea`
copied those exact bytes into an owned aligned buffer and called the firmware
semaphore service command 15 once. Input and output service sizes were 28;
the linked EABI call uses argument registers a0..a3 and t0 for command 15.
The successful 1,084-byte raw record SHA-256 is
`70c9f1fc7e8f9017a57fc98007069139d3ccbe3e4a8fb5ba155dd704f7c8b1e0`.
Output SHA-256 is
`7198fa62403437da51c732afda22c382b3b1e4f4e96f694373c762770fb4e57f`.
The input and guard lines were unchanged; output changes stayed within 28 bytes.
Owned hardware addresses were input `0x08072dc0`, output `0x08072d00`.
The canonical in-place address mapping relies on uOFW's read-then-write DMA
sequence, not a claim that the probe occupied firmware RAM at `0x0805a300`.

The owned UID `0x04083f4b` stopped/unloaded successfully. PSPLink version,
module list and memory totals were unchanged across this invocation. Frozen
source, manifest, raw data, and logs are under
`F:\Projects\psprecomp\psp-probe-host\step7-20260911-01\kirk15-*`.

`tools/psp/kirk_cmd15_seed_probe/prepare_captured_profile.py` validates the
frozen manifest, service record and canonical input before creating a new
56-byte input/output tuple and explicit profile. The runtime's optional
`kirk_cmd15_capture` declaration binds its digest, addresses, provenance and
positive functional latency. It represents one captured peripheral transaction.
The default remains fail-closed and a consumed tuple cannot be reused.

Command 15 mutates hidden RNG state: uOFW `src/kirk/kirk-rom.c:2568-2642`
mixes TRNG/SHA1, PRNG mode 3 and per-console keyseed 6. The visible output
does not reconstruct that state. An opaque completed-state identity must not
authorize later RNG-consuming commands, and no hardware RNG/reset or measured
KIRK-latency claim follows from this capture. This work is a reached Step 9
dependency of Step 7, not an interrupt-delivery gate.
