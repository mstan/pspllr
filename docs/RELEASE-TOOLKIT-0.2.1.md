# Private PSPLLR toolkit 0.2.1

The developer toolkit adds checked ELF symbol discovery, optional normalized
DWARF evidence and an exact-input compiler adapter. The native generator admits
qualified VFPU branch selectors 0–5; reserved selectors retain fallback. The
[burndown](../PLAN.md#debug-symbol-runtime-and-discovery-burndown) and
[qualification record](reference-results/PSP-DEBUG-SYMBOL-BURNDOWN-20261105.json)
give the executed evidence and explicit limits. No PSP Menu or MHX player
binary is replaced by this toolkit release, and no gameplay/performance or
whole-hardware accuracy claim is added.

Private repository: `mstan/pspllr`; tag `v0.2.1`. The assets are
`PSPLLR-toolkit-windows-x64-0.2.1.zip`,
`PSPLLR-toolkit-linux-x86_64-0.2.1.tar.gz`, and `PSPLLR-source-0.2.1.zip`.
The two toolkit packages belong in `G:/Nextcloud/Games/PSP`; source/checksum
assets and historical evidence remain outside that delivery directory. Replace
the earlier toolkit archive for each platform only after verifying the new copy.
Preserve all player packages, settings, saves and running sessions.

Both toolkits bundle their existing native entry point, isolated Python and
pyelftools 0.32 with its license and source. External compiler checkouts and
build tools remain required. Original game/firmware images, private discovery
maps/profiles, generated guest code and optional Unicorn research fixtures are
excluded. The compiler source revision and decoder correction are checked
before use; translation is not a playable-title qualification.
The `python` subcommand also ignores host Python environment settings and
user-site packages; standalone Linux validation exposed the inherited failure
when a caller supplied an incompatible `PYTHONHOME`.

The release gates are standalone bundled-interpreter command/argument checks,
actual `discover` and `compile` against an authored ELF fixture on each platform,
retained executable research/reference counterparts, source/dependency/license
closure, archive content/hash readback, private GitHub upload/download identity
and final Nextcloud-copy hash verification. The existing entry-point binaries
are reused only while their C++/CMake source remains identical to 0.2.0.

Full-tree source policy still reports the six stubs/two purity findings recorded
in the pre-existing baseline. The new source adds none; these scoped toolkit
gates do not assert a successful full-repository build or erase donor markers.
The source commit's D6 row stays open until actual packaging and delivery pass;
the subsequent delivery record is the authority for completion.

Published and delivered November 5, 2026 from `19d85c2`. The
[verified delivery record](releases/toolkit-0.2.1-delivery.json) resolves the
annotated tag to that exact source commit and records standalone checks, full
remote downloads/server digests and Nextcloud copy hashes. Both old toolkit
archives were removed only after replacement verification. Disposable Windows
and WSL packaging stages/download duplicates were cleaned; private corpus
fixtures and necessary raw evidence remain outside Git and delivery folders.
