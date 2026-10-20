# Chains of Olympus donor baseline

On October 20, the private external donor compiled the owner's disc executable
to native C++ and reached the title menu, New Game and difficulty selection.
The coordinator independently repeated the 1,200-frame no-bypass run and
inspected the resulting Hero (Normal) difficulty screen. This establishes a
useful donor baseline, not a PSPRecomp product release or gameplay qualification.

The pinned MIT donor is
[psp-web-recomp](https://github.com/snuri00/psp-web-recomp/tree/37826ab881d9a593efb842fe47adfae2e9118b5d).
Its framework starts from Jessica's
[PSPRecomp](https://github.com/jessicanataliagta/PSPRecomp/tree/f6e7d415c7f447b934cc3865a31eb725f353d659),
with the donor's local patch set. License qualification is per compiled source
closure, including separately licensed codec dependencies; a repository's MIT
top-level notice is insufficient by itself.

| Private input or artifact | SHA-256 |
|---|---|
| Owner-supplied ZIP | `d46301d1d555cb58017cd63c4002e166fcb4fd89db153511174305654224ab0d` |
| ISO | `60792a8752fa595ec5ab4726be062d1e8ad0456c9914d2b8b249ef726af3026f` |
| Decrypted EBOOT | `7498bed2471b920040108077a0141c7dd3126c0d1c98c3b529e3d274ea89d9a2` |
| Native donor executable | `67b140c7ae1a5f6c6dbc645b855c62eba2822ca5a3f5462b2369751038a09b9a` |

The generator emitted 211 source units and 158,094 registered blocks; the
252-step native build passed. Both the worker and coordinator runs completed
1,200 frames with no movie bypass, failed file opens or unimplemented-import
fallback messages. The coordinator used WSL software OpenGL (`llvmpipe`) and
muted output. Those frame counts are execution budgets, not measured fresh
frame performance, audio qualification or combat evidence.

The additional 1,800-frame worker run used `PSPWEB_SKIP_MOVIES=1`. It reached an
eye transition and then a black frame. The bypass forces PMF opens to fail;
the donor MPEG implementation drains packets without decoding access units.
Neither run establishes movie playback, combat, save/reload or successful
progression beyond the opening transition. The donor also contains unknown-NID
return-zero and forced-YES dialog paths. No matching invocation was observed
in these runs; their existence still disqualifies an unreviewed wholesale import.

The exact commands, hashes, logs and captures are retained privately in
`F:/Projects/psprecomp/research/donor-gow-20261020/BASELINE-RECEIPT.md`.
The independent replay is `root-replay-01`, with its inspected capture
`root-replay-01.ppm.1200.png`. Firmware, disc bytes, decrypted executable,
generated game C++, screenshots and donor binaries are not committed here.
The GPL private decryption tool remains outside the production dependency graph.

The disc metadata independently identifies **UCUS98653, revision 1.00**,
system version 3.80 and category UG. A separately built private candidate now
retains the donor's coherent MIT CPU/memory, allocator, renderer and implemented
services while replacing its known unknown-import, forced-dialog, MPEG and
key-vault shortcuts with explicit stops. The pinned source, compile inventory,
dependency receipt and executable identities are preserved. The candidate
does not mix its allocator or thread stacks with the separate NativeServices
heap.

The coordinator reproduced and inspected the guarded title menu, then replayed
New Game and difficulty selection with actual button inputs. The game opens
`movies/dx_persinv.pmf`, fills its MPEG ringbuffer and stops at the guarded
AU/decode boundary. The replay reports 1,463 frames at termination; this is
neither a precise timestamp for the first guard nor a fresh-frame performance
measurement. The native process returns zero after handling the guest stop,
so the runner independently records `stopped_unsupported` and returns failure.
No movie skip or forced save choice is enabled. The black output at this
frontier is not movie playback.

[The guarded candidate record](reference-results/NATIVE-DONOR-INTEGRATION-20261020.json)
contains the independent menu and New Game receipts. The reusable AVC
[decoder proof](NATIVE_VIDEO.md) uses a different representative PMF; connecting
that decoder to the reached guest MPEG calls remains open.

The useful next integration unit is the donor's licensed CPU/memory/rendering
closure plus real service families under declared native contracts. MPEG,
dialogs, module substitutes and fallback registration require separate review.
The shared service adapter must stop on unknown calls and inaccessible memory;
it cannot inherit success shortcuts to reproduce this baseline.
