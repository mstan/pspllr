# Reached ATRAC decoder restoration

Source27, `beads-tud.30.17.15`, follows the Source26 delivery gates and the
earlier service selection in `.30.17.2`. This is a bounded catalogue21/F08
correctness change at the native `sceAudiocodec` provider used by the maintained
original-MPEG frontend. It is not independent codec LLE or an audio-quality pass.

## Confirmed gap and correction

The production AudioList state previously saved codec/context identifiers and
recreated fresh decoders on load. At the retained warm cut after 21 ATRAC AUs,
a fresh decoder changes two of the 89 continued PCM blocks despite returning
the expected consumption and sample counts. Replaying the immutable prefix
reproduces all 729,088 continued PCM bytes exactly. This demonstrates a decoder
state difference; no audible defect is inferred from it.

The correction records constructor parameters, compressed inputs and decode
results per reached ATRAC context. Input is copied before Decode to preserve
input/output aliases. Removal, reinitialization, frame-size rebuild and shutdown
end that history. Restore recreates the native decoder, replays into scratch,
checks results and replaces decoder pointers after successful reconstruction.
It also restores the late-bound frame-size cache: otherwise mpeg.prx's next
ordinary decode would discard the reconstructed decoder and create another.

AudioList format4 carries the current-build data and rejects older formats.
No snapshot migration is required. Native in-game progress files are separate
and untouched. The helper is selected by default for newly generated owned
game builds, frozen by hash, with native service defaults and existing fixed
original selections preserved. It adds no kernel, allocator, UID domain or
guest-time side effects during restoration.

History storage and restore work grow with the context lifetime. The selected
cut retains 15,624 compressed bytes; its complete fixture snapshot is 16,229
bytes. Reinitialization/release frees the history. Other codecs' pre-existing
state limitations and broader ATRAC frontend/ME/audio obligations remain open.

## Actual state and rejection controls

The existing production standalone codec objects, actual native serializer
methods and emitted AudioList/removal/late-size rebuild bodies pass 127 checks.
Measure/write/verify and restoration preserve all 89 continued PCM blocks,
consumption/sample counts, priming metadata and context reuse. Truncated,
negative-count and older-format snapshots reject. Guest context setup, Memory
and unrelated factory branches are explicit doubles; this is not full guest
execution evidence.

An independent extension adds three checks for the common native-default empty
AudioList: measure/write/verify/load an empty state, then load it over a populated
map and require all decoder/cache/priming/history maps empty. All 130 checks pass.
Root reproduces that executable's entire stdout/stderr under the existing capped
lease. This is an empty provider-state check, not a native runtime qualification.

All three deliberate defects are rejected: the original AudioList3 body,
omitted replay and omitted late-size-cache restoration. Early fixture adapter
compile failures are retained separately and are not successful controls.
No new capture, package, UI or general validation framework was added.

## Built consumer

The isolated original-MPEG runtime builds successfully in 735.44 seconds;
executable SHA256:
`996e8314f3826b465ec03bcd2c3668e63bc41df2499ff2ead794980e82111043`.
The accepted 68,550-site CPU source remains
`40806904268ddaaef23aac24d5d48dcb7b53c80ab08448d6465e8418df85b9b7`.

Actual original-MPEG same-build save/load/verify passes at 18 seconds, followed
by fresh-process guest-zero load/verify and the existing 20/22/28/36-second
continuation. Both processes complete normally with exit0 and completed entry
reports. The new snapshot is 7,026,870 bytes, SHA256
`14791371d9ad77a8d936007b18cbaa97b5f0250d3ffba67619310eb73d33b150`.
Five same-process and four cold-process captures retain the expected glyphs,
CAPCOM logo and subsequent animation. No historical snapshot was loaded.

The reused WAV checks establish stereo44.1kHz/16-bit format and length, while
byte-exact codec continuation is qualified by the populated AudioList fixture
above. Neither substitutes for complete A/V quality/timing. Both routes were
hidden/muted under the existing0.5-core cap; no performance result is claimed.

[Machine-readable evidence](reference-results/PSPLLR-AUDIOCODEC-STATE-20261101.json)
retains exact input/source/binary/state/control and actual-consumer identities.
Independent actual-result/source review and exact remote/root gates follow.

Private evidence: `owned-mmx-movie-r3-20261030/source27-audiocodec-state`.
Source25/26 and MMX passing builds/profiles, held cache/candidates, GoW, saves,
sessions and owner visual acceptance remain preserved. No new visible launch,
hardware probe, merge or strategy push is authorized. Whole catalogue/family
counts remain unchanged; publication and exact independent/root/remote gates
are still required before another queue item.
