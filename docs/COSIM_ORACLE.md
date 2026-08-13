# Cosimulation and oracle contract

PSPrecomp uses separate instruments for separate truths. No single comparison
is allowed to claim more than its independence and modeled surface support.

## Interpreter versus compiled tier

The first implemented same-process protocol compares complete structured CPU
state at strictly advancing, cycle-keyed checkpoints. The interpreter submits
first and the compiled engine must follow at the identical sequence and Main
CPU cycle. The protocol latches its first failure so a later match cannot hide
an earlier divergence.

Memory observation is non-destructive and requires a quiescent authoritative
`MachineMemory`. The current checkpoint retains canonical bytes for physical
RAM, VRAM, configured Main/ME functional I/D caches, and memory-control/profile
identity. Domain-separated SHA-256 digests accelerate mismatch classification;
exact byte comparison decides equality and identifies the first physical address
or canonical cache/control offset on mismatch. This deliberately hashes the
complete modeled state today.
Dirty-region incremental hashing remains a performance follow-on and must
preserve the same canonical comparison surface.

Both engines share decoded semantics and timing tables, so agreement proves C
emission parity but cannot prove PSP accuracy. The current protocol is an
in-process checkpoint contract; external transport, schema negotiation, and
the full corpus coordinator remain open.

Admission requires four validation gates: known-equal success, injected
register divergence detection, injected memory divergence detection, and
protocol/checkpoint ordering failure detection. Those gates are now executable
alongside the first framebuffer-derived compiled slice. A future cross-process
shared state schema must retain them. Undefined fields require explicit masks
backed by hardware evidence.

## Independent instruments

PPSSPP is authoritative only for narrow visible/API surfaces it models well;
JPCSP LLE supplies boot/module/MMIO ordering leads; uOFW supplies names and
control-flow hypotheses; hardware-derived pspautotests and PSPLink settle PSP
semantics. Emulator processes are developer-only and independently authored.
`JPCSP_ORACLE.md` records the pinned-source assessment and the qualification
gate that must pass before a Jpcsp trace is admitted. The built-in HLE autotest
runner and the experimental LLE reboot path are separate instruments; neither
is presently a structured, repeatable PSPrecomp oracle.

Comparisons use defined test-owned buffers, relocated bytes, binding results,
GE streams, framebuffer/audio output, and ordered events. Whole arbitrary RAM
diffs against an HLE oracle are not meaningful. Boot comparisons align by
architectural checkpoint and order/state/caller, not frame.

Every trace carries test ID, machine/firmware digests, input seed, ordered
records, compared ranges/fields, undefined masks, and tool identity.
The future PSPLink instrument follows the same record discipline. Its current
availability, probe backlog, and ask-again rule live in `HARDWARE_ORACLE.md`;
emulator agreement cannot silently close an item queued there.
