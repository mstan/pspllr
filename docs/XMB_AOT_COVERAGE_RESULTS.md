# XMB native instruction coverage

The genuine firmware XMB boots, enters Saved Data Utility, returns and changes
categories on the native CPU build. The final batch executes **99.84973%** of
startup plus navigation instructions natively, and **99.86215%** during the
unchanged 14..23-second navigation interval. These are observed main Allegrex
instruction counts on this route, not host CPU time or the fraction of the PSP
operating system reimplemented. Performance remains unqualified.

Two fresh interpreted references and three fresh native runs match at six
paused checkpoints each. The third native comparison reuses the first reference.
Exposed GPR/FPR/VFPU bits, CPU/control banks, HI/LO, FPU control, reported threads
and modules, modeled PC/time/ticks/clock and every 4 KiB page of the **32 MiB main
RAM** match exactly. Service-call counts, indirect-call counts and executed PC
counts also match. There are no memory exemptions or numerical tolerances.

The batch contains 123,122 compiled instruction sites across 3,164 nonempty
emission groups. Selection considered 2,125 symbol regions and 1,089 reached
blocks missing from the symbol inventory; 50 selected regions contained no
supported instructions to emit. These are not 3,164 fully compiled functions.
Unsupported operations and guarded accesses still use the interpreter. The measured whole route
retires 365,952,239 of 366,502,975 instructions natively; navigation retires
117,350,240 of 117,512,235. The owner accepts the remaining approximately 0.15%
and has deferred further coverage expansion and performance tuning.

The [expansion receipt](reference-results/XMB-AOT-COVERAGE-EXPANSION-20261023.json)
pins the runnable reference/native builds, observations, comparisons, scalar
check and review. The original 51-check caller/fault review still passes. The
24-check coverage review additionally checks full-state comparisons, accounting, static
native bodies, preserved guards and rejection of altered results or malformed
evidence. The final desktop preview was subsequently opened at the owner's
request, windowed with audio. Owner feedback: "A bit sluggish but honestly not
bad." [The handoff receipt](reference-results/XMB-OWNER-PREVIEW-20261023.json)
records this qualitative observation; formal desktop/controller/audio and
performance QA stay open. The owner reaffirmed that LLE scaffolding and matching
borrowed-HLE contracts remain mandatory.

## Remaining interpreter work and batching

The whole-route tail is 550,736 instructions. Its largest families are captured
PAF syscalls (342,670), PAF cache operations (102,747), uncaptured/unmapped code
(61,313) and opening-plugin code unloaded before capture (19,621). Actual guarded
fallback retirements total 2,618. Smaller syscall families and six control
operations complete the partition. There is no remaining supported, captured,
ordinary instruction family left uncompiled in this inventory. This establishes
the stopping point for this route, not universal instruction or menu coverage.

The 800-routine batch first reached 99.61175% whole-route / 99.77222% navigation;
the broader symbol batch reached 99.71832% / 99.81851%. Capturing all loaded
modules once and compiling reached blocks outside incomplete symbols produced
the final result. This avoids one missing function per rebuild and does not
require recovering complete function boundaries before translating known code.

Comparisons select the same **external inputs**. RTC comes from a recorded
original run, applied through the existing replay time API at the unchanged
first paused firmware entry. Recorded creation/access/write times for copied
NAND files and the empty Memory Stick directory tree are preserved on fresh
private fixtures. Ordinary filesystem operations still execute. No guest
register, RAM or scheduler state is overridden, and CPU clock/virtual elapsed
time are unchanged. The comparison initially rejected differing real clock and
fresh-copy file dates; matching those inputs removed the differences without a
memory exemption or relaxed tolerance. Owner profiles use their normal clock
and persistent files; this pairing is limited to comparison fixtures.

The native HI/LO implementation additionally passes 10,240 executed edge cases
against the pinned interpreter's actual `Int_MulDivType` C++ body, including
zero divisors, signed overflow and accumulator wrapping. Generation keeps
unknown instructions, dynamic code changes and unsupported data accesses on
the original path. Guard attempts may repeat; residual accounting uses actual
interpreted retirements rather than attempted guard counts.

The original 32-bit compiler host exhausted its heap on the larger batch.
`xmb_build.py` now defaults to the installed 64-bit MSVC host; the original host
remains available with `--compiler-host default`. This requires one cache
refresh. Reference builds omit unreachable native bodies while retaining the
same selected-PC witness inventory and zero native retirements.

## Reproduce the expansion

Run from this repository with the retained private inputs. Use fresh output
paths. To regenerate either implementation, set `--reference` only for the
all-interpreted counterpart; restore each overlay after its build. Both builds
use the same selection, code, inputs and observation boundaries.

```powershell
$task = 'G:/Temp/Codex/psprecomp/ppsspp-xmb-20261023'
$donor = 'G:/Temp/Codex/psprecomp/gow-exact-candidate-20261022/upstream'
# Add --reference for the interpreted counterpart.
python -X utf8 -B tools/pspref/xmb_aot.py --source-root "$task/source-build/checkout" --compiler-donor $donor --profile "$task/aot-profile-08/receipt.json" --discovery "$task/batch-discovery-01/receipt.json" --module-capture "$task/coverage-reference-01/receipt.json" --scope whole --functions 1200 --reached-blocks --output <fresh-overlay>
python -X utf8 -B tools/pspref/xmb_build.py --source-root "$task/source-build/checkout" --overlay <fresh-overlay>/receipt.json --frontend headless --output <fresh-build>
python -X utf8 -B tools/pspref/xmb_aot.py --source-root "$task/source-build/checkout" --compiler-donor $donor --restore-overlay <fresh-overlay>/receipt.json
```

Run once for each retained reference/native build, selecting a fresh observation
directory for each run. The runner chooses an available debugger port, launches
headlessly, mutes output and bounds the route.

```powershell
python -X utf8 -B tools/pspref/xmb_leaf_observe.py --foundation-receipt "$task/interpreter-route-01/receipt.json" --build-receipt <build>/receipt.json --websocket-wheel "$task/websocket_client-1.9.0-py3-none-any.whl" --profile --aot-state --rtc-reference "$task/coverage-reference-04/receipt.json" --metadata-input "$task/coverage-reference-06/input-metadata.json" --output <fresh-observation>
python -X utf8 -B tools/pspref/xmb_aot_coverage_compare.py --reference <reference-observation>/receipt.json --candidate <native-observation>/receipt.json --output <fresh-comparison>.json
python -X utf8 -B tools/pspref/xmb_aot_inventory.py --profile <native-observation>/receipt.json --output <fresh-residual>.json
```

The offline coverage review accepts two fresh pairs, the executed scalar check
and the original caller/fault review. It performs no firmware or GUI launch:

```powershell
python -X utf8 -B tools/pspref/xmb_aot_coverage_review.py --reference "$task/coverage-reference-09/receipt.json" --candidate "$task/coverage-native-08/receipt.json" --reference "$task/coverage-reference-10/receipt.json" --candidate "$task/coverage-native-09/receipt.json" --source-root "$task/source-build/checkout" --scalar "$task/coverage-scalar-check-01/receipt.json" --previous-review "$task/root-aot-review-03/receipt.json" --output <fresh-review>
```

## Initial substantial batch

The first substantial native CPU batch executes blocks across 34 reached PAF
routines (4,197 compiled instruction sites). Three fresh 23-second guest routes
retire 74.9606%, 74.9606% and 74.9616% of the fixed 14..23-second navigation
interval natively. The first run covers about 52.03% of startup plus navigation.
These are dynamic instruction counts, not host CPU time or the fraction of the
operating system reimplemented.

The compiler adapts the pinned GPL-3.0 Allegrex decoder/scalar emitter recorded
in [the donor inventory](DONOR_INVENTORY.md). Private translations use the
working core's single CPU, memory and scheduling domain. Per-instruction code
and delay-word guards, original cycle estimates and original IR observation
boundaries remain. Unknown instructions/data fall back to the interpreter.
There is no JIT or instruction-semantic interpreter call inside compiled
bodies. One MULT site remains interpreted. Routine `0x0894a7ac` is excluded:
its original/native observations entered with different time and memory, so
it has no accepted pair.

Two fresh pairs compare 34 real caller entries/returns each: exposed GPR,
FPR/VFPU bits, FCR31/cached FP condition, continuation, reported threads,
modeled time, code, SHA-256 memory-access transcripts and final written
windows match. Linked wrong-return and wrong-store variants are each rejected
from equal inputs in the expected domain. This exact CPU translation check
does not require future HLE operations to preserve instruction/access history.
The offline root review passes 51 checks and independently reconciles native
counts against compiled PCs. Utility entry/return, Video and Game images from
the final first route were inspected. Desktop/controller/audio QA stays open.

Reproduce with the private receipt paths in the
[structured result](reference-results/XMB-AOT-COVERAGE-20261023.json):

```powershell
python -X utf8 -B tools/pspref/xmb_aot_review.py --evidence-root <task-root> --source-root <task-root>/source-build/checkout --output <fresh-review>
```

`xmb_aot.py --help`, `xmb_build.py --help` and
`xmb_leaf_observe.py --help` describe generation, source builds and actual
call/profile captures. Build receipts freeze source and executable hashes;
observations run headlessly with muted output and fresh private firmware and
registry copies. Firmware, generated native code and executables stay private.
At this initial batch milestone the desktop preview was prepared but unopened. The live donor checkout
is restored after experiments. Eight prior parked WIP files remain unchanged.

No CPU speedup is established. Counter-disabled software-renderer diagnostics
were modestly slower with this AOT batch. Inherited kernel/device/HLE services
remain largely adopted; the strict LLE runtime is separate. No HLE, product or
performance acceptance gate advances.

The coverage-first target is now met and its residual accepted. Further work
should qualify reached inherited service contracts and measure performance when
resumed, keeping the all-interpreted counterpart and portable renderer available.
This milestone does not qualify inherited services or establish a CPU speedup.
