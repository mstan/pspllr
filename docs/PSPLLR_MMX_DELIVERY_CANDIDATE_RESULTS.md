# Current private native MMX candidate

Source31 refreshes the private Maverick Hunter X package from Source24/PR27 to
accepted PR30, including the ATRAC current-build state repair. Native movie/ATRAC
remain the defaults. Rejected math batching and candidate52 are excluded. This
is a bounded private Windows candidate; final delivery and full LLE remain open.

The packaged build uses code commit
`dd698c7e571a05f21c3e69846a71ed869a8a43d2`, based on PR30
`129cf5bc9c04eb4839c8073c76e3a9c31ea5f29a`. Later publication changes are docs
only. This refresh introduces no runtime C++ changes.

## Launcher and preservation

The old MMX launcher followed an existing `Launches` junction and wrote sessions
outside its package. The original fails the real rejection control. Reusing
XMB's qualified local-directory/non-reparse guard rejects the junction before
writes or process launch. All ten launcher controls pass.

Two actual hidden/muted twelve-second launches from a relocated Unicode and
special-character path admit native movie/ATRAC. The second preserves settings,
a progress-file sentinel and all four native SYSTEM DATA files copied from
Source30. The external ISO stays byte-identical. Both processes are stopped by
the harness; these are launcher/preservation checks, not gameplay or normal exits.

For owner use, extract to a writable folder and run `Play.cmd` with the owner's
ISO path, or place that image at `game.iso`. Normal launches have a regular
window, normal audio and no debugger. Settings/native saves use the package's
`UserData`. Execution snapshots are build-specific. No ISO is included.

## Source and artifact

The package contains matching application/dependency sources, all sixty frozen
runtime inputs, accepted AOT source, pinned FFmpeg source/build materials and
`Source/Build.cmd`. A separate source copy rebuilds with MSVC14.41.34120 and
SDK10.0.22621.0 in 262.225 seconds. Delivered executable SHA256:
`67b1d1e432cb0d7223edd9e0f6d7677f61954642bc5d0154d8f9d101248ace7d`.
Rebuilt executable SHA256:
`b6efabe54f1ea80e61568a7db2d5c63780b33e8eb276553a6e8124ecaf1ab5c8`.
Both are PE subsystem2; bit-identical reproduction is not claimed. The generated
version lock prevents regeneration without changing the application version.

GPL, FFmpeg LGPL/source, FreeType FTL and full replacement-font OFL notices are
retained. All eighteen replacement PGFs match the pinned donor. Owner firmware,
ISO, saves and QA outputs are excluded.

The ZIP contains 20,333 files, 107,082,419 compressed and 373,182,359 uncompressed bytes.
SHA256: `e5579db344491603fcb556c06758242e78d9b08d69bd446774577bf48237640d`.
Independent review and root readback verify every staged archive file, all sixty
frozen sources and 168 files from the relocated tested runtime.

After replacement verification, the previous ZIP was moved unchanged to
`source24-delivery-candidate/archive-history/MMX-Source24-PR27-d2a217ca.zip`.
The retirement record maps historical receipt paths to those preserved bytes.
One current ZIP remains in Source31's private delivery directory. No owner
installation was replaced or release published.

## Reused acceptance and limits

Source24's accepted 150 guest-second highway run measured 99.87113% guest speed over
10.006212 wall seconds with 61/60 FPS snapshots. This is historical cadence evidence,
not a Source31 measurement or speedup. Owner visual acceptance, Source28 active
warm/fresh-process state continuation and Source30 native SYSTEM DATA persistence
are reused without reruns. Scripted deaths suffice; stage clear and dependent
progress-slot saves await later human QA.

The accepted 68550-site CPU source remains
`40806904268ddaaef23aac24d5d48dcb7b53c80ab08448d6465e8418df85b9b7`;
prior-route 99.839769% AOT/0.160231% residual, JIT/IR off. Coverage is not recomputed.
The maintained build-selected original MPEG/PSMF counterpart remains separate
through PR30, shares native lower services and is not final LLE. Only the native
executable is delivered here. Broader families, A/V quality/timing, rewind,
rollback, portability and whole-game/final delivery remain open. Counts unchanged.

[Current evidence](reference-results/PSPLLR-MMX-DELIVERY-REFRESH-20261101.json)
records exact identities. The unchanged
[Source24 record](reference-results/PSPLLR-MMX-DELIVERY-CANDIDATE-20261031.json)
is historical. Same-reviewer/root exact remote verification is required on the
publication head before advancing. No merge or strategy push is authorized.
