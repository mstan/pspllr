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
