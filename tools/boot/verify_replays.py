"""Replay an integration record and verify its exact, completed reports.

Run from any directory. Paths in the record are relative to the repository.
Outputs must be new directories so earlier evidence is never overwritten.
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
from pathlib import Path
import subprocess


ROOT = Path(__file__).resolve().parents[2]


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify_report(output: Path, case: dict, returncode: int) -> dict:
    if returncode != 2:
        raise ValueError(f"expected terminal/checkpoint exit 2, got {returncode}")
    path = output / "last_run_report.json"
    report = json.loads(path.read_text(encoding="utf-8"))
    if report.get("schema") != "psprecomp.boot-report.v1":
        raise ValueError("missing completed boot-report schema")
    if report.get("stop_reason") in (None, "starting", "input_rejected", "instruction_budget"):
        raise ValueError("incomplete, input-rejected or budget report is not replay evidence")
    if report.get("stop_reason") != case["stop_reason"]:
        raise ValueError(f"unexpected stop: {report.get('stop_reason')}")
    if report.get("main", {}).get("pc") != case["pc"]:
        raise ValueError("unexpected stopping PC")
    if (type(report.get("retired_instructions")) is not int or
            report["retired_instructions"] < 0):
        raise ValueError("completed instruction count is missing")
    digest = sha256(path)
    if digest != case["expected_sha256"]:
        raise ValueError(f"report SHA mismatch: {digest}")
    misses = json.loads((output / "dispatch_misses.log").read_text(encoding="utf-8"))
    if (misses.get("schema") != "psprecomp.dispatch-misses.v1" or
            misses.get("records") != [] or
            misses.get("compiled_dispatch_active") is not False):
        raise ValueError("expected an interpreter replay with no dispatch miss records")
    return {"report": str(path), "sha256": digest,
            "stop_reason": report["stop_reason"], "pc": case["pc"],
            "retired_instructions": report["retired_instructions"]}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", type=Path, required=True)
    parser.add_argument("--runtime", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--budget", type=int, default=30_000_000)
    args = parser.parse_args()
    if not 1 <= args.jobs <= 4 or args.budget <= 0:
        parser.error("jobs must be 1..4 and budget must be positive")
    runtime = args.runtime.resolve(strict=True)
    manifest = args.manifest.resolve(strict=True)
    record = json.loads(manifest.read_text(encoding="utf-8"))
    output_root = args.output_dir.resolve()
    if output_root.exists():
        parser.error("output directory already exists; choose a new evidence directory")
    cases = record["replay_cases"]
    work = []
    names = set()
    for case in cases:
        name = case["name"]
        if not name or any(c not in "abcdefghijklmnopqrstuvwxyz0123456789-" for c in name):
            parser.error("case names must contain only lowercase letters, numbers and hyphens")
        if name in names:
            parser.error("duplicate case name")
        names.add(name)
        handoff = (ROOT / case["handoff"]).resolve(strict=True)
        repetitions = case["repetitions"]
        if type(repetitions) is not int or not 1 <= repetitions <= 3:
            parser.error("repetitions must be 1..3")
        if len(case["expected_sha256"]) != 64:
            parser.error("expected report SHA256 must have 64 characters")
        for repetition in range(1, repetitions + 1):
            work.append((case, handoff, output_root / f"{name}-{repetition:02}"))
    if not work:
        parser.error("manifest contains no replay cases")
    output_root.mkdir(parents=True)

    def run(item: tuple) -> dict:
        case, handoff, output = item
        result = {"name": output.name, "handoff_sha256": sha256(handoff)}
        try:
            completed = subprocess.run(
                [str(runtime), "--handoff", str(handoff),
                 "--output-dir", str(output), "--budget", str(args.budget)],
                cwd=ROOT, capture_output=True, text=True, check=False)
            result.update(verify_report(output, case, completed.returncode))
            result["passed"] = True
        except (OSError, ValueError, KeyError) as error:
            result.update(passed=False, error=str(error))
        return result

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        results = list(pool.map(run, work))
    summary = {"schema": "psprecomp.replay-verification.v1",
               "runtime_sha256": sha256(runtime),
               "manifest_sha256": sha256(manifest), "cases": results,
               "passed": all(result["passed"] for result in results)}
    summary_path = output_root / "verification.json"
    summary_path.write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    for result in results:
        print(result["name"], "PASS" if result["passed"] else "FAIL",
              result.get("sha256", result.get("error")))
    print(f"Evidence: {summary_path}")
    return 0 if summary["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
