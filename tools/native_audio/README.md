# Private native ATRAC3+ boundary

`runtime/src/native_audio/native_audio.hpp` and `.cpp` provide a small RAII
adapter around an externally selected LGPL `at3_standalone` library. The
adapter validates the measured OMA/ATRAC class (`codec_params=0x285c`, stereo,
44,100 Hz, 744 coded bytes), requires each submitted access unit to contain
exactly those 744 bytes, rejects decoder errors and non-finite PCM, and returns
owned interleaved signed 16-bit PCM with saturation and nonzero counts.

The coded-length derivation follows the locally reviewed primary FFmpeg 9.0.2
`libavformat/omadec.c` logic (`((codec_params & 0x3ff) * 8) + 8`); the stereo
and 44,100 Hz values are explicit source-header parameters for the qualified
`0x285c` class. They are not inferred from PES packet sizes.

The eight-byte PMF access-unit header and PES timestamps belong to the movie
frontend. The adapter never infers a timestamp or guesses a PES block size.

The optional CMake file requires an external private root or full library path;
it never copies codec sources, binaries, firmware, or game data into this
repository. The fixture runner is intentionally tied to the actual opening PMF
fixture: it retains the first stream-zero record, removes four bytes per PES,
validates 1,292 752-byte access units, strips each eight-byte header, and
submits each 744-byte coded payload. `run_fixture.py` computes source,
dependency, input, binary, WAV, and log hashes and refuses to overwrite
evidence. Its WAV, receipt, and log arguments are required and must point to a
fresh private directory outside the core worktree; source-tree outputs are
rejected.

Example private build from the separately audited research decoder:

```text
cmake -S runtime/src/native_audio -B build-native-audio \
  -DNATIVE_AUDIO_AT3_ROOT=F:/Projects/psprecomp/research/native-pmf-audio-20261020
cmake --build build-native-audio --target psprecomp_native_audio_fixture
```

Run `run_fixture.py` with the resulting binary, the actual PMF path, a fresh
WAV path, a fresh receipt path, and the external AT3 library path. The receipt
records the computed proof rather than accepting typed artifact hashes.
