#!/usr/bin/env python3
"""Create and merge immutable, fail-closed P0 ABI evidence records."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import uuid
from typing import Any


SCHEMA = "psprecomp.p0.evidence-matrix.v1"


def digest_bytes(value: bytes) -> str:
    return hashlib.sha256(value).hexdigest()


def digest_file(path: Path) -> str:
    if not path.is_file():
        raise ValueError(f"required file is missing: {path}")
    return digest_bytes(path.read_bytes())


def assignment(value: str) -> tuple[str, Path]:
    label, separator, rendered = value.partition("=")
    if not separator or not label or not rendered:
        raise argparse.ArgumentTypeError("expected pinned-label=executable-path")
    return label, Path(rendered)


def load_json(path: Path) -> dict[str, Any]:
    with path.open("r", encoding="utf-8") as source:
        result = json.load(source)
    if not isinstance(result, dict):
        raise ValueError(f"JSON object required: {path}")
    return result


def validate_plan(plan: dict[str, Any]) -> None:
    if plan.get("schema_version") != SCHEMA:
        raise ValueError("unsupported matrix schema")
    if plan.get("decision_policy", {}).get("abi_decision") != "prohibited":
        raise ValueError("matrix plan must prohibit ABI selection")
    if plan.get("required_toolchains") != ["mingw", "msvc"]:
        raise ValueError("v1 matrix requires ordered MinGW and MSVC coverage")
    semantic = plan.get("semantic_commands")
    benchmarks = plan.get("benchmark_commands")
    if not isinstance(semantic, dict) or set(semantic) != {"strict_candidate", "emitted", "c_abi"}:
        raise ValueError("pinned semantic command set is incomplete")
    if not isinstance(benchmarks, dict) or set(benchmarks) != {
        "model_throughput", "emitted_throughput_deopt", "block_lease_throughput_deopt"
    }:
        raise ValueError("pinned benchmark command set is incomplete")
    if benchmarks["model_throughput"]["producer"]["samples"] != 7:
        raise ValueError("model benchmark producer contract is not pinned to seven samples")
    for label in ("emitted_throughput_deopt", "block_lease_throughput_deopt"):
        producer = benchmarks[label].get("producer", {})
        if producer.get("samples") != 21 or not producer.get("interleaved"):
            raise ValueError(f"{label} sample/interleaving contract is invalid")
        if producer.get("noise_fields") != ["median", "MAD", "p10", "p90"]:
            raise ValueError(f"{label} noise contract is invalid")
        if producer.get("confidence") != "not_computed":
            raise ValueError(f"{label} must not invent confidence intervals")
    symbols = plan.get("symbol_size", {}).get("symbols")
    if not isinstance(symbols, list) or len(symbols) != 9 or len(set(symbols)) != 9:
        raise ValueError("fixed emitted ABI symbol set is incomplete")


def cmake_cache(build_dir: Path) -> dict[str, str]:
    cache = build_dir / "CMakeCache.txt"
    if not cache.is_file():
        raise ValueError(f"missing CMakeCache.txt: {cache}")
    result: dict[str, str] = {}
    for line in cache.read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith(("#", "//")) or "=" not in line:
            continue
        left, value = line.split("=", 1)
        key, separator, _kind = left.partition(":")
        if separator:
            result[key] = value
    return result


def find_compiler_id(build_dir: Path, compiler: str) -> str:
    for file in build_dir.rglob("CMakeCXXCompiler.cmake"):
        match = re.search(r'set\(CMAKE_CXX_COMPILER_ID "([^"]+)"\)',
                          file.read_text(encoding="utf-8", errors="replace"))
        if match:
            return match.group(1)
    if compiler.lower().endswith("cl.exe"):
        return "MSVC"
    raise ValueError("unable to identify configured C++ compiler")


def configured_toolchain(build_dir: Path, cache: dict[str, str]) -> dict[str, str]:
    compiler = cache.get("CMAKE_CXX_COMPILER", "")
    if not compiler:
        raise ValueError("CMake cache lacks CMAKE_CXX_COMPILER")
    compiler_kind = find_compiler_id(build_dir, compiler)
    normalized = compiler.replace("\\", "/").lower()
    if compiler_kind == "MSVC":
        identity = "msvc"
    elif compiler_kind == "GNU" and ("mingw" in normalized or os.name == "nt"):
        identity = "mingw"
    else:
        raise ValueError(f"unsupported configured toolchain for v1 evidence: {compiler_kind}")
    return {"id": identity, "compiler_id": compiler_kind, "compiler": compiler}


def invoke(command: list[str]) -> dict[str, Any]:
    completed = subprocess.run(command, check=False, capture_output=True, text=True,
                               encoding="utf-8", errors="replace")
    output = completed.stdout + completed.stderr
    return {"command": command, "exit_code": completed.returncode,
            "output": output, "output_sha256": digest_bytes(output.encode("utf-8", "replace"))}


def source_identity(plan_path: Path) -> dict[str, str]:
    root = plan_path.parent.parent.parent
    revision = invoke(["git", "-C", str(root), "rev-parse", "HEAD"])
    dirty = invoke(["git", "-C", str(root), "status", "--porcelain=v1"])
    if revision["exit_code"] != 0 or dirty["exit_code"] != 0:
        raise ValueError("unable to establish source revision")
    return {"revision": revision["output"].strip(), "dirty_sha256": dirty["output_sha256"]}


def tool_identity(path: Path, flavor: str) -> dict[str, Any]:
    if not path.is_file():
        raise ValueError(f"tool is unavailable: {path}")
    version = invoke([str(path), "--version"] if flavor == "gnu" else [str(path)])
    return {"path": str(path.resolve()), "sha256": digest_file(path),
            "version_command": version["command"], "version_exit_code": version["exit_code"],
            "version_output": version["output"], "version_output_sha256": version["output_sha256"]}


def locate_size_tool(requested: str, toolchain: dict[str, str]) -> tuple[Path, str]:
    if requested:
        candidate = Path(requested)
        if candidate.is_file():
            flavor = "msvc" if candidate.name.casefold() == "dumpbin.exe" else "gnu"
            return candidate, flavor
    if toolchain["id"] == "msvc":
        fallback = shutil.which("dumpbin.exe")
        if fallback:
            return Path(fallback), "msvc"
        raise ValueError("MSVC size tool unavailable: configure PSPRECOMP_CRUCIBLE_SIZE_TOOL=dumpbin.exe or llvm-nm")
    raise ValueError("configured GNU objdump is unavailable")


def validate_configuration(cache: dict[str, str], configuration: str, executables: list[Path]) -> None:
    multi = cache.get("CMAKE_CONFIGURATION_TYPES", "")
    if multi:
        if configuration != "Release":
            raise ValueError("multi-config evidence must name Release explicitly")
        for executable in executables:
            if "release" not in {part.casefold() for part in executable.parts}:
                raise ValueError(f"multi-config artifact is not a Release artifact: {executable}")
    else:
        configured = cache.get("CMAKE_BUILD_TYPE", "")
        if configured != "Release" or configuration != "Release":
            raise ValueError(f"single-config evidence requires Release, found {configured or 'unset'}")


def ensure_expected_executables(items: list[tuple[str, Path]], definitions: dict[str, Any]) -> None:
    names = [label for label, _path in items]
    if set(names) != set(definitions) or len(names) != len(definitions):
        raise ValueError("every pinned label must be supplied exactly once")
    for label, executable in items:
        if not executable.is_file():
            raise ValueError(f"missing executable for {label}: {executable}")
        expected = definitions[label]["target"]
        stem = executable.stem
        if stem != expected:
            raise ValueError(f"{label} is bound to {stem}, not pinned target {expected}")


def parse_model(output: str, definition: dict[str, Any]) -> dict[str, Any]:
    if not re.search(r"median of 7 samples, 10 repetitions/sample; order alternates", output):
        raise ValueError("model producer sample/interleaving contract changed")
    if "Benchmark correctness guard failed." in output or "DEOPT" in output or "MISMATCH" in output:
        raise ValueError("model benchmark reported a correctness/deopt failure")
    rows: list[str] = []
    for workload in definition["workloads"]:
        expression = rf"^{re.escape(workload)}\s+\d+\.\d{{3}}\s+\d+\.\d{{3}}\s+\d+\.\d{{3}}\s+0\s+0$"
        if len(re.findall(expression, output, re.MULTILINE)) != 1:
            raise ValueError(f"model benchmark row is missing or malformed: {workload}")
        rows.append(workload)
    return {"validated_rows": rows, "producer": definition["producer"]}


def parse_emitted(output: str, definition: dict[str, Any]) -> dict[str, Any]:
    if not re.search(r"21 interleaved samples; each sample calibrated to >=100ms", output):
        raise ValueError("emitted producer sample/interleaving contract changed")
    if "controls: stale generation rejected and replayed" not in output:
        raise ValueError("emitted deopt control did not run")
    for workload in definition["workloads"]:
        if len(re.findall(rf"^{re.escape(workload)}$", output, re.MULTILINE)) != 1:
            raise ValueError(f"emitted workload heading is missing: {workload}")
    for variant in definition["variants"]:
        expression = rf"^{re.escape(variant)}\s+\d+\.\d{{3}}\s+\d+\.\d{{3}}\s+\d+\.\d{{3}}\s+\d+\.\d{{3}}\s+\d+$"
        if len(re.findall(expression, output, re.MULTILINE)) != len(definition["workloads"]):
            raise ValueError(f"emitted timing rows are malformed: {variant}")
    if len(re.findall(r"^  counters: accesses=", output, re.MULTILINE)) != 12:
        raise ValueError("emitted counter/deopt receipts are incomplete")
    return {"validated_workloads": definition["workloads"], "producer": definition["producer"]}


def parse_block(output: str, definition: dict[str, Any]) -> dict[str, Any]:
    if not re.search(r"21 interleaved samples; each sample >=100ms", output):
        raise ValueError("block producer sample/interleaving contract changed")
    if "controls: PASS lease+hybrid cold authorization" not in output:
        raise ValueError("block lease/deopt controls did not pass")
    for count in definition["access_counts"]:
        if len(re.findall(rf"^N={count} static accesses$", output, re.MULTILINE)) != 1:
            raise ValueError(f"block access-count section is missing: N={count}")
    for variant in definition["variants"]:
        if len(re.findall(rf"^{re.escape(variant)} accepted-batches>=\d+ total-blocks=\d+$", output, re.MULTILINE)) != 3:
            raise ValueError(f"block timing rows are malformed: {variant}")
    if len(re.findall(r"^  counters: site-fast=", output, re.MULTILINE)) != 9:
        raise ValueError("block counter/deopt receipts are incomplete")
    return {"validated_access_counts": definition["access_counts"], "producer": definition["producer"]}


def parse_benchmark(label: str, output: str, definition: dict[str, Any]) -> dict[str, Any]:
    if label == "model_throughput":
        return parse_model(output, definition)
    if label == "emitted_throughput_deopt":
        return parse_emitted(output, definition)
    if label == "block_lease_throughput_deopt":
        return parse_block(output, definition)
    raise ValueError(f"unknown pinned benchmark label: {label}")


def validate_semantic_output(output: str, definition: dict[str, Any]) -> bool:
    final_success = definition.get("success", "")
    if final_success and final_success not in output:
        return False
    expected_lines = definition.get("successes", [])
    if any(line not in output for line in expected_lines):
        return False
    minimum = definition.get("minimum_pass_lines", 0)
    return len(re.findall(r"^PASS ", output, re.MULTILINE)) >= minimum


def symbol_sizes(tool: Path, flavor: str, object_file: Path, symbols: list[str]) -> dict[str, Any]:
    if not object_file.is_file():
        raise ValueError(f"fixed-symbol object is missing: {object_file}")
    if flavor != "gnu":
        raise ValueError("MSVC dumpbin fallback identifies the tool but cannot prove individual COFF symbol sizes; configure an llvm-nm/objdump size tool")
    result = invoke([str(tool), "-t", str(object_file)])
    if result["exit_code"] != 0:
        raise ValueError("symbol-table query failed")
    sizes: dict[str, int] = {}
    for symbol in symbols:
        match = re.search(rf"\b([0-9a-fA-F]+)\s+{re.escape(symbol)}$", result["output"], re.MULTILINE)
        if not match:
            raise ValueError(f"fixed emitted ABI symbol has no size receipt: {symbol}")
        sizes[symbol] = int(match.group(1), 16)
    return {"object": str(object_file.resolve()), "object_sha256": digest_file(object_file),
            "command": result["command"], "output_sha256": result["output_sha256"], "bytes": sizes}


def canonical_record_hash(record: dict[str, Any]) -> str:
    copied = dict(record)
    copied.pop("integrity_sha256", None)
    return digest_bytes((json.dumps(copied, sort_keys=True, separators=(",", ":")) + "\n").encode())


def write_new_record(path: Path, record: dict[str, Any]) -> None:
    if path.exists():
        raise ValueError(f"immutable evidence record already exists: {path}")
    path.parent.mkdir(parents=True, exist_ok=True)
    record["integrity_sha256"] = canonical_record_hash(record)
    encoded = json.dumps(record, sort_keys=True, indent=2) + "\n"
    with tempfile.NamedTemporaryFile("w", encoding="utf-8", delete=False, dir=path.parent,
                                     prefix=".evidence-") as temporary:
        temporary.write(encoded)
        transient = Path(temporary.name)
    transient.replace(path)


def collect(arguments: argparse.Namespace) -> int:
    plan_path = arguments.plan.resolve()
    runner_path = Path(__file__).resolve()
    plan = load_json(plan_path)
    validate_plan(plan)
    cache = cmake_cache(arguments.build_dir)
    toolchain = configured_toolchain(arguments.build_dir, cache)
    semantic = arguments.semantic
    benchmarks = arguments.benchmark
    ensure_expected_executables(semantic, plan["semantic_commands"])
    ensure_expected_executables(benchmarks, plan["benchmark_commands"])
    executable_paths = [path for _label, path in semantic + benchmarks]
    validate_configuration(cache, arguments.configuration, executable_paths)
    size_tool, flavor = locate_size_tool(arguments.size_tool, toolchain)
    record: dict[str, Any] = {
        "schema_version": SCHEMA,
        "record_kind": "per-toolchain",
        "run_id": str(uuid.uuid4()),
        "decision_policy": plan["decision_policy"],
        "source": source_identity(plan_path),
        "inputs": {"plan": {"path": str(plan_path), "sha256": digest_file(plan_path)},
                   "runner": {"path": str(runner_path), "sha256": digest_file(runner_path)}},
        "host": {"platform": platform.platform(), "python": sys.version.split()[0],
                 "environment": {name: os.environ.get(name, "") for name in
                                 ("CC", "CXX", "VSINSTALLDIR", "VSCMD_VER", "VisualStudioVersion")},
                 "path_sha256": digest_bytes(os.environ.get("PATH", "").encode())},
        "build": {"directory": str(arguments.build_dir.resolve()), "configuration": arguments.configuration,
                  "generator": cache.get("CMAKE_GENERATOR", ""), "toolchain": toolchain,
                  "multi_config": bool(cache.get("CMAKE_CONFIGURATION_TYPES", ""))},
        "tools": {"compiler": tool_identity(Path(toolchain["compiler"]), "msvc" if toolchain["id"] == "msvc" else "gnu"),
                  "size": {"flavor": flavor, **tool_identity(size_tool, flavor)}},
        "semantic": [], "benchmarks": [], "status": "passed"
    }
    failures: list[str] = []
    for label, executable in semantic:
        result = invoke([str(executable)])
        valid = result["exit_code"] == 0 and validate_semantic_output(
            result["output"], plan["semantic_commands"][label])
        entry = {"label": label, "target": plan["semantic_commands"][label]["target"],
                 "executable": str(executable.resolve()), "executable_sha256": digest_file(executable),
                 "command": result["command"], "exit_code": result["exit_code"],
                 "output": result["output"], "output_sha256": result["output_sha256"],
                 "status": "passed" if valid else "failed"}
        record["semantic"].append(entry)
        if not valid:
            failures.append(f"semantic receipt failed: {label}")
    for label, executable in benchmarks:
        result = invoke([str(executable)])
        try:
            parsed = parse_benchmark(label, result["output"], plan["benchmark_commands"][label])
            valid = result["exit_code"] == 0
        except ValueError as error:
            parsed = {"parser_error": str(error)}
            valid = False
        entry = {"label": label, "target": plan["benchmark_commands"][label]["target"],
                 "executable": str(executable.resolve()), "executable_sha256": digest_file(executable),
                 "command": result["command"], "exit_code": result["exit_code"],
                 "output": result["output"], "output_sha256": result["output_sha256"],
                 "parsed": parsed, "status": "passed" if valid else "failed"}
        record["benchmarks"].append(entry)
        if not valid:
            failures.append(f"benchmark receipt failed: {label}")
    try:
        record["symbol_size"] = symbol_sizes(size_tool, flavor, arguments.block_object,
                                               plan["symbol_size"]["symbols"])
    except ValueError as error:
        record["symbol_size"] = {"status": "blocked", "detail": str(error)}
        failures.append(f"fixed-symbol code-size receipt failed: {error}")
    record["failures"] = failures
    record["status"] = "passed" if not failures else "failed"
    output = arguments.record_dir / toolchain["id"] / f"{record['run_id']}.json"
    write_new_record(output, record)
    print(f"P0 per-toolchain evidence {record['status']}; record={output}")
    return 0 if not failures else 1


def merge(arguments: argparse.Namespace) -> int:
    plan = load_json(arguments.plan.resolve())
    validate_plan(plan)
    records: dict[str, dict[str, Any]] = {}
    failures: list[str] = []
    for path in arguments.record:
        try:
            record = load_json(path)
            if record.get("record_kind") != "per-toolchain" or record.get("status") != "passed":
                raise ValueError("record is not a passed per-toolchain receipt")
            if record.get("integrity_sha256") != canonical_record_hash(record):
                raise ValueError("record integrity hash mismatch")
            if record.get("inputs", {}).get("plan", {}).get("sha256") != digest_file(arguments.plan):
                raise ValueError("record is stale for this plan")
            if record.get("inputs", {}).get("runner", {}).get("sha256") != digest_file(Path(__file__)):
                raise ValueError("record is stale for this runner")
            identity = record.get("build", {}).get("toolchain", {}).get("id")
            if identity not in plan["required_toolchains"] or identity in records:
                raise ValueError("record has unknown or duplicate toolchain coverage")
            records[identity] = record
        except (OSError, ValueError, json.JSONDecodeError) as error:
            failures.append(f"invalid record {path}: {error}")
    required = plan["required_toolchains"]
    missing = [identity for identity in required if identity not in records]
    if missing:
        failures.append(f"required toolchain records missing: {', '.join(missing)}")
    revisions = {record["source"]["revision"] for record in records.values()}
    if len(revisions) > 1:
        failures.append("toolchain records do not share one source revision")
    summary = {"schema_version": SCHEMA, "record_kind": "complete-matrix",
               "decision_policy": plan["decision_policy"], "records": {key: str(value) for key, value in zip(records, arguments.record)},
               "status": "passed" if not failures else "failed", "failures": failures}
    encoded = json.dumps(summary, sort_keys=True, indent=2) + "\n"
    arguments.output.parent.mkdir(parents=True, exist_ok=True)
    arguments.output.write_text(encoded, encoding="utf-8")
    print(f"P0 complete matrix {summary['status']}; report={arguments.output}")
    return 0 if not failures else 1


def self_test(plan_path: Path) -> int:
    plan = load_json(plan_path)
    validate_plan(plan)
    model = "P0 cache microbenchmark (median of 7 samples, 10 repetitions/sample; order alternates)\n"
    for workload in plan["benchmark_commands"]["model_throughput"]["workloads"]:
        model += f"{workload} 1.000 2.000 2.000 0 0\n"
    parse_model(model, plan["benchmark_commands"]["model_throughput"])
    try:
        parse_model(model.replace("7 samples", "21 samples"), plan["benchmark_commands"]["model_throughput"])
    except ValueError:
        print("P0 evidence matrix parser negative self-test passed")
        return 0
    raise ValueError("model sample-count negative parser self-test failed")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--plan", type=Path, required=True)
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--merge-record", action="store_true")
    parser.add_argument("--record", type=Path, action="append", default=[])
    parser.add_argument("--output", type=Path)
    parser.add_argument("--build-dir", type=Path)
    parser.add_argument("--record-dir", type=Path)
    parser.add_argument("--configuration")
    parser.add_argument("--size-tool", default="")
    parser.add_argument("--block-object", type=Path)
    parser.add_argument("--semantic", type=assignment, action="append", default=[])
    parser.add_argument("--benchmark", type=assignment, action="append", default=[])
    arguments = parser.parse_args()
    try:
        if arguments.self_test:
            return self_test(arguments.plan)
        if arguments.merge_record:
            if arguments.output is None:
                parser.error("--merge-record requires --output")
            return merge(arguments)
        required = (arguments.build_dir, arguments.record_dir, arguments.configuration,
                    arguments.block_object)
        if any(value is None for value in required):
            parser.error("collection requires --build-dir --record-dir --configuration --block-object")
        return collect(arguments)
    except (OSError, ValueError, json.JSONDecodeError) as error:
        print(f"P0 evidence matrix configuration error: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
