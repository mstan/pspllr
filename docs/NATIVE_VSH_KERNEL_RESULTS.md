# Genuine VSH on the game Kernel

The actual owned PAF, common-util and VSH initializers now return zero on one
native `Kernel`/`Runtime`/guest-memory domain. Two fresh reviewed consumer runs
record 8,650 instruction fetches and then stop at common-util's first registry
request, `sceReg:92E41280`. This is an initializer milestone, not an XMB frame.
VSH creates a real thread; no completion flag or initialization state is forced.

The root PRX loader now exports a staging-only, hash-bound linked capsule.
It resolves 292 symbols, including required data imports, before any guest
execution. A separately selected native consumer reserves those images in the
game Kernel's allocator and executes their file-backed executable bytes through
the retained interpreter. It uses actual registered native imports, the same
UID counter and scheduled threads. The detached service prototype does not
participate in that process. The existing game renderer/route remains available.

Six bounded profile contract calls have paired evidence from two fresh original
firmware runs and two native dispatcher runs. The original firmware executes
154 instructions for the six calls in each run, without a tested host syscall
or emulator instruction. It reports VSH caller level 4, PSP-1000 model 0 and a
24 MiB primary-user partition; SDK write/readback returns `0x06060110` and the
compiler setter accepts VSH's actual `0x00030306`. The fixture injects direct
export calls at original `vsh_module.module_start`; native calls run on a
scheduled loader thread with explicit VSH attributes. The caller-level query
and SDK readback expose dependencies/state for comparison; they are not claimed
as additional natural VSH import sites. The native comparison matches
returns, preserved ABI/K1 and continuation. An injected model result of 1 is
rejected in both runs. Private storage and instruction counts may differ.

The SDK value is established by guest write, not an assumed reset seed. An
exploratory incompatible SDK version enters an original firmware assertion
loop and exhausts the bounded instruction budget. That run is retained as a
rejection, never a pass; the native versioned setter explicitly rejects that
unsupported input. The compiler setter is likewise limited to the sole
compared value `0x00030306`; two fresh comparisons of that narrowed build
match and reject the wrong-model injection. No broad firmware-version or unprivileged-call contract is
claimed. These calls have no caller buffer, ownership, callback or wait outputs;
asynchronous timing and interruption remain outside this bounded fixture.

All 18 native host objects are rebuilt against one derived header. The existing
35-call/seven-payload allocator fixture and 15-call/14-workarea mutex fixture
still match this closure and detect their original injected mismatches. The
root native-service, module-linker and runner checks cover staging without
execution, unresolved-data rejection and preservation of existing outputs.

Remaining consumed services are not automatically qualified by reaching VSH.
The priority-attribute mutex use, interrupt masking/delivery, other donor
services, registry/configuration, provider/module lifetime and subsequent
rendering/input/audio need their reached comparisons. There is no native XMB
visual/input evidence or performance pass. The reached native registry caller
currently has K1 zero, whereas an original live registry caller was observed
with `0x00100000` at a different kernel-export boundary. That difference alone
does not establish a thread-start/inheritance defect: syscall entry can change
K1. The correct caller/syscall boundary remains to be compared; copying a value
into a thread would not qualify it. The bounded
[original Registry scaffold](../tools/pspref/registry/README.md) runs its real
initializer and empty-root mode-2 Open/Close with declared HLE dependencies in
two fresh scheduled runs. Open writes handle `0`, and Close(0) succeeds. This
supersedes the former I/O handoff stop for the bounded original reference;
the subsequent sequential native handle comparison below is now matched.
The actual consumer context and broader `.30.14`/`.30.15` issues remain open.

The [structured receipt](reference-results/NATIVE-VSH-KERNEL-20261022.json)
pins owned image identities, reference/build/report hashes, substitutions,
normalization and the explicit next stop. Raw capsules, code windows and
reports remain under `G:/Temp/Codex/psprecomp/vsh-kernel-20261022/`.
[Reproduction commands](../tools/native_vsh/README.md) keep this runnable.

The selected host family now has explicit flash mount routing. It no longer
reads flash1 requests from the disc root; unconfigured flash1 stops. A real
Kernel file-dispatch fixture checks four different device payloads and rejects
the restored disc alias. Its rebuilt closure retains the allocator and mutex
matches and their original injected-error rejections. The consumer stages the
two owned Registry files into a private hash-checked copy; all three provider
initializers still return zero in 8,650 instructions, then stop at the same
unsupported Registry Open. No Registry result or native XMB frame follows from
staging the data. See the [mount receipt](reference-results/NATIVE-FLASH-MOUNTS-20261023.json).

Adding the owned Registry PRX as a fourth provider currently rejects its
syscall-export boundary before guest execution. The linker reported 26
function errors; the old runner instead blamed uncommitted variables. The
runner now preserves the primary function failure and emits per-symbol link
errors. Seven authored CLI cases and the real four-provider zero-instruction
replay pass the diagnostic checks. Existing syscall/privilege guards remain.
Resolved provider calls already patch staged bytes; no capsule export-record
feature is needed for those calls. [Evidence](reference-results/NATIVE-REGISTRY-PROVIDER-FRONTIER-20261023.json).

The [bounded Registry reference](reference-results/REGISTRY-SUBSYSTEM-REFERENCE-20261023.json)
now resumes normally through I/O scheduling. Its original export/loaded helper
instruction fences, preserved handoff rejection and deliberately corrupted
helper rejection pass. This supports the next reached native Registry family;
it does not make a full strict syscall table a prerequisite for HLE. The
subsequent handle/error cases and actual dispatcher comparison below pass for
their bounded caller profile. No native XMB frame has been obtained.

The [sequential Registry handle pair](REGISTRY_NATIVE_CONTRACT_RESULTS.md) now
matches 14 calls twice through the actual Kernel dispatcher, including shared
numeric handle-zero lifetime, observed errors and every caller buffer window.
Its selected GPL closure retains allocator/mutex matches and the old rejection
checks. The real consumer still stops before Registry Open returns because its
child caller does not meet the compared role. Original thread creation and
attribute normalization are next; the bounded pair does not qualify that context
or advance the native XMB milestone. The old-family control reaches the same
frontier but differs in time-dependent import records, so raw replay equality
is not claimed.
