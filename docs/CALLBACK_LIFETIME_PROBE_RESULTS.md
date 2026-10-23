# Callback lifetime probe preparation

The source-only [user-mode probe](../tools/psp/callback_lifetime_probe/README.md)
builds with matching PSP EABI flags and only 12 ThreadManForUser imports.
Root reproduced its eight host lifecycle/query scenarios and seven output-path
rejections. The public build produces the exact privately reviewed ELF/PRX;
root independently parsed its user attributes/imports, 80-byte callback frame,
owned ring symbols and release SYNC. No PSP or emulator execution occurred.

The one-shot probe records real callback creation, metadata/counts, two
notifications, CheckCallback, leaf entry and deletion from an owned USER
thread. It records observations, without assuming their results. It never
reuses a successfully deleted UID. Unload is refused while owned execution or
objects are unresolved; there is no routine reset or forced thread kill.

The callback trampoline records raw a0/a1/a2 and entry context, but writes only
the linked owned ring. Its frame size preserves incoming alignment; actual
PSP entry alignment/ABI behavior is still unmeasured. Host tests execute the
actual C with controlled API stubs and do not execute this assembly or prove
callback delivery. Their seeded overflow case checks copying only.

The query export returns a copied, checksummed report with writer/count guards.
A safe transport is still needed; this package is not capture-ready. Passive
Windows enumeration still shows no Sony PSP USB device or PSPLink process.
The owner?s game playtest suspension remains in effect. USER callback results
will not by themselves establish VSH thread privilege/attribute inheritance or
bridge/Power behavior.

The authored code is MIT licensed; the applicable pinned PSPSDK BSD notice is
retained. [Structured preparation evidence](reference-results/CALLBACK-LIFETIME-PROBE-BUILD-20261023.json)
pins all builds, reviews and scope limits. Hardware evidence and native callback
qualification remain open in PLAN.md and central Beads.

## Offline report reader

The [host inspector](../tools/psp/callback_lifetime_probe/host/BSS_INSPECTOR.md)
now checks two complete, identical4,364-byte BSS snapshots against the frozen
ELF/PRX, stable module metadata, all retirement flags, event-ring copies,
guards and checksum. Its layout is generated from the actual C declarations.
Raw callback A2 remains an observation, without an assumed pointer identity.
Root regenerated the layout, reproduced two synthetic positives and20
rejections, and exercised the public inspect CLI with authored input and a
truncated-file rejection. These checks do not establish callback behavior or
that a real capture happened. No target function call or second PSP helper
is needed for the proposed passive transport. PSPLink command return0 alone
cannot establish a complete memory read; its raw output/diagnostics still
need capture-time verification.

The owner requested continued work without PSP hardware. No module was staged,
loaded or captured. [Reader evidence](reference-results/CALLBACK-BSS-INSPECTOR-20261023.json)
pins the host review and official PSPLink source assessment.
