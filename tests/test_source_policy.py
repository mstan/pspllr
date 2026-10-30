#!/usr/bin/env python3
"""Black-box adversarial tests for the Git-authoritative policy command."""

from __future__ import annotations

from pathlib import Path
import importlib.util
import os
import subprocess
import sys
import tempfile


def command(arguments: list[str], cwd: Path | None = None, data: bytes | None = None) -> subprocess.CompletedProcess:
    return subprocess.run(
        arguments,
        cwd=cwd,
        input=data,
        check=False,
        capture_output=True,
    )


def run(audit: Path, mode: str, root: Path) -> subprocess.CompletedProcess:
    return command([sys.executable, str(audit), mode, "--root", str(root)])


def require(condition: bool, message: str, result: subprocess.CompletedProcess | None = None) -> None:
    if condition:
        return
    detail = ""
    if result is not None:
        detail = "\nstdout:\n" + result.stdout.decode("utf-8", "replace")
        detail += "\nstderr:\n" + result.stderr.decode("utf-8", "replace")
    raise RuntimeError(message + detail)


def git(root: Path, *arguments: str, data: bytes | None = None) -> subprocess.CompletedProcess:
    result = command(["git", *arguments], cwd=root, data=data)
    require(result.returncode == 0, "git fixture setup failed", result)
    return result


def repository(parent: Path, name: str) -> Path:
    root = parent / name
    root.mkdir()
    git(root, "init", "-q")
    (root / ".gitignore").write_text("/build/\n/build-*\n/dumps/\n*.iso\n", encoding="utf-8")
    (root / "runtime").mkdir()
    (root / "runtime" / "clean.c").write_text(
        "int answer(void) { return 42; }\n", encoding="utf-8"
    )
    (root / "runtime" / "lifetime.cpp").write_text(
        "struct Lifetime { Lifetime() {} ~Lifetime() {} };\n", encoding="utf-8"
    )
    return root


def expect_reject(audit: Path, mode: str, root: Path, label: str) -> None:
    result = run(audit, mode, root)
    require(result.returncode != 0, label + " was accepted", result)


def timeout_regression(audit: Path) -> None:
    """Ensure a stuck read-only Git child fails closed with its command."""
    spec = importlib.util.spec_from_file_location("psprecomp_source_policy", audit)
    require(spec is not None and spec.loader is not None,
            "could not load source policy module for timeout regression")
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)

    original_run = module.subprocess.run

    def timed_out(*arguments: object, **kwargs: object) -> None:
        require(
            kwargs.get("timeout") == module.GIT_COMMAND_TIMEOUT_SECONDS,
            "Git subprocess did not receive the configured timeout",
        )
        command = arguments[0] if arguments else []
        raise module.subprocess.TimeoutExpired(
            command, module.GIT_COMMAND_TIMEOUT_SECONDS)

    module.subprocess.run = timed_out
    try:
        try:
            module._git(Path("timeout-fixture"), "cat-file", "--batch", data=b"x\n")
        except module.AuditConfigurationError as error:
            message = str(error)
            require("timed out" in message,
                    "Git timeout was not classified as configuration failure")
            require("cat-file --batch" in message,
                    "Git timeout omitted the command diagnostic")
        else:
            raise RuntimeError("stuck Git child was accepted by source policy")
    finally:
        module.subprocess.run = original_run


def index_only(root: Path, path: str, mode: str, content: bytes) -> None:
    object_id = git(root, "hash-object", "-w", "--stdin", data=content).stdout.decode().strip()
    git(root, "update-index", "--add", "--cacheinfo", mode, object_id, path)


def main() -> int:
    audit = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="psprecomp-policy-") as temporary:
        parent = Path(temporary)

        missing = parent / "missing"
        expect_reject(audit, "purity", missing, "nonexistent audit root")

        ordinary_file = parent / "ordinary-file"
        ordinary_file.write_text("text\n", encoding="utf-8")
        expect_reject(audit, "purity", ordinary_file, "file audit root")

        nonrepo = parent / "nonrepo"
        nonrepo.mkdir()
        expect_reject(audit, "purity", nonrepo, "non-repository root")

        clean = repository(parent, "clean")
        (clean / "NORTH-STAR.md").write_text(
            "# Maintained project direction\n", encoding="utf-8"
        )
        for mode in ("stubs", "purity"):
            result = run(audit, mode, clean)
            require(result.returncode == 0, "clean repository failed " + mode, result)

        profile_topology = repository(parent, "profile-topology")
        (profile_topology / "profiles").mkdir()
        (profile_topology / "profiles" / "locked.json").write_text(
            '{"schema":"example"}\n', encoding="utf-8"
        )
        for mode in ("stubs", "purity"):
            result = run(audit, mode, profile_topology)
            require(result.returncode == 0, "declared profiles topology failed " + mode, result)

        nested_root = clean / "runtime"
        expect_reject(audit, "purity", nested_root, "nested repository root")

        unfinished = repository(parent, "unfinished")
        (unfinished / "runtime" / "incomplete.c").write_text(
            "void work(void) { /* " + "TO" + "DO" + " */ }\n", encoding="utf-8"
        )
        expect_reject(audit, "stubs", unfinished, "unfinished marker")

        empty_body = repository(parent, "empty-body")
        (empty_body / "runtime" / "empty.c").write_text(
            "int empty_function(void) {}\n", encoding="utf-8"
        )
        expect_reject(audit, "stubs", empty_body, "empty C function")

        multiline_empty = repository(parent, "multiline-empty-body")
        (multiline_empty / "runtime" / "empty.cpp").write_text(
            "int\nmultiline_empty(\n    int value\n)\n{\n  /* no implementation */\n}\n",
            encoding="utf-8",
        )
        expect_reject(audit, "stubs", multiline_empty, "multiline empty C++ function")

        fake_success = repository(parent, "fake-success")
        (fake_success / "runtime" / "fake.c").write_text(
            "int " + "stub_success" + "(void) { return 0; }\n", encoding="utf-8"
        )
        expect_reject(audit, "stubs", fake_success, "unconditional fake success")

        custom_bypass = repository(parent, "custom-target-bypass")
        (custom_bypass / "cmake").mkdir()
        (custom_bypass / "cmake" / "bypass.cmake").write_text(
            "add_custom_target(unregistered_generated COMMAND tool)\n", encoding="utf-8"
        )
        expect_reject(audit, "stubs", custom_bypass, "unregistered custom target")

        legitimate_fixture = repository(parent, "legitimate-fixture")
        (legitimate_fixture / "tests").mkdir()
        (legitimate_fixture / "tests" / "fixture.cpp").write_text(
            "void fixture_empty_body() {}\n", encoding="utf-8"
        )
        result = run(audit, "stubs", legitimate_fixture)
        require(result.returncode == 0, "test fixture produced a stub false positive", result)

        cmake_leak = repository(parent, "cmake-leak")
        (cmake_leak / "cmake").mkdir()
        (cmake_leak / "cmake" / "leak.cmake").write_text(
            "target_link_libraries(ship PRIVATE " + "ppsspp_core" + ")\n", encoding="utf-8"
        )
        expect_reject(audit, "purity", cmake_leak, "all-CMake oracle identifier")

        forced = repository(parent, "forced")
        secret = forced / "secret.iso"
        secret.write_bytes(b"not a real image")
        git(forced, "add", "-f", "secret.iso")
        secret.unlink()
        expect_reject(audit, "purity", forced, "force-staged ignored artifact")

        case_escape = repository(parent, "case-escape")
        escaped_directory = case_escape / "DuMpS"
        escaped_directory.mkdir()
        (escaped_directory / "escape.c").write_text("int x;\n", encoding="utf-8")
        git(case_escape, "add", "-f", "DuMpS/escape.c")
        expect_reject(audit, "purity", case_escape, "case-mismatched excluded directory")

        index_binary = repository(parent, "index-binary")
        index_only(index_binary, "runtime/index_only.c", "100644", b"\x7fELF\x00hidden")
        expect_reject(audit, "purity", index_binary, "index-only binary blob")

        disguised_binary = repository(parent, "disguised-binary")
        (disguised_binary / "runtime" / "looks_like_text.c").write_bytes(b"text\x00binary")
        expect_reject(audit, "purity", disguised_binary, "arbitrary NUL content")

        parameter_file = repository(parent, "param-sfo")
        (parameter_file / "PARAM.SFO").write_bytes(b"plain text disguise")
        expect_reject(audit, "purity", parameter_file, "PARAM.SFO name")

        generated_escape = repository(parent, "generated-escape")
        (generated_escape / "generated").mkdir()
        (generated_escape / "generated" / "code.c").write_text("int generated;\n", encoding="utf-8")
        expect_reject(audit, "purity", generated_escape, "trackable generated source")

        unknown_topology = repository(parent, "unknown-topology")
        (unknown_topology / "surprise.txt").write_text("unexpected\n", encoding="utf-8")
        expect_reject(audit, "purity", unknown_topology, "undeclared top-level file")

        tracked_symlink = repository(parent, "tracked-symlink")
        index_only(tracked_symlink, "runtime/link.c", "120000", b"clean.c")
        expect_reject(audit, "purity", tracked_symlink, "tracked symbolic link")

        worktree_symlink = repository(parent, "worktree-symlink")
        link = worktree_symlink / "runtime" / "link.c"
        try:
            os.symlink("clean.c", link)
        except OSError:
            link = None
        if link is not None:
            expect_reject(audit, "purity", worktree_symlink, "worktree symbolic link")

    timeout_regression(audit)
    print("source policy adversarial tests passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
