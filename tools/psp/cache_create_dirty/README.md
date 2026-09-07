# CACHE 0x18 create/dirty discriminant probe

Status: source/build package for root review only. Do not run on PSP hardware until root accepts the exact PRX, manifest, static inspection, and staging runbook.

This focused probe targets the canonical firmware stop at `cache 0x18,63($t3)` with `$t3 = anchor + 5`, so the effective address is `target + 4` for `target = anchor + 64`. The anchor line is metadata only and is not the CACHE18 target.

The fixed record contains 48 rows: six setup cases, two touch modes, two offsets (`0`, `4096`), and two repeats. The setup cases are target hit clean, target hit dirty, two known invalid ways, one known invalid way, two clean valid victim lines, and two dirty valid victim lines. A and B are same-index victim lines at `target+0x2000` and `target+0x4000`; X is an off-index dirty control.

The critical leaf disables interrupts, performs setup, executes the one literal CACHE18, records immediate uncached K1 observations before any cached target read, then records a cached target read and two separate CACHE14 cleanup/eviction observations. The C call path records the actual linked post-flush stack-load address for cache-index exclusion. SDK cache cleanup and final K1 observations occur after the leaf returns and are recorded separately.

The probe records observations only. It does not admit runtime CACHE18 semantics, K1 operands, Media Engine behavior, alternate geometries, or unrelated selectors.