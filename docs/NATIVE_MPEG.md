# Native MPEG integration

The experimental native frontend replaces the guarded donor MPEG object with
actual program-stream demultiplexing, AVC access units, H.264 decoding and
ATRAC3plus PCM output. The donor's generated CPU, memory, scheduler, GE and
other host objects remain the frozen implementation. This is a compile/link
selection, with one authoritative guest memory and allocator.

Video PES packets are reassembled into H.264 access units rather than treated
as individual frames. SPS/PPS prefixes remain with their picture. Decoder
buffering consumes the submitted AU and reports zero pictures until output is
available. The guest's framebuffer argument is a pointer slot; both the slot
and pointed output span are checked. The supported movie class uses
limited-range BT.601 conversion and PSP 8888/5650/5551/4444 packing with stride
validation. This does not qualify general AVC profiles or color metadata.
Stream tokens and AVC ES handles have explicit registration/allocation and
release lifetimes. The pointer-returning registration/allocation calls use
null for failure, following the [SDK declarations](https://github.com/pspdev/pspsdk/blob/master/src/mpeg/pspmpeg.h).

The separate streaming audio parser follows ordered PS/PES lengths, selects
the declared private audio stream and retains incomplete units across ring
chunks. For the opening movie's selector zero, its eight-byte framing header
precedes 744 coded bytes. The real decoder writes 2,048 stereo sample frames
per AU into the guest's 8,192-byte output buffer. No audio samples are invented.

The coordinator independently reproduced the complete opening audio stream
through the parser and unchanged LGPL codec: 1,292 units, 482 source timestamp
anchors, 2,646,016 samples per channel and PCM FNV-1a
`c29f4f40715dfc7e`, with no parser residue. This matches the independent wrapper
proof in [Native audio](NATIVE_AUDIO.md). Fixture decoding alone does not prove
the registered guest ABI, visible movie playback or A/V synchronization.

`sceMpegAvcDecodeFlush` has no output buffer. This frontend resets its codec
and discards codec-held delayed pictures while preserving demux queues and
unsubmitted guest AUs. That reset behavior is an explicit functional
compatibility inference, not measured PSP hardware behavior. DecodeStop's
output-buffer drain is a separate contract; delayed-frame output there stops
explicitly until implemented. YCbCr, decode-detail and other unsupported paths
also stop explicitly. No complete sceMpeg-family qualification is claimed.

The frontend exposes counters for ring packets, AUs, video submissions/output,
PCM sample frames, flushes, errors and source timestamp endpoints. The player
queries them before runtime teardown and writes a structured receipt. Counts
of decoded frames alone do not establish display timing or visible content.

The corrected ring ingestion consumes only enough packets to satisfy the
requested stream. The previous bulk implementation emptied the guest ring
while host queues still held almost the entire movie; its early level entry
was rejected. A fresh corrected run submitted 1,794 video units, output 1,793
pictures and decoded 1,288 audio units before reaching the Attica tutorial.
The source inventory contains 1,795 pictures and 1,292 audio units. These
counts expose an unresolved stream-tail difference; they do not establish
which final units the original caller consumes.

The coordinator diagnosed the earlier black movie picture and overlapping
subtitles as stale GPU framebuffer content. Decoder writes now notify the GE
texture cache and queue the written spans on framebuffer surfaces before the
next draw. A fresh capture shows the real Kratos cinematic and a single clean
subtitle line; the raw displayed video memory contains the same background.
That 1,800-step run took 237.8 seconds. It qualifies the reached 8888 output with
512-pixel stride only. Full playback, synchronization, stream tail and speed
remain open. Ordinary GE copies retain their original renderer path; the
explicit decoder write entry point selects the corrected CPU ownership path.

Source and build identities, actual guest run evidence and remaining limits
belong in the accompanying integration record. All owned streams, generated
game code, objects, private build receipts and rendered captures remain outside
version control. The [MIT donor/framework notices](licenses/README.md) cover
the retained source provenance. The H.264 and ATRAC dependencies retain their
LGPL terms; redistribution still requires the applicable source, notices and
relinking/replacement material. GPL emulator implementations are development
references only and are not linked into this player.
