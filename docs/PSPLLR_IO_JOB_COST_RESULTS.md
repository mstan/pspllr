# PSPLLR: file/media read-job cost and deferred batching

`beads-tud.30.16.5`, campaign `beads-2wy8.1`, catalog17. Root passes107 source,
output and preservation checks. This proposes a precise read-batching deferral;
fresh validation passes258 checks/99 pinned artifacts. Root independently
reproduces all258; `.30.16.5` is deferred/unresolved. No product
optimization candidate/default change or success PR is produced. Catalog17
stays **Open**. Frozen native30 remains production baseline.

The retained native19 last-checkpoint profile records342 `sceIoRead` calls,
5.1905ms inclusive. All recorded `sceIo`/`__Io` services total6.3575ms. Dispatch
time omits the actual worker read, so it cannot establish the job's cost.
Private35 adds that missing witness on the unchanged muted, capacity-reserved
startup/movie/title prefix. All34 production sources remain exact; three
additional donor sources and one private header add host-only observation.
Reversing every edit reconstructs the complete pinned original bodies.

The observer records1,130 gap-free rows with zero drops through normal process
completion, including startup and continuation after the36-second checkpoint.
Its parent IDs distinguish nested worker, ISO and raw-sector scopes.

| Whole-process observed scope | Calls | Host ms | Returned/requested data |
|---|---:|---:|---|
| Actual asynchronous worker read and result publication | 363 | 15.6085 | 11,131,768 bytes returned; all requests complete |
| ISO reads nested in those worker jobs | 363 | 5.7431 | Same11,131,768 bytes |
| All ISO reads, including loader/startup | 373 | 6.1390 | 13,484,580 bytes |
| Raw bulk-sector reads | 369 | 5.8119 | 13,475,840 bytes;1–1,120 sectors per call |
| Individual raw-sector reads | 25 | 0.0751 | All25 return2,048 bytes |

These are **nested steady-clock host wall observations**, including observer
work and preemption. Do not sum the rows or treat them as exclusive CPU,
production A/B performance or a speedup. The workload has run repeatedly;
this is not a cold-storage measurement. Completion-wait, file open/path,
cancel/error costs and unrelated media decode are not qualified by these
scopes. This does not prove that all I/O is cheap or no future optimization
exists.

The actual adopted ISO implementation already combines aligned middle sectors
into one `ReadBlocks`, and `FileBlockDevice::ReadBlocks` passes that whole range
to `ReadAt`. The local loader is selected directly for the owned local image;
the Windows implementation makes one read for the requested byte range. No
material redundant per-sector loop is demonstrated here. Extra prefetch/cache
or a worker-thread toggle would be an unmeasured package with additional
ownership/publication/completion obligations. Defer further read batching on
this prefix until a material file/media bottleneck or redundant work is
demonstrated. This is a prioritization decision, not a reproduced defect,
hardware timing claim or implementation of a replacement.

All reached worker reads return their requested byte counts; every successful
ISO read advances its file position by the returned units. No zero/EOF,
short-read or error case is reached. Nine ISO reads assign the existing
100,000us seek estimate; the observer records assignments without reading an
otherwise uninitialized output reference. No observer adds a guest-clock read.
The existing worker result's finish tick is copied from its single ordinary
construction. Returned data, positions, EOF/errors, cancellation, memory and
code invalidation, callbacks/waits/completion, lifetime and meaningful guest
time remain required boundary outputs for any later replacement. These source
observations do not independently qualify those contracts or PSP timing.

Private35 exits0 with complete owned-entry/CPU reports. Complete37.021315s PCM
and all six guest checkpoints match production30. Five images match; the14s
animation and full RAM vary as in retained baselines, still undiagnosed.
Exit residual dispatches remain1,647,022; no new instruction-coverage percentage
is claimed. No determinism, audio/A-V, interactive or LLE agreement is implied.

Exact private deltas are checked before restoring all production30 source
bytes and removing the agent-created private header. The shared **compiled**
cache remains diagnostic35; use the explicit frozen native30 receipt. The
nine parked WIP files, owner saves/settings/sessions, GoW, genuine XMB and
unopened/Unverified window13 remain preserved. No visible/device/endpoint,
hardware, strict-boot or additional gameplay route is used.

The [machine-readable receipt](reference-results/PSPLLR-IO-JOB-COST-20261029.json)
pins the exact inputs, source/binary/helper closure, raw rows, outputs, jobs,
reservations and restoration. Existing runnable originals and unsupported
selection rejection remain unchanged. Final LLE/native comparison remains
required/deferred. Full catalog remains1 historical bounded completion,
19 partial,13 open and4 parked GoW rows. The same validator directs ONE next
catalog15 scheduling/event cost item after root reproduction and the precise
Beads deferral. Its initial overload-selector fixture failure is retained; the
full-signature repair changes only that control. PLAN remains the sole queue.
