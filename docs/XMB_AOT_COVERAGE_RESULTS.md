# XMB native instruction coverage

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
The native desktop preview is prepared but unopened. The live donor checkout
is restored after experiments. Eight prior parked WIP files remain unchanged.

No CPU speedup is established. Counter-disabled software-renderer diagnostics
were modestly slower with this AOT batch. Inherited kernel/device/HLE services
remain largely adopted; the strict LLE runtime is separate. No HLE, product or
performance acceptance gate advances.

Owner priority is now coverage first, performance later. Expand compatible
measured batches toward at least 99% of both whole-route and navigation
instruction work, pursue further inexpensive gains, and report every remaining
fallback family and measured diminishing return. Performance/HLE work follows;
do not inflate coverage by excluding startup or counting host services as
translated firmware.
