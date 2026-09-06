"""Repository entry point for the host-only CP0 Status probe rejection tests."""

from pathlib import Path
import subprocess
import sys


def main() -> int:
    probe = next(
        (candidate / "tools" / "psp" / "cp0_status"
         for candidate in (Path.cwd(), *Path(__file__).resolve().parents)
         if (candidate / "tools" / "psp" / "cp0_status").is_dir()),
        None,
    )
    if probe is None:
        raise RuntimeError("CP0 Status probe package is unavailable")
    result = subprocess.run([sys.executable, "test_cp0_status_probe.py"], cwd=probe)
    return result.returncode


if __name__ == "__main__":
    raise SystemExit(main())
