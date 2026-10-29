# PSPLLR production frame-history default

Catalog18 / `beads-tud.30.16.1`, campaign `beads-2wy8.1`.
New owned builds disable frame-history recording by default. Explicit debugger
recording and one-shot screenshots still work. This removes unused recording;
the bounded MMX measurements are **neutral/inconclusive**, not a proven speedup.

The entire generated-source change from native24 to native26 is the
`NativeXmbLive.h` enabled initializer, true to false. All other32 files are byte
identical, including AOT code, validity guards, residual/error reports, memory,
kernel, scheduling, renderer and codecs. A frozen optional runtime descriptor
and helper preserve regeneration of historical builds and development modes.
The retained content observer, service-history and instruction profiler already
default off. Required correctness/admission hashes are not optional diagnostics.

Root ran the unchanged36-second MMX prefix twice per build, in A/B then B/A
order, on the same capacity-reserved Windows host/configuration, D3D11 backend
and two-logical-CPU affinity. All launches were hidden and muted with complete
PCM capture, isolated profiles and the retained input macro. No owner session,
visible window, device, GoW, XMB or strict firmware boot was launched.

| Sample | Default history | Measured process CPU seconds | Host seconds including observer |
|---|---|---:|---:|
| A1 native24 | On,2096 rows | 3.765625 | 4.140 |
| B1 native26 | Off,0 rows | 3.375000 | 3.765 |
| B2 native26 | Off,0 rows | 3.296875 | 3.891 |
| A2 native24 | On,2096 rows | 3.296875 | 3.672 |

CPU is the process kernel+user delta between paused ready entry and last paused
checkpoint. Matched debugger observations are included; the subsequent RAM read,
toggle/capture controls and teardown are excluded. It is not interactive FPS,
fresh-content cadence or whole-process startup cost. The first pair's10.37%
lower candidate CPU does not repeat: reverse-pair CPU is identical, host-wall
direction reverses, and the baseline itself varies. No speedup is accepted.

All four processes complete their entry/CPU reports and exit0. Guest
microseconds, ticks, PC and clock frequency match at all six checkpoints; all
four complete PCM files are identical. The reverse pair also matches all six
PNG files and the entire32MiB RAM hash. The first pair differs at the14-second
animation image and in full RAM; the baseline repeat differs there too. This
variation is retained and not diagnosed or presented as full deterministic
agreement. Final independent LLE comparison remains required/deferred.

On actual native26, a one-shot screenshot completes while history is disabled
and its sequence stays0. Explicit recording then produces7 rows; disabling it
again leaves7. Root's72 host methods pass. Native24/native26 regenerate and
rehash; all nine parked WIP hashes, prior original-library/window builds,
unopened window13 observations and canonical gate bytes remain preserved.

The [machine-readable evidence](reference-results/PSPLLR-PRODUCTION-DIAGNOSTICS-20261029.json)
pins raw samples, reservations, source/binary/settings/input identities,
the frozen private measurement runner and functional controls. Fresh validation
and the success PR are still required at this checkpoint. Catalog18 stays
**Partial**: owned interactive and other-consumer overhead is unqualified.
