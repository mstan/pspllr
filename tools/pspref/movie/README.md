# Owned movie integration over the adopted runtime

These sources retain the qualified source19 MPEG/PSMF integration and current-build
movie state replay. Donor copyright/license headers are preserved. New parser and
ownership code belongs to this project's GPL integration; no firmware or game
content is included. Repository text only normalizes newlines/trailing whitespace.

The owned-entry generator selects native movie HLE normally. Use
`--movie-backend original-library` for the explicit original MPEG/PSMF frontend in
the same memory/kernel/UID/scheduler domain. Missing original imports fail rather
than silently selecting native HLE. The qualified MMX image contains the original
MPEG/PSMF modules; PSMFPlayer is absent and unreached. The counterpart still shares
native kernel, memory, scheduling, Videocodec, MPEGbase and Audiocodec lower layers.
It does not establish final hardware LLE agreement.

The bounded native path covers the MMX H.264/ATRAC3+ PMF class, real movie/menu/
highway output, and active-movie state load plus continuation. Audio PES parameters,
image dimensions, queues, source history and replay are bounded and fail explicitly
on unsupported input. State replay preserves acquired AUs, both codecs, current
YUV and actual RGB output, including skipped frames. Decoder-flush snapshots,
rewind/rollback, full cinematic drain, A/V quality and performance remain
unqualified. Old-state migration is unnecessary; backend admission precedes guest
state restoration.

Component evidence is recorded in PLAN R3 and
`docs/reference-results/NATIVE-DELIVERY-GATES-20261022.json`.
The production selection must pass its own build/admission/consumer gates; component
evidence alone does not qualify a newly built selection.

The source21 lower Videocodec repair records bounded decode/picture/stop/flush
inputs and reconstructs decoder progression without guest or ME publication. It
retains the frame-store index, ME bytes/allocator and a validated pending deadline.
Journals are limited to64MiB/16384commands per context and128MiB retained across
live contexts; state sections admit64contexts. Playback continues if history
recording exceeds its bounds, but state measurement rejects incomplete history.
SaveStart8 rejects older snapshots before guest restoration. FFmpeg-free builds
retain their existing unavailable-video behavior and reject present decoder states.
Bounded source/admission, codec progression, portable link and both current-build
warm/cold movie-state routes pass. Full runtime equality,A/V quality/timing,
natural drain,rewind/rollback and final LLE remain unqualified.
