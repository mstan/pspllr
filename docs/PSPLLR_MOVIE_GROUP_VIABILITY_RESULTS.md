# PSPLLR movie group: failed native viability

PLAN A3, `beads-tud.30.17.3`. The validator of
[ATRAC PR4](https://github.com/mstan/psprecomp/pull/4) directed one coherent
`sceMpeg`/`scePsmf`/`scePsmfPlayer` selection. The first bounded checks find a
native-MPEG functional failure. No movie selector or changed product default
is implemented or promoted. There is no passing movie PR.
[Private evidence index](reference-results/PSPLLR-MOVIE-GROUP-VIABILITY-20261028.json).

The preserved `route-services-19-native` prefix already runs the game's original
MPEG and PSMF libraries over the shared native kernel/codecs: MPEG4,293 PCs /
78,837,608 guest instructions; PSMF1,101 PCs /4,572 instructions;430 native
`sceVideocodecDecode` calls, real title images and clean completion. This is a
runnable bounded original-library counterpart, not independent hardware or
whole-game LLE. PSMFPlayer is absent from this disc inventory and not reached;
no PSMFPlayer operation is qualified.

The native viability run uses retained headless02, the existing input pulses
through36 guest seconds, fresh private data, muted output and a capacity
reservation. `ForceEnableHLEFlags=28` selects MPEG, PSMF and PSMFPlayer HLE
together; there is no owned selector yet. It captures six images, complete PCM
and exit0, but only24 `sceMpegAvcDecode` calls. Images18/28/36 are black where
the original path progresses to the title. **The exit status is not a functional
pass and the short observer wall time is not a speedup.**

A retained foundation control executes zero native guest CPU instructions and
reproduces24 native MPEG decodes and the black-output failure. An explicitly
unshipped diagnostic keeps original PSMF while selecting native MPEG; it fails
the same way. These controls narrow the problem to reused native MPEG behavior,
rather than establishing an AOT CPU defect or proposing a mixed production group.

Post-start logs show MPEG1.03/CRC8f5e036c rejecting callback batches in
`PostPutAction::run`. Its error branch advances write/available counts without
advancing the validation read field; later callbacks repeatedly encounter the
rejected data. A bounded filtered service trace retains472 MPEG dispatch events
without gaps and ringbuffer observations. Dispatch exit register values are
explicitly not qualified ABI completion returns. Early14-second log/trace runs
ended before MPEG starts at16.71 seconds and provide no movie-boundary evidence.

One private repair experiment changes validation from each2048-byte cut to the
whole callback batch, retaining the same demuxer and rejection on a failed
whole-batch check. It builds and performs its current-build snapshot roundtrip,
but still produces24 video decodes and black28/36 images. It is rejected. No
unproven change to ringbuffer accounting, error behavior or guest timing is
adopted. A working native MPEG consumer boundary remains the exact unresolved
prerequisite for changing this group's default. The validation symptom is known;
the complete causal repair is not established by this investigation.

All runs are serial, bounded, muted and use isolated profiles/snapshots. No
owner-facing window, desktop/device control or PSP hardware probe occurs.
Native progress saves, parked GoW/WIP, genuine XMB and prior passing builds
remain preserved. The shared disposable source cache now has private
`pspllr-overlay-movie-experiment-08`; its immutable generator/helper identifies
the experimental native flags and batch check. It must not be described as an
accepted selector or owner preview. Reapply a selected frozen overlay before
another build; do not reset the cache or any owner work.

Final LLE/native comparison, native movie functionality, full playback/A-V/tail,
matched performance, PSMFPlayer coverage and wider gameplay remain open. This
failed item received fresh `terra_validate_a3_movie` PASS-failure-disposition:
362 pin checks, eight routes, zero-native CPU control, actual black/title images,
472 gap-free MPEG dispatch rows and exact experiment provenance. It remains
explicitly deferred/unresolved in Beads and PLAN, with no success PR or default
promotion. The validator directs only A3 synthesis counterpart viability next
(`beads-tud.30.17.4`). PLAN remains the sole execution queue.
