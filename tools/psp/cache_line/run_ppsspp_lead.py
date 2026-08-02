#!/usr/bin/env python3
"""Normalize a PPSSPP-headless capture of the cache-line payload as a LEAD.

This is not a hardware oracle. `docs/COSIM_ORACLE.md` and
`docs/HARDWARE_ORACLE.md` both require independently authored emulator
agreement to be labeled a lead, never treated as PSP-accurate or used to
silently resolve `HW-CACHE-001`. This wrapper reuses the exact same
`normalize_cache_probe.normalize` parser used for real hardware captures (so
the two are byte-for-byte comparable field by field) but always marks the
result with `source: "ppsspp-headless-lead"` and a `review_status` that can
never collide with a hardware `captured_unreviewed`/`reviewed_resolved`
record, so a lead can never be mistaken for or merged into hardware evidence.

Baseline procedure (documented here since no prior probe under tools/psp
ships a PPSSPP script to mirror):

1. Build a PPSSPP binary with headless/debugger support enabled (the
   upstream `ppsspp` project's `PPSSPPHeadless` target, or the regular UI
   build's built-in disc/homebrew debugger; either exposes the `host0:`
   device PSPLink homebrew relies on for the same file path this payload
   writes).
2. Point PPSSPP at the built `psprecomp_cache_line.prx` the same way any
   homebrew PRX is launched (headless: `PPSSPPHeadless psprecomp_cache_line.prx`;
   UI build: load as a homebrew ISO/EBOOT wrapper). PPSSPP's `host0:` maps to
   a real host directory; capture whatever directory it resolves to.
3. Locate `psprecomp_cache_line_v1.bin` under that host0 directory once the
   emulated module_start returns. PPSSPP does not need PSPLink; it is not
   running on PSPLink at all, so the "clean load/stop/unload" runbook in
   README.md does not apply here -- only the raw output record does.
4. Run this script against that file. It writes a normalized record with the
   `ppsspp-headless-lead` marker so it can be diffed field-by-field against a
   real hardware `normalize_cache_probe.py` output without ever being
   confused for one.

Known emulator-modeled-surface caveat: PPSSPP's own cache model is a
software approximation memory-mapped over real host RAM, not a distinct
congruent-address cache array; agreement or disagreement with a future
hardware capture is a lead about implementation intent, not a hardware
result. `docs/COSIM_ORACLE.md`'s "PPSSPP is authoritative only for narrow
visible/API surfaces it models well" applies in full: CACHE-instruction
semantics are exactly the kind of thing PPSSPP does NOT claim to model with
hardware fidelity for undefined bits.
"""

import argparse
import json
import pathlib
import sys

import normalize_cache_probe as normalizer


def build_lead(data: bytes) -> dict:
    result = normalizer.normalize(data)
    result["schema"] = "psprecomp.cache-line-ppsspp-lead.v1"
    result["review_status"] = "emulator_lead_not_hardware_evidence"
    result["source"] = "ppsspp-headless-lead"
    result["authority_note"] = (
        "PPSSPP agreement or disagreement is a lead only; it never "
        "resolves HW-CACHE-001 and must never be merged with a hardware "
        "normalize_cache_probe.py record."
    )
    return result


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("capture", type=pathlib.Path,
                         help="psprecomp_cache_line_v1.bin from PPSSPP's "
                              "resolved host0: directory")
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = build_lead(args.capture.read_bytes())
    except (OSError, normalizer.CacheError) as error:
        print(f"PPSSPP lead normalization failed: {error}", file=sys.stderr)
        return 2

    encoded = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output is None:
        sys.stdout.write(encoded)
    else:
        try:
            with args.output.open("x", encoding="utf-8", newline="\n") as stream:
                stream.write(encoded)
        except OSError as error:
            print(f"PPSSPP lead normalization failed: {error}", file=sys.stderr)
            return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
