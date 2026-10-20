#!/usr/bin/env python3
"""Mint an immutable donor link-input receipt for the native player.

This command intentionally hashes the 19 donor link inputs once. The player
builder can then use the receipt as the selected artifact set and populate its
verified ext4 cache without repeatedly hashing mutable F: files.
"""

from __future__ import annotations

import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import sys

from build_player import (
    EXPECTED_DONOR,
    EXPECTED_FRAMEWORK,
    LINK_INPUTS_SCHEMA,
    LINK_INPUT_ARTIFACTS,
    require_manifest,
    sha256,
    sha256_bytes,
    within,
)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--candidate", type=Path, required=True,
                        help="private native-donor-candidate directory")
    parser.add_argument("--output", type=Path, required=True,
                        help="new receipt path outside the source tree")
    args = parser.parse_args()
    candidate = args.candidate.resolve()
    output = args.output.resolve()
    repo = Path(__file__).resolve().parents[2]
    if within(candidate, repo):
        raise SystemExit(f"candidate must stay outside the source tree: {candidate}")
    if within(output, repo):
        raise SystemExit(f"receipt must stay outside the source tree: {output}")
    if output.exists():
        raise SystemExit(f"refusing to overwrite existing receipt: {output}")

    manifest = require_manifest(candidate)
    manifest_path = candidate / "candidate-manifest.json"
    source_closure = manifest.get("source_closure", {})
    compiled_closure = manifest.get("compiled_closure", {})
    source_closure_sha256 = source_closure.get("sha256")
    compiled_sources_sha256 = compiled_closure.get("compiled_sources_sha256")
    if not isinstance(source_closure_sha256, str) or not isinstance(compiled_sources_sha256, str):
        raise SystemExit("candidate manifest lacks durable source/compiled closure digests")

    artifacts = []
    for role, kind, relative in LINK_INPUT_ARTIFACTS:
        path = (candidate / Path(relative)).resolve()
        if not within(path, candidate) or not path.is_file():
            raise SystemExit(f"missing or escaping donor link input: {role}: {path}")
        artifacts.append({
            "role": role,
            "kind": kind,
            "path": relative,
            "size": path.stat().st_size,
            "sha256": sha256(path),
        })
    artifact_set_sha256 = sha256_bytes(json.dumps(
        artifacts, sort_keys=True, separators=(",", ":")).encode("utf-8"))
    receipt = {
        "schema": LINK_INPUTS_SCHEMA,
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "candidate_root": str(candidate),
        "candidate_manifest_sha256": sha256(manifest_path),
        "source_closure_sha256": source_closure_sha256,
        "compiled_sources_sha256": compiled_sources_sha256,
        "pins": {
            "donor_commit": manifest["donor"]["commit"],
            "framework_commit": manifest["framework"]["observed_commit"],
            "expected_donor": EXPECTED_DONOR,
            "expected_framework": EXPECTED_FRAMEWORK,
        },
        "artifacts": artifacts,
        "artifact_set_sha256": artifact_set_sha256,
        "authority": "selected immutable artifact set; mutable candidate bytes are used only to warm a missing verified ext4 cache entry",
    }
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("x", encoding="utf-8", newline="\n") as stream:
        stream.write(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps({"receipt": str(output), "artifact_set_sha256": artifact_set_sha256}, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
