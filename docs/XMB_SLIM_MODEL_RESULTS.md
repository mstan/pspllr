# Bounded original Slim model contract

The model getter now has runnable original-firmware counterparts for both
PSP-1000 and PSP-2000. Two fresh actual adopted Slim callers match two fresh
original Slim runs, and a native Slim XMB Game/Video route passes. This extends
the [1000 getter result](XMB_MODEL_IDENTITY_RESULTS.md); it does not promote the
64 MB default or qualify every memory/device service.

[Structured evidence](reference-results/XMB-SLIM-MODEL-20261025.json),
[reproduction](../tools/pspref/model/README.md) and
[attribution](../tools/pspref/model/NOTICE.md) accompany the implementation.

## Original initialization and actual adopted provider

The earlier attempt combined a Slim hardware selection with the available
1000 IPL and a staged 01g-only file list. It did not reach SysMem. A structured,
bounded bootstrap report then showed that the reference's existing load-exec
loader returned false before decompression because its 02g input was absent.
The owned full input manifest already contains those files.

The new route selects the existing model-specific load-exec/reboot loader,
stages all twelve model-suffixed owned inputs and validates their raw hashes.
Eleven wrappers pass the existing reference's actual CMD5/CMD8 compatibility
roundtrip and one-byte corruption rejection; the remaining data file is copied.
This retains the disclosed zero-key reference compatibility identity. Original
inputs are unchanged; no key bytes or firmware enter the repository.

The existing loader produces model 1 / 64 MB reboot arguments. Original reboot
and SysMem code initialize the kernel before the first InterruptMan initializer.
The test resolves the actual original export, interprets its three instructions
and observes the load from `0x88014540` returning one. Neither the cached model
nor the getter is replaced. Authored boot parameters and function-entry/return
register setup remain explicit. The pinned
[uOFW SysMem interpretation](https://github.com/uofw/uofw/blob/28306bb5bd4fcdcc0c1d469bf1f3bdb885dde3e9/src/kd/sysmem/sysmem.c)
corroborates initialization from `SysMemConfig.model`; the executed code is the
owned original firmware, not uOFW or the reference's Java model handler.

Both independent original pairs complete in about 7–9 seconds of reference
execution, excluding compilation/preparation. This is a shorter subsystem
boundary, not a product performance benchmark. A missing-loader control now
reports failure and exits with code 4 in about 2.8 seconds, without invoking
the tested getter; it previously consumed the 60/120-second outer bounds.

The actual adopted kernel SDK caller returns one twice in each fresh process,
using the existing authoritative memory/object/scheduler domain. The tiny SDK
program uses the existing interpreter fallback; it is not new native CPU
coverage. Exact returns, saved registers/GP/K1, output guards, stable live
caller identity and monotone/ordered guest times pass. A retained actual Fat
report compared against the Slim reference rejects both returns. This is an
explicit cross-profile control, not a linked faulty-HLE build.

The adopted runner verifies raw and staged input hashes, unique ordered loader
stages, source identities, boot arguments, successful loading and actual CMD8
controls before running. Sixteen malformed-metadata/file controls and the
existing fourteen report controls reject. These controls are not substitutes
for the real original/adopted runs. The preserved IPL/Fat route also passes a
fresh original regression with the original three-instruction zero result.

## Menu evidence and limits

The counter-disabled native Slim route uses configuration 1, genuine owned VSH
and the existing static native executable. Five reviewed 480×272 captures show
Game/Saved Data Utility, its empty state, return, Video/Memory Stick and return.
All four guest-sampled pulses have observed release. The diagnostic gateway
retains context after deliberate owned-process loss. No visible owner window
was opened; unattended runs were muted.

This is a short route. Dynamic native-coverage percentages, desktop cadence,
audio quality, complete inventory sweeps and the formal soak remain unqualified.
The frozen native CPU/HLE/renderer build is unchanged; a model-selection flag
does not establish complete model support. Existing owner profiles/previews
remain unchanged and the fresh-profile default remains PSP-1000 for now.

A separate later original Slim run reaches the AV-codec wrapper but does not
reach VSH within 45 seconds. It is retained as an unsuccessful broader prefix.
Fixing that prefix is not a prerequisite for the bounded model contract.

## Memory observations and next boundary

Original kernel partition queries for IDs 0–12 run through interpreted export
`0xc4eeaf20`, with 16-byte outputs, preserved guards/ABI/interrupt state and
instruction witnesses. They establish original geometry at the observed phases:

| Domain / partition IDs | Fat at VSH initializer | Slim at first InterruptMan initializer |
|---|---|---|
| Kernel: 1, 3, 12 | `0x88000000`, 3 MB | `0x88000000`, 6 MB |
| Memory manager: 4 | `0x88300000`, 1 MB | `0x88600000`, 2 MB |
| User: 2, 6 | `0x08800000`, 24 MB | `0x08800000`, 48 MB |
| VSH: 5 | `0x08400000`, 4 MB | `0x0b800000`, 8 MB |

The other tested IDs return `0x800200d2` while preserving the caller's output
sentinels. The phases differ; this is not a matching-state HLE memory comparison
or proof of final retail/game partition behavior. The generic adopted ELF
loader can enlarge its user allocation domain. Proper model-specific bounds,
ownership and reached errors must be matched rather than granting all physical
RAM to an application.

`beads-tud.30.15.5` closes only the bounded Fat/Slim model-getter slice.
`beads-tud.30.15.6` owns matched memory domains and a qualified fresh-profile
default. 3000/Go/Street remain explicit targets. PLAN.md owns ordering; no strict
research or product-delivery gate advances from this result.
