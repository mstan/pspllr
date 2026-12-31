# Runtime mod plans

PSPLLR uses the pinned recomp-mod-core transaction API for guarded guest-RAM
and loaded-image writes, trusted runtime hooks, and memory-backed filesystem
overlays. The original disc image is opened read-only and remains the input
for recompilation. Image and RAM writes share the PSP address space, so
aliasing claims conflict instead of escaping overlap checks.

A title may declare `[build] mod_plans = "mods/plans.json"` in game.toml.
The engine reads that `pspllr.plan-recipes.v1` document and derives each
`expected_from` guard from the player's linked module in the input-generation
cache. The title contains authored replacement values and addresses, never
original game bytes. Generated packages go in the output's `mods/plans`.
Users may also install packages in their profile's `mods/plans`; a matching
feature id replaces its bundled one.

The Mods page lists what is for players. A title names those of its plans in
`[launcher] player_plans = ["id", ...]` in game.toml; any other plan it brings, such
as an example for mod authors, is in the package but not in the list, in player and
developer builds alike. Every plan in the player's own profile is listed. To
see the rest, start the launcher with `PSPLLR_ALL_PLANS=1`, or copy the
package from the output's `mods/plans` into the profile's. Plans are off by default,
except a title's Language. The choices saved for listed plans are preserved.

The generated `pspllr.mod-package.v1` package identifies the exact target and
original image SHA-256, one feature, and one plan. Plans have a unique id and
`boot` or `frame` phase. Conditions defer application until the required guest
state exists. A patch names `ram` or `image`, a PSP address and optional offset
or pointer dereference, equal-length expected and replacement hex bytes.
Hooks name statically registered engine/title callbacks. A build with the
optional Visual Remix adapter registers one more, `pspllr.visual_remix`, whose
package keeps its data in a folder beside the JSON file; see
[VISUAL_REMIX.md](VISUAL_REMIX.md). Overlays name a guest
path, its expected SHA-256 (or `absent`), and a package-relative payload with
its own SHA-256. Resources are validated and copied by the engine launcher.

## Edited archive members

`archives` changes members of a CPK archive on the disc without storing any of
the original. An entry names the archive's guest path, the `copies` a title may
install of it on the memory stick, `format` (`cpk`), and a pack with its
SHA-256. A pack (`pspllr_archive.py`, magic `PSPARC01`) names the original
image, and for each member the size and SHA-256 of its stored bytes, the byte
ranges to replace in its unpacked form, and the size and SHA-256 of the result.
Archive plans apply in the `boot` phase only, because a title keeps the index it
read first.

The title reads a view of the same archive. Every original byte keeps its place;
the index rows of edited members point past the original's end, where the edited
bytes stand unpacked. Row sums and the index sum are recomputed. Nothing has to
fit its old place and no compressor is needed. The view stays below 2 GiB.
`Core/PspllrArchive.h` makes it and `pspllr_archive.py` is the reference; both
give the same bytes.

At apply time every member is checked: stored bytes, unpacked size, result. A
member that fails keeps its original row, is named in the report, and the others
still apply. An archive whose index cannot be read rejects the plan and is served
unchanged. A member is made again when it is read, from the disc, behind the same
guard, with at most 32 MiB kept. If the disc fails then, the read returns
nothing and is counted; half-edited bytes are never returned.

An installed copy always holds the original archive. Index bytes a title copied
from the view are stored as the original's, and bytes past the original's end are
not stored. A copy of exactly the original's size reads as the view; any other
size is unfinished or not this archive and reads as it is. Turning a mod off or
changing it therefore needs no new installation. `ms0:`, `fatms0:`, `fatms:`,
`pfat0:` and `memstick:` name the same file, in any letter case. Guest memory
ownership is unchanged: reads fill the title's buffer through the usual file
calls. Mods may still write guest RAM, including anything read from an archive.

Mods that change different members share an archive. The same member twice, or a
whole-file overlay on an edited archive, is a conflict. The report's `archives`
lists members, edited members, members kept original, check time, reads, failed
reads, and what copies did not store. Open handles and positions are part of a
save state.

`dialog_language` (a sceUtility language number) sets the language of the
engine's own system dialogs while the plan is applied. The title is not told, and
its requests keep the language they were written for.

## Language

A title with translations names their folder in game.toml:
`[launcher] localization = "translations"`. The folder holds `catalog.json`
(schema `pspllr.localization.v1`: image, archive, languages), `fields.json`
(where text stands: offsets, sizes and hashes, never original text), one JSON
file per language with the layers it includes, and optional `notices/*.txt`,
which go into the package's notices. The build compiles every language against
the player's image; a broken rule (codes, commands, balloon counts, separators,
missing letters, line width, rows, stale guards, a picture that does not come out as
drawn) refuses the build and names every line.

A table's rule in `fields.json` gives its box: `cells` (half-width letters a
row) and `rows`, never fewer than the original text has. Where one table feeds
different boxes, `styles` lists the exceptions by how the original text starts:
`{"starts": "<colorFFFFFF>", "cells": 74, "rows": 2}`, or by `keys`. A box that
scrolls long texts and draws a fixed number of letters at a time sets `still` to
that number: a longer text must fit the box and end in a line break, which such a
box shows without scrolling. `icon` is the width of a button picture (4 cells).
Line breaks at the start and end of a text have to match the original, because
games join texts.

A game can also show one text in parts, each found by its own byte length and
place. A file's `parts` names those numbers for a text: `[length offset, place
offset, start, stop]` for every part, in order, covering the whole text. Each part
starts with a command (`<color000000>`), the translation keeps the same commands
in the same order, and the compiler writes the new lengths and places. Numbers
that do not match the original, or other commands, refuse the build.

Mods then lists one feature, Language, on by default, with one choice per catalog
entry. Off plays the original. Adding a language is one catalog entry and its
files. A package whose language data is damaged shows a notice and plays the
original.

Tests: `tools/pspref/pspllr_archive_test.py` (with
`tests/pspref/archive_contract.cpp`), `pspllr_localization_test.py` and
`pspllr_language_test.py`, all on made-up archives.

## Applying plans

Before mutation the engine validates identity, resources, expected bytes and
claims. recomp-mod-core applies the writes and hooks as one transaction per
plan. Failed guards change no bytes. Failed mutation restores bytes and hook
state; failure to restore stops guest execution. Overlay publication happens
only on commit. The process reports each plan's fingerprint and outcome.
Runtime-plan identity is part of the active configuration identity; host
filesystem paths are excluded. Original native saves are independent.

Patched instruction words execute through a cache of portable IR blocks,
returning to the generated dispatcher after each architectural instruction
(and any required delay slot). This preserves neighbouring compiled hooks.
Live words and rounding mode invalidate cached blocks. Unsupported/debugger
cases use the linked, counted interpreter. Startup and exit reports state the
available and used tiers, block count, patched interpreter count, hook calls,
and each plan's result. With no plan enabled the original AOT path remains.

Reports also contain the most recent completed frame and aggregate harness
wall-time partitions: control/wait, guest execution including synchronous
services, and render/present. Their sum equals frame wall time; worker CPU
time is not added to wall time. These are coarse partitions, not GPU timings
or per-provider measurements. No recording or framebuffer readback is enabled
by these counters. Strict LLE boot reports its interpreted instruction count
and explicitly reports that it has no displayed-frame harness.

Bad or incompatible installed packages are skipped individually and listed as
disabled notices on Mods. Their saved selections are ignored, so a broken or
removed package cannot prevent the menu opening. Static write, hook and overlay
conflicts appear before Play; turn one conflicting plan off. RAM and image
aliases claim the same physical bytes. Indirect targets are also checked when
guest memory becomes available, with the application-time guard retained for
targets whose pointers change later.

The report's `fallbackAttemptsByPage` lists interpreter dispatch attempts in
4 KiB guest-RAM pages, plus a count outside that range. It uses a bounded array
and the existing dispatch callback, with no per-instruction allocation or
recording. The counts identify changed executed routes; they are not a timing
measurement or an optimization claim.
