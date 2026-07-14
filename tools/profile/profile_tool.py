#!/usr/bin/env python3
"""Build and validate PSPrecomp's locked machine-profile identity."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import stat
import sys
import unicodedata
from typing import Any


FLASH_SCHEMA = "psprecomp.flash0-manifest.v1"
PROFILE_SCHEMA = "psprecomp.machine-profile.v1"
IDSTORAGE_RECIPE = "psprecomp.synthetic-idstorage.01g.v1"
FLASH_DOMAIN = b"psprecomp.flash0-manifest.v1\0"
IDSTORAGE_DOMAIN = b"psprecomp.synthetic-idstorage-presence.v1\0"
PROFILE_DOMAIN = b"psprecomp.machine-profile.v1\0"
SHA256_HEX_LENGTH = 64
MAX_FILE_SIZE = (1 << 63) - 1

# Presence follows the keys used by the clean-room 01g synthetic profile.
# It describes available leaves only; leaf contents are not part of this M0 artifact.
SYNTHETIC_01G_LEAF_IDS = (
    "0004", "0005", "0006", "0007", "0008", "0010", "0011", "0041",
    "0043", "0044", "0045", "0046", "0047", "0054", "0100", "0101",
    "0102", "0103", "0104", "0105", "0106", "0120", "0121", "0122",
    "0123", "0124", "0125", "0126",
)


class ProfileError(ValueError):
    """A profile input failed a deterministic, fail-closed validation rule."""


def canonical_bytes(value: Any) -> bytes:
    return (json.dumps(value, ensure_ascii=False, separators=(",", ":"),
                       sort_keys=True) + "\n").encode("utf-8")


def domain_digest(domain: bytes, value: Any) -> str:
    return hashlib.sha256(domain + canonical_bytes(value)).hexdigest()


def _object_without_duplicates(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    result: dict[str, Any] = {}
    for key, value in pairs:
        if key in result:
            raise ProfileError(f"duplicate JSON member: {key!r}")
        result[key] = value
    return result


def read_canonical_json(path: Path) -> Any:
    try:
        raw = path.read_bytes()
    except OSError as error:
        raise ProfileError(f"cannot read {path}: {error}") from error
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as error:
        raise ProfileError(f"{path} is not UTF-8: {error}") from error
    try:
        value = json.loads(
            text,
            object_pairs_hook=_object_without_duplicates,
            parse_constant=lambda token: (_ for _ in ()).throw(
                ProfileError(f"non-finite JSON number: {token}")
            ),
        )
    except (json.JSONDecodeError, ProfileError) as error:
        raise ProfileError(f"invalid JSON in {path}: {error}") from error
    if raw != canonical_bytes(value):
        raise ProfileError(
            f"{path} is not canonical JSON (UTF-8, sorted keys, compact separators, one LF)"
        )
    return value


def _require_exact_keys(value: Any, expected: set[str], context: str) -> dict[str, Any]:
    if not isinstance(value, dict):
        raise ProfileError(f"{context} must be an object")
    actual = set(value)
    if actual != expected:
        missing = sorted(expected - actual)
        unknown = sorted(actual - expected)
        raise ProfileError(f"{context} keys differ: missing={missing}, unknown={unknown}")
    return value


def _require_plain_int(value: Any, context: str, minimum: int, maximum: int) -> int:
    if type(value) is not int or not minimum <= value <= maximum:
        raise ProfileError(f"{context} must be an integer in [{minimum}, {maximum}]")
    return value


def _require_sha256(value: Any, context: str) -> str:
    if (not isinstance(value, str) or len(value) != SHA256_HEX_LENGTH or
            any(character not in "0123456789abcdef" for character in value)):
        raise ProfileError(f"{context} must be a lowercase SHA-256 hex digest")
    return value


def normalize_relative_path(value: str) -> str:
    if not isinstance(value, str) or not value:
        raise ProfileError("manifest path must be a non-empty string")
    if "\\" in value or "\x00" in value:
        raise ProfileError(f"unsafe manifest path: {value!r}")
    normalized = unicodedata.normalize("NFC", value)
    if normalized != value:
        raise ProfileError(f"manifest path is not NFC-normalized: {value!r}")
    path = PurePosixPath(value)
    if path.is_absolute() or any(part in {"", ".", ".."} for part in path.parts):
        raise ProfileError(f"unsafe manifest path: {value!r}")
    if len(path.parts[0]) >= 2 and path.parts[0][1] == ":":
        raise ProfileError(f"drive-qualified manifest path: {value!r}")
    if any(":" in part for part in path.parts):
        raise ProfileError(f"colon in manifest path component: {value!r}")
    if any(ord(character) < 32 or ord(character) == 127 for character in value):
        raise ProfileError(f"control character in manifest path: {value!r}")
    rendered = path.as_posix()
    if rendered != value:
        raise ProfileError(f"manifest path is not normalized: {value!r}")
    return rendered


def _hash_file(path: Path) -> tuple[int, str]:
    digest = hashlib.sha256()
    size = 0
    try:
        with path.open("rb") as source:
            while True:
                block = source.read(1024 * 1024)
                if not block:
                    break
                size += len(block)
                if size > MAX_FILE_SIZE:
                    raise ProfileError(f"file is too large for the manifest: {path}")
                digest.update(block)
    except OSError as error:
        raise ProfileError(f"cannot hash {path}: {error}") from error
    return size, digest.hexdigest()


def _reject_reparse_or_nonfile(path: Path, require_directory: bool) -> None:
    try:
        info = path.lstat()
    except OSError as error:
        raise ProfileError(f"cannot inspect {path}: {error}") from error
    reparse = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
    if stat.S_ISLNK(info.st_mode) or getattr(info, "st_file_attributes", 0) & reparse:
        raise ProfileError(f"symbolic links and reparse points are forbidden: {path}")
    expected = stat.S_ISDIR(info.st_mode) if require_directory else stat.S_ISREG(info.st_mode)
    if not expected:
        kind = "directory" if require_directory else "regular file"
        raise ProfileError(f"expected {kind}: {path}")


def inventory_flash0(root: Path) -> dict[str, Any]:
    root = root.absolute()
    _reject_reparse_or_nonfile(root, require_directory=True)
    records: list[dict[str, Any]] = []
    seen_folded: dict[str, str] = {}
    for directory, directory_names, file_names in os.walk(root, topdown=True, followlinks=False):
        directory_path = Path(directory)
        directory_names.sort()
        file_names.sort()
        for name in directory_names:
            _reject_reparse_or_nonfile(directory_path / name, require_directory=True)
        for name in file_names:
            source = directory_path / name
            _reject_reparse_or_nonfile(source, require_directory=False)
            relative = normalize_relative_path(source.relative_to(root).as_posix())
            folded = relative.casefold()
            previous = seen_folded.get(folded)
            if previous is not None and previous != relative:
                raise ProfileError(
                    f"case-insensitive manifest collision: {previous!r} and {relative!r}"
                )
            seen_folded[folded] = relative
            size, sha256 = _hash_file(source)
            records.append({"path": relative, "sha256": sha256, "size": size})
    records.sort(key=lambda record: record["path"])
    manifest = {"files": records, "schema": FLASH_SCHEMA}
    validate_manifest(manifest)
    return manifest


def validate_manifest(value: Any) -> dict[str, Any]:
    manifest = _require_exact_keys(value, {"files", "schema"}, "manifest")
    if manifest["schema"] != FLASH_SCHEMA:
        raise ProfileError(f"unknown manifest schema: {manifest['schema']!r}")
    files = manifest["files"]
    if not isinstance(files, list):
        raise ProfileError("manifest.files must be an array")
    previous_path: str | None = None
    seen_folded: dict[str, str] = {}
    for index, raw_record in enumerate(files):
        record = _require_exact_keys(
            raw_record, {"path", "sha256", "size"}, f"manifest.files[{index}]"
        )
        path = normalize_relative_path(record["path"])
        if previous_path is not None and path <= previous_path:
            raise ProfileError("manifest files must be strictly sorted by case-preserving path")
        previous_path = path
        folded = path.casefold()
        previous = seen_folded.get(folded)
        if previous is not None:
            raise ProfileError(f"case-insensitive manifest collision: {previous!r} and {path!r}")
        seen_folded[folded] = path
        _require_plain_int(record["size"], f"manifest.files[{index}].size", 0, MAX_FILE_SIZE)
        _require_sha256(record["sha256"], f"manifest.files[{index}].sha256")
    return manifest


def manifest_digest(manifest: Any) -> str:
    return domain_digest(FLASH_DOMAIN, validate_manifest(manifest))


def synthetic_idstorage() -> dict[str, Any]:
    presence = {
        "kind": "synthetic",
        "leaf_ids": list(SYNTHETIC_01G_LEAF_IDS),
        "leaf_size_bytes": 512,
        "recipe": IDSTORAGE_RECIPE,
    }
    return {**presence, "sha256": domain_digest(IDSTORAGE_DOMAIN, presence)}


def build_profile(manifest: Any) -> dict[str, Any]:
    valid_manifest = validate_manifest(manifest)
    profile = {
        "firmware_version": "6.61",
        "flash0_manifest": {
            "file_count": len(valid_manifest["files"]),
            "sha256": manifest_digest(valid_manifest),
        },
        "idstorage": synthetic_idstorage(),
        "model_generation": "01g",
        "ram_size_bytes": 32 * 1024 * 1024,
        "schema": PROFILE_SCHEMA,
    }
    validate_profile(profile)
    return profile


def validate_profile(value: Any) -> dict[str, Any]:
    profile = _require_exact_keys(
        value,
        {"firmware_version", "flash0_manifest", "idstorage", "model_generation",
         "ram_size_bytes", "schema"},
        "profile",
    )
    if profile["schema"] != PROFILE_SCHEMA:
        raise ProfileError(f"unknown profile schema: {profile['schema']!r}")
    if profile["model_generation"] != "01g":
        raise ProfileError("the M0 profile is locked to model_generation='01g'")
    if profile["firmware_version"] != "6.61":
        raise ProfileError("the M0 profile is locked to firmware_version='6.61'")
    if profile["ram_size_bytes"] != 32 * 1024 * 1024:
        raise ProfileError("the 01g profile requires exactly 32 MiB of RAM")

    flash = _require_exact_keys(
        profile["flash0_manifest"], {"file_count", "sha256"}, "profile.flash0_manifest"
    )
    _require_plain_int(flash["file_count"], "profile.flash0_manifest.file_count", 1, 1 << 31)
    _require_sha256(flash["sha256"], "profile.flash0_manifest.sha256")

    idstorage = _require_exact_keys(
        profile["idstorage"],
        {"kind", "leaf_ids", "leaf_size_bytes", "recipe", "sha256"},
        "profile.idstorage",
    )
    if idstorage["kind"] != "synthetic":
        raise ProfileError("the 01g M0 profile requires synthetic idstorage")
    if idstorage["recipe"] != IDSTORAGE_RECIPE:
        raise ProfileError(f"unknown synthetic idstorage recipe: {idstorage['recipe']!r}")
    if idstorage["leaf_size_bytes"] != 512:
        raise ProfileError("synthetic idstorage leaves must be 512 bytes")
    if idstorage["leaf_ids"] != list(SYNTHETIC_01G_LEAF_IDS):
        raise ProfileError("synthetic idstorage presence differs from the 01g recipe")
    presence = {
        "kind": idstorage["kind"],
        "leaf_ids": idstorage["leaf_ids"],
        "leaf_size_bytes": idstorage["leaf_size_bytes"],
        "recipe": idstorage["recipe"],
    }
    expected_digest = domain_digest(IDSTORAGE_DOMAIN, presence)
    if idstorage["sha256"] != expected_digest:
        raise ProfileError("synthetic idstorage presence digest does not match")
    return profile


def machine_profile_digest(profile: Any) -> str:
    return domain_digest(PROFILE_DOMAIN, validate_profile(profile))


def cpp_header_bytes(profile: Any) -> bytes:
    """Render the validated profile identity consumed by the C++ runtime."""
    valid = validate_profile(profile)
    flash = valid["flash0_manifest"]
    idstorage = valid["idstorage"]
    lines = (
        "// Generated by tools/profile/profile_tool.py; do not edit.\n"
        "#pragma once\n"
        "\n"
        "#include <cstdint>\n"
        "\n"
        "namespace psprecomp::generated::profile_01g_661 {\n"
        f'inline constexpr char kSchema[] = "{valid["schema"]}";\n'
        f'inline constexpr char kModelGeneration[] = "{valid["model_generation"]}";\n'
        f'inline constexpr char kFirmwareVersion[] = "{valid["firmware_version"]}";\n'
        f"inline constexpr std::uint32_t kRamSizeBytes = {valid['ram_size_bytes']}U;\n"
        f"inline constexpr std::uint32_t kFlash0FileCount = {flash['file_count']}U;\n"
        f'inline constexpr char kFlash0ManifestSha256[] = "{flash["sha256"]}";\n'
        f'inline constexpr char kIdstorageRecipe[] = "{idstorage["recipe"]}";\n'
        f'inline constexpr char kIdstoragePresenceSha256[] = "{idstorage["sha256"]}";\n'
        f'inline constexpr char kMachineProfileSha256[] = "{machine_profile_digest(valid)}";\n'
        "}  // namespace psprecomp::generated::profile_01g_661\n"
    )
    return lines.encode("ascii")


def _repo_root() -> Path:
    return Path(__file__).resolve().parents[2]


def _expected_flash0_root() -> Path:
    return _repo_root().parent / "dumps" / "firmware661" / "out" / "F0"


def _write_canonical(path: Path, value: Any) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    try:
        path.write_bytes(canonical_bytes(value))
    except OSError as error:
        raise ProfileError(f"cannot write {path}: {error}") from error


def _command_inventory(args: argparse.Namespace) -> None:
    root = _expected_flash0_root()
    manifest = inventory_flash0(root)
    _write_canonical(args.output, manifest)
    print(f"flash0 files={len(manifest['files'])} digest={manifest_digest(manifest)}")


def _command_build(args: argparse.Namespace) -> None:
    manifest = validate_manifest(read_canonical_json(args.manifest))
    profile = build_profile(manifest)
    _write_canonical(args.output, profile)
    print(f"machine_profile_sha256={machine_profile_digest(profile)}")


def _command_validate(args: argparse.Namespace) -> None:
    value = read_canonical_json(args.input)
    if not isinstance(value, dict):
        raise ProfileError("top-level JSON value must be an object")
    schema = value.get("schema")
    if schema == FLASH_SCHEMA:
        print(f"flash0_manifest_sha256={manifest_digest(value)}")
    elif schema == PROFILE_SCHEMA:
        print(f"machine_profile_sha256={machine_profile_digest(value)}")
    else:
        raise ProfileError(f"unknown schema: {schema!r}")


def _command_verify(args: argparse.Namespace) -> None:
    manifest = validate_manifest(read_canonical_json(args.manifest))
    profile = validate_profile(read_canonical_json(args.profile))
    expected = build_profile(manifest)
    if profile != expected:
        raise ProfileError("profile does not exactly match the supplied Flash0 manifest")
    print(f"machine_profile_sha256={machine_profile_digest(profile)}")


def _command_emit_cpp(args: argparse.Namespace) -> None:
    profile = validate_profile(read_canonical_json(args.profile))
    try:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_bytes(cpp_header_bytes(profile))
    except OSError as error:
        raise ProfileError(f"cannot write {args.output}: {error}") from error
    print(f"machine_profile_sha256={machine_profile_digest(profile)}")


def _parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    inventory = commands.add_parser(
        "inventory", help="inventory only ../dumps/firmware661/out/F0"
    )
    inventory.add_argument(
        "--output", type=Path,
        default=_repo_root() / "generated" / "flash0-manifest.json",
    )
    inventory.set_defaults(handler=_command_inventory)
    build = commands.add_parser("build", help="build the locked profile from a manifest")
    build.add_argument("--manifest", type=Path, required=True)
    build.add_argument("--output", type=Path, required=True)
    build.set_defaults(handler=_command_build)
    validate = commands.add_parser("validate", help="strictly validate a manifest or profile")
    validate.add_argument("input", type=Path)
    validate.set_defaults(handler=_command_validate)
    verify = commands.add_parser("verify", help="bind a profile to its complete local manifest")
    verify.add_argument("--manifest", type=Path, required=True)
    verify.add_argument("--profile", type=Path, required=True)
    verify.set_defaults(handler=_command_verify)
    emit_cpp = commands.add_parser(
        "emit-cpp", help="emit the value-owned runtime identity for a locked profile"
    )
    emit_cpp.add_argument("--profile", type=Path, required=True)
    emit_cpp.add_argument("--output", type=Path, required=True)
    emit_cpp.set_defaults(handler=_command_emit_cpp)
    return parser


def main(argv: list[str] | None = None) -> int:
    args = _parser().parse_args(argv)
    try:
        args.handler(args)
    except (OSError, ProfileError) as error:
        print(f"profile tool rejected input: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
