# PSPLLR ATRAC service-group selection

PLAN A3, `beads-tud.30.17.2`, stacked on the window-host
[PR3](https://github.com/mstan/psprecomp/pull/3). This is one reached streaming
frontend group. The original ATRAC library runs over the same adopted kernel,
memory/UID domain and native `sceAudiocodec`; those lower layers are outside
this counterpart. It does not supply a whole-game or hardware LLE floor.
Final LLE/native comparison remains required and deferred.
[Structured evidence](reference-results/PSPLLR-SERVICE-SELECTION-20261028.json).

New `game_overlay.py --owned-entry` and `--owned-window` selections default to
native ATRAC HLE. `--atrac-backend original-library` builds a separately selected
executable using the existing original-module loader. The choice is fixed for
the process, appears in `--describe` and completed entry reports, and cannot be
changed through a session or hostile INI flags. An optional `atrac_backend`
session field must match the compiled choice. Whole-game `services=lle` remains
unavailable and rejects. Other service groups retain their existing policies.

The original selection requires an absolute private NAND root containing the
owned `flash0/kd/libatrac3plus.prx`, exactly 17,458 bytes with SHA256
`f973a6596291c8030211971824bceae304ca583200714d720bac3c689d9df8cb`.
The native entry verifies actual bytes before reports or core startup. Missing,
different and corrupt modules reject; there is no fallback to native ATRAC.
Output paths, including hardlink aliases, cannot overwrite this input. The
automated runner accepts `--atrac-library` only for that selection, verifies it
before creating outputs, stages a private copy and records before/after input
identities. Native ATRAC needs no firmware library.

The fixed ATRAC flag is applied after adopted configuration, compatibility and
module-availability processing, then latched by the existing core. The original
loader owns that library's guest code and state; native ATRAC is not run beside
it. The existing module dependency on `sceAudiocodec` remains explicit. No
second kernel, allocator or scheduler is introduced.

SaveStart version 6 carries this group identity before guest restoration. Old
snapshots and snapshots from the other selection reject. Current-build
same-selection save/load remains required; cross-build save-state compatibility
is not required. Native in-game progress saves are a separate preserved
contract and are not qualified by a disposable snapshot check.

The helper and selected source closure are frozen with each overlay/build.
Legacy receipts without the group field retain their original generation path.
Headless generation explicitly restores the known adopted platform/project
files after a prior window overlay, keeping automated runs headless. Frozen
window builds and prepared owner profiles remain preserved. This change does
not authorize any visible launch or qualify actual window/input/audio behavior.

The existing owned decrypted firmware library stays private. Adopted loader,
serializer and SHA256 sources retain their original licenses and notices;
module bytes are not repository or PR contents. GPL distribution and other
release obligations remain open.

Root validation builds native19 and original-library18 successfully. Each runs
the same existing 36-second startup/movie prefix in a fresh private profile,
muted under a capacity reservation, with six images, completed PSPLLR reports,
complete stereo PCM and exit0. Native records115 `sceAtracDecodeData` calls.
Original records1,125 module PCs /38,311 guest instructions,429 shared
`sceAudiocodecDecode` calls and no native ATRAC service calls. Service/edge
counters report no saturation or drops. This is functional reachability,
not an independent codec proof, final agreement, audio quality or performance
qualification; observer/state-check wall times are not an A/B benchmark.

Both actual builds save/load their own disposable snapshots. Original18 rejects
native19's snapshot at SaveStart, then continues to normal completion. An earlier
native17 correctly exposed a defect in this adapter: casting the adopted section
object to an integer used its boolean conversion, making version6 appear as1.
The repair calls `Version()`; the regression uses the real donor section type.
The rejected build and failed checker attempts remain retained. Native progress
save/reload and the wider gameplay gates remain open.

66 host methods pass without skips, covering the compiled native/window entry
composition without devices, real SHA256 admission, input aliases, selected
flags after hostile INI/availability/compatibility settings, latching and early
state rejection. 20 actual release-binary admission probes pass without entering
a game/window/device. Frozen source/provenance, old entry/window builds, the
owned ISO, parked WIP and canonical gates receive a separate preservation audit.
This bounded item still requires fresh validation-only review and its PR;
PLAN controls the next item. No full optimization row or runtime/LLE gate closes.
