# SPDX-License-Identifier: MIT
"""Bounded host resource policy and cancellation of a runner's own child."""
from __future__ import annotations

from dataclasses import dataclass
from datetime import datetime, timezone
import json
import math
import os
from pathlib import Path
import re
import subprocess
import time


STOP_SCHEMA = "psprecomp.runner-stop.v1"
SESSION_SCHEMAS = {
    "psprecomp.gow.live-controller-route.v1",
    "psprecomp.gow-native-route-receipt.v1",
}


def renderer_thread_budget(environment: dict[str, str], count: int) -> dict:
    if isinstance(count, bool) or not isinstance(count, int) or not 1 <= count <= 32:
        raise ValueError("Software renderer thread budget must be from 1 to 32")
    # Override inherited settings: the donor otherwise defaults to all logical CPUs.
    environment["RT_GE_THREADS"] = str(count)
    return {"software_renderer_threads": count,
            "host_logical_processors": os.cpu_count(),
            "scope": "software GE workers including the calling thread; not a process CPU cap",
            "game_performance_qualified": False}


def process_cpu_usage(child: subprocess.Popen) -> dict:
    """Account for an exited owned child, without opening a PID from a receipt.

    Windows retains final all-thread CPU times on Popen's owned process handle.
    CPython exposes that handle as _handle; reject unavailable implementations
    rather than falling back to a PID that could have been reused. Other hosts
    keep running normally and report the missing measurement explicitly.
    """
    result = {"status": "unavailable", "scope": "owned process, all threads; excludes child processes",
              "game_performance_qualified": False}
    if os.name != "nt":
        return result | {"reason": "final per-process accounting is not implemented on this host"}
    if child.returncode is None:
        return result | {"reason": "owned process has not been reaped"}
    handle = getattr(child, "_handle", None)
    if handle is None:
        return result | {"reason": "Popen does not expose its owned Windows process handle"}
    import ctypes
    from ctypes import wintypes

    try:
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        get_times = kernel.GetProcessTimes
        get_times.argtypes = [wintypes.HANDLE] + [ctypes.POINTER(wintypes.FILETIME)] * 4
        get_times.restype = wintypes.BOOL
        processors = kernel.GetActiveProcessorCount
        processors.argtypes = [wintypes.WORD]
        processors.restype = wintypes.DWORD
        creation, exit_time, kernel_time, user_time = (wintypes.FILETIME() for _ in range(4))
        if not get_times(int(handle), ctypes.byref(creation), ctypes.byref(exit_time),
                         ctypes.byref(kernel_time), ctypes.byref(user_time)):
            raise ctypes.WinError(ctypes.get_last_error())
        logical_processors = processors(0xFFFF)  # ALL_PROCESSOR_GROUPS, whole host.
        if logical_processors == 0:
            raise ctypes.WinError(ctypes.get_last_error())

        def ticks(value):
            return (value.dwHighDateTime << 32) | value.dwLowDateTime

        elapsed = ticks(exit_time) - ticks(creation)
        if elapsed <= 0:
            return result | {"reason": "process lifetime is not positive"}
        cpu = ticks(kernel_time) + ticks(user_time)
        return result | {"status": "complete", "method": "Windows.GetProcessTimes/GetActiveProcessorCount",
            "creation_filetime_100ns": ticks(creation), "exit_filetime_100ns": ticks(exit_time),
            "kernel_time_100ns": ticks(kernel_time), "user_time_100ns": ticks(user_time),
            "elapsed_process_seconds": elapsed / 10_000_000,
            "cpu_seconds": cpu / 10_000_000, "host_logical_processors": logical_processors,
            "average_cores_used": cpu / elapsed,
            "average_machine_cpu_percent": 100 * cpu / elapsed / logical_processors,
            "normalization": "total CPU time / OS process lifetime / all host logical processors; average, not peak"}
    except (OSError, AttributeError, TypeError, ValueError) as error:
        return result | {"reason": str(error)}


def _valid_token(token: str) -> bool:
    return isinstance(token, str) and re.fullmatch(r"[0-9a-f]{32}", token) is not None


def request_stop(session: Path) -> Path:
    """Publish cancellation; only the parent can terminate its owned Popen child."""
    receipt = json.loads(session.read_bytes())
    if not isinstance(receipt, dict):
        raise ValueError("Session receipt must be a JSON object")
    token = receipt.get("session_token")
    if (receipt.get("schema") not in SESSION_SCHEMAS or receipt.get("status") != "running"
            or not _valid_token(token)):
        raise ValueError("Session must be a running route created by the current runner")
    path = session.parent / "stop-request.json"
    temporary = path.with_suffix(".json.tmp")
    temporary.write_text(json.dumps({"schema": STOP_SCHEMA, "session_token": token,
        "requested_utc": datetime.now(timezone.utc).isoformat()}, indent=2) + "\n",
        encoding="utf-8", newline="\n")
    temporary.replace(path)
    return path


def _stop_requested(path: Path, token: str) -> bool:
    try:
        value = json.loads(path.read_bytes())
        return (isinstance(value, dict) and value.get("schema") == STOP_SCHEMA
                and value.get("session_token") == token)
    except (OSError, ValueError):
        return False


@dataclass(frozen=True)
class ProcessOutcome:
    return_code: int
    stop_reason: str | None
    termination_escalated: bool = False


def _terminate_owned(child: subprocess.Popen) -> tuple[int, bool]:
    if child.poll() is not None:
        return child.returncode, False
    child.terminate()
    try:
        return child.wait(timeout=10), False
    except subprocess.TimeoutExpired:
        child.kill()
        return child.wait(timeout=10), True


def wait_owned_process(child: subprocess.Popen, *, timeout_seconds: float,
                       stop_path: Path, session_token: str) -> ProcessOutcome:
    if not math.isfinite(timeout_seconds) or timeout_seconds <= 0 or not _valid_token(session_token):
        raise ValueError("A finite positive deadline and unique session token are required")
    deadline = time.monotonic() + timeout_seconds
    try:
        while child.poll() is None:
            if _stop_requested(stop_path, session_token):
                code, escalated = _terminate_owned(child)
                return ProcessOutcome(code, "requested", escalated)
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                code, escalated = _terminate_owned(child)
                return ProcessOutcome(code, "timeout", escalated)
            try:
                child.wait(timeout=min(0.2, remaining))
            except subprocess.TimeoutExpired:
                continue
        return ProcessOutcome(child.returncode, None)
    except KeyboardInterrupt:
        code, escalated = _terminate_owned(child)
        return ProcessOutcome(code, "operator_interrupt", escalated)
    finally:
        # Also reap our child if polling/reporting itself unexpectedly fails.
        if child.poll() is None:
            _terminate_owned(child)
