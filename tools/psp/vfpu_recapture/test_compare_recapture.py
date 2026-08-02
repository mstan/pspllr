#!/usr/bin/env python3
"""Host-only tests for the vfpu recapture comparison tool."""

import pathlib
import tempfile

import compare_recapture as tool


def assert_raises(exception_type, callable_, message):
    try:
        callable_()
    except exception_type:
        return
    raise AssertionError(message)


def make_shipped(directory: pathlib.Path) -> pathlib.Path:
    directory.mkdir(parents=True, exist_ok=True)
    for name in tool.VFPU_TESTS:
        (directory / f"{name}.expected").write_bytes(
            f"Started\n{name}: AAAA\nEnded\n".encode("ascii")
        )
    return directory


def test_identical_capture_reports_identical():
    with tempfile.TemporaryDirectory() as temporary:
        base = pathlib.Path(temporary)
        shipped = make_shipped(base / "shipped")
        capture = base / "capture"
        capture.mkdir()
        for name in tool.VFPU_TESTS:
            (capture / f"{name}.recaptured.txt").write_bytes(
                (shipped / f"{name}.expected").read_bytes()
            )
        result = tool.compare_all(shipped, capture)
        assert result["counts"] == {
            "identical": 8, "divergent": 0, "failed_to_run": 0,
        }
        for test in result["tests"]:
            assert test["verdict"] == "identical"


def test_divergent_capture_reports_first_difference():
    with tempfile.TemporaryDirectory() as temporary:
        base = pathlib.Path(temporary)
        shipped = make_shipped(base / "shipped")
        capture = base / "capture"
        capture.mkdir()
        for name in tool.VFPU_TESTS:
            (capture / f"{name}.recaptured.txt").write_bytes(
                (shipped / f"{name}.expected").read_bytes()
            )
        # Diverge exactly one test on the real-value line.
        (capture / "colors.recaptured.txt").write_bytes(
            b"Started\ncolors: BBBB\nEnded\n"
        )
        result = tool.compare_all(shipped, capture)
        assert result["counts"] == {
            "identical": 7, "divergent": 1, "failed_to_run": 0,
        }
        colors_result = next(
            test for test in result["tests"] if test["test"] == "colors"
        )
        assert colors_result["verdict"] == "divergent"
        assert colors_result["first_difference"]["line_number"] == 2
        assert colors_result["first_difference"]["shipped_line"] == (
            "colors: AAAA"
        )
        assert colors_result["first_difference"]["fresh_line"] == (
            "colors: BBBB"
        )


def test_missing_capture_reports_failed_to_run():
    with tempfile.TemporaryDirectory() as temporary:
        base = pathlib.Path(temporary)
        shipped = make_shipped(base / "shipped")
        capture = base / "capture"
        capture.mkdir()
        for name in tool.VFPU_TESTS:
            if name == "vector":
                continue
            (capture / f"{name}.recaptured.txt").write_bytes(
                (shipped / f"{name}.expected").read_bytes()
            )
        result = tool.compare_all(shipped, capture)
        assert result["counts"] == {
            "identical": 7, "divergent": 0, "failed_to_run": 1,
        }
        vector_result = next(
            test for test in result["tests"] if test["test"] == "vector"
        )
        assert vector_result["verdict"] == "failed_to_run"


def test_empty_capture_file_is_failed_to_run_not_divergent():
    with tempfile.TemporaryDirectory() as temporary:
        base = pathlib.Path(temporary)
        shipped = make_shipped(base / "shipped")
        capture = base / "capture"
        capture.mkdir()
        for name in tool.VFPU_TESTS:
            content = (
                b"" if name == "gum"
                else (shipped / f"{name}.expected").read_bytes()
            )
            (capture / f"{name}.recaptured.txt").write_bytes(content)
        result = tool.compare_all(shipped, capture)
        gum_result = next(
            test for test in result["tests"] if test["test"] == "gum"
        )
        assert gum_result["verdict"] == "failed_to_run"


def test_missing_shipped_corpus_is_a_hard_error():
    with tempfile.TemporaryDirectory() as temporary:
        base = pathlib.Path(temporary)
        shipped = base / "does-not-exist"
        capture = base / "capture"
        capture.mkdir()
        assert_raises(
            tool.RecaptureError,
            lambda: tool.compare_all(shipped, capture),
            "missing shipped corpus directory was silently accepted",
        )


def test_missing_capture_dir_is_a_hard_error():
    with tempfile.TemporaryDirectory() as temporary:
        base = pathlib.Path(temporary)
        shipped = make_shipped(base / "shipped")
        capture = base / "does-not-exist"
        assert_raises(
            tool.RecaptureError,
            lambda: tool.compare_all(shipped, capture),
            "missing capture directory was silently accepted",
        )


def test_real_shipped_corpus_is_discoverable_at_default_path():
    # This does not require a fresh capture; it only proves the default
    # shipped-corpus path resolution used by the CLI actually finds the
    # real refs/pspautotests vfpu .expected files when they are present in
    # this checkout, matching what compare_recapture.py's --shipped-dir
    # default claims.
    if not tool.DEFAULT_SHIPPED_DIR.is_dir():
        print(
            "skip: refs/pspautotests is absent from this checkout "
            f"({tool.DEFAULT_SHIPPED_DIR})"
        )
        return
    for name in tool.VFPU_TESTS:
        path = tool.DEFAULT_SHIPPED_DIR / f"{name}.expected"
        assert path.is_file(), f"missing shipped {path}"


def main():
    tests = [
        value for name, value in sorted(globals().items())
        if name.startswith("test_") and callable(value)
    ]
    for test in tests:
        test()
        print(f"ok: {test.__name__}")
    print("vfpu-recapture host tests passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
