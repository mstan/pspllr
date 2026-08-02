# VFPU `.expected` real-hardware recapture (`HW-VFPU-004`)

This directory does not carry a new payload. `HW-VFPU-004`'s falsifiable
question, quoted from `docs/HARDWARE_ORACLE.md`:

> Are the eight `pspautotests` vfpu `.expected` transcripts
> (`colors`/`convert`/`gum`/`matrix`/`prefixes`/`vavg`/`vector`/`vregs`)
> real-hardware ground truth?

`refs/pspautotests/tests/not_working_on_real_psp.txt` lists the bare
category `vfpu`:

```
icache
vfpu
```

with no further documentation, and no automation in `pspautotests` or
PPSSPP consumes that file. This tooling exists to disposition that row with
a fresh, independently reviewable hardware capture rather than to interpret
`not_working_on_real_psp.txt` further from the host side.

## The eight files

All eight already exist under
`refs/pspautotests/tests/cpu/vfpu/{colors,convert,gum,matrix,prefixes,vavg,
vector,vregs}.{c,cpp,expected,prx}`, built by that directory's own
`Makefile` (`TARGETS = vector matrix prefixes colors convert gum vavg
vregs`). Nothing here recompiles them; they are the exact shipped PRX/
`.expected` pairs already in the tree.

## Recapture mechanism: `refs/pspautotests/gentest.py`

`gentest.py` is the same tool that produced every `.expected` file in
`pspautotests` in the first place (`gen_test_expected`, line ~289). Its
mechanism, read directly from the source:

1. `prepare_test` rebuilds the named test's PRX via `make` in its test
   directory (skippable with `-k`/`--keep` to use the PRX already built).
2. `gen_test` (line ~226) requires `usbhostfs_pc` (`HOSTFS`) to be running
   and `pspsh` (`PSPSH`) connected over USB (`PORT = 3000`), then launches
   the PRX with `pspsh -p 3000 -e <test>.prx <args>` and asserts the
   `Load/Start ... UID: 0x... Name: TESTMODULE` transcript line -- the same
   PSPLink load pattern every other probe in `tools/psp/` already parses.
3. The test binary's own `common/` framework writes its textual output to
   `__testoutput.txt` (`OUTFILE`) over the hostfs transport; `gen_test`
   waits for `__testfinish.txt` (`FINISHFILE`) up to `TIMEOUT` seconds,
   then returns that file's contents (or reports a timeout/empty-output
   error and resets the target -- never proceeds on ambiguous output).
4. `gen_test_expected` (line ~289) copies that captured text over the
   existing `<test>.expected` file.

**This bundle does not run `gentest.py`** (no PSPSDK/PSPLink/`usbhostfs_pc`
transport is available on the machine that authored it -- see "What could
not be verified" below), and it never overwrites the shipped `.expected`
files in place; `gen_test_expected`'s in-place overwrite is exactly the
behavior a provenance re-capture must NOT reproduce blindly, since the goal
here is to compare a fresh capture against the shipped file, not replace it.

## Recapture runbook

1. Follow `docs/HARDWARE_ORACLE.md`'s preservation-first PSPLink procedure:
   read-only preflight, one clean load per test, confirm module absence and
   a responsive `ver` afterward. This uses the already-approved PSPLink
   transport and the bounded trace-profile seed; it introduces no new
   device risk beyond what every other probe already does, and it touches
   no flash/idstorage/NAND/game content -- the eight tests only exercise
   VFPU registers and print ASCII text.
2. For each of the eight tests, run `gentest.py`'s `gen_test` mechanism
   (either through `gentest.py` itself with `-k` against the already-built
   PRX, or by hand: `pspsh -p 3000 -e refs/pspautotests/tests/cpu/vfpu/
   <test>.prx`) and capture the resulting `__testoutput.txt` contents
   **without** letting `gen_test_expected` overwrite the shipped
   `<test>.expected`.
3. Save each capture as `<test>.recaptured.txt` in a fresh, otherwise-empty
   directory (never inside `refs/pspautotests`).
4. Run:

   ```sh
   python compare_recapture.py /path/to/capture-dir --output report.json
   ```

   This defaults `--shipped-dir` to this checkout's
   `refs/pspautotests/tests/cpu/vfpu` (resolved relative to this file, not
   the current directory, so it works from anywhere) and can be overridden
   explicitly.
5. Read `report.json`'s per-test `verdict`:
   * `identical` -- the fresh hardware capture matches the shipped
     `.expected` byte for byte. This is provenance evidence *for that one
     file, on this one motherboard* -- not a blanket statement about the
     other seven, and not proof every undefined bit is motherboard-
     independent.
   * `divergent` -- the fresh capture differs. `docs/HARDWARE_ORACLE.md`
     already notes VFPU undefined-bit results are known to vary by
     motherboard revision, so a divergence is motherboard-dependence
     evidence, not automatically "the shipped file was wrong."
   * `failed_to_run` -- no usable fresh capture exists for that test. This
     reproduces `not_working_on_real_psp.txt`'s bare `vfpu` listing's
     reading for that file and must not be silently treated as a pass.

Run three independent attempts per test before drawing any conclusion,
matching every other probe's three-run discipline, even though this tool
does not itself aggregate multiple recapture runs (`compare_recapture.py`
compares one fresh capture against the shipped file at a time; running it
three times and comparing its own reports by hand is the current
review step).

## Host tooling and tests

* `compare_recapture.py`: fail-closed byte-exact diff, described above.
  `--shipped-dir` defaults to `refs/pspautotests/tests/cpu/vfpu` resolved
  from this file's own location; a missing shipped file or missing capture
  directory is a hard error, never a silently skipped verdict.
* `test_compare_recapture.py`: host-only unit tests covering identical/
  divergent/failed-to-run/empty-file verdicts, both directory-missing
  hard-error paths, and a check that the real shipped corpus is
  discoverable at the tool's own default path in this checkout. Run with
  `python test_compare_recapture.py`.

## What could not be verified on this host

No PSPSDK/PSPLink/`usbhostfs_pc` transport is available on the machine that
authored this bundle (see the cache-line probe's README for the same
finding), so `gentest.py` was not run, no fresh hardware capture exists, and
`HW-VFPU-004` remains undispositioned. `python test_compare_recapture.py`
was run directly on this host; all of its rejection tests pass, and its
final test confirms the tool's default shipped-corpus path resolves to the
real, present `refs/pspautotests/tests/cpu/vfpu/*.expected` files in this
checkout. No claim is made here about whether any of the eight files is or
is not real-hardware ground truth -- that is exactly what running this
tooling against a fresh capture would determine.
