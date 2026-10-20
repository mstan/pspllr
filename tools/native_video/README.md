# Native H.264 decoder backend

This is a reusable streaming H.264 backend built on the official FFmpeg
`avcodec` parser/decoder APIs. It accepts bounded elementary-stream chunks and
returns explicit `NeedInput`, `FrameReady`, `End`, or `Error` events. Returned
frames own tightly packed Y, U, and V planes, dimensions, and an optional
decoder PTS. Parser padding, decoder `EAGAIN` retry, parser flush, decoder EOF,
and `AVFrame` lifetime are handled inside the backend.

The standalone build requires an explicit FFmpeg prefix. The qualified prefix
used for the smoke is FFmpeg 9.0.2 configured with H.264 decoder/parser only,
`--disable-gpl --disable-version3 --disable-nonfree`, static libraries, and
`--disable-x86asm`. Runtime license and configuration checks require the exact
LGPL 2.1-or-later strings and reject GPL, version-3, or nonfree enable options.
The `--disable-x86asm` setting is recorded as a build configuration; it does
not claim that every assembler implementation in FFmpeg is absent.
Any distribution of this backend with FFmpeg must preserve the applicable
FFmpeg LGPL source, configuration, and notices obligations; this folder does
not redistribute FFmpeg.
The backend has no PSP NID, PMF, timing, audio, movie, or game integration.

The private smoke driver reads the owned PES-record format used by the decoder
research receipt, writes structured JSON and optional representative PPMs, and
checks true frame-content hashes. PPM output is an RGB preview for inspection;
it is not a PSP color or display contract. It also runs truncated-header and zero-size
records, which must produce structured errors. No game bytes or generated
assets belong in this source tree.

From PowerShell, use a new output directory for each receipt:

```powershell
& 'C:\Users\Matthew\AppData\Local\Programs\Python\Python312\python.exe' `
  tools/native_video/run_smoke.py `
  --input F:\Projects\psprecomp\research\native-avc-20261020\dx_vb1.pesbin `
  --research-receipt F:\Projects\psprecomp\research\native-avc-20261020\dx_vb1.receipt `
  --build-dir F:\Projects\psprecomp\wt-native-services-20261020\build-native-video-<receipt> `
  --output F:\Projects\psprecomp\wt-native-services-20261020\build-native-video-<receipt>\report.json `
  --ppm-dir F:\Projects\psprecomp\wt-native-services-20261020\build-native-video-<receipt>\ppm
```

This receipt qualifies only the decoder backend and its input contract. It
does not claim PSP playback behavior or product performance.
