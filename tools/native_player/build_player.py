#!/usr/bin/env python3
"""Build and run the experimental SDL native pilot against frozen donor objects.

The donor profile is prepared separately by tools/native_donor/run_candidate.py.
This script imports its existing host objects and archives, compiling only
player_main.cpp.  It never invokes the donor's 211-unit generated build.
"""

from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import time
import uuid
from typing import Iterable


EXPECTED_DONOR = "37826ab881d9a593efb842fe47adfae2e9118b5d"
EXPECTED_FRAMEWORK = "6304660d9986719ed97b3b631d8e159e0716f6f2"
HOST_OBJECT_NAMES = (
    "kernel.cpp.o", "devices.cpp.o", "io.cpp.o", "modules.cpp.o",
    "pgd_candidate_reject.cpp.o", "mpeg.cpp.o", "sas.cpp.o", "atrac.cpp.o",
    "font.cpp.o", "savedata.cpp.o", "ge.cpp.o", "ge_gl.cpp.o",
    "ge_worker.cpp.o", "webfs.cpp.o", "no_modules.cpp.o", "no_dynamic_code.cpp.o",
)
LINK_INPUTS_SCHEMA = "native-donor-link-inputs.v1"
LINK_INPUT_ARTIFACTS = tuple(
    [(f"host:{name}", "host", f"build/profiles/web/CMakeFiles/pspweb.dir/host/{name}")
     for name in HOST_OBJECT_NAMES]
    + [
        ("archive:generated", "archive", "build/profiles/web/libpspweb_generated.a"),
        ("archive:core", "archive", "build/libpsprecomp_core.a"),
        ("archive:at3", "archive", "build/profiles/web/libpspweb_at3.a"),
    ]
)
MPEG_BUILD_SCHEMA = "native-mpeg-launcher-build.v1"
MPEG_SOURCE_ROLES = {
    "mpeg": "mpeg.cpp",
    "native_mpeg": "native_mpeg.cpp",
    "native_mpeg_header": "native_mpeg.hpp",
    "audio_pes": "audio_pes.cpp",
    "audio_pes_header": "audio_pes.hpp",
    "h264_decoder": "h264_decoder.cpp",
    "h264_decoder_header": "h264_decoder.hpp",
    "native_audio": "native_audio.cpp",
    "native_audio_header": "native_audio.hpp",
}
MPEG_OBJECT_ROLES = ("mpeg", "native_mpeg", "audio_pes", "native_audio", "h264_decoder")
MPEG_LIBRARY_ROLES = {
    "ffmpeg_avcodec": "libavcodec.a",
    "ffmpeg_avutil": "libavutil.a",
}
MPEG_PROTECTED_NAMES = {
    "kernel.cpp.o", "pgd_candidate_reject.cpp.o", "libpspweb_generated.a",
    "libpsprecomp_core.a", "libpspweb_at3.a",
}
RENDERER_BUILD_SCHEMA = "native-ge-renderer-build.v2"
RENDERER_API_HEADER_SHA256 = "2ae30de19ef92a21b1d644e55507143118993a896d42a10096cdd8acaa38e041"
RENDERER_ORIGINAL_SOURCE_HASHES = {
    "ge_gl_cpp": "11f0fd7800dd63ab02b4456f40f4b6ae1637e657d8ff8ecdb3031fcc63fd1ec3",
    "ge_gl_header": "d438260354fbc35221888d9afdf6bfa37c06b0e9a96995e95cbc0994761a5842",
}


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def is_wsl_path(path: str) -> bool:
    return path.startswith("/") and not (len(path) >= 3 and path[1] == ":")


def artifact_name(path: str | Path) -> str:
    return Path(str(path)).name


def artifact_size(path: str | Path) -> int:
    text = str(path)
    if not is_wsl_path(text):
        local = Path(text)
        if not local.is_file():
            raise SystemExit(f"missing link-input artifact: {local}")
        return local.stat().st_size
    try:
        result = run_wsl(["stat", "-c", "%s", text], capture=True)
    except subprocess.CalledProcessError as error:
        raise SystemExit(f"missing WSL link-input artifact: {text}") from error
    value = result.stdout.strip()
    if not value.isdigit():
        raise SystemExit(f"invalid size output for link-input artifact: {text}")
    return int(value)


def artifact_wsl_path(path: str | Path) -> str:
    text = str(path)
    return text if is_wsl_path(text) else wsl_path(Path(text))


def artifact_sha256(path: str | Path) -> str:
    text = str(path)
    if not is_wsl_path(text):
        local = Path(text)
        if not local.is_file():
            raise SystemExit(f"missing MPEG build artifact: {local}")
        return sha256(local)
    try:
        result = run_wsl(["sha256sum", text], capture=True)
    except subprocess.CalledProcessError as error:
        raise SystemExit(f"missing WSL MPEG build artifact: {text}") from error
    fields = result.stdout.strip().split()
    if len(fields) < 1 or len(fields[0]) != 64:
        raise SystemExit(f"invalid sha256sum output for MPEG build artifact: {text}")
    return fields[0].lower()


def artifact_stats(path: str | Path) -> dict:
    text = str(path)
    if not is_wsl_path(text):
        stat = Path(text).stat()
        return {"size": stat.st_size, "mtime_ns": stat.st_mtime_ns,
                "sha256": artifact_sha256(text)}
    try:
        result = run_wsl(["stat", "-c", "%s %Y", text], capture=True)
    except subprocess.CalledProcessError as error:
        raise SystemExit(f"missing WSL MPEG build artifact: {text}") from error
    fields = result.stdout.strip().split()
    if len(fields) != 2:
        raise SystemExit(f"invalid stat output for MPEG build artifact: {text}")
    return {"size": int(fields[0]), "mtime_s": int(fields[1]),
            "sha256": artifact_sha256(text)}


def within(path: Path, parent: Path) -> bool:
    try:
        path.resolve().relative_to(parent.resolve())
        return True
    except ValueError:
        return False


def validate_private_paths(args: argparse.Namespace) -> None:
    repo = Path(__file__).resolve().parents[2]
    output = args.output.resolve()
    if within(output, repo):
        raise SystemExit(f"build output must stay outside the source tree: {output}")
    if args.mpeg_build is not None:
        mpeg_receipt = args.mpeg_build.resolve()
        if within(mpeg_receipt, repo):
            raise SystemExit(f"MPEG build receipt must stay outside the source tree: {mpeg_receipt}")
    if args.renderer_build is not None:
        renderer_receipt = args.renderer_build.resolve()
        if within(renderer_receipt, repo):
            raise SystemExit(f"renderer build receipt must stay outside the source tree: {renderer_receipt}")
    if args.link_inputs is not None:
        link_receipt = args.link_inputs.resolve()
        if within(link_receipt, repo):
            raise SystemExit(f"link-input receipt must stay outside the source tree: {link_receipt}")
    if args.command == "build":
        return
    if args.module is None or args.disc is None or args.ms is None:
        raise SystemExit("--module, --disc and --ms are required for run/test")
    module = args.module.resolve()
    disc = args.disc.resolve()
    memstick = args.ms.resolve()
    if not module.is_file() or not disc.is_dir() or not memstick.is_dir():
        raise SystemExit("module must be a file and disc/memstick must be directories")
    if within(memstick, repo):
        raise SystemExit(f"memstick root must stay outside the source tree: {memstick}")
    receipt = (args.receipt or (output / "player-receipt.json")).resolve()
    if within(receipt, repo) or within(receipt, memstick):
        raise SystemExit(f"receipt must stay outside source and memstick trees: {receipt}")
    ppm = Path(str(receipt) + ".ppm").resolve()
    if within(ppm, repo) or within(ppm, memstick):
        raise SystemExit(f"readback PPM must stay outside source and memstick trees: {ppm}")
    vram = Path(str(receipt) + ".vram.raw").resolve()
    if within(vram, repo) or within(vram, memstick):
        raise SystemExit(f"raw VRAM snapshot must stay outside source and memstick trees: {vram}")
    if receipt.exists():
        raise SystemExit(f"refusing to overwrite existing receipt: {receipt}")
    if ppm.exists():
        raise SystemExit(f"refusing to overwrite existing readback PPM: {ppm}")
    if vram.exists():
        raise SystemExit(f"refusing to overwrite existing raw VRAM snapshot: {vram}")
    observed = sha256(module).upper()
    if observed != args.expected_elf_sha256.upper():
        raise SystemExit(f"refusing module outside declared ELF identity: {observed}")


def wsl_path(path: Path) -> str:
    resolved = path.resolve()
    text = str(resolved).replace("\\", "/")
    if len(text) >= 2 and text[1] == ":":
        return "/mnt/" + text[0].lower() + text[2:]
    return text


def wsl_scratch_root() -> Path:
    root = Path(os.environ.get("PSPRECOMP_WSL_SCRATCH", "G:/Temp/Codex/psprecomp/native-player")).resolve()
    if root.drive.upper() not in {"F:", "G:"}:
        raise SystemExit("PSPRECOMP_WSL_SCRATCH must resolve to F: or G: storage")
    for relative in ("tmp", "home", "cache"):
        (root / relative).mkdir(parents=True, exist_ok=True)
    return root


def wsl_environment() -> dict[str, str]:
    root = wsl_scratch_root()
    return {"TMPDIR": wsl_path(root / "tmp"), "TMP": wsl_path(root / "tmp"),
            "TEMP": wsl_path(root / "tmp"), "HOME": wsl_path(root / "home"),
            "XDG_CACHE_HOME": wsl_path(root / "cache"), "CCACHE_DISABLE": "1",
            "MESA_SHADER_CACHE_DISABLE": "true", "__GL_SHADER_DISK_CACHE": "0"}


def run_wsl(args: list[str], *, cwd: Path | None = None, env: dict[str, str] | None = None,
            unset: Iterable[str] = (), capture: bool = False,
            check: bool = True) -> subprocess.CompletedProcess[str]:
    command = [r"C:\Windows\System32\wsl.exe"]
    if cwd is not None:
        command += ["--cd", wsl_path(cwd)]
    command += ["--exec"]
    command += ["/usr/bin/env"] + [item for key in unset for item in ("-u", key)]
    command += [f"{key}={value}" for key, value in (wsl_environment() | (env or {})).items()]
    command += args
    return subprocess.run(command, check=check, text=True,
                          capture_output=capture, encoding="utf-8", errors="replace")


def require_manifest(candidate: Path) -> dict:
    manifest_path = candidate / "candidate-manifest.json"
    if not manifest_path.is_file():
        raise SystemExit(f"missing frozen donor manifest: {manifest_path}")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    donor = manifest.get("donor", {})
    framework = manifest.get("framework", {})
    if donor.get("commit") != EXPECTED_DONOR:
        raise SystemExit(f"unexpected donor commit: {donor.get('commit')}")
    if framework.get("observed_commit") != EXPECTED_FRAMEWORK:
        raise SystemExit(f"unexpected framework commit: {framework.get('observed_commit')}")
    if not donor.get("clean") or not framework.get("clean"):
        raise SystemExit("donor/framework must be clean in the frozen manifest")
    if manifest.get("status") not in {"ran_stopped_unsupported", "built"}:
        raise SystemExit(f"donor manifest is not a buildable guarded candidate: {manifest.get('status')}")
    return manifest


def validate_link_inputs(receipt_path: Path, candidate: Path, manifest: dict) -> dict:
    """Validate a frozen 19-artifact donor receipt without reading F: bytes."""
    if not receipt_path.is_file():
        raise SystemExit(f"missing frozen link-input receipt: {receipt_path}")
    try:
        receipt = json.loads(receipt_path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise SystemExit(f"invalid frozen link-input receipt: {receipt_path}") from error
    if receipt.get("schema") != LINK_INPUTS_SCHEMA:
        raise SystemExit(f"unexpected frozen link-input receipt schema: {receipt.get('schema')}")

    def same_path(left: str, right: Path) -> bool:
        return str(Path(left).resolve()).casefold() == str(right.resolve()).casefold()

    candidate = candidate.resolve()
    declared_root = receipt.get("candidate_root")
    if not isinstance(declared_root, str) or not same_path(declared_root, candidate):
        raise SystemExit("frozen link-input receipt candidate root mismatch")
    manifest_path = candidate / "candidate-manifest.json"
    manifest_hash = sha256(manifest_path)
    if receipt.get("candidate_manifest_sha256", "").lower() != manifest_hash.lower():
        raise SystemExit("frozen link-input receipt manifest hash mismatch")
    pins = receipt.get("pins")
    if not isinstance(pins, dict) or pins.get("donor_commit") != manifest["donor"]["commit"] \
            or pins.get("framework_commit") != manifest["framework"]["observed_commit"]:
        raise SystemExit("frozen link-input receipt donor/framework pin mismatch")
    source_closure = manifest.get("source_closure", {})
    compiled_closure = manifest.get("compiled_closure", {})
    source_digest = source_closure.get("sha256")
    compiled_digest = compiled_closure.get("compiled_sources_sha256")
    valid_digest = lambda value: isinstance(value, str) and len(value) == 64 \
        and all(char in "0123456789abcdefABCDEF" for char in value)
    if not valid_digest(source_digest) or not valid_digest(compiled_digest) \
            or not valid_digest(receipt.get("source_closure_sha256")) \
            or not valid_digest(receipt.get("compiled_sources_sha256")) \
            or receipt.get("source_closure_sha256").lower() != source_digest.lower() \
            or receipt.get("compiled_sources_sha256").lower() != compiled_digest.lower():
        raise SystemExit("frozen link-input receipt source closure mismatch")

    declared = receipt.get("artifacts")
    expected_roles = {role for role, _, _ in LINK_INPUT_ARTIFACTS}
    if not isinstance(declared, list) or len(declared) != len(LINK_INPUT_ARTIFACTS):
        raise SystemExit("frozen link-input receipt must contain exactly 19 artifacts")
    by_role: dict[str, dict] = {}
    expected_by_role = {role: (kind, relative) for role, kind, relative in LINK_INPUT_ARTIFACTS}
    for item in declared:
        if not isinstance(item, dict):
            raise SystemExit("invalid frozen link-input artifact record")
        role = item.get("role")
        if not isinstance(role, str) or role in by_role or role not in expected_roles:
            raise SystemExit(f"unexpected or duplicate frozen link-input role: {role}")
        kind, expected_relative = expected_by_role[role]
        if item.get("kind") != kind or item.get("path") != expected_relative:
            raise SystemExit(f"frozen link-input path/role mismatch: {role}")
        digest = item.get("sha256")
        if not isinstance(digest, str) or len(digest) != 64 \
                or any(char not in "0123456789abcdefABCDEF" for char in digest):
            raise SystemExit(f"invalid frozen link-input digest: {role}")
        size = item.get("size")
        if type(size) is not int or size < 0:
            raise SystemExit(f"invalid frozen link-input size: {role}")
        artifact_path = (candidate / Path(expected_relative)).resolve()
        if not within(artifact_path, candidate):
            raise SystemExit(f"frozen link-input path escapes candidate: {role}")
        by_role[role] = {
            "role": role, "kind": kind, "path": expected_relative,
            "size": size, "sha256": digest.lower(),
            "absolute_path": str(artifact_path),
        }
    if set(by_role) != expected_roles:
        raise SystemExit("frozen link-input role set is incomplete")
    artifacts = [{key: item[key] for key in ("role", "kind", "path", "size", "sha256")}
                 for role, _, _ in LINK_INPUT_ARTIFACTS for item in (by_role[role],)]
    artifact_set = sha256_bytes(json.dumps(
        artifacts, sort_keys=True, separators=(",", ":")).encode("utf-8"))
    if receipt.get("artifact_set_sha256", "").lower() != artifact_set.lower():
        raise SystemExit("frozen link-input artifact-set digest mismatch")
    return {
        "schema": receipt["schema"],
        "receipt_path": str(receipt_path),
        "receipt_sha256": sha256(receipt_path),
        "candidate_root": str(candidate),
        "candidate_manifest_sha256": manifest_hash,
        "source_closure_sha256": receipt["source_closure_sha256"],
        "compiled_sources_sha256": receipt["compiled_sources_sha256"],
        "pins": pins,
        "artifacts": artifacts,
        "artifact_set_sha256": artifact_set,
        "artifact_hashes": {item["absolute_path"]: item["sha256"] for item in by_role.values()},
        "artifact_sizes": {item["absolute_path"]: item["size"] for item in by_role.values()},
    }


def pkg_config(flag: str) -> list[str]:
    result = run_wsl(["pkg-config", flag, "sdl2"], capture=True)
    return shlex.split(result.stdout.strip())


_BATCH_STAGE_SCRIPT = r'''
import hashlib
import json
import os
from pathlib import Path
import sys
import uuid


def digest(path):
    if not path.is_file():
        raise RuntimeError(f"missing link-cache source or target: {path}")
    hasher = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            hasher.update(block)
    return hasher.hexdigest()


def verify_target(path, expected, expected_size):
    observed = digest(path)
    if observed.lower() != expected.lower():
        raise RuntimeError(
            f"corrupt immutable link-cache collision: {path} "
            f"has {observed}, expected {expected}"
        )
    observed_size = path.stat().st_size
    if expected_size is not None and observed_size != expected_size:
        raise RuntimeError(
            f"immutable link-cache size mismatch: {path} "
            f"has {observed_size}, expected {expected_size}"
        )
    return observed.lower(), observed_size


try:
    request = json.load(sys.stdin)
    entries = request["entries"]
    if not isinstance(entries, list):
        raise RuntimeError("batched link-cache request entries must be a list")
    records = []
    for item in entries:
        source = Path(item["source"])
        target = Path(item["target"])
        expected = str(item["sha256"]).lower()
        expected_size = item.get("size")
        target.parent.mkdir(parents=True, exist_ok=True)
        if target.exists():
            observed, observed_size = verify_target(target, expected, expected_size)
        else:
            temporary = target.parent / f".{target.name}.tmp-{uuid.uuid4().hex}"
            try:
                hasher = hashlib.sha256()
                total = 0
                with source.open("rb") as source_stream, temporary.open("xb") as target_stream:
                    for block in iter(lambda: source_stream.read(1024 * 1024), b""):
                        target_stream.write(block)
                        hasher.update(block)
                        total += len(block)
                observed = hasher.hexdigest()
                if observed.lower() != expected:
                    raise RuntimeError(
                        f"link-cache staging hash mismatch: {temporary} "
                        f"has {observed}, expected {expected}"
                    )
                if expected_size is not None and total != expected_size:
                    raise RuntimeError(
                        f"link-cache staging size mismatch: {temporary} "
                        f"has {total}, expected {expected_size}"
                    )
                # Verify the bytes actually written to the temporary file
                # before publishing its inode into the immutable cache.
                observed, observed_size = verify_target(temporary, expected, expected_size)
                try:
                    os.link(str(temporary), str(target))
                except FileExistsError:
                    # Another build won the immutable publication race. Its
                    # bytes still require the same hash and size validation.
                    observed, observed_size = verify_target(target, expected, expected_size)
                except OSError as error:
                    raise RuntimeError(
                        f"unable to publish immutable link-cache entry {target}: {error}"
                    ) from error
            finally:
                temporary.unlink(missing_ok=True)
        records.append({"path": str(target), "sha256": observed.lower(), "size": observed_size})
    print(json.dumps({"records": records}, separators=(",", ":")))
except Exception as error:
    print(f"ERROR: {error}", file=sys.stderr)
    raise SystemExit(1)
'''


def _run_batched_stage(entries: list[dict[str, str | int | None]]) -> list[dict[str, str | int]]:
    """Run one structured WSL worker for all immutable link-cache entries."""
    request = json.dumps({"entries": entries}, separators=(",", ":")).encode("utf-8")
    try:
        result = subprocess.run(
            [r"C:\Windows\System32\wsl.exe", "--exec", "/usr/bin/env",
             *[f"{key}={value}" for key, value in wsl_environment().items()],
             "/usr/bin/python3", "-c", _BATCH_STAGE_SCRIPT],
            input=request,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=False,
        )
    except OSError as error:
        raise SystemExit(f"batched link-input staging could not start WSL worker: {error}") from error
    stdout = result.stdout.decode("utf-8", "replace")
    stderr = result.stderr.decode("utf-8", "replace")
    if result.returncode != 0:
        detail = stderr.strip() or stdout.strip() or f"worker exit {result.returncode}"
        raise SystemExit(f"batched link-input staging failed: {detail}")
    try:
        response = json.loads(stdout)
    except json.JSONDecodeError as error:
        detail = stderr.strip() or stdout.strip() or "empty worker response"
        raise SystemExit(f"batched link-input staging returned invalid JSON: {detail}") from error
    records = response.get("records") if isinstance(response, dict) else None
    if not isinstance(records, list):
        raise SystemExit("batched link-input staging returned no records")
    return records


def stage_link_inputs(
        paths: Iterable[str | Path],
        expected_hashes: dict[str, str] | Iterable[str] | None = None,
        expected_sizes: dict[str, int] | Iterable[int] | None = None,
) -> tuple[str, list[str], list[dict[str, str | int]]]:
    """Publish immutable per-artifact inputs to WSL's ext4 link cache.

    The donor files stay authoritative and are hashed in the receipt.  The
    cache avoids repeatedly faulting a 129 MiB LTO archive through /mnt/f,
    even when another frontend object changes. Each artifact lives under its
    full digest, so unrelated closure changes do not create a new archive
    copy.
    Existing entries are verified and reused. New entries are copied to a
    unique temporary name, verified, and hard-linked into place so a concurrent
    build can never observe a truncated shared artifact. A hash collision with
    an existing cache entry is an explicit error.
    """
    paths = list(paths)
    if expected_hashes is None:
        snapshot = [artifact_sha256(path) for path in paths]
    elif isinstance(expected_hashes, dict):
        snapshot = []
        for path in paths:
            candidates = [str(path)]
            if not is_wsl_path(str(path)):
                candidates.append(str(Path(path).resolve()))
            for candidate in candidates:
                if candidate in expected_hashes:
                    snapshot.append(expected_hashes[candidate])
                    break
            else:
                raise SystemExit(f"missing link-input hash snapshot: {path}")
    else:
        snapshot = list(expected_hashes)
        if len(snapshot) != len(paths):
            raise SystemExit("link-input hash snapshot length mismatch")
    if expected_sizes is None:
        sizes = [None] * len(paths)
    elif isinstance(expected_sizes, dict):
        sizes = []
        for path in paths:
            candidates = [str(path)]
            if not is_wsl_path(str(path)):
                candidates.append(str(Path(path).resolve()))
            for candidate in candidates:
                if candidate in expected_sizes:
                    sizes.append(expected_sizes[candidate])
                    break
            else:
                raise SystemExit(f"missing link-input size snapshot: {path}")
    else:
        sizes = list(expected_sizes)
        if len(sizes) != len(paths):
            raise SystemExit("link-input size snapshot length mismatch")
    expected = [(artifact_name(path), digest.lower())
                for path, digest in zip(paths, snapshot)]
    stage = wsl_path(wsl_scratch_root() / "native-player-link-artifacts-v1")
    entries = []
    expected_paths = []
    for path, (name, expected_hash), expected_size in zip(paths, expected, sizes):
        staged_path = f"{stage}/{expected_hash.lower()}/{name}"
        entries.append({
            "name": name,
            "source": artifact_wsl_path(path),
            "target": staged_path,
            "sha256": expected_hash.lower(),
            "size": expected_size,
        })
        expected_paths.append(staged_path)
    records = _run_batched_stage(entries)
    if len(records) != len(entries):
        raise SystemExit(
            f"batched link-input staging returned {len(records)} records for {len(entries)} entries"
        )
    staged = []
    staged_records: list[dict[str, str | int]] = []
    for entry, expected_path, record in zip(entries, expected_paths, records):
        if not isinstance(record, dict):
            raise SystemExit("batched link-input staging returned a malformed record")
        actual_path = record.get("path")
        actual_hash = record.get("sha256")
        actual_size = record.get("size")
        if actual_path != expected_path:
            raise SystemExit(
                f"batched link-input staging returned unexpected path: {actual_path!r}"
            )
        if not isinstance(actual_hash, str) or actual_hash.lower() != entry["sha256"]:
            raise SystemExit(
                f"batched link-input staging returned unexpected hash for {expected_path}"
            )
        if type(actual_size) is not int or actual_size < 0:
            raise SystemExit(
                f"batched link-input staging returned invalid size for {expected_path}"
            )
        if entry["size"] is not None and actual_size != entry["size"]:
            raise SystemExit(
                f"immutable link-cache size mismatch: {expected_path} "
                f"has {actual_size}, expected {entry['size']}"
            )
        staged.append(actual_path)
        staged_records.append({"path": actual_path, "sha256": actual_hash.lower(),
                               "size": actual_size})
    return stage, staged, staged_records


def publish_wsl_artifact(source: str, expected_hash: str, name: str) -> str:
    """Publish one verified WSL artifact into the immutable execution cache."""
    root = wsl_path(wsl_scratch_root() / "native-player-executable-v1")
    digest_dir = f"{root}/{expected_hash.lower()}"
    target = f"{digest_dir}/{name}"
    run_wsl(["mkdir", "-p", digest_dir])
    exists = run_wsl(["test", "-e", target], capture=True, check=False).returncode == 0
    if exists:
        observed = artifact_sha256(target)
        if observed.lower() != expected_hash.lower():
            raise SystemExit(f"corrupt immutable execution-cache collision: {target}")
        return target
    temporary = f"{digest_dir}/.{name}.tmp-{uuid.uuid4().hex}"
    try:
        run_wsl(["cp", source, temporary])
        observed = artifact_sha256(temporary)
        if observed.lower() != expected_hash.lower():
            raise SystemExit(f"execution-cache staging hash mismatch: {temporary}")
        published = run_wsl(["ln", temporary, target], capture=True, check=False)
        if published.returncode != 0:
            raced = run_wsl(["test", "-e", target], capture=True, check=False).returncode == 0
            if not raced or artifact_sha256(target).lower() != expected_hash.lower():
                raise SystemExit(f"corrupt immutable execution-cache collision: {target}")
        return target
    finally:
        run_wsl(["rm", "-f", temporary], check=False)


def publish_windows_copy(source: str, expected_hash: str, target: Path) -> None:
    """Stream a verified WSL ELF/object into a private Windows proof path."""
    target.parent.mkdir(parents=True, exist_ok=True)
    if target.is_file() and sha256(target).lower() == expected_hash.lower():
        return
    temporary = target.with_name(f".{target.name}.tmp-{uuid.uuid4().hex}")
    try:
        with temporary.open("xb") as stream:
            subprocess.run(["wsl.exe", "--exec", "cat", source],
                           stdout=stream, check=True)
        observed = sha256(temporary)
        if observed.lower() != expected_hash.lower():
            raise SystemExit(f"Windows proof copy hash mismatch: {target}")
        os.replace(temporary, target)
    finally:
        if temporary.exists():
            temporary.unlink()


def host_objects(build: Path) -> list[Path]:
    host_dir = build / "profiles" / "web" / "CMakeFiles" / "pspweb.dir" / "host"
    unexpected = sorted(path.name for path in host_dir.glob("*.o") if path.name not in HOST_OBJECT_NAMES and path.name != "main.cpp.o")
    if unexpected:
        raise SystemExit(f"unexpected donor host objects (refusing arbitrary closure): {unexpected}")
    objects = [host_dir / name for name in HOST_OBJECT_NAMES]
    if any(not path.is_file() for path in objects):
        raise SystemExit(f"frozen host object closure is incomplete: {host_dir}")
    return objects


def resolve_receipt_artifact(raw_path: str, receipt_path: Path, receipt: dict, repo: Path) -> str:
    """Resolve the receipt's repo-relative paths without trusting its cwd."""
    if is_wsl_path(raw_path):
        return raw_path
    candidate = Path(raw_path)
    if candidate.is_absolute():
        return str(candidate.resolve())
    worktree_raw = receipt.get("worktree")
    candidates: list[Path] = []
    if isinstance(worktree_raw, str):
        worktree = Path(worktree_raw)
        worktree_name = worktree.name.replace("\\", "/")
        normalized = raw_path.replace("\\", "/")
        prefix = worktree_name + "/"
        if normalized.startswith(prefix):
            candidates.append(worktree / normalized[len(prefix):])
        if normalized.startswith("research/"):
            candidates.append(worktree.parent / normalized)
    candidates.extend((receipt_path.parent / candidate, repo.parent / candidate, repo / candidate))
    for path in candidates:
        if path.is_file():
            return str(path.resolve())
    # Preserve a useful path in the later missing-artifact error.
    return str(candidates[0].resolve() if candidates else candidate.resolve())


def validate_mpeg_build(receipt_path: Path, candidate: Path, repo: Path) -> dict:
    if not receipt_path.is_file():
        raise SystemExit(f"missing private MPEG build receipt: {receipt_path}")
    try:
        receipt = json.loads(receipt_path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise SystemExit(f"invalid private MPEG build receipt: {receipt_path}") from error
    if receipt.get("schema") != MPEG_BUILD_SCHEMA:
        raise SystemExit(f"unexpected MPEG build receipt schema: {receipt.get('schema')}")
    if not isinstance(receipt.get("compile_commands"), list) or not receipt["compile_commands"]:
        raise SystemExit("MPEG build receipt must include compile commands")

    def role_entries(field: str, expected: dict[str, str]) -> dict[str, dict]:
        value = receipt.get(field)
        if not isinstance(value, dict) or set(value) != set(expected):
            actual = sorted(value) if isinstance(value, dict) else type(value).__name__
            raise SystemExit(f"MPEG build {field} role allowlist mismatch: {actual}")
        result: dict[str, dict] = {}
        for role, expected_name in expected.items():
            item = value[role]
            if not isinstance(item, dict) or not isinstance(item.get("path"), str):
                raise SystemExit(f"invalid MPEG build {field} entry: {role}")
            declared_hash = item.get("sha256")
            if not isinstance(declared_hash, str) or len(declared_hash) != 64 \
                    or any(char not in "0123456789abcdefABCDEF" for char in declared_hash):
                raise SystemExit(f"invalid MPEG build hash: {field}.{role}")
            path = resolve_receipt_artifact(item["path"], receipt_path, receipt, repo)
            basename = artifact_name(path)
            lower_path = path.replace("\\", "/").lower()
            if basename in MPEG_PROTECTED_NAMES or any(
                    token in lower_path for token in ("generated", "kernel.cpp.o", "pgd_candidate")):
                raise SystemExit(f"MPEG build receipt cannot override protected artifact: {role}")
            if field == "sources" and basename != expected_name:
                raise SystemExit(f"MPEG source basename mismatch: {role}")
            if field == "objects" and not basename.endswith(".o"):
                raise SystemExit(f"MPEG object is not an object file: {role}")
            if field == "libraries" and basename != expected_name:
                raise SystemExit(f"MPEG library basename mismatch: {role}")
            observed = artifact_sha256(path)
            if observed.lower() != declared_hash.lower():
                raise SystemExit(f"MPEG build artifact hash mismatch: {field}.{role}")
            result[role] = {"role": role, "path": path, "sha256": observed}
        return result

    sources = role_entries("sources", MPEG_SOURCE_ROLES)
    objects = role_entries("objects", {role: "object.o" for role in MPEG_OBJECT_ROLES})
    libraries = role_entries("libraries", MPEG_LIBRARY_ROLES)
    for role, item in libraries.items():
        lower_path = item["path"].replace("\\", "/").lower()
        if "/prefix-min/lib/" not in lower_path or any(
                token in lower_path for token in ("nonfree", "version3")):
            raise SystemExit(f"MPEG library is outside the pinned LGPL-only prefix: {role}")

    active_sources = {
        "mpeg": repo / "tools" / "native_mpeg" / "mpeg.cpp",
        "native_mpeg": repo / "tools" / "native_mpeg" / "native_mpeg.cpp",
        "native_mpeg_header": repo / "tools" / "native_mpeg" / "native_mpeg.hpp",
        "audio_pes": repo / "tools" / "native_mpeg" / "audio_pes.cpp",
        "audio_pes_header": repo / "tools" / "native_mpeg" / "audio_pes.hpp",
        "h264_decoder": repo / "runtime" / "src" / "native_video" / "h264_decoder.cpp",
        "h264_decoder_header": repo / "runtime" / "src" / "native_video" / "h264_decoder.hpp",
        "native_audio": repo / "runtime" / "src" / "native_audio" / "native_audio.cpp",
        "native_audio_header": repo / "runtime" / "src" / "native_audio" / "native_audio.hpp",
    }
    for role, active in active_sources.items():
        if not active.is_file():
            raise SystemExit(f"missing active MPEG source: {active}")
        active_hash = sha256(active)
        if sources[role]["sha256"].lower() != active_hash.lower():
            raise SystemExit(f"MPEG source does not match active core: {role}")

    frozen_mpeg = candidate / "build" / "profiles" / "web" / "CMakeFiles" / "pspweb.dir" / "host" / "mpeg.cpp.o"
    frozen_text = str(frozen_mpeg.resolve()).replace("\\", "/").lower()
    for role, item in objects.items():
        object_text = item["path"].replace("\\", "/").lower()
        if object_text == frozen_text:
            raise SystemExit(f"private MPEG receipt points at the frozen donor object: {role}")

    # The public frontend builder stops after the five objects and two
    # libraries. A binary is useful provenance when supplied, but requiring it
    # would make the player build depend on a prior product link.
    binary = receipt.get("binary")
    normalized_binary = None
    if binary is not None:
        if not isinstance(binary, dict) or not isinstance(binary.get("path"), str) \
                or not isinstance(binary.get("sha256"), str):
            raise SystemExit("invalid optional MPEG build binary record")
        binary_path = resolve_receipt_artifact(binary["path"], receipt_path, receipt, repo)
        if artifact_sha256(binary_path).lower() != binary["sha256"].lower():
            raise SystemExit("MPEG build receipt binary hash mismatch")
        normalized_binary = {"path": binary_path, "sha256": artifact_sha256(binary_path)}
    normalized = {
        "receipt_path": str(receipt_path),
        "receipt_sha256": sha256(receipt_path),
        "schema": receipt["schema"],
        "scope": receipt.get("scope", ""),
        "sources": [sources[role] for role in MPEG_SOURCE_ROLES],
        "objects": [objects[role] for role in MPEG_OBJECT_ROLES],
        "libraries": [libraries[role] for role in MPEG_LIBRARY_ROLES],
        "compile_commands": receipt["compile_commands"],
        "metrics_api": receipt.get("metrics_api"),
    }
    if normalized_binary is not None:
        normalized["binary"] = normalized_binary
    return normalized


def validate_renderer_build(receipt_path: Path, candidate: Path, repo: Path) -> dict:
    """Validate one privately built GE renderer object for link substitution."""
    if not receipt_path.is_file():
        raise SystemExit(f"missing private renderer build receipt: {receipt_path}")
    try:
        receipt = json.loads(receipt_path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise SystemExit(f"invalid private renderer build receipt: {receipt_path}") from error
    if receipt.get("schema") != RENDERER_BUILD_SCHEMA:
        raise SystemExit(f"unexpected renderer build receipt schema: {receipt.get('schema')}")

    manifest = require_manifest(candidate)
    donor_commit = receipt.get("donor_commit")
    framework_commit = receipt.get("framework_commit")
    if not isinstance(donor_commit, str) or not isinstance(framework_commit, str):
        raise SystemExit("renderer build receipt donor/framework pins must be strings")
    if donor_commit != manifest["donor"]["commit"] or framework_commit != manifest["framework"]["observed_commit"]:
        raise SystemExit("renderer build receipt donor/framework pin mismatch")

    def digest_record(value: object, label: str) -> tuple[str, str]:
        if not isinstance(value, dict) or not isinstance(value.get("path"), str):
            raise SystemExit(f"invalid renderer build {label} record")
        declared_hash = value.get("sha256")
        if not isinstance(declared_hash, str) or len(declared_hash) != 64 \
                or any(char not in "0123456789abcdefABCDEF" for char in declared_hash):
            raise SystemExit(f"invalid renderer build hash: {label}")
        raw_path = resolve_receipt_artifact(value["path"], receipt_path, receipt, repo)
        if is_wsl_path(raw_path):
            raise SystemExit(f"renderer build {label} must use a host path: {value['path']}")
        path = str(Path(raw_path).resolve())
        if not Path(path).is_file():
            raise SystemExit(f"missing renderer build {label}: {path}")
        observed = artifact_sha256(path)
        if observed.lower() != declared_hash.lower():
            raise SystemExit(f"renderer build artifact hash mismatch: {label}")
        return path, observed.lower()

    original_sources = receipt.get("original_sources")
    expected_sources = {
        "ge_gl_cpp": (
            candidate / "overlay" / "PSPRecomp" / "profiles" / "web" / "host" / "ge_gl.cpp",
            candidate / "overlay" / "profile" / "host" / "ge_gl.cpp",
        ),
        "ge_gl_header": (
            candidate / "overlay" / "PSPRecomp" / "profiles" / "web" / "host" / "ge_gl.hpp",
            candidate / "overlay" / "profile" / "host" / "ge_gl.hpp",
        ),
    }
    if not isinstance(original_sources, dict) or set(original_sources) != set(expected_sources):
        raise SystemExit("renderer build original source allowlist mismatch")
    normalized_sources: dict[str, dict[str, str]] = {}
    for role, expected_path in expected_sources.items():
        path, observed = digest_record(original_sources[role], f"original_sources.{role}")
        if Path(path) not in {item.resolve() for item in expected_path}:
            raise SystemExit(f"renderer build original source path mismatch: {role}")
        if observed.lower() != RENDERER_ORIGINAL_SOURCE_HASHES[role]:
            raise SystemExit(f"renderer build pinned original source hash mismatch: {role}")
        normalized_sources[role] = {"path": path, "sha256": observed}

    builder_path, builder_hash = digest_record(receipt.get("builder"), "builder")
    expected_builder = (repo / "tools" / "native_renderer" / "build_renderer.py").resolve()
    if Path(builder_path) != expected_builder:
        raise SystemExit("renderer build builder path mismatch")

    derived_path, derived_hash = digest_record(receipt.get("derived_source"), "derived_source")
    if within(Path(derived_path), repo):
        raise SystemExit("renderer derived source must stay outside the source tree")
    if Path(derived_path) in {Path(item["path"]) for item in normalized_sources.values()}:
        raise SystemExit("renderer derived source must differ from original source")
    renderer_spec = importlib.util.spec_from_file_location("native_ge_renderer_builder", builder_path)
    if renderer_spec is None or renderer_spec.loader is None:
        raise SystemExit("cannot load the active renderer source transformation")
    renderer_module = importlib.util.module_from_spec(renderer_spec)
    renderer_spec.loader.exec_module(renderer_module)
    expected_derived = renderer_module.derive_source(
        Path(normalized_sources["ge_gl_cpp"]["path"]).read_text(encoding="utf-8"))
    if sha256_bytes(expected_derived.encode("utf-8")).lower() != derived_hash:
        raise SystemExit("renderer derived source does not match the active source transformation")

    object_record = receipt.get("object")
    if not isinstance(object_record, dict) or object_record.get("role") != "ge_gl":
        raise SystemExit("renderer build object role must be ge_gl")
    object_path, object_hash = digest_record(object_record, "object")
    if artifact_name(object_path) != "ge_gl.cpp.o":
        raise SystemExit("renderer build object must be ge_gl.cpp.o")
    if within(Path(object_path), repo):
        raise SystemExit("renderer build object must stay outside the source tree")
    frozen_object = candidate / "build" / "profiles" / "web" / "CMakeFiles" / "pspweb.dir" / "host" / "ge_gl.cpp.o"
    if Path(object_path) == frozen_object.resolve():
        raise SystemExit("renderer build receipt points at the frozen donor object")

    compile_command = receipt.get("compile_command")
    if not isinstance(compile_command, list) or not compile_command \
            or any(not isinstance(argument, str) for argument in compile_command):
        raise SystemExit("renderer build receipt compile_command must be an argv list")
    if compile_command.count("-c") != 1 or compile_command.count("-o") != 1:
        raise SystemExit("renderer build compile_command must select one source and output")
    source_index = compile_command.index("-c") + 1
    output_index = compile_command.index("-o") + 1
    if source_index >= len(compile_command) or output_index >= len(compile_command) \
            or compile_command[source_index] != wsl_path(Path(derived_path)) \
            or compile_command[output_index] != wsl_path(Path(object_path)):
        raise SystemExit("renderer build compile_command does not compile ge_gl.cpp to ge_gl.cpp.o")
    renderer_include = wsl_path(repo / "tools" / "native_renderer")
    include_selected = any(
        argument == "-I" + renderer_include
        or (argument == renderer_include and index > 0 and compile_command[index - 1] == "-I")
        for index, argument in enumerate(compile_command)
    )
    if not include_selected:
        raise SystemExit("renderer build compile_command omits the active renderer API include directory")

    api_header_path, api_header_hash = digest_record(receipt.get("api_header"), "api_header")
    expected_api_header = (repo / "tools" / "native_renderer" / "renderer_bridge.hpp").resolve()
    if Path(api_header_path) != expected_api_header:
        raise SystemExit("renderer build API header path mismatch")
    if api_header_hash.lower() != RENDERER_API_HEADER_SHA256:
        raise SystemExit("renderer build API header hash mismatch")

    return {
        "receipt_path": str(receipt_path),
        "receipt_sha256": sha256(receipt_path),
        "schema": receipt["schema"],
        "donor_commit": donor_commit,
        "framework_commit": framework_commit,
        "original_sources": normalized_sources,
        "builder": {"path": builder_path, "sha256": builder_hash},
        "derived_source": {"path": derived_path, "sha256": derived_hash},
        "api_header": {"path": api_header_path, "sha256": api_header_hash},
        "object": {"role": "ge_gl", "path": object_path, "sha256": object_hash,
                   "size": Path(object_path).stat().st_size},
        "compile_command": compile_command,
    }


def prepare_kernel_correction(candidate: Path, output: Path) -> dict:
    """Compile the contract correction into the actual selected player kernel."""
    patch_file = Path(__file__).resolve().parents[1] / "native_kernel/allocator_patch.py"
    spec = importlib.util.spec_from_file_location("native_allocator_patch", patch_file)
    patch = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(patch)
    overlay = candidate / "overlay/PSPRecomp"
    original = overlay / "profiles/web/host/kernel.cpp"
    corrected = patch.corrected_source(original.read_text(encoding="utf-8"))
    expected_source = sha256_bytes(corrected.encode("utf-8"))
    source = output / ("kernel-contract-" + expected_source + ".cpp")
    obj = output / ("kernel-contract-" + expected_source + ".o")
    receipt_path = output / "kernel-contract-build.json"
    identity = {"original_sha256": sha256(original), "source_sha256": expected_source,
                "patch_sha256": sha256(patch_file)}
    if receipt_path.is_file() and source.is_file() and obj.is_file():
        cached = json.loads(receipt_path.read_text(encoding="utf-8"))
        if all(cached.get(key) == value for key, value in identity.items()) \
                and sha256(source) == expected_source and sha256(obj) == cached.get("object_sha256"):
            return cached
    source.write_text(corrected, encoding="utf-8", newline="\n")
    command = ["/usr/bin/c++", "-O3", "-DNDEBUG", "-std=c++20", "-Wall", "-Wextra",
               "-I" + wsl_path(overlay / "include"), "-I" + wsl_path(overlay / "profiles/web/host"),
               "-I" + wsl_path(overlay / "profiles/web/third_party/at3_standalone"),
               *pkg_config("--cflags"), "-c", wsl_path(source), "-o", wsl_path(obj)]
    run_wsl(command)
    receipt = {"schema": "native-kernel-contract-build.v1", **identity,
               "object_path": str(obj), "object_sha256": sha256(obj), "compile_command": command}
    receipt_path.write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8", newline="\n")
    return receipt


def build(args: argparse.Namespace) -> str:
    candidate = args.candidate.resolve()
    manifest = require_manifest(candidate)
    repo = Path(__file__).resolve().parents[2]
    frozen_inputs = (validate_link_inputs(args.link_inputs.resolve(), candidate, manifest)
                     if args.link_inputs is not None else None)
    renderer_build = (validate_renderer_build(args.renderer_build.resolve(), candidate, repo)
                      if args.renderer_build is not None else None)
    if args.mpeg_build is not None and renderer_build is None:
        raise SystemExit("--mpeg-build requires a validated --renderer-build")
    mpeg_build = (validate_mpeg_build(args.mpeg_build.resolve(), candidate, repo)
                  if args.mpeg_build is not None else None)
    overlay = candidate / "overlay"
    frozen_build = candidate / "build"
    include_dir = overlay / "PSPRecomp" / "include"
    host_include = overlay / "PSPRecomp" / "profiles" / "web" / "host"
    at3_include = overlay / "PSPRecomp" / "profiles" / "web" / "third_party" / "at3_standalone"
    generated_archive = frozen_build / "profiles" / "web" / "libpspweb_generated.a"
    core_archive = frozen_build / "libpsprecomp_core.a"
    at3_archive = frozen_build / "profiles" / "web" / "libpspweb_at3.a"
    frozen_host_objects = host_objects(frozen_build)
    required = [overlay, include_dir, host_include, at3_include, generated_archive, core_archive, at3_archive]
    required += frozen_host_objects
    missing = [str(path) for path in required if not path.exists()]
    if missing:
        raise SystemExit("frozen donor build is incomplete:\n" + "\n".join(missing))

    source = args.source.resolve()
    source_bytes = source.read_bytes()
    source_hash = hashlib.sha256(source_bytes).hexdigest()
    output_dir = args.output.resolve()
    output_dir.mkdir(parents=True, exist_ok=True)
    if output_dir.drive.upper() == "C:":
        raise SystemExit("Native player outputs must reside outside C:")
    kernel_correction = prepare_kernel_correction(candidate, output_dir)
    object_path = output_dir / "player_main.cpp.o"
    executable = output_dir / "native-player"
    build_started = time.monotonic()
    phase_seconds: dict[str, float] = {}
    phase_started = time.monotonic()

    def mark_phase(name: str) -> None:
        nonlocal phase_started
        phase_seconds[name] = round(time.monotonic() - phase_started, 3)
        phase_started = time.monotonic()

    input_stats = {
        str(path): {"size": path.stat().st_size, "mtime_ns": path.stat().st_mtime_ns}
        for path in required
    }
    mpeg_artifacts = [] if mpeg_build is None else (
        mpeg_build["sources"] + mpeg_build["objects"] + mpeg_build["libraries"])
    mpeg_input_stats = {
        item["path"]: artifact_stats(item["path"])
        for item in mpeg_artifacts
    }
    renderer_artifacts = [] if renderer_build is None else [renderer_build["object"]]
    renderer_input_stats = {
        item["path"]: artifact_stats(item["path"])
        for item in renderer_artifacts
    }
    if frozen_inputs is None:
        link_input_hashes = {
            str(path): sha256(path) for path in required if path.is_file()
        }
        link_input_sizes = {
            str(path): path.stat().st_size for path in required if path.is_file()
        }
    else:
        frozen_hashes = {
            path.casefold(): digest
            for path, digest in frozen_inputs["artifact_hashes"].items()
        }
        frozen_sizes = {
            path.casefold(): size
            for path, size in frozen_inputs["artifact_sizes"].items()
        }
        link_input_hashes = {}
        link_input_sizes = {}
        for path in required:
            if not path.is_file():
                continue
            digest = frozen_hashes.get(str(path.resolve()).casefold())
            size = frozen_sizes.get(str(path.resolve()).casefold())
            if digest is None or size is None:
                raise SystemExit(f"frozen link-input receipt lacks required path: {path}")
            link_input_hashes[str(path)] = digest
            link_input_sizes[str(path)] = size
    link_input_hashes.update({
        item["path"]: mpeg_input_stats[item["path"]]["sha256"]
        for item in mpeg_artifacts
    })
    link_input_sizes.update({
        item["path"]: mpeg_input_stats[item["path"]]["size"]
        for item in mpeg_artifacts
    })
    link_input_hashes.update({
        item["path"]: renderer_input_stats[item["path"]]["sha256"]
        for item in renderer_artifacts
    })
    link_input_sizes.update({
        item["path"]: renderer_input_stats[item["path"]]["size"]
        for item in renderer_artifacts
    })
    receipt_path = output_dir / "build-receipt.json"
    link_input_hashes[kernel_correction["object_path"]] = kernel_correction["object_sha256"]
    link_input_sizes[kernel_correction["object_path"]] = Path(kernel_correction["object_path"]).stat().st_size
    if executable.is_file() and receipt_path.is_file():
        try:
            cached = json.loads(receipt_path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            cached = None
        current_source_sha = source_hash
        current_link_hashes = dict(link_input_hashes)
        recorded_link_hashes = {
            item["path"]: item["sha256"]
            for item in (cached or {}).get("host_objects", []) + (cached or {}).get("archives", [])
            if "path" in item and "sha256" in item
        }
        cached_mpeg = (cached or {}).get("mpeg_build") or {}
        for section in ("sources", "objects", "libraries"):
            recorded_link_hashes.update({item["path"]: item["sha256"]
                                         for item in cached_mpeg.get(section, [])
                                         if "path" in item and "sha256" in item})
        cached_renderer = (cached or {}).get("renderer_build") or {}
        cached_kernel = (cached or {}).get("kernel_correction") or {}
        if cached_kernel.get("object_path") and cached_kernel.get("object_sha256"):
            recorded_link_hashes[cached_kernel["object_path"]] = cached_kernel["object_sha256"]
        cached_renderer_object = cached_renderer.get("object")
        if isinstance(cached_renderer_object, dict) \
                and "path" in cached_renderer_object and "sha256" in cached_renderer_object:
            recorded_link_hashes[cached_renderer_object["path"]] = cached_renderer_object["sha256"]
        mpeg_cache_match = (
            (mpeg_build is None and (cached or {}).get("mpeg_build") is None and
             (cached or {}).get("mpeg_input_stats") in (None, {})) or
            (mpeg_build is not None and (cached or {}).get("mpeg_build") == mpeg_build and
             (cached or {}).get("mpeg_input_stats") == mpeg_input_stats)
        )
        renderer_cache_match = (
            (renderer_build is None and (cached or {}).get("renderer_build") is None
             and (cached or {}).get("renderer_input_stats") in (None, {})) or
            (renderer_build is not None and (cached or {}).get("renderer_build") == renderer_build
             and (cached or {}).get("renderer_input_stats") == renderer_input_stats)
        )
        link_receipt_cache_match = (
            (frozen_inputs is None and (cached or {}).get("link_inputs") is None)
            or (frozen_inputs is not None and (cached or {}).get("link_inputs") == frozen_inputs)
        )
        cached_execution = (cached or {}).get("execution_binary")
        execution_cache_match = False
        if (isinstance(cached_execution, dict)
                and isinstance(cached_execution.get("path"), str)
                and isinstance(cached_execution.get("sha256"), str)
                and isinstance(cached.get("binary_sha256"), str)):
            try:
                execution_cache_match = (
                    artifact_sha256(cached_execution["path"]).lower()
                    == cached_execution["sha256"].lower()
                    == cached.get("binary_sha256", "").lower()
                )
            except SystemExit:
                execution_cache_match = False
        if (cached and cached.get("source_sha256") == current_source_sha
                and cached.get("title") == args.title
                and cached.get("expected_module_sha256") == args.expected_elf_sha256.upper()
                and cached.get("input_stats") == input_stats
                and mpeg_cache_match
                and renderer_cache_match
                and (cached or {}).get("kernel_correction") == kernel_correction
                and link_receipt_cache_match
                and recorded_link_hashes == current_link_hashes
                and cached.get("binary_sha256") == sha256(executable)
                and execution_cache_match):
            print(json.dumps({"executable": str(executable), "binary_sha256": cached.get("binary_sha256"),
                              "cached": True}, indent=2))
            return cached_execution["path"]
    # Compile an immutable snapshot. An editor changing the live source while
    # inputs are staged must not make the receipt describe different bytes.
    source_snapshot = output_dir / ("player_main-" + source_hash + ".cpp")
    if source_snapshot.exists():
        if sha256(source_snapshot) != source_hash:
            raise SystemExit(f"source snapshot changed: {source_snapshot}")
    else:
        with source_snapshot.open("xb") as stream:
            stream.write(source_bytes)
    mark_phase("prepare")
    compile_command = [
        "/usr/bin/c++", "-O3", "-DNDEBUG", "-std=c++20", "-Wall", "-Wextra",
        "-Wpedantic", "-I" + wsl_path(include_dir), "-I" + wsl_path(host_include),
        "-I" + wsl_path(at3_include),
        *pkg_config("--cflags"),
    ]
    if mpeg_build is not None:
        compile_command += ["-DPSPRECOMP_NATIVE_MPEG=1",
                            "-I" + wsl_path(repo / "tools" / "native_mpeg")]
    if renderer_build is not None:
        compile_command += ["-DPSPRECOMP_NATIVE_RENDERER=1",
                            "-I" + wsl_path(repo / "tools" / "native_renderer")]
    build_workspace = wsl_path(wsl_scratch_root() / ("native-player-build-v1-" + uuid.uuid4().hex))
    linux_object_path = f"{build_workspace}/player_main.cpp.o"
    linux_executable = f"{build_workspace}/native-player"
    run_wsl(["mkdir", "-p", build_workspace])
    compile_command += ["-c", wsl_path(source_snapshot), "-o", linux_object_path]
    link_host_objects: list[str | Path] = list(frozen_host_objects)
    link_libraries: list[str | Path] = []
    if mpeg_build is not None:
        mpeg_objects = {item["role"]: item["path"] for item in mpeg_build["objects"]}
        replaced: list[str | Path] = []
        for path in link_host_objects:
            if artifact_name(path) == "mpeg.cpp.o":
                replaced += [mpeg_objects["mpeg"], mpeg_objects["native_mpeg"],
                             mpeg_objects["audio_pes"], mpeg_objects["native_audio"]]
            elif artifact_name(path) == "no_modules.cpp.o":
                replaced += [mpeg_objects["h264_decoder"], path]
            elif renderer_build is not None and artifact_name(path) == "ge_gl.cpp.o":
                replaced.append(renderer_build["object"]["path"])
            else:
                replaced.append(path)
        link_host_objects = replaced
        link_libraries = [item["path"] for item in mpeg_build["libraries"]]
    elif renderer_build is not None:
        link_host_objects = [
            renderer_build["object"]["path"] if artifact_name(path) == "ge_gl.cpp.o" else path
            for path in link_host_objects
        ]
    link_inputs = link_host_objects + [generated_archive, core_archive, at3_archive] + link_libraries
    link_inputs = [kernel_correction["object_path"] if artifact_name(path) == "kernel.cpp.o" else path
                   for path in link_inputs]
    stage, staged_inputs, staged_input_records = stage_link_inputs(
        link_inputs, link_input_hashes, link_input_sizes)
    mark_phase("stage_inputs")
    link_command = [
        "/usr/bin/c++", "-O3", "-DNDEBUG", "-std=c++20", "-pthread", "-o", linux_executable,
        linux_object_path, *staged_inputs,
        "-lEGL", "-lGLESv2", *pkg_config("--libs"),
    ]
    run_wsl(compile_command)
    mark_phase("compile")
    run_wsl(link_command)
    mark_phase("link")
    linux_object_hash = artifact_sha256(linux_object_path)
    linux_binary_hash = artifact_sha256(linux_executable)
    execution_binary = publish_wsl_artifact(linux_executable, linux_binary_hash, "native-player")
    publish_windows_copy(linux_object_path, linux_object_hash, object_path)
    publish_windows_copy(linux_executable, linux_binary_hash, executable)
    mark_phase("publish")
    receipt = {
        "schema": "native-player-build-receipt.v1",
        "title": args.title,
        "expected_module_sha256": args.expected_elf_sha256.upper(),
        "compile_only": [source.name, "kernel.cpp (allocator contract correction)"],
        "kernel_correction": kernel_correction,
        "linux_environment": wsl_environment(),
        "donor_manifest": str(candidate / "candidate-manifest.json"),
        "donor_commit": manifest["donor"]["commit"],
        "framework_commit": manifest["framework"]["observed_commit"],
        "source_sha256": source_hash,
        "source_snapshot": str(source_snapshot),
        "binary": str(executable),
        "binary_sha256": linux_binary_hash,
        "execution_binary": {"path": execution_binary, "sha256": linux_binary_hash},
        "linux_object": {"path": linux_object_path, "sha256": linux_object_hash},
        "linux_binary": {"path": linux_executable, "sha256": linux_binary_hash},
        "object": str(object_path),
        "object_sha256": linux_object_hash,
        "build_workspace": build_workspace,
        "host_objects": [
            {"path": str(path), "sha256": link_input_hashes[str(path)]}
            for path in host_objects(frozen_build)
        ],
        "archives": [
            {"path": str(path), "sha256": link_input_hashes[str(path)]}
            for path in (generated_archive, core_archive, at3_archive)
        ],
        "input_stats": input_stats,
        "sdl_cflags": pkg_config("--cflags"),
        "sdl_libs": pkg_config("--libs"),
        "compile_command": compile_command,
        "link_command": link_command,
        "staged_link_input_dir": stage,
        "staged_link_inputs": staged_input_records,
        "phase_seconds": phase_seconds,
        "build_seconds": round(time.monotonic() - build_started, 3),
    }
    if mpeg_build is not None:
        receipt["mpeg_build"] = mpeg_build
        receipt["mpeg_input_stats"] = mpeg_input_stats
    if renderer_build is not None:
        receipt["renderer_build"] = renderer_build
        receipt["renderer_input_stats"] = renderer_input_stats
    if frozen_inputs is not None:
        receipt["link_inputs"] = frozen_inputs
    with (output_dir / "build-receipt.json").open("w", encoding="utf-8", newline="\n") as stream:
        stream.write(json.dumps(receipt, indent=2) + "\n")
    print(json.dumps({"executable": str(executable),
                      "execution_binary": execution_binary,
                      "binary_sha256": receipt["binary_sha256"]}, indent=2))
    return execution_binary


def run_player(args: argparse.Namespace, executable: str | Path) -> Path:
    observed_sha = sha256(args.module.resolve()).upper()
    expected_sha = args.expected_elf_sha256.upper()
    if observed_sha != expected_sha:
        raise SystemExit(f"refusing module outside declared ELF identity: {observed_sha}")
    receipt = args.receipt.resolve()
    receipt.parent.mkdir(parents=True, exist_ok=True)
    command = [artifact_wsl_path(executable), wsl_path(args.module.resolve()), "--title", args.title,
               "--disc", wsl_path(args.disc.resolve()),
               "--ms", wsl_path(args.ms.resolve()), "--frames", str(args.frames), "--receipt", wsl_path(receipt)]
    if args.hidden:
        command.append("--hidden")
    if args.mute:
        command.append("--mute")
    if args.push_keytest:
        command.append("--push-keytest")
    command += ["--threads", "0" if args.no_threads else "1"]
    for press in args.press or []:
        command += ["--press", press]
    env = {}
    if args.hidden:
        env["SDL_VIDEODRIVER"] = "dummy"
    if args.mute:
        env["SDL_AUDIODRIVER"] = "dummy"
    result = run_wsl(command, env=env, unset=("PSPWEB_SKIP_MOVIES", "PSPWEB_SAVE_CHOICE"))
    if not receipt.is_file():
        raise SystemExit(f"player did not produce receipt: {receipt}")
    return receipt


def test(args: argparse.Namespace, executable: Path) -> None:
    receipt_path = args.receipt.resolve()
    run_args = argparse.Namespace(
        receipt=receipt_path, module=args.module, disc=args.disc, ms=args.ms,
        title=args.title, expected_elf_sha256=args.expected_elf_sha256,
        frames=args.frames, hidden=True, mute=True, no_threads=True, press=args.press,
        push_keytest=True,
    )
    receipt = json.loads(run_player(run_args, executable).read_text(encoding="utf-8"))
    window = receipt["window"]
    guest = receipt["guest"]
    presentation = receipt["presentation"]
    audio = receipt["audio"]
    checks = {
        "title": receipt["title"] == args.title,
        "hidden": receipt["mode"]["hidden"] is True,
        "muted": receipt["mode"]["muted"] is True,
        "window_created": window["created"] is True,
        "caption": window["caption"] == args.title,
        "readback": window["readback_frames"] > 0,
        "guest_progress": guest["frames"] > 0,
        "fresh_presents": presentation["fresh_presents"] > 0,
        "changed_pixels": presentation["changed_pixel_frames"] > 0,
        "distinct_frames": presentation["distinct_frame_hashes"] > 1,
        "input_path": receipt["input"]["pad_calls"] == guest["frames"],
        "key_transitions": receipt["input"]["pad_changes"] >= 2
            and receipt["input"]["final_buttons"] == 0,
        "sdl_key_event_path": receipt["input"]["sdl_pushed_events"] >= 2
            and receipt["input"]["sdl_polled_events"] >= 2,
        "audio_queue": audio["queue_calls"] > 0 and audio["queue_errors"] == 0,
        "completed_without_guard_stop": receipt["status"] == "requested_frames"
            and not guest["halt_reason"],
    }
    failed = [name for name, passed in checks.items() if not passed]
    if failed:
        raise SystemExit("native-player hidden/muted checks failed: " + ", ".join(failed))
    print(json.dumps({"receipt": str(receipt_path), "checks": checks,
                      "status": receipt["status"], "frames": guest["frames"]}, indent=2))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("build", "run", "test"))
    parser.add_argument("--title", required=True, help="owner-facing SDL window title")
    parser.add_argument("--expected-elf-sha256", required=True,
                        help="SHA-256 of the permitted module input")
    parser.add_argument("--candidate", type=Path, required=True,
                        help="private native-donor-candidate directory")
    parser.add_argument("--source", type=Path,
                        default=Path(__file__).with_name("player_main.cpp"))
    parser.add_argument("--output", type=Path, required=True,
                        help="private build/receipt directory outside the repository")
    parser.add_argument("--module", type=Path)
    parser.add_argument("--disc", type=Path)
    parser.add_argument("--ms", type=Path)
    parser.add_argument("--receipt", type=Path)
    parser.add_argument("--frames", type=int, default=0,
                        help="0 for owner run until guest stop; test defaults to 1200")
    parser.add_argument("--press", action="append", default=None,
                        help="repeatable frame:buttons_hex:length guest input schedule")
    parser.add_argument("--mpeg-build", type=Path,
                        help="private verified native MPEG build receipt")
    parser.add_argument("--renderer-build", type=Path,
                        help="private verified native GE renderer build receipt")
    parser.add_argument("--link-inputs", type=Path,
                        help="private frozen native-donor-link-inputs.v1 receipt")
    parser.add_argument("--push-keytest", action="store_true")
    parser.add_argument("--hidden", action="store_true")
    parser.add_argument("--mute", action="store_true")
    parser.add_argument("--no-threads", action="store_true")
    args = parser.parse_args()
    validate_private_paths(args)
    executable = build(args)
    if args.command == "build":
        return 0
    if args.module is None or args.disc is None or args.ms is None:
        parser.error("--module, --disc and --ms are required for run/test")
    if args.receipt is None:
        args.receipt = args.output / "player-receipt.json"
    if args.command == "run":
        run_player(args, executable)
        return 0
    if args.command == "test" and args.frames == 0:
        args.frames = 1200
    test(args, executable)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
