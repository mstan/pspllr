# Native opening-movie audio qualification

The actual reached opening movie, `movies/dx_persinv.pmf`, decodes through the
unmodified pinned LGPL ATRAC3+ implementation to 2,646,016 PCM samples per
channel: two channels at 44,100 Hz, approximately 60 seconds. The coordinator
rebuilt the decoder/probe in a fresh directory and reproduced all 1,292 frames
and the complete WAV hash. Nothing was played through the speakers.

Stream selector zero contributes 482 PES packets. Removing each packet's
four-byte prefix, including the first packet, produces 971,584 bytes. Each
audio access unit has an eight-byte `0fd0285c00000000` header followed by 744
coded bytes. All 1,292 units consume the stream exactly. The size follows the
ATRAC3+ parameter formula in the official FFmpeg 9.0.2 `omadec.c`; PES packet
sizes do not define codec-frame boundaries.

The first attempt treated roughly 2,016-byte PES payloads as codec frames and
dropped the initial packet. That produced misleading decoder errors. Review
corrected the framing; the unchanged decoder then consumed every actual frame.
The exploratory codec change was rejected and restored. It is not part of the
qualified source or a justification for admitting missing-codec behavior.

The decoder source comes from the separately licensed standalone ATRAC package
at pin `c162eb3d74347bf9d2658649e6dea4fa43175b0b`. The coordinator compared
25 retained source/header files byte for byte with the pinned donor. The root
proof contains 5,282,038 nonzero interleaved samples and 1,292 distinct frame
signatures. The PCM signature is `0xc29f4f40715dfc7e`; the WAV SHA-256 is
`b554d2df50135591e646f68f65556b8be5310f9c9ec1bfb72adadbedee93cf52`.

This establishes one decoder boundary. Guest MPEG audio calls, source timestamp
association, A/V synchronization, full-game audio quality and other PMF variants
remain open. Applicable LGPL source, notices and relinking/replacement material
must accompany a future distribution; [dependency notices](licenses/README.md)
do not constitute a completed release package.

The reusable `native_audio` wrapper also passed a fresh coordinator Release
build against that independently built decoder. Its contract test checks
parameter, creation, size and null-input rejection with checks active under
`NDEBUG`. The complete fixture reproduces the same PCM and WAV hashes.
Non-finite output is rejected; finite PCM is clamped before integer conversion.
The fixture runner rejects source-tree output, output aliases and overwriting
existing evidence. These checks do not qualify guest playback or A/V sync.

The private proof is retained under
`F:/Projects/psprecomp/research/native-pmf-audio-20261020/` with the fresh root
build `root-build-20261020-01` and WAV `root-framed-20261020-01.wav`.
The wrapper reproduction is `root-wrapper-20261020-02/`, built under
`/tmp/native-audio-root-20261020-01` to avoid repeated DrvFS build I/O.
[Machine-readable identities](reference-results/NATIVE-AUDIO-INTEGRATION-20261020.json)
record the bounded result. Movie bytes, decoded audio and codec binaries are
not committed.
