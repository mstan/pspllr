# XMB configured hardware-model identity

The adopted kernel getter now reads the existing initialized memory-domain
model instead of always reporting Slim. Two fresh actual adopted SDK callers
match two bounded original-firmware runs for the PSP-1000 fixture. A native
XMB Game/Video route still works. This qualifies the reached read-only getter,
not every model, firmware initialization, RAM partition or peripheral.

The subsequent [Slim counterpart](XMB_SLIM_MODEL_RESULTS.md) now also runs
original Slim initialization and matches two actual adopted callers. The
earlier results below remain the 1000 checkpoint; memory/default qualification
is tracked separately under `beads-tud.30.15.6`.

The [structured receipt](reference-results/XMB-MODEL-IDENTITY-20261024.json)
pins the builds, original instruction witnesses, caller observations and controls.
[Reproduction instructions](../tools/pspref/model/README.md) and
[attribution](../tools/pspref/model/NOTICE.md) accompany the tools.

## Runnable original and actual adopted calls

The original counterpart resolves NID `0x07c586a1` from the live original
SysMem export table at the qualified bootstrap's natural VSH initializer
boundary. Each of two calls interprets three real instructions at `0x8800a0b0`:
LUI, JR and its LW delay slot. Every opcode equals its recorded RAM word;
the load reads initialized model storage at `0x88014540` and returns zero.
Saved registers/GP/K1 and interrupt state are preserved. Tested host syscalls,
emulator opcodes and execution outside admitted kernel RAM reject.

The caller sets an authored entry/return register context and restores the
original context afterward. It does not write a desired model value or replace
the getter. The existing qualified bootstrap dependencies remain, as described
in [the reference record](JPCSP_ORACLE.md); this is not strict cold-boot proof.
Three complete original runs are retained. The latest recipe reads its
hash-checked bases from pinned Git history, preserving parked SysMem work.

The authored kernel SDK ELF invokes the actual adopted import twice in each
fresh process. Its small guest program uses the existing interpreter fallback;
the HLE provider is the actual adopted host implementation and authoritative
memory/object/scheduler domain. The host only observes natural completion and
reads the 144-byte report, without guest RAM/register seeds. Both fresh pairs
match exact returns, saved ABI including GP/K1, caller guards and stable live
caller identity. Guest times remain monotone and ordered.

The original's volatile a0 clobber, private storage addresses and instruction
history need not match. Exact elapsed guest time and adopted CP0 preservation
are not compared. This operation has no allocation, UID lifetime, error input,
callback, completion or wait/wakeup. Caller guards do not establish arbitrary
memory equivalence; the original trace has no store and the adapted provider
only reads existing model state. Permission/interrupt-context families remain
outside this legal kernel-caller slice.

## Fix, controls and native menu regression

`Memory::g_PSPModel` already receives the configured model at core startup and
belongs to the existing serialized memory domain. The fix adds its declaration
and returns that field. It introduces no model state, allocator or kernel and
does not enlarge memory or grant games additional RAM. The new delivery-overlay
command includes this correctness fix by default. `--legacy-slim-model` retains
the known faulty getter only as a regression control; older overlays/builds
remain reproducible. Strict runtime targets are unchanged.

The actual old provider returns one twice for configuration zero, and the
comparison rejects both calls. Four comparator test methods exercise fourteen
report mutations: wrong return, truncation/extra bytes, incomplete completion,
guards, NID, ABI, caller identity and time ordering. These mutations are report
controls, not linked faulty-HLE builds. The original first wrong-alias attempt
and SDK physical-only completion-marker timeout are retained as unsuccessful
harness experiments, excluded from passing pairs.

Only `Core/HLE/sceKernelHeap.cpp` differs between the retained candidate and
previous Registry build's frozen source sets. Static native CPU and renderer
source bytes are unchanged; dynamic coverage and performance are not inferred
from that. The counter-disabled, muted headless native XMB route visibly shows
Game/Saved Data Utility, its genuine empty state, return and Video/Memory Stick.
Four guest-sampled pulses have observed press/release, guest time advances and
the diagnostic gateway retains context after deliberate owned-process loss.
Actual images were reviewed. This is neither a complete menu sweep nor desktop
cadence measurement.

Both headless and desktop builds pass. A separate normal-window/audio owner
profile is prepared without launching it; existing previews and owner settings
remain preserved. Preparation is not desktop performance validation.

## Model coverage and default policy

The product targets PSP-1000, 2000, 3000, Go and Street. Physical PSP-1000
ownership selects one useful hardware oracle; it does not limit the product.
A coherent PSP-2000 is the planned default once its reached identity, memory
and owned-XMB route are qualified. Sony specifies 64 MB for that model.
[Sony PSP-2000 specification](https://sonyinteractive.com/en/press-releases/2007/pspplaystationportable-becomes-slimmer-and-lighter/)
Keep the 1000's 32 MB compatibility profile and preserve existing owner profiles.
Games retain their proper allocation limits rather than receiving all physical
RAM automatically. Do not combine incompatible features into an invented model.

| Profile | Current evidence | Remaining scope |
|---|---|---|
| PSP-1000 | Bounded original/adopted getter agreement; short native XMB route | Full model identity, partition/device contracts and complete inventory |
| PSP-2000 | Subsequent bounded original/adopted getter agreement and short native XMB route | Matched memory domains and a qualified 64 MB default; broader model/device coverage |
| PSP-3000 | Product target | Generation-specific firmware/model/provider qualification |
| PSP Go | Product target | Model/provider, internal-storage and relevant input behavior |
| PSP Street | Product target | Model/provider and reached device differences |

Selecting Slim in the reference while retaining the owned PSP-1000 inputs did
not reach SysMem within its 45-second bound; the last observed boot-MMIO PC is
`0x000100a0`. No tested getter ran. Preserve this failed experiment; do not seed
a successful model value or claim a matching Slim reference. Bounded original
initialization with legal model inputs can qualify the boundary: full Slim
cold boot is not a new prerequisite. The current donor only defines Fat/Slim
configuration values; arbitrary extra integers do not establish other revisions.
Historical menu captures configured zero with the faulty getter returning one;
their observed lists remain evidence, requiring model-specific rechecks.

PLAN.md remains the only execution queue. The bounded getter issue is completed
by the Slim follow-up; memory/default qualification moves to `.30.15.6`.
Three full inventory sweeps, formal soak,
broader HLE/LLE families and desktop performance remain open. No product or
strict research gate advances from this slice.
