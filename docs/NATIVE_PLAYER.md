# Native development player

The shared SDL player displays the owned *Chains of Olympus* title menu through
the retained MIT donor CPU, memory, services and GE renderer. The coordinator
reproduced 1,200 steps, 1,187 fresh guest presents, 555 distinct frame hashes,
and 879,921 stereo PCM frames queued without audio errors. SDL key events
produced both a press and release; the final button mask is zero.

The default threaded GE path also passed a fresh 1,200-step coordinator run:
1,186 fresh presents, 562 distinct frames and 879,922 stereo PCM frames, with
press/release, clean shutdown and no queue errors. Both paths used hidden,
muted validation; the owner's window/audio defaults remain unchanged.

The final SDL renderer readback was taken before presentation and inspected:
it contains the actual title, New Game/Load Game/Options/Treasures menu and
Kratos image. It is not a fabricated launcher or a framebuffer from another
emulator. The private screenshot and exact build/run identities are retained in
`research/gow-player-runs/root-title-20261020-03/`, outside version control.

This proof used SDL's dummy window/audio drivers and a hidden, muted run.
It establishes the presentation/input/PCM boundary, not an audible quality
check, desktop interaction, combat, movie playback, save/reload or gameplay
performance. Menu render timings do not qualify gameplay speed.

A connected New Game run rendered Kratos and **The Shores of Attica** at the
level entrance. Review rejected its movie result: bulk ring consumption caused
the roughly 60-second opening stream to end after only 19 decoded pictures.
The level capture is real, but later gameplay checks require the corrected
movie route. Combat and movie completion are not established by that capture.

After the ring-consumption correction, a 6,000-step run reached the actual
Attica attack tutorial without sending a movie-skip input. Its GE context
reports `D3D12 (NVIDIA GeForce RTX 3080 Ti)`, separately from SDL's software
presentation renderer. The run decoded 1,793 video pictures and 1,288 audio
units without a reported decoder or audio-queue error. A later partial run
corrected the stale GPU framebuffer: the coordinator inspected real movie
picture and clean subtitles in both the SDL output and raw video memory.
Full-movie timing, the source-tail difference and speed remain unresolved.
The final level image demonstrates entry, not attacks or combat correctness.
The final scoped-renderer full caller run took 598.3 seconds for 6,000 steps;
full playback performance remains open.

The player uses the donor interactive runner's 12 ms host scheduling slice.
The earlier 50 ms value came from its batch tool and could continue scheduling
after the functional guest clock reached its frame cap. The receipt records
this host budget. A fresh partial scene with identical decoder endpoints took
38.7 seconds rather than 74.3 seconds. This is a bounded functional comparison,
not a game FPS or strict timing qualification. The 6,000-step opening-to-level
run retained the same decoded counts and PTS endpoints in 177.3 seconds,
versus 598.3 seconds with the batch slice. Actual Attica tutorial pixels were
inspected again. Further profiling should separate CPU work, synchronous GPU
capture/presentation and asset I/O before assigning the remaining cost.

`tools/native_player/build_player.py` imports the frozen candidate's explicit
host-object closure and generated archive, compiling only the player adapter.
It records source snapshots and input/binary hashes and rejects mismatched
executables and source-tree output. Optional MPEG integration replaces only
the declared MPEG object and qualifies the additional codec closure separately.
Movie builds also require the reviewed CPU framebuffer renderer receipt; a
normal menu-only build can retain the original renderer. A frozen link-input
manifest selects immutable cached donor objects, reducing repeated Windows/WSL
transport while retaining hash checks.
The donor's unknown-call, dialog and movie shortcut guards stay active.

Normal launches use the supplied game title, a normal window, normal audio
and a 59.94 Hz presentation limit. Tests explicitly request hidden/muted mode;
they do not change the owner's defaults. Keyboard controls are arrows, Enter
(Start), Backspace (Select), Z/X/A/S (Cross/Circle/Square/Triangle) and Q/E
(triggers). SDL game controllers use the corresponding pad controls.

Title identity and owner input paths belong in the thin sibling repository,
`GodOfWarChainsOfOlympus/`. The shared engine takes title/hash metadata and
does not embed a game executable or generated game code. The development
player currently targets Linux/WSL; it is not a Windows release package.

The retained donor/framework MIT notices and external codec LGPL terms apply.
SDL2 is a separately linked system dependency with its own license notice.
Source/relinking material and the full dependency package must be qualified
before distribution. No GPL emulator implementation is linked into this
player. [Dependency notices](licenses/README.md) cover the retained source
provenance; they are not a completed release audit.
