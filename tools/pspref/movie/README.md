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
Source21 used SaveStart8 to reject older snapshots before guest restoration. FFmpeg-free builds
retain their existing unavailable-video behavior and reject present decoder states.
Bounded source/admission, codec progression, portable link and both current-build
warm/cold movie-state routes pass. Full runtime equality,A/V quality/timing,
natural drain,rewind/rollback and final LLE remain unqualified.

Source22 repairs the RGB Stop caller contract: drain submitted decoder work only,
then store total count and convert the output-pointer array. Queued/acquired AUs
remain caller-owned; repeat Stop returns zero, including a null array. Conversion
errors may follow earlier writes. New replay commands preserve decoder-only drain;
SaveStart9 and movie section6 reject older disposable states. Real codec/state
controls and production-body ABI controls pass separately; both canonical builds
and native warm/cold plus original warm consumer routes continue through36s.
The runtime Take counter includes discarded pictures and is not proof of returned
status, output-array contents or displayed final-frame parity. Immediate HLE
timing, YCbCr and full natural EOS/drain remain unqualified. These bounded gaps
do not hold independent eligible optimization work.

Source23 ends a stream at the size its PSMF header declares (offset12). Once every
declared byte is accepted, the last picture is released and an audio unit that can
no longer complete is dropped with a warning, so the ring drains and a title that
waits for `sceMpegRingbufferAvailableSize` to equal the ring size stops by itself.
An empty ring before that byte is still only a producer drain. Movie section7
rejects older states. The rule rests on that title contract, not on a hardware
trace; a stream entered part-way, or one whose header declares the wrong size, is
not covered. `movie_tail_test.py` compiles the shipped parser and state replay.
