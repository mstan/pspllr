# PSPLLR: scheduling/event job cost and deferred consolidation

`beads-tud.30.16.6`, campaign `beads-2wy8.1`, catalog15. Root passes108 source,
output and preservation checks. This proposes a precise queue/event-consolidation
deferral. Fresh validation passes193 checks/41 pinned artifacts; root independently
reproduces all193. `.30.16.6` is deferred/unresolved. No
optimization candidate/default change or success PR is produced. Catalog15
stays **Open**; explicit frozen native30 remains production baseline.

Retained native19 profiling records58,157 `_sceKernelIdle` calls/257.2588ms
inclusive,244,689 semaphore signals/19.4600ms and234,541 semaphore waits/18.2887ms.
Those last-checkpoint dispatch scopes select investigation; they do not prove
reducible scheduling cost. Retained171-sample native27 host attribution mainly
selects AOT boundaries and includes waits; it is not exclusive CPU attribution
or evidence of a scheduling speedup. The rejected inlining package stays retired.

The source already implements event-driven idle: `CoreTiming::Idle` advances
the downcount toward the next event, then rescheduling advances time and runs
due callbacks. `ProcessEvents` drains due events in one loop. Private36 adds
the smallest missing aggregate witness over the unchanged muted, reserved
startup/movie/title prefix. All34 production sources remain exact; two extra
donor sources and one private header add observation. Reversing every edit
reconstructs the entire pinned original bodies. No guest-clock read is added.

| Whole-process observed scope | Calls | Host ms |
|---|---:|---:|
| Idle including rescheduling/events | 59,776 | 109.4577 |
| Existing idle cycle skip | 59,776 | 1.3796 |
| Rescheduling including events | 391,313 | 185.7491 |
| Callback check within rescheduling | 391,313 | 8.0775 |
| Next-thread selection within rescheduling | 373,793 | 10.6676 |
| Context switch within rescheduling | 92,067 | 5.5314 |
| Advance including event processing | 402,488 | 133.6135 |
| ProcessEvents including callbacks | 402,488 | 114.1061 |
| Ordered event-queue insertion | 74,055 | 2.6117 |

The existing idle path skips7,191,683,235 guest cycles. Queue insertion visits
222,089 entries in total, at most9 for one insertion. The measured callback
scopes include AudioUpdate39.0005ms, SAS completion27.6932ms, I/O sync completion
10.9111ms, scheduled wakeup6.8020ms and display/vtimer/GE events. These are
**nested and sometimes recursive host steady-clock wall scopes**, including
instrumentation and preemption. Do not sum them or infer exclusive CPU shares,
production A/B performance, regression or speedup. Whole-process counters cover
normal completion after the36-second checkpoint and37.021315s complete PCM;
they are not the same interval as the retained last-checkpoint dispatch profile.

The aggregate recorder emits27 reached keys with no out-of-range index or
truncated event name. Event keys retain registered names; each callback records
its existing lateness argument once and passes that integer unchanged. No
additional guest time query is performed. Lateness values are observations of
the adopted runtime, not a PSP timing qualification. Recursion reaches depth11
across the nested scopes, another reason not to subtract/sum aggregates as
though they were disjoint jobs.

No material redundant queue walk or non-native idle loop is demonstrated.
Replacing a queue whose reached insertion visits at most9 entries is not a
useful measured package here. Skipping callback checks or combining events by
count alone would require a coherent contract preserving their state effects,
waiter priority, timeout/cancel, callbacks, interrupt delivery, completion order
and meaningful guest time. The actual rescheduler checks callbacks, processes
events and respects dispatch/interrupt state before choosing/switching threads.
Callbacks can cause further scheduling. The ordered queue inserts new equal-time
events after existing ones; a replacement must preserve that order where
observable. No such consolidation is implemented here. Defer this slice until
a material redundant event/device job is demonstrated, rather than rewriting
the queue or dropping events speculatively. This is a cost/prioritization
decision, not proof that no scheduling optimization exists or a new mismatch.

Private36 exits0 with complete owned-entry/CPU reports. Complete PCM and all
six guest checkpoints match production30. Five images match;14s animation and
full RAM vary as in retained baselines and remain undiagnosed. Exit residual
dispatches remain1,647,022; no new instruction-coverage percentage, determinism,
interactive, audio/A-V or independent LLE agreement is claimed.

Exact private deltas are checked before restoring all production30 cache source
bytes and removing the private header. Shared **compiled** cache remains
diagnostic36; use the frozen native30 receipt. All nine parked WIP files,
owner saves/settings/sessions, GoW, genuine XMB and unopened/Unverified window13
are preserved. No extra gameplay, visible/device/endpoint, hardware or strict
boot run is used. Native HLE/original admission and one runtime authority remain
unchanged; final LLE/native comparison remains required/deferred.

The [machine-readable receipt](reference-results/PSPLLR-SCHEDULING-JOB-COST-20261029.json)
pins raw counters, exact sources/helpers/binaries/input/runner, reservations,
outputs and restoration. Full catalog remains1 historical bounded completion,
19 partial,13 open and4 parked GoW rows. This does not close catalog15 or wider
synchronization/lifecycle `.30.14`. Initial output-path/x64 affinity-control
harness failures are retained; their repairs affect only private controls. The
same validator directs ONE next catalog9 RAM/code-access host-cost item after
root reproduction and Beads deferral. PLAN remains the sole execution queue.
