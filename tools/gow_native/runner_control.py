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
