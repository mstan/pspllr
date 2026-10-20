#!/usr/bin/env python3
"""Build and run a private, guarded PSP Web donor candidate.

This tool never edits the donor checkout. It copies the pinned source into a
research overlay, applies deterministic stop-on-unknown guards, and builds the
native title runner there. The overlay and all game-generated outputs belong in
research/, outside this repository. It does not connect PSPRecomp NativeServices.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
from datetime import datetime, timezone
from typing import Iterable

DONOR_COMMIT = "37826ab881d9a593efb842fe47adfae2e9118b5d"
FRAMEWORK_COMMIT = "6304660d9986719ed97b3b631d8e159e0716f6f2"
EXPECTED_EBOOT_SHA256 = "7498BED2471B920040108077A0141C7DD3126C0D1C98C3B529E3D274EA89D9A2"
DEFAULT_DONOR = Path(r"F:\Projects\psprecomp\refs\psp-web-recomp-20261020")
DEFAULT_RESEARCH = Path(r"F:\Projects\psprecomp\research\donor-gow-20261020\native-donor-candidate")
LICENSE_RELATIVE = {
    "donor_mit": "LICENSE",
    "framework_mit": "PSPRecomp/LICENSE",
    "third_party_notice": "profile/third_party/README.md",
    "atrac_notice": "profile/third_party/at3_standalone/README.txt",
    "lgpl_v2_1": "profile/third_party/at3_standalone/COPYING.LGPLv2.1",
}
EXPECTED_LICENSE_HASHES = {
    "donor_mit": "6C0E3D033AE273F580B39B57486C532AEE12ED2D1CF69A6E7279B399F40C14EB",
    "framework_mit": "FAE5DF829CF209894CB5BC7B284F759266CC959A9FC06734B5186C72BBC8D70D",
    "third_party_notice": "A6F9378C05A08A8DB096017D10EB990374AD757A127A610BB8E0826EAE461C00",
    "atrac_notice": "0C6EFCA877832E25B03B4C22BF67519C3F421FA4F724747D807550895FB5E3DA",
    "lgpl_v2_1": "246041B6ECF9BC32D718A62C57877C78B5EB397B6467E74ED7AE2626AB189C30",
}


def write_utf8(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="\n") as stream:
        stream.write(text)


def canonical_json(value: object) -> str:
    return json.dumps(value, sort_keys=True, separators=(",", ":"))


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest().upper()


def run(argv: list[str], *, cwd: Path | None = None, check: bool = True) -> subprocess.CompletedProcess[str]:
    print("+", " ".join(str(x) for x in argv), flush=True)
    return subprocess.run(argv, cwd=cwd, text=True, check=check, capture_output=True)


def git_output(repo: Path, *args: str, check: bool = True) -> str:
    result = run(["git", "-C", str(repo), *args], check=check)
    return result.stdout.strip()


def wsl_path(path: Path) -> str:
    resolved = path.resolve()
    drive = resolved.drive.rstrip(":").lower()
    if not drive:
        raise RuntimeError(f"WSL path conversion requires a drive path: {resolved}")
    return "/mnt/" + drive + resolved.as_posix()[2:]


def windows_from_wsl(path: str) -> Path:
    normalized = path.replace("\\", "/")
    if not normalized.startswith("/mnt/") or len(normalized) < 7:
        raise RuntimeError(f"expected a mounted Windows path from WSL, got {path!r}")
    drive = normalized[5]
    return Path(drive.upper() + ":" + normalized[6:])


def file_records(root: Path) -> list[dict[str, object]]:
    records: list[dict[str, object]] = []
    for path in sorted((item for item in root.rglob("*") if item.is_file()), key=lambda item: item.as_posix()):
        relative = path.relative_to(root).as_posix()
        records.append({"path": relative, "sha256": sha256(path), "size": path.stat().st_size})
    return records


def records_digest(records: list[dict[str, object]]) -> str:
    digest = hashlib.sha256()
    digest.update(canonical_json(records).encode("utf-8"))
    return digest.hexdigest().upper()


def source_tree_record(root: Path) -> dict[str, object]:
    records = file_records(root)
    return {"root": str(root), "files": records, "sha256": records_digest(records)}


def verify_source_tree(record: object, root: Path) -> None:
    if not isinstance(record, dict) or not isinstance(record.get("files"), list):
        raise RuntimeError("manifest has no source closure; rerun prepare")
    expected = record["files"]
    actual = file_records(root)
    if actual != expected or records_digest(actual) != record.get("sha256"):
        raise RuntimeError(f"candidate source overlay changed after preparation: {root}")


def break_link(path: Path) -> None:
    """Make an edited hardlinked source file private to the overlay."""
    private = path.with_name(path.name + ".native-donor-private")
    shutil.copyfile(path, private)
    os.replace(private, path)


def replace_exact(path: Path, old: str, new: str, patches: list[dict[str, str]]) -> None:
    break_link(path)
    original = path.read_text(encoding="utf-8")
    count = original.count(old)
    if count != 1:
        raise RuntimeError(f"guard patch expected one match in {path}: found {count}")
    before = sha256(path)
    path.write_text(original.replace(old, new), encoding="utf-8", newline="")
    patches.append({"path": str(path), "kind": "exact", "before_sha256": before, "after_sha256": sha256(path)})


def replace_span(path: Path, start_marker: str, end_marker: str, replacement: str, patches: list[dict[str, str]]) -> None:
    break_link(path)
    original = path.read_text(encoding="utf-8")
    start = original.find(start_marker)
    end = original.find(end_marker, start + len(start_marker))
    if start < 0 or end < 0 or original.find(start_marker, start + 1) >= 0:
        raise RuntimeError(f"guard patch span markers are not unique in {path}")
    before = sha256(path)
    path.write_text(original[:start] + replacement + original[end:], encoding="utf-8", newline="")
    patches.append({"path": str(path), "kind": "anchored-span", "before_sha256": before, "after_sha256": sha256(path)})


def verify_donor(donor: Path) -> dict[str, object]:
    if not donor.is_dir():
        raise RuntimeError(f"donor directory does not exist: {donor}")
    observed = git_output(donor, "rev-parse", "HEAD")
    if observed != DONOR_COMMIT:
        raise RuntimeError(f"donor pin mismatch: expected {DONOR_COMMIT}, got {observed}")
    status = git_output(donor, "status", "--porcelain")
    if status:
        raise RuntimeError("donor worktree is dirty; refusing to copy it:\n" + status)
    licenses: dict[str, dict[str, str]] = {}
    for name, relative in LICENSE_RELATIVE.items():
        path = donor / relative
        actual = sha256(path)
        expected = EXPECTED_LICENSE_HASHES[name]
        if actual != expected:
            raise RuntimeError(f"license hash mismatch for {relative}: expected {expected}, got {actual}")
        licenses[name] = {"path": relative, "sha256": actual}
    return {"commit": observed, "clean": True, "licenses": licenses}


def framework_identity(framework_root: Path | None) -> dict[str, object]:
    if framework_root is None:
        raise RuntimeError("framework checkout is required for a verified candidate")
    observed = git_output(framework_root, "rev-parse", "HEAD")
    if observed != FRAMEWORK_COMMIT:
        raise RuntimeError(f"framework pin mismatch: expected {FRAMEWORK_COMMIT}, got {observed}")
    try:
        status = subprocess.run(
            ["git", "-C", str(framework_root), "status", "--porcelain"],
            check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=5,
        ).stdout.strip()
    except subprocess.TimeoutExpired:
        raise RuntimeError("framework clean check timed out; refusing to claim a verified source")
    if status:
        raise RuntimeError("framework worktree has tracked changes; refusing to use it")
    license_path = framework_root / "LICENSE"
    license_hash = sha256(license_path)
    expected_license = EXPECTED_LICENSE_HASHES["framework_mit"]
    if license_hash != expected_license:
        raise RuntimeError(f"framework license hash mismatch: expected {expected_license}, got {license_hash}")
    return {
        "root": str(framework_root),
        "expected_commit": FRAMEWORK_COMMIT,
        "observed_commit": observed,
        "verified": True,
        "clean": True,
        "license_sha256": license_hash,
    }


def copy_overlay(donor: Path, framework_source: Path, overlay: Path) -> None:
    if overlay.exists():
        raise RuntimeError(f"overlay already exists; remove only this private research path before retrying: {overlay}")
    overlay.parent.mkdir(parents=True, exist_ok=True)

    def copy_tracked(repo: Path, destination: Path, skip_prefixes: tuple[str, ...]) -> None:
        tracked = subprocess.run(["git", "-C", str(repo), "ls-files", "-z"], check=True, stdout=subprocess.PIPE).stdout
        for encoded in tracked.split(b"\0"):
            if not encoded:
                continue
            relative = Path(os.fsdecode(encoded))
            relative_text = relative.as_posix()
            if any(relative_text == prefix or relative_text.startswith(prefix + "/") for prefix in skip_prefixes):
                continue
            source = repo / relative
            if source.is_symlink():
                continue
            target = destination / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            # Source is immutable input. Hardlink first for a fast overlay;
            # patch_overlay() breaks links for the few files it edits.
            os.link(source, target)

    # Copy both pinned repositories file-by-file. The donor's web profile is
    # an ignored symlink, while PSPRecomp is a nested repository; neither is
    # safe to follow with copytree on Windows.
    copy_tracked(donor, overlay, ("profile/generated", "PSPRecomp"))
    framework_target = overlay / "PSPRecomp"
    copy_tracked(framework_source, framework_target, ("profiles/vcs/generated", "profiles/web"))

    # Generated game C++ is private, immutable input. Hardlinking avoids a
    # second 90 MB copy while keeping the source checkout unmodified.
    source_generated = donor / "profile" / "generated"
    overlay_generated = overlay / "profile" / "generated"
    shutil.copytree(source_generated, overlay_generated, copy_function=os.link)

    # Replace the ignored web-profile symlink with a hardlinked private view
    # of the copied donor profile. This keeps CMake self-contained without
    # requiring Windows symlink privileges.
    web_profile = overlay / "PSPRecomp" / "profiles" / "web"
    hardlink_tree(overlay / "profile", web_profile)


def hardlink_tree(source: Path, target: Path) -> None:
    target.mkdir(parents=True, exist_ok=False)
    for entry in source.iterdir():
        destination = target / entry.name
        if entry.is_dir():
            hardlink_tree(entry, destination)
        elif entry.is_file():
            os.link(entry, destination)


def patch_overlay(overlay: Path) -> list[dict[str, str]]:
    patches: list[dict[str, str]] = []
    profile = overlay / "PSPRecomp" / "profiles" / "web"
    kernel = profile / "host" / "kernel.cpp"
    replace_exact(kernel, "#include <sstream>\n", "#include <sstream>\n#include <stdexcept>\n", patches)
    replace_exact(
        kernel,
        '''void Kernel::install_fallback(const psprecomp::PspImport &import) {
    const std::string key = import.library + ":" + hex(import.nid);
    if (registered_.contains(key)) return;
    registered_.insert(key);
    const std::string name = import.library + "::" +
        rt_.nids().resolve(import.library, import.nid).value_or(hex(import.nid));
    rt_.register_hle(import.library, import.nid, [this, name](psprecomp::Runtime &, Ctx &ctx) {
        if (fallback_logged_.insert(name).second) {
            std::cerr << "[hle] unimplemented " << name << "(" << hex(ctx.gpr[4]) << ", " << hex(ctx.gpr[5])
                      << ", " << hex(ctx.gpr[6]) << ", " << hex(ctx.gpr[7]) << ") -> 0\\n";
        }
        finish(ctx, 0u);
    });
}''',
        '''void Kernel::install_fallback(const psprecomp::PspImport &import) {
    const std::string key = import.library + ":" + hex(import.nid);
    if (registered_.contains(key)) return;
    registered_.insert(key);
    const std::string name = import.library + "::" +
        rt_.nids().resolve(import.library, import.nid).value_or(hex(import.nid));
    rt_.register_hle(import.library, import.nid, [name](psprecomp::Runtime &, Ctx &) {
        throw std::runtime_error("[native-donor] unsupported import " + name);
    });
}''',
        patches,
    )

    devices = profile / "host" / "devices.cpp"
    replace_exact(devices, "#include <cstring>\n", "#include <cstring>\n#include <stdexcept>\n", patches)
    replace_exact(
        devices,
        '''void Kernel::sceUtilityMsgDialogInitStart(Ctx &ctx) {
    const std::uint32_t params = ctx.gpr[4];
    std::cerr << "[utility] message dialog: \\\"" << read_string(params + 0x3Cu, 512) << "\\\"\\n";
    rt_.memory().store32(params + 0x1Cu, 0u);   // result
    rt_.memory().store32(params + 0x240u, 1u);  // buttonPressed = YES
    msg_dialog_ = UtilityDialog{1u, params};
    finish(ctx, 0u);
}''',
        '''void Kernel::sceUtilityMsgDialogInitStart(Ctx &) {
    throw std::runtime_error("[native-donor] forced-success utility dialog");
}''',
        patches,
    )

    mpeg = profile / "host" / "mpeg.cpp"
    replace_exact(mpeg, "#include <iostream>\n", "#include <iostream>\n#include <stdexcept>\n", patches)
    replace_span(
        mpeg,
        "    // Access units: consume whatever was fed and report that nothing decodes.\n",
        "    // sceMpegRingbufferPut calls the game's reader on a guest thread.\n",
        '''    // The donor's MPEG path drains packets and returns zero output. A candidate
    // must stop at the first AU/decode contract until a separately licensed AVC
    // implementation is installed; it must never consume input as a bypass.
    auto stop_mpeg = [](Ctx &) -> std::uint32_t {
        throw std::runtime_error("[native-donor] unsupported MPEG AU/decode path");
    };
    simple(0xFE246728u, "sceMpegGetAvcAu", stop_mpeg);
    simple(0xE1CE83A7u, "sceMpegGetAtracAu", stop_mpeg);
    simple(0x0E3C2E9Du, "sceMpegAvcDecode", stop_mpeg);
    simple(0x740FCCD1u, "sceMpegAvcDecodeStop", stop_mpeg);
    simple(0x4571CC64u, "sceMpegAvcDecodeFlush", stop_mpeg);
    simple(0xA11C7026u, "sceMpegAvcDecodeMode", stop_mpeg);
    simple(0x0F6C18D7u, "sceMpegAvcDecodeDetail", stop_mpeg);
    simple(0xF0EB1125u, "sceMpegAvcDecodeYCbCr", stop_mpeg);
    simple(0xF2930C9Cu, "sceMpegAvcDecodeStopYCbCr", stop_mpeg);
    simple(0x31BD0272u, "sceMpegAvcCsc", stop_mpeg);
    simple(0x800C44DFu, "sceMpegAtracDecode", stop_mpeg);

''',
        patches,
    )

    cmake = profile / "CMakeLists.txt"
    replace_exact(cmake, "host/pgd.cpp", "host/pgd_candidate_reject.cpp", patches)
    pgd = profile / "host" / "pgd_candidate_reject.cpp"
    pgd.write_text('''// Candidate guard: PGD key-vault decryption is deliberately excluded.\n#include "pgd.hpp"\n\n#include <stdexcept>\n\nnamespace pspweb::pgd {\n\nbool is_pgd(std::span<const std::uint8_t> file) noexcept {\n    return file.size() >= kHeaderSize && file[0] == 0u && file[1] == 'P' && file[2] == 'G' && file[3] == 'D';\n}\n\nbool decrypt(std::span<const std::uint8_t> file, const std::uint8_t *, std::vector<std::uint8_t> &) {\n    if (!is_pgd(file)) return false;\n    throw std::runtime_error("[native-donor] unsupported PGD/KIRK key-vault path");\n}\n\n} // namespace pspweb::pgd\n''', encoding="utf-8", newline="")
    patches.append({"path": str(pgd), "kind": "new-replacement", "before_sha256": "", "after_sha256": sha256(pgd)})
    return patches


def verify_binary_record(manifest: dict[str, object], binary: Path) -> None:
    expected = manifest.get("binary")
    if not isinstance(expected, dict):
        if binary.exists():
            raise RuntimeError("candidate binary exists without a manifest identity; refusing to reuse it")
        return
    if not binary.exists():
        raise RuntimeError(f"manifest binary is missing: {binary}")
    actual_sha = sha256(binary)
    actual_size = binary.stat().st_size
    if actual_sha != expected.get("sha256") or actual_size != expected.get("size"):
        raise RuntimeError(f"candidate binary changed after build: {binary}")


def verify_guest_elf(elf: Path) -> dict[str, object]:
    if not elf.exists():
        raise RuntimeError(f"guest EBOOT is missing: {elf}")
    actual = sha256(elf)
    if actual != EXPECTED_EBOOT_SHA256:
        raise RuntimeError(
            f"guest EBOOT hash mismatch: expected {EXPECTED_EBOOT_SHA256}, got {actual}"
        )
    return {"path": str(elf), "sha256": actual, "size": elf.stat().st_size}


def verify_manifest_identity(manifest: dict[str, object]) -> None:
    donor = manifest.get("donor")
    framework = manifest.get("framework")
    if not isinstance(donor, dict) or donor.get("commit") != DONOR_COMMIT or donor.get("clean") is not True:
        raise RuntimeError("manifest donor identity is missing or does not match the pinned clean checkout")
    if (
        not isinstance(framework, dict)
        or framework.get("expected_commit") != FRAMEWORK_COMMIT
        or framework.get("observed_commit") != FRAMEWORK_COMMIT
        or framework.get("verified") is not True
        or framework.get("clean") is not True
    ):
        raise RuntimeError("manifest framework identity is missing or was not fully verified")


def compiled_closure(overlay: Path, build: Path, research: Path) -> dict[str, object]:
    compile_commands_path = build / "compile_commands.json"
    if not compile_commands_path.exists():
        raise RuntimeError(f"build has no compile_commands.json: {compile_commands_path}")
    compile_commands = json.loads(compile_commands_path.read_text(encoding="utf-8"))
    compiled_sources: list[dict[str, object]] = []
    seen: set[str] = set()
    for entry in compile_commands:
        source = windows_from_wsl(entry["file"])
        try:
            relative = source.resolve().relative_to(overlay.resolve()).as_posix()
        except ValueError as exc:
            raise RuntimeError(f"compiled source escaped candidate overlay: {source}") from exc
        if relative in seen:
            continue
        seen.add(relative)
        compiled_sources.append({"path": relative, "sha256": sha256(source), "size": source.stat().st_size})
    compiled_sources.sort(key=lambda item: str(item["path"]))

    excluded = "PSPRecomp/profiles/web/host/pgd.cpp"
    replacement = "PSPRecomp/profiles/web/host/pgd_candidate_reject.cpp"
    source_paths = {str(item["path"]) for item in compiled_sources}
    if excluded in source_paths:
        raise RuntimeError("key-bearing host/pgd.cpp was compiled into the candidate")
    if replacement not in source_paths:
        raise RuntimeError("guarded PGD replacement was not compiled into the candidate")

    ninja_result = run(
        ["wsl.exe", "--cd", wsl_path(build), "--exec", "ninja", "-t", "deps"],
        check=True,
    )
    ninja_deps_text = ninja_result.stdout
    ninja_deps_path = research / "ninja-deps.txt"
    write_utf8(ninja_deps_path, ninja_deps_text)
    closure = {
        "compile_commands": {
            "path": str(compile_commands_path),
            "sha256": sha256(compile_commands_path),
            "entries": len(compile_commands),
        },
        "compiled_sources": compiled_sources,
        "compiled_sources_sha256": records_digest(compiled_sources),
        "ninja_deps": {
            "path": str(ninja_deps_path),
            "sha256": sha256(ninja_deps_path),
            "size": ninja_deps_path.stat().st_size,
            "database_sha256": sha256(build / ".ninja_deps"),
        },
        "key_unit_exclusion": {
            "excluded": excluded,
            "excluded_present": False,
            "replacement": replacement,
            "replacement_present": True,
        },
    }
    return closure


def cmake_build(overlay: Path, build: Path, jobs: int) -> dict[str, str]:
    build.parent.mkdir(parents=True, exist_ok=True)
    source = wsl_path(overlay / "PSPRecomp")
    out = wsl_path(build)
    configure = ["wsl.exe", "--cd", source, "--exec", "cmake", "-S", source, "-B", out, "-G", "Ninja",
                 "-DCMAKE_BUILD_TYPE=Release", "-DPSPRECOMP_PROFILE=web", "-DPSPWEB_GAME=gow-canonical",
                 "-DPSPWEB_GUEST_PATH=ms0:/PSP/GAME/PSPWEB/EBOOT.PBP", "-DPSPRECOMP_BUILD_TESTS=OFF",
                 "-DPSPRECOMP_BUILD_PROFILE_TESTS=OFF", "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"]
    conf = run(configure)
    build_cmd = ["wsl.exe", "--cd", source, "--exec", "cmake", "--build", out, "--target", "pspweb", "-j", str(jobs)]
    built = run(build_cmd)
    return {"configure_stdout": conf.stdout[-4000:], "build_stdout": built.stdout[-4000:]}


def tool_versions() -> dict[str, str]:
    versions: dict[str, str] = {}
    for name in ("cmake", "c++"):
        result = run(["wsl.exe", "--exec", name, "--version"], check=False)
        versions[name] = (result.stdout or result.stderr).splitlines()[0] if (result.stdout or result.stderr) else "unavailable"
    return versions


def prepare(args: argparse.Namespace) -> tuple[Path, dict[str, object]]:
    donor = args.donor.resolve()
    research = args.research.resolve()
    identity = verify_donor(donor)
    framework_source = args.framework_root.resolve() if args.framework_root else donor / "PSPRecomp"
    framework = framework_identity(framework_source)
    overlay = research / "overlay"
    build = research / "build"
    report = research / "candidate-manifest.json"
    copy_overlay(donor, framework_source, overlay)
    patches = patch_overlay(overlay)
    source_closure = source_tree_record(overlay)
    manifest: dict[str, object] = {
        "schema": "native-donor-candidate.v1",
        "created_utc": datetime.now(timezone.utc).isoformat(),
        "status": "prepared_unbuilt",
        "candidate_frontier": [
            "generated GoW title-menu corpus through donor MIT Runtime/GuestMemory, GE, I/O, audio, and registered HLE services",
            "validation scope is the 1200-frame title-menu run with --press 1:8:2; no NewGame, combat, or playability claim",
            "no WAV/PCM output was requested; audio functional correctness remains unproven",
            "no movie, AVC, or PGD path was reached; each guarded path stops before bypass, drain, or zero output",
            "unknown imports stop with an explicit unsupported exception",
            "forced-success utility dialogs stop",
            "MPEG AU/decode calls stop before packet drain or zero output",
            "PGD/KIRK key-vault paths stop",
        ],
        "not_connected": ["PSPRecomp NativeServices bridge", "root MachineMemory", "root scheduler", "root display service"],
        "donor": identity,
        "framework": framework,
        "overlay": str(overlay),
        "source_closure": source_closure,
        "build": str(build),
        "patches": patches,
        "licenses": identity["licenses"],
        "no_downloads": True,
        "game_data_in_repository": False,
        "movie_failure_bypass_enabled": False,
        "audio_sink": "candidate default: no --wav output; unattended run is muted",
    }
    research.mkdir(parents=True, exist_ok=True)
    write_utf8(report, json.dumps(manifest, indent=2) + "\n")
    print(f"prepared overlay: {overlay}")
    print(f"manifest: {report}")
    if not framework.get("verified", False):
        raise RuntimeError("framework identity was not verified")
    return overlay, manifest


def build(args: argparse.Namespace) -> int:
    research = args.research.resolve()
    manifest_path = research / "candidate-manifest.json"
    if (research / "overlay").is_dir() and manifest_path.exists():
        overlay = research / "overlay"
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        if manifest.get("schema") != "native-donor-candidate.v1":
            raise RuntimeError(f"unexpected candidate manifest schema: {manifest_path}")
        verify_manifest_identity(manifest)
        verify_source_tree(manifest.get("source_closure"), overlay)
        existing_binary = research / "build" / "profiles" / "web" / "pspweb_gow-canonical"
        verify_binary_record(manifest, existing_binary)
        print(f"reusing prepared overlay: {overlay}")
    else:
        overlay, manifest = prepare(args)
    result = cmake_build(overlay, research / "build", args.jobs)
    manifest["status"] = "built"
    manifest["tool_versions"] = tool_versions()
    manifest["build_log_tail"] = result
    binary = research / "build" / "profiles" / "web" / "pspweb_gow-canonical"
    if not binary.exists():
        raise RuntimeError(f"candidate build did not produce {binary}")
    verify_source_tree(manifest.get("source_closure"), overlay)
    manifest["binary"] = {"path": str(binary), "sha256": sha256(binary), "size": binary.stat().st_size}
    manifest["compiled_closure"] = compiled_closure(overlay, research / "build", research)
    write_utf8(manifest_path, json.dumps(manifest, indent=2) + "\n")
    print(f"candidate binary: {binary}")
    return 0


def run_candidate(args: argparse.Namespace) -> int:
    research = args.research.resolve()
    manifest_path = research / "candidate-manifest.json"
    if not manifest_path.exists():
        raise RuntimeError("candidate is not prepared; run prepare or build first")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    verify_manifest_identity(manifest)
    overlay = research / "overlay"
    verify_source_tree(manifest.get("source_closure"), overlay)
    binary = research / "build" / "profiles" / "web" / "pspweb_gow-canonical"
    verify_binary_record(manifest, binary)
    if not isinstance(manifest.get("compiled_closure"), dict):
        raise RuntimeError("manifest has no compiled source closure; rerun build")
    guest_elf = verify_guest_elf(args.elf)
    if os.environ.get("PSPWEB_SKIP_MOVIES"):
        raise RuntimeError("PSPWEB_SKIP_MOVIES is forbidden for the candidate runner")
    output = research / "runs" / args.label
    if output.exists():
        raise RuntimeError(f"run label already exists; choose a fresh label: {output}")
    output.mkdir(parents=True, exist_ok=False)
    log = output / "run.log"
    ppm = output / "frame.ppm"
    env = os.environ.copy()
    env.pop("PSPWEB_SKIP_MOVIES", None)
    env.pop("PSPWEB_SAVE_CHOICE", None)
    presses = args.press if args.press else ["1:8:2"]
    cmd = ["wsl.exe", "--cd", wsl_path(research), "--exec", "/usr/bin/env",
           "-u", "PSPWEB_SKIP_MOVIES", "-u", "PSPWEB_SAVE_CHOICE",
           "PSPWEB_TRACE_HLE=1", "PSPWEB_TRACE_IO=1", "PSPWEB_TRACE_MPEG=1",
           str(wsl_path(binary)),
           wsl_path(args.elf), "--disc", wsl_path(args.disc), "--ms", wsl_path(args.ms),
           "--frames", str(args.frames), "--dump", wsl_path(ppm), "--gl", "1", "--threads", "0"]
    for press in presses:
        cmd.extend(["--press", press])
    completed = subprocess.run(cmd, env=env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    write_utf8(log, completed.stdout)
    text = completed.stdout
    unsupported = sorted(set(line.strip() for line in text.splitlines() if "[native-donor]" in line))
    first_guard = next((line.strip() for line in text.splitlines() if "[native-donor]" in line), None)
    ran_match = re.search(r"\[pspweb\] ran (\d+) frames", text)
    reported_frames = int(ran_match.group(1)) if ran_match else None
    forbidden = [line.strip() for line in text.splitlines() if "unimplemented" in line.lower() or "PSPWEB_SKIP_MOVIES" in line]
    if forbidden:
        raise RuntimeError("candidate guard audit failed:\n" + "\n".join(forbidden[:20]))
    status = "completed" if not unsupported and completed.returncode == 0 else "stopped_unsupported"
    run_record = {
        "label": args.label,
        "command": cmd,
        "presses": presses,
        "guest_elf": guest_elf,
        "exit_code": completed.returncode,
        "status": status,
        "invoked_unsupported": unsupported,
        "first_guard": first_guard,
        "reported_frames": reported_frames,
        "guard_frame": None,
        "guard_frame_note": "The donor reports total frames at termination, not a timestamp for the first guard.",
        "log": {"path": str(log), "sha256": sha256(log), "size": log.stat().st_size},
        "frame": {"path": str(ppm), "sha256": sha256(ppm), "size": ppm.stat().st_size} if ppm.exists() else None,
        "movie_failure_bypass_enabled": False,
        "audio_sink": "muted/default (no --wav)",
    }
    manifest.setdefault("runs", []).append(run_record)
    manifest["status"] = "ran_" + status
    write_utf8(manifest_path, json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(run_record, indent=2))
    return 0 if status == "completed" else 4


def parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--donor", type=Path, default=DEFAULT_DONOR)
    p.add_argument("--research", type=Path, default=DEFAULT_RESEARCH)
    p.add_argument("--framework-root", type=Path, default=None)
    sub = p.add_subparsers(dest="command", required=True)
    sub.add_parser("prepare")
    b = sub.add_parser("build")
    b.add_argument("--jobs", type=int, default=8)
    r = sub.add_parser("run")
    r.add_argument("--elf", type=Path, required=True)
    r.add_argument("--disc", type=Path, required=True)
    r.add_argument("--ms", type=Path, required=True)
    r.add_argument("--frames", type=int, default=1200)
    r.add_argument("--press", action="append", default=None,
                   help="repeatable frame:buttons_hex:length event; defaults to 1:8:2")
    r.add_argument("--label", default="title-menu")
    return p


def main() -> int:
    args = parser().parse_args()
    if args.command == "prepare":
        prepare(args)
        return 0
    if args.command == "build":
        return build(args)
    if args.command == "run":
        return run_candidate(args)
    raise AssertionError(args.command)


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except subprocess.CalledProcessError as exc:
        print(exc.stdout or exc.stderr or str(exc), file=sys.stderr)
        raise SystemExit(exc.returncode or 1)
    except Exception as exc:
        print(f"native-donor candidate error: {exc}", file=sys.stderr)
        raise SystemExit(1)
