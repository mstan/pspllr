#!/usr/bin/env python3
"""Fail-closed Git topology, unfinished-code, and clean-room policy audit."""

from __future__ import annotations

import argparse
import ast
from dataclasses import dataclass
import os
from pathlib import Path, PurePosixPath
import re
import stat
import subprocess
import sys
import tempfile
from typing import Iterable


SOURCE_SUFFIXES = {
    ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inl",
    ".py", ".cmake", ".ps1",
}
SOURCE_NAMES = {"CMakeLists.txt"}

TOP_LEVEL_FILES = {
    ".gitignore", ".gitattributes", ".gitmodules", "AGENTS.md", "CLAUDE.md", "CMakeLists.txt", "DEBUG.md",
    "PLAN.md", "PLAN-HISTORY-THROUGH-20261101.md", "NORTH-STAR.md", "PRINCIPLES.md", "README.md", "TCP.md", "build.ps1",
}
TOP_LEVEL_DIRECTORIES = {
    "cmake", "docs", "external", "generated", "profiles", "recompiler", "runtime", "tests", "tools",
}
RESERVED_COMPONENTS = {
    ".git", ".idea", ".vscode", "__pycache__", "build", "cache", "dumps",
    "refs",
}
SELF_RELATIVE = PurePosixPath("cmake/audits/source_policy.py")
CUSTOM_TARGET_IMPLEMENTATIONS = {
    PurePosixPath("cmake/psprecomp_policy_gates.cmake"),
    PurePosixPath("cmake/psprecomp_target_roles.cmake"),
}

UNFINISHED_PATTERNS = (
    ("unfinished marker", re.compile(r"\b(?:TO" + r"DO|FIX" + r"ME|X" + r"XX)\b")),
    ("unimplemented exception", re.compile(r"\bNotImplemented" + r"Error\b")),
    (
        "unfinished implementation label",
        re.compile(
            r"\b(?:st" + r"ub|place" + r"holder|dummy)\s+"
            r"(?:implementation|function|body|return|value)\b",
            re.IGNORECASE,
        ),
    ),
)

EMPTY_CPP_BODY = re.compile(
    r"(?ms)^[ \t]*(?!if\b|for\b|while\b|switch\b|catch\b|explicit\b)"
    r"(?:(?:static|inline|constexpr|virtual)\s+)*"
    r"(?:[A-Za-z_]\w*(?:::\w+)*(?:[ \t]*<[^;{}()]+>)?[\s*&]+)+"
    r"[A-Za-z_]\w*\s*\([^;{}]*\)\s*"
    r"(?:const\s*)?(?:noexcept(?:\s*\([^)]*\))?\s*)?"
    r"(?:override\s*)?(?:final\s*)?"
    r"\{(?:\s|//[^\n]*(?:\n|$)|/\*.*?\*/)*\}",
)

FAKE_SUCCESS_BODY = re.compile(
    r"(?ms)^[ \t]*(?:(?:static|inline|constexpr|virtual)[ \t]+)*"
    r"(?:[A-Za-z_]\w*(?:[ \t:*&<>]+))+"
    r"(?P<name>(?:st" + r"ub|fake|dummy|unimplemented|unsupported|not_implemented)\w*)"
    r"\s*\([^;{}]*\)\s*(?:const\s*)?(?:noexcept\s*)?\{\s*"
    r"return\s+(?:0|1|true|false|nullptr|NULL|SCE_OK)\s*;\s*\}",
    re.IGNORECASE,
)

COMMENTED_FAKE_SUCCESS = re.compile(
    r"return\s+(?:0|1|true|false|nullptr|NULL|SCE_OK)\s*;"
    r"\s*(?://|/\*)[^\n]*(?:success|ignore|temporary|fake)",
    re.IGNORECASE,
)

RESTRICTED_SUFFIXES = {
    ".prx", ".bin", ".iso", ".cso", ".pbp", ".sfo", ".elf",
    ".exe", ".dll", ".so", ".dylib", ".a", ".lib", ".o", ".obj",
    ".key", ".keys",
}
RESTRICTED_NAMES = (
    re.compile(r"^PARAM\.SFO$", re.IGNORECASE),
    re.compile(r"^EBOOT(?:\.|$)", re.IGNORECASE),
    re.compile(r"^flash0", re.IGNORECASE),
    re.compile(r"^idstorage", re.IGNORECASE),
    re.compile(r"^pspbtcnf", re.IGNORECASE),
)
ORACLE_REFERENCE = re.compile(r"(?:ppsspp|jpcsp|libretro)", re.IGNORECASE)
DEV_ORACLE_CMAKE_ROOT = PurePosixPath("tools/pspref")
GIT_COMMAND_TIMEOUT_SECONDS = 60.0


class AuditConfigurationError(RuntimeError):
    """The requested audit cannot establish a trustworthy repository view."""


@dataclass(frozen=True)
class FileRecord:
    path: PurePosixPath
    index_mode: str | None
    index_blob: bytes | None
    worktree_path: Path | None


def _run_git_process(command: list[str], **kwargs: object) -> subprocess.CompletedProcess:
    try:
        return subprocess.run(command, timeout=GIT_COMMAND_TIMEOUT_SECONDS, **kwargs)
    except subprocess.TimeoutExpired as error:
        raise AuditConfigurationError(
            f"git command timed out after {GIT_COMMAND_TIMEOUT_SECONDS:g}s: {' '.join(command)}"
        ) from error
    except OSError as error:
        raise AuditConfigurationError(f"cannot run git: {error}") from error


def _git(root: Path, *args: str, text: bool = False,
         data: bytes | None = None) -> subprocess.CompletedProcess:
    command = ["git", "-C", str(root), *args]
    if data is None:
        result = _run_git_process(
            command, check=False, capture_output=True, text=text)
    else:
        if text:
            raise AuditConfigurationError("binary Git batch requested in text mode")
        # Named regular files preserve exact byte I/O and one Git process. This
        # was an observed workaround for the Windows TemporaryFile-handle
        # behavior in this batch; it is not a universal filesystem guarantee.
        with tempfile.TemporaryDirectory(prefix="psprecomp-source-policy-") as directory:
            directory_path = Path(directory)
            request_path = directory_path / "requests.bin"
            output_path = directory_path / "output.bin"
            error_path = directory_path / "errors.bin"
            request_path.write_bytes(data)
            with request_path.open("rb") as requests, \
                    output_path.open("wb") as output, \
                    error_path.open("wb") as errors:
                process = _run_git_process(
                    command, check=False, stdin=requests, stdout=output,
                    stderr=errors)
            result = subprocess.CompletedProcess(command, process.returncode,
                                                 output_path.read_bytes(),
                                                 error_path.read_bytes())
    if result.returncode != 0:
        stderr = result.stderr if text else result.stderr.decode("utf-8", "replace")
        raise AuditConfigurationError(f"git {' '.join(args)} failed: {stderr.strip()}")
    return result


def validate_root(candidate: Path) -> Path:
    root = candidate.resolve()
    if not root.exists():
        raise AuditConfigurationError(f"audit root does not exist: {root}")
    if not root.is_dir():
        raise AuditConfigurationError(f"audit root is not a directory: {root}")

    inside = _git(root, "rev-parse", "--is-inside-work-tree", text=True).stdout.strip()
    prefix = _git(root, "rev-parse", "--show-prefix", text=True).stdout.strip()
    if inside != "true" or prefix:
        raise AuditConfigurationError(
            f"audit root must be the repository top level: root={root}, git-prefix={prefix!r}"
        )
    return root


def _parse_index(root: Path) -> dict[PurePosixPath, tuple[str, bytes]]:
    output = _git(root, "ls-files", "--stage", "-z").stdout
    records: dict[PurePosixPath, tuple[str, bytes]] = {}
    entries: list[tuple[PurePosixPath, str, str]] = []
    for raw in output.split(b"\0"):
        if not raw:
            continue
        metadata, raw_path = raw.split(b"\t", 1)
        mode, object_id, stage = metadata.decode("ascii").split()
        if stage != "0":
            raise AuditConfigurationError(
                f"unmerged index entry is not auditable: {raw_path.decode('utf-8', 'replace')}"
            )
        decoded = raw_path.decode("utf-8", "surrogateescape")
        path = PurePosixPath(decoded)
        entries.append((path, mode, object_id))
    # One native Git process replaces one process per tracked file. Still read
    # the exact index objects, including deleted/staged content and symlinks.
    # Gitlinks name commits in another repository, not blobs in this object
    # database. Preserve their topology entry without treating a commit as text.
    identities = list(dict.fromkeys(identity for _, mode, identity in entries if mode != "160000"))
    if not identities:
        return {path: (mode, b"") for path, mode, _ in entries}
    batch = _git(root, "cat-file", "--batch",
                 data=("\n".join(identities) + "\n").encode("ascii")).stdout
    blobs: dict[str, bytes] = {}
    cursor = 0
    for expected in identities:
        end = batch.find(b"\n", cursor)
        if end < 0:
            raise AuditConfigurationError("truncated index-object header")
        header = batch[cursor:end].decode("ascii").split()
        if len(header) != 3 or header[0] != expected or header[1] != "blob":
            raise AuditConfigurationError("index-object identity/type mismatch")
        size = int(header[2])
        cursor = end + 1
        if size < 0 or cursor + size >= len(batch) or batch[cursor + size] != 10:
            raise AuditConfigurationError("truncated index-object payload")
        blobs[expected] = batch[cursor:cursor + size]
        cursor += size + 1
    if cursor != len(batch):
        raise AuditConfigurationError("unexpected index-object trailing data")
    for path, mode, identity in entries:
        records[path] = (mode, b"" if mode == "160000" else blobs[identity])
    return records


def _parse_untracked(root: Path) -> set[PurePosixPath]:
    output = _git(root, "ls-files", "--others", "--exclude-standard", "-z").stdout
    return {
        PurePosixPath(raw.decode("utf-8", "surrogateescape"))
        for raw in output.split(b"\0") if raw
    }


def collect_files(root: Path) -> list[FileRecord]:
    indexed = _parse_index(root)
    paths = set(indexed) | _parse_untracked(root)
    records: list[FileRecord] = []
    for path in sorted(paths, key=lambda item: str(item).casefold()):
        native = root.joinpath(*path.parts)
        worktree_path = native if native.exists() or native.is_symlink() else None
        mode, blob = indexed.get(path, (None, None))
        records.append(FileRecord(path, mode, blob, worktree_path))
    return records


def _path_failures(record: FileRecord) -> list[str]:
    failures: list[str] = []
    path = record.path
    rendered = str(path)
    if path.is_absolute() or not path.parts or any(part in {"", ".", ".."} for part in path.parts):
        return [f"{rendered}: unsafe repository path"]
    if any("\\" in part for part in path.parts):
        failures.append(f"{rendered}: backslash path separator is forbidden")
    if any(ord(character) < 32 or ord(character) == 127 for character in rendered):
        failures.append(f"{rendered!r}: control characters in repository path")

    top = path.parts[0]
    if len(path.parts) == 1:
        if top not in TOP_LEVEL_FILES:
            failures.append(f"{rendered}: undeclared top-level file")
    elif top not in TOP_LEVEL_DIRECTORIES:
        failures.append(f"{rendered}: undeclared or case-mismatched top-level directory")

    for part in path.parts:
        lowered = part.casefold()
        if lowered in RESERVED_COMPONENTS or lowered.startswith("build-"):
            failures.append(f"{rendered}: reserved/excluded path component {part!r}")
            break

    if top.casefold() == "generated":
        if top != "generated" or path != PurePosixPath("generated/README.md"):
            failures.append(f"{rendered}: only generated/README.md may be trackable")
    return failures


def _is_reparse(path: Path) -> bool:
    info = path.lstat()
    if stat.S_ISLNK(info.st_mode) or not stat.S_ISREG(info.st_mode):
        return True
    attributes = getattr(info, "st_file_attributes", 0)
    reparse_flag = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
    return bool(attributes & reparse_flag)


def _reparse_component(root: Path, path: PurePosixPath, *, gitlink: bool = False) -> str | None:
    current = root
    for index, part in enumerate(path.parts):
        current = current / part
        try:
            info = current.lstat()
        except FileNotFoundError:
            return None
        attributes = getattr(info, "st_file_attributes", 0)
        reparse_flag = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
        if stat.S_ISLNK(info.st_mode) or attributes & reparse_flag:
            return str(PurePosixPath(*path.parts[: index + 1]))
        if index < len(path.parts) - 1 and not stat.S_ISDIR(info.st_mode):
            return str(PurePosixPath(*path.parts[: index + 1]))
        if index == len(path.parts) - 1 and not (stat.S_ISDIR(info.st_mode) if gitlink else stat.S_ISREG(info.st_mode)):
            return str(path)
    return None


def topology_failures(root: Path, records: Iterable[FileRecord]) -> list[str]:
    failures: list[str] = []
    seen_casefold: dict[str, str] = {}
    for record in records:
        rendered = str(record.path)
        failures.extend(_path_failures(record))
        folded = rendered.casefold()
        previous = seen_casefold.get(folded)
        if previous is not None and previous != rendered:
            failures.append(f"{rendered}: case-collides with {previous}")
        seen_casefold[folded] = rendered

        if record.index_mode == "120000":
            failures.append(f"{rendered}: tracked symbolic links are not authorized")
        if record.worktree_path is not None:
            try:
                component = _reparse_component(root, record.path, gitlink=record.index_mode == "160000")
                if component is not None:
                    failures.append(
                        f"{rendered}: symbolic link, reparse point, or non-file at {component}"
                    )
            except OSError as error:
                failures.append(f"{rendered}: cannot inspect filesystem entry: {error}")
    return failures


def _content_variants(root: Path, record: FileRecord) -> Iterable[tuple[str, bytes]]:
    if record.index_mode == "160000":
        return
    if record.index_blob is not None:
        yield "index", record.index_blob
    if (
        record.worktree_path is not None
        and _reparse_component(root, record.path) is None
        and not _is_reparse(record.worktree_path)
    ):
        try:
            worktree = record.worktree_path.read_bytes()
        except OSError:
            return
        if record.index_blob is None or worktree != record.index_blob:
            yield "worktree", worktree


def _signature_label(data: bytes) -> str | None:
    signatures = (
        (b"\x00PBP", "PBP container"),
        (b"CISO", "CSO container"),
        (b"\x00PSF", "PARAM.SFO/PSF container"),
        (b"\x7fELF", "ELF/PRX/native binary"),
        (b"MZ", "PE native binary"),
        (b"!<arch>\n", "static-library archive"),
    )
    for signature, label in signatures:
        if data.startswith(signature):
            return label
    if data[:4] in {
        b"\xfe\xed\xfa\xce", b"\xce\xfa\xed\xfe", b"\xfe\xed\xfa\xcf",
        b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe",
    }:
        return "Mach-O native binary"
    if len(data) > 0x8006 and data[0x8001:0x8006] == b"CD001":
        return "ISO9660 image"
    if b"\0" in data:
        return "binary/NUL content"
    return None


def purity_failures(root: Path, records: Iterable[FileRecord]) -> list[str]:
    failures: list[str] = []
    for record in records:
        path = record.path
        rendered = str(path)
        if Path(path.name).suffix.casefold() in RESTRICTED_SUFFIXES or any(
            pattern.search(path.name) for pattern in RESTRICTED_NAMES
        ):
            failures.append(f"{rendered}: restricted firmware, game, key, or binary artifact")

        for source, data in _content_variants(root, record):
            signature = _signature_label(data)
            if signature:
                failures.append(f"{rendered} ({source}): forbidden {signature}")

            is_cmake = path.name == "CMakeLists.txt" or path.suffix.casefold() == ".cmake"
            in_dev_oracle_cmake = path == DEV_ORACLE_CMAKE_ROOT or DEV_ORACLE_CMAKE_ROOT in path.parents
            in_shipping_source = bool(path.parts) and path.parts[0] in {"runtime", "recompiler"}
            if (is_cmake and not in_dev_oracle_cmake) or in_shipping_source:
                text = data.decode("utf-8", "replace")
                for match in ORACLE_REFERENCE.finditer(text):
                    line = text.count("\n", 0, match.start()) + 1
                    column = match.start() - text.rfind("\n", 0, match.start())
                    failures.append(
                        f"{rendered}:{line}:{column} ({source}): external oracle identifier in shipping/all-CMake surface"
                    )
    return failures


def _production_source(record: FileRecord) -> bool:
    path = record.path
    if path == SELF_RELATIVE or not path.parts:
        return False
    if path.parts[0] in {"tests", "docs", "generated"}:
        return False
    return path.name in SOURCE_NAMES or path.suffix.casefold() in SOURCE_SUFFIXES


def stub_failures(root: Path, records: Iterable[FileRecord]) -> list[str]:
    failures: list[str] = []
    for record in records:
        if not _production_source(record):
            continue
        for source, data in _content_variants(root, record):
            text = data.decode("utf-8", "replace")
            if record.path.suffix.casefold() == ".py":
                try:
                    module = ast.parse(data, filename=str(record.path))
                except SyntaxError as error:
                    failures.append(f"{record.path}:{error.lineno} ({source}): invalid Python source")
                else:
                    for node in ast.walk(module):
                        if not isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef)):
                            continue
                        body = list(node.body)
                        if body and isinstance(body[0], ast.Expr) and isinstance(body[0].value, ast.Constant) and isinstance(body[0].value.value, str):
                            body = body[1:]
                        if not body or (len(body) == 1 and (isinstance(body[0], ast.Pass) or
                                isinstance(body[0], ast.Expr) and isinstance(body[0].value, ast.Constant) and body[0].value.value is Ellipsis)):
                            failures.append(f"{record.path}:{body[0].lineno if body else node.lineno} ({source}): empty Python implementation")
            for label, pattern in UNFINISHED_PATTERNS:
                for match in pattern.finditer(text):
                    line = text.count("\n", 0, match.start()) + 1
                    column = match.start() - text.rfind("\n", 0, match.start())
                    failures.append(f"{record.path}:{line}:{column} ({source}): {label}")
            if (
                (record.path.name == "CMakeLists.txt" or record.path.suffix.casefold() == ".cmake")
                and record.path not in CUSTOM_TARGET_IMPLEMENTATIONS
            ):
                for direct_custom in re.finditer(r"\badd_custom_target\s*\(", text, re.IGNORECASE):
                    line = text.count("\n", 0, direct_custom.start()) + 1
                    failures.append(
                        f"{record.path}:{line} ({source}): direct custom target bypasses "
                        "psprecomp_add_generated_target"
                    )
            if record.path.suffix.casefold() in {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}:
                for label, pattern in (
                    ("empty C/C++ function body", EMPTY_CPP_BODY),
                    ("named unconditional fake-success body", FAKE_SUCCESS_BODY),
                    ("commented unconditional fake-success return", COMMENTED_FAKE_SUCCESS),
                ):
                    for match in pattern.finditer(text):
                        line = text.count("\n", 0, match.start()) + 1
                        column = match.start() - text.rfind("\n", 0, match.start())
                        failures.append(f"{record.path}:{line}:{column} ({source}): {label}")
    return failures


def run_audit(mode: str, root_argument: Path) -> list[str]:
    root = validate_root(root_argument)
    records = collect_files(root)
    failures = topology_failures(root, records)
    failures.extend(purity_failures(root, records))
    if mode == "stubs":
        failures.extend(stub_failures(root, records))
    return failures


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("stubs", "purity"))
    parser.add_argument("--root", type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        failures = run_audit(args.mode, args.root)
    except (AuditConfigurationError, OSError, UnicodeError, TypeError, ValueError) as error:
        print(f"{args.mode} policy could not establish authority: {error}", file=sys.stderr)
        return 2

    if failures:
        unique_failures = list(dict.fromkeys(failures))
        print(f"{args.mode} policy failed with {len(unique_failures)} violation(s):", file=sys.stderr)
        for failure in unique_failures:
            print(f"  {failure}", file=sys.stderr)
        return 1

    print(f"{args.mode} policy passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
