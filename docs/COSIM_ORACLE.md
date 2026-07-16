# Cosimulation and oracle contract

PSPrecomp uses separate instruments for separate truths. No single comparison
is allowed to claim more than its independence and modeled surface support.

## Interpreter versus compiled tier

Cycle-keyed lockstep compares complete structured CPU state and a strong
incremental digest over dirty memory, followed by byte inspection on mismatch.
Both engines share decoded semantics and timing tables, so agreement proves C
emission parity but cannot prove PSP accuracy.

Admission requires four validation gates: known-equal success, injected
register divergence detection, injected memory divergence detection, and
protocol/checkpoint ordering failure detection. The shared state schema is
compiled into both sides. Undefined fields require explicit masks backed by
hardware evidence.

## Independent instruments

PPSSPP is authoritative only for narrow visible/API surfaces it models well;
JPCSP LLE supplies boot/module/MMIO ordering leads; uOFW supplies names and
control-flow hypotheses; hardware-derived pspautotests and PSPLink settle PSP
semantics. Emulator processes are developer-only and independently authored.

Comparisons use defined test-owned buffers, relocated bytes, binding results,
GE streams, framebuffer/audio output, and ordered events. Whole arbitrary RAM
diffs against an HLE oracle are not meaningful. Boot comparisons align by
architectural checkpoint and order/state/caller, not frame.

Every trace carries test ID, machine/firmware digests, input seed, ordered
records, compared ranges/fields, undefined masks, and tool identity.
The future PSPLink instrument follows the same record discipline. Its current
availability, probe backlog, and ask-again rule live in `HARDWARE_ORACLE.md`;
emulator agreement cannot silently close an item queued there.
