# Native AVC qualification

The owned *Chains of Olympus* PMF fixture decodes to 6,598 actual 480×272
YUV420P frames with 6,435 distinct frame signatures. The coordinator repeated
the extraction and decode in a fresh directory and inspected first, middle and
late captures. The aggregate decoded-plane signature and all three captures
match the research receipt. This qualifies a decoder input/output boundary;
PSP movie playback remains a separate integration task.

The fixture is `movies/dx_vb1.pmf`, a representative movie containing a studio
logo and recorded development footage. It has not been established as the
movie reached by New Game. Its source timestamps and decoded timestamp range
are 90,000 through 19,849,740 in the 90 kHz timebase. Exact per-frame PTS
association, PSP color conversion, audio and A/V synchronization are not
qualified by this result. PPM previews are inspection artifacts.

The dependency is the official FFmpeg 9.0.2 release archive, SHA-256
`8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e`.
The coordinator independently verified its release signature against
`FCF986EA15E6E293A5644F10B4322F04D67658D8`. The minimal configuration enables
the H.264 decoder/parser and avcodec/avutil, with GPL, version-3, nonfree,
other codecs and demuxers disabled. Both actual runtime libraries identify
their license as LGPL 2.1 or later. Disabling external x86 assembly does not
disable inline assembly or qualify another host platform.

[FFmpeg's license guidance](https://www.ffmpeg.org/legal.html) and the exact
release's license files govern distribution. Retain the corresponding source,
patches, configuration, copyright and license notices. A static distribution
also needs the applicable application objects/relinking materials and terms;
a dynamic distribution must allow compatible library replacement. The local
static decoder experiment is not a release package or a completed compliance
delivery. GPL emulator source is absent from this decoder implementation.

The reusable wrapper lives in `runtime/src/native_video/` and has a standalone
optional CMake build. It accepts elementary-stream chunks and returns owned
Y/U/V planes, dimensions, available timestamps and explicit decode states. Its
smoke runner is [tools/native_video/README.md](../tools/native_video/README.md).
The coordinator independently built and ran the wrapper in
`build-native-video-root-20261020-01`: frame count, distinct/content signatures,
dimensions and available timestamp range match the research receipt. Invalid
headers, zero-size records and invalid H.264 payloads return structured errors.
Actual LGPL-only library qualification is checked before decoder initialization;
synthetic GPL, nonfree and version-3 configurations are rejected.
The wrapper does not contain PSP NID dispatch, PSMF audio or a renderer.

Private research source, archive/signature, build configuration, input,
receipts and captures are retained under
`F:/Projects/psprecomp/research/native-avc-20261020/`. The coordinator's fresh
replay is `root-replay-20261020-01`. No movie bytes, decoded captures or codec
binaries are committed. Machine-readable identities and validation are in
[the integration record](reference-results/NATIVE-VIDEO-INTEGRATION-20261020.json).
