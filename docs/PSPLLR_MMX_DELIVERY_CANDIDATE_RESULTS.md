# Private native MMX delivery candidate

Source24 prepares one Windows x64 candidate over the reviewed Source23 native
movie/ATRAC and framebuffer implementation. This is a bounded private packaging
milestone; final LLE, service comparisons and whole-game delivery remain open.

## Application and launcher

The owned window target now links as PE Windows subsystem2 with
`mainCRTStartup`, retaining the existing `main` and session admission. The
portable headless target is unchanged. Candidate executable SHA256:
`0ba7e4fad6a1cceed59bba16720f757eddf1a504908b23e73f1b1da093139ae9`.

`Play.cmd` accepts the owner's ISO or local `game.iso`. Each launch creates a
fresh session directory with create-new writes and preserves existing settings
and native saves. Relative ASCII session arguments retain Unicode package paths.
Normal launches use a regular window/audio and no debugger. Unattended validation
uses the existing process-local hidden/muted policy.

The real special-character-folder launch initially failed because PowerShell
resolved brackets in `WorkingDirectory` as wildcards. The retained failure is a
rejection witness. Escaping that parameter fixes literal resolution; the actual
corrected launcher starts the candidate from `MMX Ω [test] & ! %`, admits native
movie/ATRAC, and remains alive for12seconds. The owned smoke process is then
stopped; that smoke establishes launch lifetime, not stage progress.

The9 launcher controls pass, including existing ISO/settings/save hardlinks,
fresh namespace failures and Unicode arguments. Earlier window/entry controls
and compiled admission checks remain retained. No new general harness is added.

## Actual paced consumer

One hidden/muted normal-affinity run reuses the accepted NewGame/highway input
sequence and completes150guest seconds with entry exit0 and the expected
emulated-time terminal. Four captures at44/75/104/135 exist;104shows X in the
highway. A gameplay sample from85.067544 to95.060861guest seconds spans
10.006212wall seconds: **99.87113% guest speed,about60FPS** (GPU snapshots61then60). This is bounded cadence
acceptance, not a performance improvement or stage-clear claim. The PowerShell
wrapper reports1 after queue-warning stderr; the authoritative pool job and
completed entry both report0. Preserve that wrapper discrepancy without rerun.

Scripted deaths suffice. Stage completion and progress saves requiring it await
later human playtesting. Owner XMB/MMX visual acceptance and Source23 current-build
state/continuation checks are reused; no further visible handoff is required.

## Corresponding source and notices

The package contains the pinned application/submodule sources, exact retained
generated/modified build inputs, accepted AOT source, selected FFmpeg headers and
static libraries, matching FFmpeg source/configuration, and `Source/Build.cmd`.
The latter rebuilds successfully from a separate source copy with MSVC14.41.34120
and SDK10.0.22621.0 in310.17seconds. Rebuilt executable SHA256:
`fd4fbc54c68a6b9229982b18e1763d20d02ca4daee056e542e1b065093b56546`,
PE subsystem2. Bit-identical reproduction is not claimed.

Selected notices include application/donor GPL texts, FFmpeg LGPL/source/build
materials, FreeType's FTL selection/text/credit, and full OFL1.1 with actual
Inconsolata/Roboto copyrights. All18 replacement PGFs match the pinned donor
blobs; no owner firmware, ISO, saves or QA captures belong in the archive.

The accepted68550-site AOT source remains
`40806904268ddaaef23aac24d5d48dcb7b53c80ab08448d6465e8418df85b9b7`.
The maintained original-library MPEG/PSMF counterpart remains separately built
and qualified to its prior bounded scope; it shares native lower services and
is not final LLE. The private candidate contains one native executable.

Private evidence: `owned-mmx-movie-r3-20261030/source24-delivery-candidate`,
including the failed/fixed launcher, pool telemetry, source rebuild and paced
session records. No merge or strategy-branch push is authorized.

## Private archive

One107,076,907-byte ZIP contains20,332files (373,166,846uncompressed bytes),
with every file read back and matched to its staged hash. Archive SHA256:
`d2a217ca3982b85efb39f6d775c34773c0fdd79af13b5549453a64c8894cd44e`.
The archive stays in the private Source24 staging folder, outside game delivery
folders. Runtime/launcher/assets match the relocated tested copy exactly.
[Machine-readable evidence](reference-results/PSPLLR-MMX-DELIVERY-CANDIDATE-20261031.json)
retains exact identities and private raw-evidence pins.

Independent source/materials and final artifact review pass. Root independently
reproduces all58 frozen source pins,168 tested runtime/launcher/asset files,
critical archive pins and full CRC/path checks. Complete the same-reviewer/root
exact remote gate before the owner-controlled ZIP handoff. Whole catalog rows
and provisional family counts do not advance.
