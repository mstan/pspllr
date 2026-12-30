#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Replay one complete PSPLLR boot diagnostic in a new private directory."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import stat
import subprocess

SCHEMA = "pspllr.playtest-diagnostic.v1"
POLICY = "pspllr-playtest-diagnostics-v1"
RESULT = "pspllr.playtest-result.v1"
BACKENDS = {"cpu": "aot-with-residual", "atrac": "native", "movie": "native", "controller": "native"}
MAX_MANIFEST = 262144
MAX_SESSION = 65536
MAX_FILES = 4096
MAX_FILE = 64 * 1024 * 1024
MAX_TOTAL = 192 * 1024 * 1024
MAX_FRAMES = 216000
MAX_HOST_SECONDS = 3 * 3600 + 30
SESSION_KEYS = set("schema cpu_policy services image config memstick nand cpu_report entry_report graphics debugger_port wall_seconds guest_seconds press screenshots dump_audio boot_target atrac_backend movie_backend controller_backend registry_backend mod_config stick_camera diagnostic_mode diagnostic_record diagnostic_replay diagnostic_result diagnostic_candidate".split())


def fingerprint(path):
    with Path(path).open("rb") as stream:
        value = hashlib.file_digest(stream, "sha256").hexdigest()
    return {"sha256": value, "bytes": Path(path).stat().st_size}


def plain(path):
    value = path.lstat()
    if stat.S_ISLNK(value.st_mode) or getattr(value, "st_file_attributes", 0) & getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0):
        raise ValueError(f"Links/reparse points are unsupported: {path}")
    if not (stat.S_ISDIR(value.st_mode) or stat.S_ISREG(value.st_mode)):
        raise ValueError(f"Expected an ordinary file or directory: {path}")


def checked_path(value):
    if not isinstance(value, str) or "\\" in value or ":" in value or "\0" in value:
        raise ValueError("Invalid recording relative path")
    name = PurePosixPath(value)
    if name.is_absolute() or not name.parts or "/".join(name.parts) != value or any(x in (".", "..") or x.endswith((".", " ")) for x in name.parts):
        raise ValueError("Noncanonical recording relative path")
    if any(x.split(".")[0].upper() in {"CON", "PRN", "AUX", "NUL", *[f"COM{i}" for i in range(1, 10)], *[f"LPT{i}" for i in range(1, 10)]} for x in name.parts):
        raise ValueError("Reserved recording filename")
    return name


def uint(value):
    return type(value) is int and 0 <= value < 2**64


def valid_pin(value):
    return isinstance(value, dict) and isinstance(value.get("sha256"), str) and len(value["sha256"]) == 64 and all(c in "0123456789abcdef" for c in value["sha256"]) and uint(value.get("bytes"))


def recording(root):
    root = Path(root).absolute()
    plain(root)
    manifest_path = root / "manifest.json"
    plain(manifest_path)
    if manifest_path.stat().st_size > MAX_MANIFEST:
        raise ValueError("Diagnostic manifest exceeds 256 KiB")
    manifest = json.loads(manifest_path.read_bytes())
    if not isinstance(manifest, dict) or manifest.get("schema") != SCHEMA or manifest.get("policy") != POLICY:
        raise ValueError("Unsupported diagnostic schema/policy")
    if manifest.get("status") != "complete" or manifest.get("origin") not in ("boot", "state") or manifest.get("event_format") != "PPREPLAY-2":
        raise ValueError("Only complete boot-origin or admitted state-origin PPREPLAY-2 recordings are replayable")
    if not all(uint(manifest.get(k)) for k in ("rtc_origin", "frame_end", "guest_us_end")) or not 0 < manifest["frame_end"] <= MAX_FRAMES or manifest["rtc_origin"] > 2**31 - 1 or not manifest["guest_us_end"]:
        raise ValueError("Invalid or empty completed recording")
    if manifest.get("checkpoint") != {"kind": "sampled-ram-v1", "bytes_per_frame": 16384, "full_machine": False} or manifest["checkpoint"]["full_machine"] is not False:
        raise ValueError("Unsupported checkpoint policy")
    identity = manifest["identity"]
    if not isinstance(identity, dict) or identity.get("backends") != BACKENDS or identity.get("model") != "PSP1000" or identity.get("cpu_policy") != "aot-with-residual":
        raise ValueError("Unsupported backend/model/CPU identity")
    if not all(valid_pin(identity.get(k)) for k in ("executable", "image", "settings", "mods")) or not valid_pin({"sha256": identity.get("runtime"), "bytes": 0}):
        raise ValueError("Invalid recording identity")
    if not isinstance(manifest.get("files"), list) or len(manifest["files"]) > MAX_FILES:
        raise ValueError("Recording exceeds file-count limit")
    pins, total = {}, 0
    for item in manifest["files"]:
        name = str(checked_path(item["path"]))
        if name in pins or name.casefold() in {x.casefold() for x in pins} or not valid_pin(item):
            raise ValueError("Duplicate/invalid recording file pin")
        if name not in {"record-session.json", "events.pprec", "checkpoints.jsonl", "initial/settings.ini", "initial/mod-selection.json"} and not (manifest["origin"] == "state" and name == "baseline.ppst") and not name.startswith(("initial/memstick/", "initial/nand/")):
            raise ValueError("Unexpected recording file layout")
        total += item["bytes"]
        if item["bytes"] > MAX_FILE or total > MAX_TOTAL:
            raise ValueError("Recording exceeds file/total byte budget")
        pins[name] = {k: item[k] for k in ("sha256", "bytes")}
    required = {"record-session.json", "events.pprec", "checkpoints.jsonl", "initial/settings.ini", "initial/mod-selection.json"}
    if not required <= pins.keys() or pins["initial/settings.ini"] != identity["settings"] or pins["initial/mod-selection.json"] != identity["mods"]:
        raise ValueError("Missing required input/settings pin")
    if manifest["origin"] == "state":
        baseline = manifest.get("baseline")
        if not isinstance(baseline, dict) or baseline.get("path") != "baseline.ppst" or not valid_pin(baseline) or not 0 < baseline["bytes"] <= MAX_FILE:
            raise ValueError("Missing/invalid current-build state baseline pin")
        if pins.get("baseline.ppst") != {key: baseline[key] for key in ("sha256", "bytes")}:
            raise ValueError("State baseline pin differs from captured file pin")
        if not uint(baseline.get("guest_us")) or manifest["guest_us_end"] <= baseline["guest_us"] or not all(uint(baseline.get(key)) and baseline[key] <= 0xffffffff for key in ("buttons", "analog")):
            raise ValueError("Invalid restored guest clock/held-input metadata")
    elif "baseline" in manifest:
        raise ValueError("Boot recording cannot declare a state baseline")
    found = set()
    for directory, folders, files in os.walk(root, followlinks=False):
        for name in folders + files:
            path = Path(directory) / name
            plain(path)
            relative = path.relative_to(root).as_posix()
            if path.is_dir():
                if relative not in {"initial", "initial/memstick", "initial/nand"} and not relative.startswith(("initial/memstick/", "initial/nand/")):
                    raise ValueError("Unexpected recording directory")
            elif relative != "manifest.json":
                found.add(relative)
    if found != pins.keys():
        raise ValueError("Recording file inventory does not match manifest")
    # Inspect ALL sizes before hashing any captured file or copying a profile.
    for name, expected in pins.items():
        actual_size = (root / name).stat().st_size
        if actual_size != expected["bytes"] or actual_size > MAX_FILE:
            raise ValueError(f"Recording input changed (size): {name}")
    if (root / "record-session.json").stat().st_size > MAX_SESSION or pins["initial/settings.ini"]["bytes"] > MAX_SESSION or pins["initial/mod-selection.json"]["bytes"] > 32768:
        raise ValueError("Recorded session/settings exceed native 64 KiB limit")
    for name, expected in pins.items():
        if fingerprint(root / name) != expected:
            raise ValueError(f"Recording input changed: {name}")
    for name in ("initial/memstick", "initial/nand"):
        if not (root / name).is_dir():
            raise ValueError("Missing initial profile directory")
    return root, manifest, pins


def copy_plain(source, target):
    plain(source)
    if source.is_dir():
        target.mkdir()
        for child in sorted(source.iterdir()):
            copy_plain(child, target / child.name)
    else:
        target.parent.mkdir(parents=True, exist_ok=True)
        with target.open("xb") as output, source.open("rb") as incoming:
            shutil.copyfileobj(incoming, output)
        shutil.copymode(source, target)


def prepare(source, executable, image, output, candidate=False):
    source, manifest, pins = recording(source)
    if manifest["origin"] == "state" and candidate:
        raise ValueError("State-origin replay requires the exact current build; --candidate is boot-only")
    manifest_pin = fingerprint(source / "manifest.json")
    executable, image, output = (Path(x).absolute() for x in (executable, image, output))
    plain(executable)
    plain(image)
    actual_executable, actual_image = fingerprint(executable), fingerprint(image)
    if actual_image != manifest["identity"]["image"]:
        raise ValueError("ISO identity mismatch")
    if not candidate and actual_executable != manifest["identity"]["executable"]:
        raise ValueError("Executable identity mismatch; explicit --candidate is required for another boot-origin build")
    if output.resolve().is_relative_to(source.resolve()) or output.resolve().is_relative_to((executable.parent / "assets").resolve()):
        raise ValueError("Replay output must be outside the recording and source assets")
    for parent in output.parents:
        if parent.exists():
            plain(parent)
    session = json.loads((source / "record-session.json").read_bytes())
    if set(session) - SESSION_KEYS or session.get("boot_target", "image") != "image":
        raise ValueError("Unsupported session/state baseline")
    if session.get("schema") != "pspllr.session.v1" or session.get("cpu_policy") != "aot-with-residual" or session.get("services") != "native-adopted":
        raise ValueError("Session execution identity mismatch")
    for key in ("atrac_backend", "movie_backend", "controller_backend", "registry_backend"):
        if session.get(key, "native") != "native":
            raise ValueError("Session backend mismatch")
    output.mkdir(parents=True, exist_ok=False)
    capture = output / "recording"
    copy_plain(source, capture)
    copy_plain(executable, output / executable.name)
    for dependency in sorted(executable.parent.glob("*.dll")):
        copy_plain(dependency, output / dependency.name)
    if (executable.parent / "assets").exists():
        copy_plain(executable.parent / "assets", output / "assets")
    copy_plain(capture / "initial/settings.ini", output / "settings.ini")
    copy_plain(capture / "initial/mod-selection.json", output / "mod-selection.json")
    for name in ("memstick", "nand"):
        copy_plain(capture / "initial" / name, output / name)
    for key in ("press", "screenshots", "dump_audio", "debugger_port", "diagnostic_record", "diagnostic_replay", "diagnostic_result", "diagnostic_candidate"):
        session.pop(key, None)
    session.update(image=str(image), mod_config=str(output / "mod-selection.json"), config=str(output / "settings.ini"), memstick=str(output / "memstick"), nand=str(output / "nand"), cpu_report=str(output / "cpu-terminal.json"), entry_report=str(output / "entry-report.json"), debugger_port=0, wall_seconds=0, guest_seconds=0, diagnostic_mode="replay", diagnostic_replay=str(capture), diagnostic_result=str(output / "native-result.json"), diagnostic_candidate=bool(candidate))
    (output / "session.json").write_text(json.dumps(session, indent=2) + "\n", encoding="utf-8")
    # Reject added/replaced files too, rather than checking only the old rows.
    try:
        for directory in (source, capture):
            _, copied_manifest, copied_pins = recording(directory)
            if copied_manifest != manifest or copied_pins != pins:
                raise ValueError("Recording manifest changed")
        for name, expected in pins.items():
            if name.startswith("initial/") and fingerprint(output / name.removeprefix("initial/")) != expected:
                raise ValueError("Private starting profile changed")
    except (OSError, ValueError) as error:
        raise ValueError(f"Recording input changed during copy: {error}") from error
    if fingerprint(source / "manifest.json") != manifest_pin or fingerprint(capture / "manifest.json") != manifest_pin or fingerprint(output / executable.name) != actual_executable:
        raise ValueError("Identity changed during replay preparation")
    env = {k: v for k, v in os.environ.items() if not k.startswith(("PSPLLR_", "PSPRECOMP_", "RT_", "PSPWEB_"))}
    env.update(PSPLLR_UNATTENDED="1", SDL_AUDIODRIVER="dummy", SDL_AUDIO_DRIVER="dummy")
    for key, name in [("TEMP", "tmp"), ("TMP", "tmp"), ("APPDATA", "appdata"), ("LOCALAPPDATA", "localappdata"), ("XDG_CACHE_HOME", "cache"), ("XDG_CONFIG_HOME", "config")]:
        (output / name).mkdir(exist_ok=True)
        env[key] = str(output / name)
    return dict(source=source, output=output, manifest=manifest, manifest_pin=manifest_pin, executable=actual_executable, image=image, image_pin=actual_image, candidate=bool(candidate), command=[str(output / executable.name), "--session", str(output / "session.json")], env=env)


def run(prepared, runner=subprocess.run):
    out = prepared["output"]
    summary = {"status": "error", "origin": prepared["manifest"]["origin"], "candidate": prepared["candidate"], "executable": prepared["executable"], "recording_manifest": prepared["manifest_pin"], "scope": "Sampled checkpoint/event agreement only; not full machine equality or timing/quality acceptance."}
    try:
        if fingerprint(prepared["image"]) != prepared["image_pin"]:
            raise ValueError("ISO changed before replay")
        duration_us = prepared["manifest"]["guest_us_end"]
        if prepared["manifest"]["origin"] == "state":
            duration_us -= prepared["manifest"]["baseline"]["guest_us"]
        timeout = min(MAX_HOST_SECONDS, max(120, duration_us / 1_000_000 * 3 + 30))
        with (out / "replay.log").open("xb") as log:
            result = runner(prepared["command"], cwd=out, env=prepared["env"], stdout=log, stderr=subprocess.STDOUT, timeout=timeout)
        summary["process_exit_code"] = result.returncode
        native_path = out / "native-result.json"
        if not native_path.is_file():
            summary.update(status="incomplete", reason="Native replay result is absent")
        else:
            plain(native_path)
            native = json.loads(native_path.read_bytes())
            if not isinstance(native, dict) or native.get("schema") != RESULT or native.get("policy") != POLICY or native.get("status") not in {"verified", "diverged", "incomplete", "error"} or native.get("candidate") is not prepared["candidate"] or native.get("origin", "boot") != prepared["manifest"]["origin"] or native.get("actual_executable") != prepared["executable"] or not valid_pin({"sha256": native.get("actual_runtime"), "bytes": 0}) or not uint(native.get("frames")) or not uint(native.get("guest_us")) or not isinstance(native.get("reason"), str):
                raise ValueError("Invalid native replay disposition/identity")
            if not prepared["candidate"] and native["actual_runtime"] != prepared["manifest"]["identity"]["runtime"]:
                raise ValueError("Runtime source identity mismatch")
            if native["status"] == "verified" and (result.returncode != 0 or native.get("frames") != prepared["manifest"]["frame_end"] or native.get("guest_us") != prepared["manifest"]["guest_us_end"]):
                raise ValueError("Premature/failed process cannot verify the recording")
            summary.update(status=native["status"], reason=native.get("reason", ""), native_result=native)
        if fingerprint(prepared["image"]) != prepared["image_pin"]:
            raise ValueError("ISO changed during replay")
    except subprocess.TimeoutExpired:
        summary.update(status="incomplete", reason="Owned replay process exceeded the host safety timeout")
    except (OSError, ValueError, KeyError, TypeError) as error:
        summary.update(status="error", reason=str(error))
    (out / "replay-summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    return summary


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--image", required=True, type=Path, help="Matching external MMX ISO; never copied")
    parser.add_argument("--output", required=True, type=Path, help="New private replay directory")
    parser.add_argument("--candidate", action="store_true", help="Boot-only changed-build exploration; state-origin replay requires exact build")
    args = parser.parse_args(argv)
    try:
        result = run(prepare(args.recording, args.exe, args.image, args.output, args.candidate))
    except (OSError, ValueError, KeyError, TypeError) as error:
        result = {"status": "error", "reason": str(error)}
    print(json.dumps(result, sort_keys=True))
    return {"verified": 0, "diverged": 3, "incomplete": 4, "error": 2}[result["status"]]


if __name__ == "__main__":
    raise SystemExit(main())
