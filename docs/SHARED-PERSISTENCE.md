# Shared persistence adapter

Owned PSP game overlays use the exact `external/recomp-persistence-core`
submodule revision recorded in `.gitmodules`/Git. The adapter is
`tools/pspref/pspllr_shared_services.py`. It composes after title and diagnostic
generation and freezes the used source, header, license and revision with the
corresponding-source output.

The shared implementation owns exclusive temporary creation, complete writes,
flush/commit, atomic replacement and failure cleanup. PSP still owns the state
header, title, compression, serializer, undo policy and native Memory Stick
formats. Diagnostic events, checkpoints, external-I/O recording, hashes and
state-bound segment transitions retain their existing protocol; only complete
metadata publication uses the shared writer. Recording remains an independent
visible mod, enabled for a new profile and respecting a saved choice.

For an existing complete corresponding-source kit, this command produces an
overlay without modifying the source kit:

```text
python tools/pspref/pspllr_shared_services.py --source <Source/runtime> --output <fresh-overlay>
```

Apply that overlay to a disposable copy of the complete source kit before its
normal `Source/Build.cmd` or CMake build. The emitted MSBuild/CMake changes compile
the same shared C implementation. The serializer's public ABI, generated AOT,
guest coverage and native HLE selections do not change. A targeted rebuild can
reuse unchanged objects when their complete input and ABI identities match.

The native debugger additionally exposes `pspllr.session.close`, using normal
`Core_Stop` shutdown. The launcher `--review-port` and process-local
`PSPLLR_REVIEW_PAUSED` let the native scenario selector wait at startup. The
selector uses the existing WebSocket debugger; no desktop automation or second
control server is needed. Owner launches keep normal Home/Play/Mods, windows,
audio and controller selection. Unattended sessions have a finite guest workload
when requested and no wall-clock termination.

Other extracted providers are not linked by this adapter. In particular, the
diagnostic raw callback still receives newline-framed messages; it cannot ingest
the existing WebSocket HTTP upgrade, masking and length-framed payloads without
a new protocol layer. The snapshot input API's fixed device key and bitmask
result cannot replace PSP's exact SDL path binding and full analog samples. The
standalone held-binding helper does not replace those responsibilities. Existing
PSP image filesystems, D3D11 rendering, resampling and deterministic replay remain
under their present owners. No R3000 CPU dependency is introduced.
