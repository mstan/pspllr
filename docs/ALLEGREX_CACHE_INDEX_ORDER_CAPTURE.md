# Focused CACHE14 selection capture

The 216-row probe follows the [physical v3 observations](ALLEGREX_CACHE_RESULTS.md).
Root independently reviewed the C and actual linked assembly, checked the
stackless SDK flush against `refs/uofw/src/kd/loadcore/cache.S`, reproduced the
positive and malformed instruction/record tests, and clean-built the frozen
package. Both builds have identical PRX, ELF, manifest and inspection bytes.

Package: `F:/Projects/psprecomp/psp-probe-host/cache-index-order-20260906-01`.
PRX SHA-256: `21f16ec257b983604ed855bc12fa76639f1ee0d9587e0867016b65cf46d9d784`.
ELF SHA-256: `118f40d238b2e21457e5a03ef488a3ba8cf76080387c43d6fa602efe8722149c`.
Manifest SHA-256: `3923d6007c9cb6093832346871bb18739051a4036a31f48c42bff9e56e8da5a7`.
Inspection SHA-256: `2e63598a26d94b9be912a60d698a5f216759646c00150c7481c1a77042ce35e4`.
Linked image extent is 53,560 bytes, below measured kernel max-free 302,080.
Only owned static data and record buffers are used; expected raw size is 33,080.

The final post-SDK caller tail has exactly one cached load, `lw v0,4(sp)`.
The 85-word interrupt-controlled leaf records that address, uses K1 for all
record/backing observations, and performs only the intended A/B/X cached
accesses. It executes two identical CACHE14 instructions without cached reads
between them. The parser retains and flags stack-index collisions, failed
stale-backing preconditions and unexpected touch/control observations.
An absent-line touch intentionally adds a clean resident.

For the connected session, preserve the existing v3 served files in a sibling
archive, then place this exact PRX in the same live USBHostFS served directory:
`F:/Projects/psprecomp/psp-probe-host/allegrex-cache-20260906-03/served`.
The verified host child is PID 37848, executable from the recorded PSPLink
3.2.1 Windows package. Keep the working connection; use a fresh `capture-01`
under the focused probe package. Record host root and payload hash there.

Preserve `ver`, `ls`, `modlist` and `meminfo`; load only
`host0:/psprecomp_cache_index_order.prx` once. Preserve the returned UID and raw
`psprecomp_cache_index_order_v1.bin` outside served, then `modstun` only that UID.
Compare module lists and free-memory reports and verify `ver` responds.
On failure preserve evidence before investigating. Normalize using the frozen
package's `normalize_cache_index_order.py` and manifest. Independently review
raw controls and selection patterns before admitting runtime behavior.

This package is hardware evidence for the canonical boot blocker. It does not
complete firmware boot or produce an XMB frame.
