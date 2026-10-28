#!/usr/bin/env python3
"""Run a bounded, headless route against the pinned GoW donor.

The runner accepts an explicit JSON route definition, emits the donor's input
script, launches a fresh process with isolated G: state, and writes a receipt.
It never enables warp, god mode, fast-forward, or scripted skip entries.
"""
from __future__ import annotations

import argparse
import csv
from datetime import datetime, timezone
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import uuid
from typing import Any

from runner_control import process_cpu_usage, renderer_thread_budget, request_stop, wait_owned_process

PIN = "ef886b037bf936921835f563e03008dea87dfa3e"
EXPECTED_EXE_SHA256 = "76d39e5f95c17e4b9f7fa4fdfea4a9f5b5b03d6dd629d333bffa75970dc31679"
EXPECTED_DISC_SHA256 = "60792a8752fa595ec5ab4726be062d1e8ad0456c9914d2b8b249ef726af3026f"
PRIVATE_ROOT = Path(r"G:\Temp\Codex\psprecomp\gow-exact-candidate-20261022")
SUPPORTED_BUTTONS = {
    "select", "start", "up", "right", "down", "left", "l", "r",
    "triangle", "circle", "cross", "square",
    "aup", "adown", "aleft", "aright",
}
FORBIDDEN_ENV_KEYS = {
    "pspweb_skip_movies", "rt_skip_movies", "rt_fast_forward",
    "psp_skip_movies", "gow_skip_movies",
    "psprecomp_qa_realtime_after_us",
}
FORBIDDEN_CONFIG_KEYS = {
    "fast_forward", "skip", "skip_movie", "movie_skip",
    "warp", "god", "god_mode", "load_level", "content_bypass",
}


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def validate_renderer_selection(renderer: str, build_receipt: dict | None) -> None:
    if (build_receipt or {}).get('ge_job_capture') and renderer != 'soft':
        raise ValueError('Job capture requires authoritative software memory; no GPU capture admission')
    if renderer == 'soft':
        return
    candidate = (build_receipt or {}).get('renderer_candidate', {})
    if (renderer not in {'gpu', 'both'} or candidate.get('kind') != 'gow-vulkan-through-contract-candidate' or
            candidate.get('driver') != 'vulkan' or build_receipt.get('packet_test_entries_linked') is not False):
        raise ValueError('GPU route requires the explicit whole-game Vulkan candidate without packet test entries')


def comparison_frames(renderer: str, value: str | None, frame_budget: int) -> list[int]:
    if renderer != 'both':
        if value is not None:
            raise ValueError('Whole-frame comparison requires both raster backends; GPU-only VRAM is not a software reference')
        return []
    if value is None or not re.fullmatch(r'[0-9]+(?:,[0-9]+){0,3}', value):
        raise ValueError('Diagnostic both renderer requires one to four explicit comparison frames')
    frames = [int(x) for x in value.split(',')]
    if len(set(frames)) != len(frames) or any(x >= frame_budget for x in frames):
        raise ValueError('Comparison frames must be distinct and below the callback budget')
    return frames


def renderer_arguments(renderer: str, build_receipt: dict | None) -> list[str]:
    """Both runners must launch the admitted backend, rather than the OS default."""
    validate_renderer_selection(renderer, build_receipt)
    result = ['--renderer', renderer]
    if renderer in {'gpu', 'both'}:
        result += ['--gpu-driver', 'vulkan']
    return result


def positive_int(value: Any, label: str, *, allow_zero: bool = False) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        raise ValueError(f"{label} must be an integer")
    if value < (0 if allow_zero else 1):
        raise ValueError(f"{label} must be {'non-negative' if allow_zero else 'positive'}")
    return value


def recorded_input(receipt_path: Path, *, executable_sha256: str, image_sha256: str,
                   disc_sha256: str, frame_budget: int) -> tuple[bytes, dict]:
    """Replay a closed input witness, including across candidate game builds."""
    source = json.loads(receipt_path.read_bytes())
    if (source.get('schema') != 'psprecomp.gow.live-controller-route.v1'
            or not source.get('status') or source.get('status') in {'starting', 'running'}
            or source.get('no_cheats_content_bypass_or_movie_skip') is not True
            or not re.fullmatch(r'[0-9a-f]{64}', source.get('executable_sha256', ''))
            or source.get('image_sha256') != image_sha256
            or source.get('disc_sha256') != disc_sha256):
        raise ValueError('Recording requires a terminal matching owned-game route')
    positive_int(frame_budget, 'replay frame bound')
    path = receipt_path.parent / 'input-recorded.txt'
    if path.stat().st_size > 8 * 1024 * 1024:
        raise ValueError('Recording exceeds the bounded input size')
    data = path.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if digest != source.get('artifacts', {}).get('input-recorded.txt'):
        raise ValueError('Recorded input changed after the source route')
    text = data.decode('utf-8')
    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith('#') or line == 'fps=60' or re.fullmatch(r'(rtc|end)=\d+', line):
            continue
        entry = re.fullmatch(r'\d+(?:@\d+)?:([^:]+):\d+(?:@\d+)?', line)
        if entry:
            for token in entry[1].split('+'):
                axis = re.fullmatch(r'l[xy]=(\d{1,3})', token)
                if token not in SUPPORTED_BUTTONS and not (axis and int(axis[1]) <= 255):
                    raise ValueError('Recording contains an unknown control')
        else:
            raise ValueError('Recording contains an unrecorded directive or time skip')
    ends = re.findall(r'^end=(\d+)\s*$', text, re.MULTILINE)
    clocks = re.findall(r'^rtc=(\d+)\s*$', text, re.MULTILINE)
    if len(ends) != 1 or len(clocks) != 1:
        raise ValueError('Recording lacks its unique closed end/observed RTC')
    count = positive_int(int(ends[0]), 'recorded frame count')
    if count > 60000 or count > positive_int(source.get('max_frames'), 'source frame bound'):
        raise ValueError('Recording exceeds its bounded source run')
    if source.get('reported_frame_count') not in {None, count}:
        raise ValueError('Recording end disagrees with the source report')
    return data, {'receipt': str(receipt_path.resolve()),
        'receipt_sha256': sha256_file(receipt_path), 'input': str(path.resolve()),
        'input_sha256': digest, 'recorded_frame_count': count,
        'replay_frame_bound': frame_budget, 'whole_recording_within_bound': frame_budget >= count,
        'source_run_status': source['status'], 'source_executable_sha256': source['executable_sha256'],
        'target_executable_sha256': executable_sha256,
        'same_executable': source['executable_sha256'] == executable_sha256,
        'observed_rtc': int(clocks[0]),
        'scope': 'exact original input bytes including within-frame timestamps; fresh empty ms0'}


def validate_route(route: Any, expected_exe_sha256: str = EXPECTED_EXE_SHA256) -> tuple[list[dict[str, Any]], list[int]]:
    if not isinstance(route, dict):
        raise ValueError("route config must be a JSON object")
    if route.get("schema") != "psprecomp.gow-native-route.v1":
        raise ValueError("route schema must be psprecomp.gow-native-route.v1")
    if route.get("donor_revision") != PIN:
        raise ValueError("route config must pin the reviewed GoW donor revision")
    if route.get("disc_id") != "UCUS98653" or route.get("disc_revision") != "1.00":
        raise ValueError("route config must identify owned disc UCUS98653 revision 1.00")
    if route.get("expected_executable_sha256") != expected_exe_sha256:
        raise ValueError("route config must pin the exact native executable SHA-256")
    if route.get("expected_disc_sha256") != EXPECTED_DISC_SHA256:
        raise ValueError("route config must pin the owned ISO SHA-256")

    fps = positive_int(route.get("fps_hz"), "fps_hz")
    fps_ceiling = positive_int(route.get("original_fps_ceiling_hz"), "original_fps_ceiling_hz")
    if fps > 60 or fps_ceiling > 60 or fps > fps_ceiling:
        raise ValueError("configured refresh and original FPS ceiling must be <= 60 Hz")
    fps_source = route.get("fps_source")
    if not isinstance(fps_source, str) or not fps_source.strip():
        raise ValueError("fps_source must name the source for the <=60 Hz cap")
    if route.get("movie_skip") is not False or route.get("fast_forward") is not False:
        raise ValueError("movie_skip and fast_forward must be explicitly false")
    if route.get("cheats") is not False or route.get("content_bypass") is not False:
        raise ValueError("cheats and content_bypass must be explicitly false")

    for key in FORBIDDEN_CONFIG_KEYS:
        if route.get(key):
            raise ValueError(f"forbidden route setting enabled: {key}")

    route_id = route.get("route_id")
    if not isinstance(route_id, str) or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,63}", route_id):
        raise ValueError("route_id must use letters, digits, underscore, and hyphen")
    positive_int(route.get("max_frames"), "max_frames")
    positive_int(route.get("wall_ms"), "wall_ms")
    positive_int(route.get("cpu_ms"), "cpu_ms")
    safe_after = positive_int(route.get("input_safe_after_frame", 0), "input_safe_after_frame", allow_zero=True)
    actions = route.get("actions")
    if not isinstance(actions, list):
        raise ValueError("actions must be a list")
    normalized: list[dict[str, Any]] = []
    for index, action in enumerate(actions):
        if not isinstance(action, dict):
            raise ValueError(f"actions[{index}] must be an object")
        start = positive_int(action.get("start_frame"), f"actions[{index}].start_frame", allow_zero=True)
        duration = positive_int(action.get("duration_frames"), f"actions[{index}].duration_frames")
        if start < safe_after:
            raise ValueError(f"actions[{index}] begins before input_safe_after_frame")
        if start + duration > route["max_frames"]:
            raise ValueError(f"actions[{index}] ends after max_frames")
        buttons = action.get("buttons", [])
        if not isinstance(buttons, list) or any(not isinstance(button, str) for button in buttons):
            raise ValueError(f"actions[{index}].buttons must be a list of button names")
        normalized_buttons = sorted(set(buttons))
        unknown = set(normalized_buttons) - SUPPORTED_BUTTONS
        if unknown:
            raise ValueError(f"unsupported button names in actions[{index}]: {sorted(unknown)}")
        lx = action.get("lx")
        ly = action.get("ly")
        for axis, value in (("lx", lx), ("ly", ly)):
            if value is not None and (isinstance(value, bool) or not isinstance(value, int) or not 0 <= value <= 255):
                raise ValueError(f"actions[{index}].{axis} must be an integer from 0 to 255")
        if not normalized_buttons and lx is None and ly is None:
            raise ValueError(f"actions[{index}] must specify at least one button or analog axis")
        note = action.get("purpose", "")
        if not isinstance(note, str):
            raise ValueError(f"actions[{index}].purpose must be text")
        normalized.append({
            "start_frame": start,
            "duration_frames": duration,
            "buttons": normalized_buttons,
            "lx": lx,
            "ly": ly,
            "purpose": note,
        })
    normalized.sort(key=lambda item: (item["start_frame"], item["duration_frames"]))

    captures = route.get("capture_frames")
    if not isinstance(captures, list) or not captures:
        raise ValueError("capture_frames must be a non-empty list")
    capture_frames = sorted(set(positive_int(frame, "capture frame", allow_zero=True) for frame in captures))
    if any(frame >= route["max_frames"] for frame in capture_frames):
        raise ValueError("capture_frames must be below max_frames")
    return normalized, capture_frames


def make_input_script(fps: int, actions: list[dict[str, Any]]) -> str:
    lines = [
        "# Generated by tools/gow_native/run_route.py",
        "# Frame inputs only; no skip, warp, or success-state directives.",
        f"fps={fps}",
    ]
    for action in actions:
        controls = list(action["buttons"])
        if action["lx"] is not None:
            controls.append(f"lx={action['lx']}")
        if action["ly"] is not None:
            controls.append(f"ly={action['ly']}")
        if not controls:
            continue
        button_text = "+".join(controls)
        lines.append(f'{action["start_frame"]}:{button_text}:{action["duration_frames"]}')
    return "\n".join(lines) + "\n"


def resolve_g_path(value: str, label: str) -> Path:
    path = Path(value).expanduser().resolve()
    if path.drive.upper() != "G:":
        raise ValueError(f"{label} must resolve to G: storage, got {path}")
    return path


def under_private_root(path: Path) -> bool:
    try:
        path.relative_to(PRIVATE_ROOT.resolve())
        return True
    except ValueError:
        return False


def write_json(path: Path, data: Any) -> None:
    path.write_text(json.dumps(data, indent=2, sort_keys=True) + "\n", encoding="utf-8", newline="\n")


def classify_run(
    *,
    timed_out: bool,
    return_code: int,
    reported_frame_count: int | None,
    frame_budget: int,
    stdout_text: str,
    stop_reason: str | None = None,
) -> tuple[str, bool]:
    reasons = re.findall(r"\[sched\]\s+stopped:\s*(.*?)\s*\(at\s", stdout_text, re.IGNORECASE)
    scheduler_error_observed = any(reason.strip() != 'frame limit reached' for reason in reasons)
    if re.search(r"\[sched\]\s+stopped:", stdout_text, re.IGNORECASE) and not reasons:
        scheduler_error_observed = True
    if stop_reason in ("requested", "operator_interrupt"):
        status = "stopped_by_request"
    elif timed_out:
        status = "runner_timeout"
    elif return_code != 0:
        status = "runtime_error"
    elif scheduler_error_observed:
        status = "scheduler_stopped"
    elif reported_frame_count == frame_budget:
        status = "completed"
    elif reported_frame_count is not None:
        status = "early_exit_before_frame_budget"
    else:
        status = "exit_zero_frame_count_unreported"
    return status, scheduler_error_observed


def summarize_perf(path: Path) -> dict[str, Any]:
    """Describe measured callback intervals; never infer fresh content cadence."""
    with path.open(encoding="utf-8", newline="") as stream:
        rows = list(csv.DictReader(stream))
    if not rows:
        raise ValueError("Performance CSV has no observations")
    columns = {key: [float(row[key]) for row in rows] for key in
               ("virtual_ms", "host_frame_ms", "ge_ms", "present_ms", "io_ms", "gpu_ms")}
    if any(not math.isfinite(value) or value < 0 for values in columns.values() for value in values):
        raise ValueError("Performance CSV has an invalid timing observation")
    intervals = sorted(columns["host_frame_ms"])
    return {
        "display_callback_count": len(rows),
        "virtual_clock_end_ms": columns["virtual_ms"][-1],
        "virtual_clock_span_seconds": (columns["virtual_ms"][-1] - columns["virtual_ms"][0]) / 1000,
        "host_callback_interval_ms": {f"p{percent}": intervals[math.ceil(percent / 100 * len(intervals)) - 1]
                                      for percent in (50, 95, 99)},
        "ge_wall_ms_sum": sum(columns["ge_ms"]),
        "present_wall_ms_sum": sum(columns["present_ms"]),
        "io_wall_ms_sum": sum(columns["io_ms"]),
        "gpu_reported_ms_sum": sum(columns["gpu_ms"]),
        "measurement_scope": "display callbacks, not fresh pixel/simulation frames; GE wall time includes worker waits",
        "fresh_frame_performance_qualified": False,
    }


def collect_perf(path: Path) -> dict[str, Any]:
    """Finalize a receipt even when cancellation leaves a partial CSV record."""
    if not path.is_file():
        return {"status": "missing", "fresh_frame_performance_qualified": False}
    try:
        return {"status": "recorded", **summarize_perf(path)}
    except (OSError, ValueError, TypeError, KeyError, csv.Error) as error:
        return {"status": "invalid_or_incomplete", "error": str(error),
                "fresh_frame_performance_qualified": False}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stop-session", type=Path, help="request stop of this runner's active receipt; launches nothing")
    parser.add_argument("--exe", help="pinned native donor executable")
    parser.add_argument("--image", help="generated UCUS98653 image.bin")
    parser.add_argument("--disc", help="owned UCUS98653 ISO")
    parser.add_argument("--config", help="explicit JSON route definition stored on G:")
    parser.add_argument("--output", help="new route-* directory under the private G: root")
    parser.add_argument("--ge-threads", type=int, default=2, help="software GE thread budget, including caller (default 2)")
    parser.add_argument("--renderer", choices=['soft', 'gpu', 'both'], default='soft', help="GPU requires its explicit candidate build receipt; both is a bounded comparison diagnostic")
    parser.add_argument("--compare-at", help="one to four callback indices for the donor's existing dual-raster comparison; requires both")
    parser.add_argument("--build-receipt", type=Path, help="explicit selected game-profile build; otherwise use the frozen baseline")
    args = parser.parse_args()

    try:
        if args.stop_session:
            session = resolve_g_path(str(args.stop_session), "session receipt")
            if not under_private_root(session):
                raise ValueError("Session receipt must be under the private route root")
            print(json.dumps({"stop_request": str(request_stop(session))}))
            return 0
        for name in ("exe", "image", "disc", "config", "output"):
            if getattr(args, name) is None:
                raise ValueError(f"--{name} is required when launching a route")
        exe = resolve_g_path(args.exe, "executable")
        image = resolve_g_path(args.image, "image")
        disc = resolve_g_path(args.disc, "disc")
        config_path = resolve_g_path(args.config, "route config")
        output = resolve_g_path(args.output, "output")
        if not under_private_root(output) or not output.name.startswith("route-"):
            raise ValueError(f"output must be a new route-* directory under {PRIVATE_ROOT}")
        if not under_private_root(config_path):
            raise ValueError(f"route config must be under {PRIVATE_ROOT}")
        for path, label in ((exe, "executable"), (image, "image"), (disc, "disc"), (config_path, "route config")):
            if not path.is_file():
                raise ValueError(f"{label} does not exist as a file: {path}")

        route = json.loads(config_path.read_text(encoding="utf-8"))
        build_receipt = None
        expected_exe = EXPECTED_EXE_SHA256
        if args.build_receipt:
            build_receipt = json.loads(args.build_receipt.read_bytes())
            if (build_receipt.get('schema') != 'psprecomp.gow.profile-build.v1' or
                    build_receipt.get('pin') != PIN or Path(build_receipt['executable']).resolve() != exe or
                    build_receipt['owned_image_sha256'] != sha256_file(image)):
                raise ValueError('Selected build receipt does not identify this executable/image')
            expected_exe = build_receipt['executable_sha256']
        validate_renderer_selection(args.renderer, build_receipt)
        actions, captures = validate_route(route, expected_exe)
        compare_at = comparison_frames(args.renderer, args.compare_at, route['max_frames'])
        exe_hash = sha256_file(exe)
        disc_hash = sha256_file(disc)
        if exe_hash != expected_exe:
            raise ValueError(f"executable hash mismatch: {exe_hash}")
        if disc_hash != EXPECTED_DISC_SHA256:
            raise ValueError(f"owned ISO hash mismatch: {disc_hash}")

        output.mkdir(parents=True, exist_ok=False)
        for child in ("tmp", "appdata", "localappdata", "home", "ms0", "frames"):
            (output / child).mkdir()
        route_copy = output / "route.json"
        write_json(route_copy, route)
        input_path = output / "input.txt"
        input_path.write_text(make_input_script(route["fps_hz"], actions), encoding="utf-8", newline="\n")
        frames_dir = output / "frames"
        perf_csv = output / "perf.csv"
        stdout_path = output / "stdout.log"
        stderr_path = output / "stderr.log"

        command = [
            str(exe),
            "--image", str(image),
            "--boot",
            "--disc", str(disc),
            "--ms0", str(output / "ms0"),
            "--input", str(input_path),
            "--mute",
            "--fps", str(route["fps_hz"]),
            "--frames-dir", str(frames_dir),
            "--frames-at", ",".join(map(str, captures)),
            "--perf-csv", str(perf_csv),
            "--max-frames", str(route["max_frames"]),
            "--wall-ms", str(route["wall_ms"]),
            "--cpu-ms", str(route["cpu_ms"]),
        ]
        command += renderer_arguments(args.renderer, build_receipt)
        if compare_at:
            command += ['--gpu-compare-at', ','.join(map(str, compare_at))]
        environment = os.environ.copy()
        removed_env_keys = []
        for key in tuple(environment):
            if key.casefold() in FORBIDDEN_ENV_KEYS:
                removed_env_keys.append(key)
                environment.pop(key)
        environment.update({
            "TEMP": str(output / "tmp"),
            "TMP": str(output / "tmp"),
            "TMPDIR": str(output / "tmp"),
            "APPDATA": str(output / "appdata"),
            "LOCALAPPDATA": str(output / "localappdata"),
            "HOME": str(output / "home"),
            "USERPROFILE": str(output / "home"),
            "XDG_CACHE_HOME": str(output / "localappdata" / "cache"),
            "XDG_CONFIG_HOME": str(output / "appdata"),
            "XDG_DATA_HOME": str(output / "localappdata" / "data"),
            "SDL_AUDIODRIVER": "dummy",
            "PYTHONDONTWRITEBYTECODE": "1",
        })
        resource_budget = renderer_thread_budget(environment, args.ge_threads)

        started_utc = datetime.now(timezone.utc).isoformat()
        running_receipt = {
            "schema": "psprecomp.gow-native-route-receipt.v1",
            "status": "running",
            "session_token": uuid.uuid4().hex,
            "host_resource_budget": resource_budget,
            "route_id": route["route_id"],
            "game": "God of War: Chains of Olympus",
            "donor_revision": PIN,
            "disc_id": "UCUS98653",
            "disc_revision": "1.00",
            "executable": str(exe),
            "executable_sha256": exe_hash,
            "build_receipt_sha256": sha256_file(args.build_receipt) if args.build_receipt else None,
            "image": str(image),
            "image_sha256": sha256_file(image),
            "disc": str(disc),
            "disc_sha256": disc_hash,
            "route_config": str(route_copy),
            "route_config_sha256": sha256_file(route_copy),
            "input_script": str(input_path),
            "input_script_sha256": sha256_file(input_path),
            "fps_hz": route["fps_hz"],
            "original_fps_ceiling_hz": route["original_fps_ceiling_hz"],
            "fps_source": route["fps_source"],
            "display_callback_budget": route["max_frames"],
            "callback_budget_at_requested_rate_seconds": route["max_frames"] / route["fps_hz"],
            "callback_budget_is_guest_time": False,
            "wall_limit_ms": route["wall_ms"],
            "cpu_limit_ms": route["cpu_ms"],
            "capture_frames": captures,
            "action_count": len(actions),
            "actions": actions,
            "cheats": False,
            "content_bypass": False,
            "movie_skip_setting_enabled": route["movie_skip"],
            "fast_forward": route["fast_forward"],
            "renderer": args.renderer,
            "gpu_driver": "vulkan" if args.renderer in {'gpu', 'both'} else None,
            "comparison_frames": compare_at,
            "comparison_scope": ('shared decoded GE and guest memory; diagnostic, not independent LLE or performance evidence' if compare_at else None),
            "muted": True,
            "window": False,
            "trace_hle": False,
            "skip_environment_variables_removed": sorted(removed_env_keys),
            "isolated_paths": {name: str(output / name) for name in ("tmp", "appdata", "localappdata", "home", "ms0", "frames")},
            "command": command,
            "stdout": str(stdout_path),
            "stderr": str(stderr_path),
            "perf_csv": str(perf_csv),
            "runner_sha256": sha256_file(Path(__file__).resolve()),
            "started_utc": started_utc,
        }
        receipt_path = output / "receipt.json"
        write_json(receipt_path, running_receipt)

        timeout_seconds = route["wall_ms"] / 1000.0 + 90.0
        creationflags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
        started = time.monotonic()
        with stdout_path.open("wb") as stdout_file, stderr_path.open("wb") as stderr_file:
            process = subprocess.Popen(
                command,
                cwd=str(output),
                env=environment,
                stdin=subprocess.DEVNULL,
                stdout=stdout_file,
                stderr=stderr_file,
                creationflags=creationflags,
            )
            running_receipt["pid"] = process.pid
            write_json(receipt_path, running_receipt)
            outcome = wait_owned_process(process, timeout_seconds=timeout_seconds,
                stop_path=output / "stop-request.json", session_token=running_receipt["session_token"])
            return_code = outcome.return_code
            timed_out = outcome.stop_reason == "timeout"
            cpu_usage = process_cpu_usage(process)
        elapsed = time.monotonic() - started

        frame_files = sorted(frames_dir.glob("frame_*.png"))
        stdout_text = stdout_path.read_text(encoding="utf-8", errors="replace")
        frame_counts = re.findall(r"\[perf\]\s+(\d+)\s+frames", stdout_text)
        reported_frame_count = int(frame_counts[-1]) if frame_counts else None
        status, scheduler_error_observed = classify_run(
            timed_out=timed_out,
            return_code=return_code,
            reported_frame_count=reported_frame_count,
            frame_budget=route["max_frames"],
            stdout_text=stdout_text,
            stop_reason=outcome.stop_reason,
        )
        comparisons = [frames_dir / f'compare_{n:06d}.png' for n in compare_at]
        if status == 'completed' and any(not p.is_file() for p in comparisons):
            status = 'comparison_capture_missing'
        final = dict(running_receipt)
        final.update({
            "status": status,
            "stop_reason": outcome.stop_reason,
            "termination_escalated": outcome.termination_escalated,
            "return_code": return_code,
            "reported_frame_count": reported_frame_count,
            "scheduler_error_observed": scheduler_error_observed,
            "scheduler_stop_reasons": re.findall(r"\[sched\]\s+stopped:\s*(.*?)\s*\(at\s", stdout_text),
            "movie_skip_log_observed": bool(re.search(r"\[mpeg\].*movie skipped", stdout_text, re.IGNORECASE)),
            "elapsed_wall_seconds": round(elapsed, 3),
            "host_process_cpu": cpu_usage,
            "stdout_sha256": sha256_file(stdout_path),
            "stderr_sha256": sha256_file(stderr_path),
            "perf_csv_sha256": sha256_file(perf_csv) if perf_csv.is_file() else None,
            "stop_request_sha256": sha256_file(output / "stop-request.json") if (output / "stop-request.json").is_file() else None,
            "captured_frames": [
                {"path": str(frame), "sha256": sha256_file(frame)}
                for frame in frame_files
            ],
            "comparison_images": [{"path": str(p), "sha256": sha256_file(p)}
                                  for p in comparisons if p.is_file()],
            "completed_utc": datetime.now(timezone.utc).isoformat(),
        })
        final["measured_performance"] = collect_perf(perf_csv)
        write_json(receipt_path, final)
        print(json.dumps({key: final[key] for key in ('status', 'reported_frame_count', 'elapsed_wall_seconds',
                          'scheduler_error_observed')} | {'receipt': str(receipt_path)}))
        return 124 if timed_out else (0 if status == "completed" else 1)
    except (OSError, ValueError, json.JSONDecodeError) as error:
        parser.error(str(error))
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
