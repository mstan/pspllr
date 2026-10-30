"""Derive the audited pre-kernel SysMem/LoadCore handoff layout.

This tool is intentionally structural.  It validates exact local firmware inputs
and emits a versioned JSON recipe describing the guest layout and native-loader
records needed by the runtime.  It does not write relocated firmware copies or
module buffer copies; the runtime integration must read the original paths,
check their raw SHA-256 values, and relocate in memory only.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import struct
from typing import Any


REBOOT_ENTRY = 0x88600000
REBOOT_SIZE = 77320
REBOOT_SHA256 = "89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4"
REBOOT_PREFIX_WORDS = [
    0x401A6000,
    0x3C1BFFBF,
    0x377BFFF9,
    0x035BD024,
    0x241B0000,
    0x035BD025,
    0x409A6000,
]

PSPBTCNF_SHA256 = "1054e8bb63f4caf0ec356388b1f381e2f88704a7610d1a46e92ea4c523e862ac"
SYSMEM_SHA256 = "8e91e1968d2608da5f752e47be72b92d54fac5274bb1dae2b54979340dde8af9"
LOADCORE_SHA256 = "a5604fdbf3e744e6c8e01bb647d513a6c80ec021e58f788e353ea93c082a809f"

PROFILE_PATH = Path("profiles/01g-661.json")
FLASH0_PATH = Path("../dumps/firmware661/out/F0")
REBOOT_PATH = Path("../dumps/firmware661/out/PSARDUMPER/reboot_01g.bin")
DATA_PSAR_PATH = Path("../dumps/firmware661/DATA.PSAR")
DATA_PSAR_SIZE = 26849168
DATA_PSAR_SHA256 = "128dd3ef81f4ee09bf771222bae5027d90cea575deab38bd154c64c18a1a98c4"
DATA_PSAR_PREFIX16 = "d5ffd30469c2611022e6ecd83669925c"
DATA_PSAR_PAYLOAD_OFFSET = 0x200
DATA_PSAR_PAYLOAD_SIZE = 26848656
DATA_PSAR_PAYLOAD_SHA256 = "0fdd5915d48a30a8b5d6f32bc343b5cc1c153c9fc8f03050cd641f9bac0189aa"
DATA_PSAR_PAYLOAD_PREFIX16 = "505341520300000070ad990101000000"
EXTRACT_ONLY_FLASH0_PATH = Path("../dumps/firmware661/out_extract_only_from_DATA_PSAR_0x200/F0")
EXTRACT_ONLY_PROFILE_PARITY_PATH = Path("../dumps/firmware661/out_extract_only_from_DATA_PSAR_0x200/PROFILE_PARITY.json")
PREDECRYPT_PROFILE_PATH = Path("profiles/01g-661-predecrypt.json")
PREDECRYPT_PROFILE_SIZE = 87572
PREDECRYPT_PROFILE_SHA256 = "dbfcb8aa350f8e972ecb43e9ecc5b33b9aaef7eaef93926cd11cb1efcbf3fa2b"
LOCKED_PROFILE_DIGEST = "6455c6dac80a433559beb42b43ca85fddbcf243f12acbb9213980e62d6bd787d"
OFFICIAL_661_EBOOT_URL = "http://du01.psp.update.playstation.org/update/psp/image/us/2014_1212_6be8878f475ac5b1a499b95ab2f7d301/EBOOT.PBP"
OFFICIAL_661_EBOOT_SIZE = 32580549
OFFICIAL_661_EBOOT_MD5 = "6be8878f475ac5b1a499b95ab2f7d301"
OFFICIAL_661_EBOOT_SHA256 = "dc23a6dabdaed40bbfaad811d1f170346b911ba9750478fe5928d9f10c94f552"
OFFICIAL_661_PBP_PSAR_OFFSET = 0x577635
PSPDECRYPT_EXE_PATH = Path("../refs/pspdecrypt/pspdecrypt.exe")
PSPDECRYPT_EXE_SIZE = 485901
PSPDECRYPT_EXE_SHA256 = "1a061869bf8ca94c561f7b9b86dd24a9ee60dfb034c6e86d099c01f339893391"
PSPDECRYPT_PSAR_SOURCE = Path("../refs/pspdecrypt/PsarDecrypter.cpp")
PSPDECRYPT_MAIN_SOURCE = Path("../refs/pspdecrypt/pspdecrypt.cpp")
ORIGINAL_UPDATER_CANDIDATE_NAMES = ("661.PBP", "EBOOT.PBP")
PSARDUMPER_FILE_TABLE_SHA256 = {
    "00001_files_table.bin": "08616e0aee1322886471d7d1c70aeda2c18e59be4973e2331c3b86c036edd04b",
    "00002_files_table.bin": "1627bbd257d2b0c319d85535175cd00c7af30e41e2ab2cfb36ad679d38698b10",
    "00003_files_table.bin": "9dd1fc795be4b4cdf43a58926826abb4b896b9575e5f225eaa53877376f8dff2",
    "00004_files_table.bin": "c1f252bd8cb4a6f5210b11884dd25ff899d683f006bc0544f0abfdf3f46364e4",
    "00007_files_table.bin": "375abcd7b1b0d1a4c30faf3908139c2e92b28f6631da02ffb9d46f808baf6352",
    "00009_files_table.bin": "eeb9c8e1f35d8874f770083192a49fdd9e8b9fb8a777f2690a81a31d6e71cf06",
    "00011_files_table.bin": "2b017525a90c1cb0b620576bb349856866e988777895248b88f53538aa547c1e",
}

BTCNF_HEADER = {
    "magic": 0x0F803001,
    "devkit": 0x06060110,
    "mode_offset": 0x40,
    "mode_count": 7,
    "module_offset": 0x120,
    "module_count": 76,
    "string_offset": 0xAA0,
    "end_offset": 0xFD0,
}

# Exact local reboot destinations derived from reboot_01g.bin, not from uOFW's
# older symbol comments.  uOFW confirms the store relationships.
BSS_CLEAR_START_PAIR = (0x8860298C, 0x88602990)
BSS_CLEAR_END_PAIR = (0x88602994, 0x88602998)
LOCAL_REBOOT = {
    "sysmem_loadcore_producer_entry": 0x88605088,
    "put_char_to_uart4": 0x88604E84,
    "sysmem_opt": 0x88613470,
    "loadcore_opt": 0x886134F0,
    "elf_info_workspace": 0x88613570,
    "dips_mask_lo_global": 0x88630EF8,
    "dips_mask_hi_global": 0x88630EFC,
    "reset_vector_info_global": 0x88630F04,
    "reset_vector_addr_global": 0x88630F08,
}

CALLBACK_GLOBALS = [
    {
        "name": "get_length_function",
        "global_address": 0x88612B88,
        "value": 0x88600D3C,
        "setter": 0x88605F88,
    },
    {
        "name": "prepare_get_length_function",
        "global_address": 0x88612B8C,
        "value": 0x88601620,
        "setter": 0x88605F98,
    },
    {
        "name": "set_mask_function",
        "global_address": 0x88612B90,
        "value": 0x8860178C,
        "setter": 0x88605FA8,
    },
    {
        "name": "compare_subtype",
        "global_address": 0x88612B94,
        "value": 0x88601844,
        "setter": 0x88605FB8,
    },
    {
        "name": "compare_latest_subtype",
        "global_address": 0x88612B98,
        "value": 0x88601858,
        "setter": 0x88605FC8,
    },
]

STRUCT_LAYOUT = {
    "reboot_info": 0x88650000,
    "config_file_destination": 0x88613370,
    "cleared_pspbtcnf_buffer": 0x88651000,
    "boot_module_descriptors": 0x88652000,
    # Original 6.61 InitInit clears around buffers below 0x89000000, assuming they fit below
    # 0x88800000. Stage in its explicit upper-buffer branch instead: the full
    # VSH inventory crosses that lower limit. Keep original wrapper bytes.
    "module_buffer_base": 0x89000000,
}

SYSMEM_LOAD_ADDRESS = 0x88000000
LOADCORE_LOAD_ADDRESS = 0x88020000
SYSMEM_ENTRY = 0x88010A90
LOADCORE_ENTRY = 0x88020AF8
SYSMEM_RELOCATED_SHA256 = "135a2fc7c745ab6d04b056a75daa156f766d4d67819de06642d56493c2dd8e58"
LOADCORE_RELOCATED_SHA256 = "6dc5211aaa0f0b2d20759223c1965405273f840cd9a62529c36546420f6b8fdf"


class LayoutError(RuntimeError):
    """Raised when locked firmware inputs do not match the reviewed layout."""


@dataclass(frozen=True)
class ModeRecord:
    index: int
    module_count: int
    mode_mask: int
    mode_id: int
    raw_words: tuple[int, ...]


@dataclass(frozen=True)
class ModuleRecord:
    index: int
    path_offset: int
    raw_words: tuple[int, ...]
    path: str
    flags: int


def u32(value: int) -> int:
    return value & 0xFFFFFFFF


def parse_int(value: str) -> int:
    return int(value, 0)


def hex32(value: int) -> str:
    return f"0x{u32(value):08x}"


def parse_protect(value: str) -> dict[str, int]:
    parts = value.split(":")
    if len(parts) != 3:
        raise argparse.ArgumentTypeError("protect entries must be addr:size:attr")
    try:
        address, size, attr = (parse_int(part) for part in parts)
    except ValueError as exc:
        raise argparse.ArgumentTypeError("protect entry fields must be integers") from exc
    if size <= 0:
        raise argparse.ArgumentTypeError("protect entry size must be nonzero")
    return {"address": address, "size": size, "attr": attr}


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def file_head_hex(path: Path, size: int = 16) -> str | None:
    if not path.is_file():
        return None
    with path.open("rb") as handle:
        return handle.read(size).hex()


def file_magic_label(path: Path) -> str:
    head = file_head_hex(path, 4)
    if head == "7f454c46":
        return "ELF"
    if head == "7e505350":
        return "~PSP"
    if head == "7e534345":
        return "~SCE"
    if head == "50534152":
        return "PSAR"
    if head == "00504250":
        return "PBP"
    return f"unknown:{head}" if head is not None else "missing"


def manifest_string(value: str) -> str:
    if any(ord(character) < 32 for character in value):
        raise LayoutError("control character in manifest string")
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def require_field(mapping: dict[str, Any], key: str, context: str) -> Any:
    if key not in mapping:
        raise LayoutError(f"pre-decrypt profile missing {context}.{key}")
    return mapping[key]


def load_predecrypt_profile(repo: Path, profile_path: Path | None = None) -> dict[str, Any]:
    path = (repo / (profile_path or PREDECRYPT_PROFILE_PATH)).resolve()
    if not path.is_file():
        raise LayoutError(f"missing pre-decrypt profile inventory: {path}")
    if path.stat().st_size != PREDECRYPT_PROFILE_SIZE or sha256_file(path) != PREDECRYPT_PROFILE_SHA256:
        raise LayoutError("pre-decrypt profile inventory does not match the pinned reviewed file digest")
    try:
        profile = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        raise LayoutError(f"malformed pre-decrypt profile inventory: {path}: {exc}") from exc

    if profile.get("schema") != "psprecomp.firmware661.predecrypt-profile.v1":
        raise LayoutError("unexpected pre-decrypt profile schema")
    provenance = require_field(profile, "provenance", "root")
    source_psar = require_field(provenance, "source_data_psar", "provenance")
    payload = require_field(provenance, "psar_payload", "provenance")
    pspdecrypt = require_field(provenance, "pspdecrypt", "provenance")
    contract = require_field(profile, "contract", "root")
    selected = require_field(profile, "selected_vsh_modules", "root")

    expected_pairs = [
        (source_psar, "size", DATA_PSAR_SIZE, "source_data_psar"),
        (source_psar, "sha256", DATA_PSAR_SHA256, "source_data_psar"),
        (source_psar, "first16", DATA_PSAR_PREFIX16, "source_data_psar"),
        (payload, "offset", hex(DATA_PSAR_PAYLOAD_OFFSET), "psar_payload"),
        (payload, "size", DATA_PSAR_PAYLOAD_SIZE, "psar_payload"),
        (payload, "sha256", DATA_PSAR_PAYLOAD_SHA256, "psar_payload"),
        (payload, "first16", DATA_PSAR_PAYLOAD_PREFIX16, "psar_payload"),
        (pspdecrypt, "tool_size", PSPDECRYPT_EXE_SIZE, "pspdecrypt"),
        (pspdecrypt, "tool_sha256", PSPDECRYPT_EXE_SHA256, "pspdecrypt"),
        (provenance, "locked_decrypted_profile_digest", LOCKED_PROFILE_DIGEST, "provenance"),
        (contract, "accepted_wrapper_magic", ["~PSP"], "contract"),
        (contract, "known_rejected_wrapper_magic", ["~SCE"], "contract"),
        (contract, "selected_mode_id", 2, "contract"),
        (contract, "selected_count", 61, "contract"),
    ]
    for mapping, key, expected, context in expected_pairs:
        actual = require_field(mapping, key, context)
        if actual != expected:
            raise LayoutError(f"pre-decrypt profile {context}.{key} changed: {actual!r}")
    if not isinstance(selected, list) or len(selected) != 61:
        raise LayoutError("pre-decrypt profile selected module inventory must contain 61 records")

    selected_paths: set[str] = set()
    for record in selected:
        for key in ("path", "source_index", "size", "sha256", "magic"):
            require_field(record, key, "selected_vsh_modules[]")
        if record["path"] in selected_paths:
            raise LayoutError(f"duplicate selected pre-decrypt module path: {record['path']}")
        selected_paths.add(record["path"])
        if record["magic"] != "~PSP":
            raise LayoutError(f"pre-decrypt profile contains non-wrapper module: {record['path']}")

    data_psar = (repo / DATA_PSAR_PATH).resolve()
    if (not data_psar.is_file() or data_psar.stat().st_size != DATA_PSAR_SIZE or
            sha256_file(data_psar) != DATA_PSAR_SHA256 or
            file_head_hex(data_psar) != DATA_PSAR_PREFIX16):
        raise LayoutError("source DATA.PSAR no longer matches the pre-decrypt profile provenance")
    data = data_psar.read_bytes()
    payload_bytes = data[DATA_PSAR_PAYLOAD_OFFSET:] if len(data) >= DATA_PSAR_PAYLOAD_OFFSET else b""
    if (data.find(b"PSAR") != DATA_PSAR_PAYLOAD_OFFSET or
            len(payload_bytes) != DATA_PSAR_PAYLOAD_SIZE or
            hashlib.sha256(payload_bytes).hexdigest() != DATA_PSAR_PAYLOAD_SHA256 or
            payload_bytes[:16].hex() != DATA_PSAR_PAYLOAD_PREFIX16):
        raise LayoutError("source DATA.PSAR payload no longer matches the pre-decrypt profile provenance")

    pspdecrypt_exe = (repo / PSPDECRYPT_EXE_PATH).resolve()
    if (not pspdecrypt_exe.is_file() or
            pspdecrypt_exe.stat().st_size != PSPDECRYPT_EXE_SIZE or
            sha256_file(pspdecrypt_exe) != PSPDECRYPT_EXE_SHA256):
        raise LayoutError("pspdecrypt.exe no longer matches the pre-decrypt profile provenance")

    profile["path"] = str(path)
    profile["sha256"] = PREDECRYPT_PROFILE_SHA256
    profile["size"] = PREDECRYPT_PROFILE_SIZE
    return profile


def verify_predecrypt_inputs(
    module_input_root: Path,
    modules: list[ModuleRecord],
    mode: ModeRecord,
    profile: dict[str, Any],
) -> dict[str, Any]:
    profile_by_path = {
        record["path"]: record
        for record in profile["selected_vsh_modules"]
    }
    selected_paths = [
        module.path
        for module in modules[:mode.module_count]
        if (module.flags & mode.mode_mask & 0xFFF) != 0
    ]
    if len(selected_paths) != len(profile_by_path):
        raise LayoutError("selected pspbtcnf module set no longer matches pre-decrypt profile")

    mismatches = []
    verified = []
    seen: set[str] = set()
    for module in modules[:mode.module_count]:
        if (module.flags & mode.mode_mask & 0xFFF) == 0:
            continue
        expected = profile_by_path.get(module.path)
        if expected is None:
            mismatches.append({"psp_path": module.path, "reason": "not present in pre-decrypt profile"})
            continue
        if expected["source_index"] != module.index:
            mismatches.append({
                "psp_path": module.path,
                "reason": "source index mismatch",
                "actual": module.index,
                "expected": expected["source_index"],
            })
            continue
        path = psp_path_to_host(module_input_root, module.path)
        if not path.is_file():
            mismatches.append({"psp_path": module.path, "reason": "missing selected input"})
            continue
        data = path.read_bytes()
        actual = {
            "psp_path": module.path,
            "source_index": module.index,
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
            "magic": file_magic_label(path),
        }
        expected_actual = {
            "psp_path": expected["path"],
            "source_index": expected["source_index"],
            "size": expected["size"],
            "sha256": expected["sha256"],
            "magic": expected["magic"],
        }
        if actual != expected_actual:
            mismatches.append({
                "psp_path": module.path,
                "reason": "size/sha256/magic mismatch",
                "actual": actual,
                "expected": expected_actual,
            })
            continue
        seen.add(module.path)
        verified.append(actual)

    missing_from_btcnf = sorted(set(profile_by_path) - seen)
    if missing_from_btcnf:
        mismatches.extend({"psp_path": path, "reason": "profile path not selected by pspbtcnf"} for path in missing_from_btcnf)

    return {
        "profile_path": profile["path"],
        "profile_sha256": profile["sha256"],
        "profile_size": profile["size"],
        "source_data_psar_sha256": profile["provenance"]["source_data_psar"]["sha256"],
        "psar_payload_sha256": profile["provenance"]["psar_payload"]["sha256"],
        "pspdecrypt_tool_sha256": profile["provenance"]["pspdecrypt"]["tool_sha256"],
        "locked_decrypted_profile_digest": profile["provenance"]["locked_decrypted_profile_digest"],
        "selected_verified_count": len(verified),
        "selected_mismatches": mismatches,
        "exact_selected_match": not mismatches and len(verified) == 61,
    }


def source_line_evidence(path: Path, patterns: list[str]) -> dict[str, Any]:
    if not path.is_file():
        return {"path": str(path), "present": False}
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    matches = []
    for number, line in enumerate(lines, start=1):
        if any(pattern in line for pattern in patterns):
            matches.append({"line": number, "text": line.strip()[:160]})
    return {"path": str(path), "present": True, "matches": matches}


def inventory_encrypted_module_sources(repo: Path, psardumper: Path) -> dict[str, Any]:
    data_psar = (repo / DATA_PSAR_PATH).resolve()
    extract_only_flash0 = (repo / EXTRACT_ONLY_FLASH0_PATH).resolve()
    profile_parity_path = (repo / EXTRACT_ONLY_PROFILE_PARITY_PATH).resolve()
    pspdecrypt_exe = (repo / PSPDECRYPT_EXE_PATH).resolve()
    psar_source = (repo / PSPDECRYPT_PSAR_SOURCE).resolve()
    main_source = (repo / PSPDECRYPT_MAIN_SOURCE).resolve()
    updater_candidates = []
    for name in ORIGINAL_UPDATER_CANDIDATE_NAMES:
        for root in [repo, repo.parent]:
            candidate = root / name
            if candidate.is_file():
                updater_candidates.append({
                    "path": str(candidate.resolve()),
                    "size": candidate.stat().st_size,
                    "sha256": sha256_file(candidate),
                    "magic": file_magic_label(candidate),
                })

    file_tables = []
    for name, expected_sha in sorted(PSARDUMPER_FILE_TABLE_SHA256.items()):
        path = (psardumper / name).resolve()
        record = {
            "path": str(path),
            "present": path.is_file(),
            "expected_sha256": expected_sha,
        }
        if path.is_file():
            data = path.read_bytes()
            record.update({
                "size": len(data),
                "sha256": sha256_file(path),
                "first16": data[:16].hex(),
                "references_sysmem": b"flash0:/kd/sysmem.prx" in data,
                "references_loadcore": b"flash0:/kd/loadcore.prx" in data,
            })
        file_tables.append(record)

    data_psar_record: dict[str, Any] = {
        "path": str(data_psar),
        "present": data_psar.is_file(),
        "expected_size": DATA_PSAR_SIZE,
        "expected_sha256": DATA_PSAR_SHA256,
        "expected_first16": DATA_PSAR_PREFIX16,
    }
    if data_psar.is_file():
        psar_data = data_psar.read_bytes()
        payload = psar_data[DATA_PSAR_PAYLOAD_OFFSET:] if len(psar_data) >= DATA_PSAR_PAYLOAD_OFFSET else b""
        data_psar_record.update({
            "size": len(psar_data),
            "sha256": sha256_file(data_psar),
            "first16": psar_data[:16].hex(),
            "magic": file_magic_label(data_psar),
            "psar_payload_offset": hex(DATA_PSAR_PAYLOAD_OFFSET) if psar_data.find(b"PSAR") == DATA_PSAR_PAYLOAD_OFFSET else None,
            "psar_payload_size": len(payload),
            "psar_payload_sha256": hashlib.sha256(payload).hexdigest() if payload else None,
            "psar_payload_first16": payload[:16].hex() if payload else None,
            "literal_magic_scan": {
                "~PSP": psar_data.find(b"~PSP"),
                "~SCE": psar_data.find(b"~SCE"),
                "ELF": psar_data.find(b"\x7fELF"),
                "PSAR": psar_data.find(b"PSAR"),
            },
            "pspdecrypt_extract_only_result": "whole file is rejected because it starts with a 512-byte prefix; DATA.PSAR[0x200:] is a valid PSAR payload",
        })

    extracted_samples = []
    for rel in ["kd/sysmem.prx", "kd/loadcore.prx", "vsh/module/vshmain.prx"]:
        path = extract_only_flash0 / rel
        record = {"path": str(path), "present": path.is_file()}
        if path.is_file():
            data = path.read_bytes()
            record.update({
                "size": len(data),
                "sha256": sha256_file(path),
                "first16": data[:16].hex(),
                "magic": file_magic_label(path),
            })
        extracted_samples.append(record)
    profile_parity: dict[str, Any] = {"path": str(profile_parity_path), "present": profile_parity_path.is_file()}
    if profile_parity_path.is_file():
        profile_parity.update(json.loads(profile_parity_path.read_text(encoding="utf-8")))
    predecrypt_profile_path = (repo / PREDECRYPT_PROFILE_PATH).resolve()
    predecrypt_profile: dict[str, Any] = {"path": str(predecrypt_profile_path), "present": predecrypt_profile_path.is_file()}
    if predecrypt_profile_path.is_file():
        try:
            profile = load_predecrypt_profile(repo)
            predecrypt_profile.update({
                "schema": profile["schema"],
                "profile": profile["profile"],
                "size": profile["size"],
                "sha256": profile["sha256"],
                "selected_count": profile["contract"]["selected_count"],
                "flash0_file_count": profile["contract"]["flash0_file_count"],
                "source_data_psar_sha256": profile["provenance"]["source_data_psar"]["sha256"],
                "psar_payload_sha256": profile["provenance"]["psar_payload"]["sha256"],
                "pspdecrypt_tool_sha256": profile["provenance"]["pspdecrypt"]["tool_sha256"],
                "locked_decrypted_profile_digest": profile["provenance"]["locked_decrypted_profile_digest"],
                "valid": True,
            })
        except LayoutError as exc:
            predecrypt_profile.update({"valid": False, "error": str(exc)})

    return {
        "data_psar": data_psar_record,
        "official_sony_661_eboot": {
            "url": OFFICIAL_661_EBOOT_URL,
            "available_over_http": True,
            "size": OFFICIAL_661_EBOOT_SIZE,
            "md5": OFFICIAL_661_EBOOT_MD5,
            "sha256": OFFICIAL_661_EBOOT_SHA256,
            "pbp_magic": "0x00504250",
            "psar_offset": hex(OFFICIAL_661_PBP_PSAR_OFFSET),
            "psar_payload_sha256": DATA_PSAR_PAYLOAD_SHA256,
            "provenance": "temporary download verified: official EBOOT.PBP PSAR section equals local DATA.PSAR[0x200:]",
        },
        "extract_only_flash0": {
            "path": str(extract_only_flash0),
            "present": extract_only_flash0.is_dir(),
            "source": "refs/pspdecrypt/pspdecrypt.exe -e -O ../dumps/firmware661/out_extract_only_from_DATA_PSAR_0x200 ../dumps/firmware661/DATA.from_0x200.PSAR",
            "provenance_file": str(extract_only_flash0.parent / "EXTRACTION_PROVENANCE.json"),
            "selected_manifest": str(extract_only_flash0.parent / "SELECTED_VSH_MODULES_ENCRYPTED.json"),
            "profile_parity": profile_parity,
            "predecrypt_profile": predecrypt_profile,
            "samples": extracted_samples,
        },
        "original_updater_candidates": updater_candidates,
        "psardumper_file_tables": file_tables,
        "file_table_module_numbers": {
            "flash0:/kd/sysmem.prx": "00481",
            "flash0:/kd/loadcore.prx": "00314",
        },
        "pspdecrypt": {
            "exe": {"path": str(pspdecrypt_exe), "present": pspdecrypt_exe.is_file()},
            "extract_only_contract": (
                "with a valid PBP or raw PSAR input, pspdecrypt -e -O writes PSAR-contained "
                "module bytes before pspDecryptPRX; these are the legitimate pre-decrypt "
                "~PSP buffers for reboot's validator. ~SCE is recognized but rejected by this raw boundary."
            ),
            "main_source": source_line_evidence(main_source, ["case PBP_MAGIC", "case PSAR_MAGIC", "psarOff", "pspDecryptPSAR"]),
            "psar_source": source_line_evidence(psar_source, ["extractOnly", "memcmp(data2, \"~PSP\"", "WriteFile(szDataPath", "Invalid PSAR magic"]),
        },
        "contract_status": "local_psar_payload_and_extract_only_wrappers_available",
        "required_next_step": (
            "run the producer with --module-input-root ../dumps/firmware661/out_extract_only_from_DATA_PSAR_0x200/F0 "
            "after verifying selected module paths have ~PSP magic and recorded SHA-256 values"
        ),
    }


def read_u32(data: bytes, offset: int) -> int:
    if offset < 0 or offset + 4 > len(data):
        raise LayoutError(f"truncated u32 at 0x{offset:x}")
    return struct.unpack_from("<I", data, offset)[0]


def read_instruction(data: bytes, address: int) -> int:
    offset = address - REBOOT_ENTRY
    if offset < 0 or offset + 4 > len(data):
        raise LayoutError(f"instruction address {hex32(address)} is outside reboot image")
    return read_u32(data, offset)


def sign_extend16(value: int) -> int:
    value &= 0xFFFF
    return value - 0x10000 if value & 0x8000 else value


def decode_lui_addiu_address(data: bytes, lui_address: int, addiu_address: int) -> dict[str, Any]:
    lui = read_instruction(data, lui_address)
    addiu = read_instruction(data, addiu_address)
    if (lui >> 26) != 0x0F:
        raise LayoutError(f"expected LUI at {hex32(lui_address)}, saw {hex32(lui)}")
    if (addiu >> 26) != 0x09:
        raise LayoutError(f"expected ADDIU at {hex32(addiu_address)}, saw {hex32(addiu)}")
    register = (lui >> 16) & 0x1F
    if ((addiu >> 21) & 0x1F) != register or ((addiu >> 16) & 0x1F) != register:
        raise LayoutError("LUI/ADDIU address pair does not reuse the same register")
    signed_low = sign_extend16(addiu)
    value = u32(((lui & 0xFFFF) << 16) + signed_low)
    return {
        "value": value,
        "lui_address": hex32(lui_address),
        "lui_word": hex32(lui),
        "addiu_address": hex32(addiu_address),
        "addiu_word": hex32(addiu),
        "signed_addiu_immediate": signed_low,
    }


def derive_bss_clear_bounds(reboot_data: bytes) -> dict[str, Any]:
    start = decode_lui_addiu_address(reboot_data, *BSS_CLEAR_START_PAIR)
    end = decode_lui_addiu_address(reboot_data, *BSS_CLEAR_END_PAIR)
    size = u32(end["value"] - start["value"])
    if end["value"] <= start["value"]:
        raise LayoutError("derived reboot BSS clear range is empty or inverted")
    return {
        "start": start,
        "end": end,
        "size": size,
        "evidence": "raw reboot words at 0x8860298c..0x8860299c compute memset start/end; ADDIU low halves are sign-extended",
    }


def read_c_string(data: bytes, offset: int, limit: int) -> str:
    if offset < 0 or offset >= limit or limit > len(data):
        raise LayoutError(f"string offset 0x{offset:x} is outside table")
    end = data.find(b"\0", offset, limit)
    if end < 0:
        raise LayoutError(f"unterminated string at 0x{offset:x}")
    try:
        return data[offset:end].decode("ascii")
    except UnicodeDecodeError as exc:
        raise LayoutError(f"non-ascii pspbtcnf string at 0x{offset:x}") from exc


def parse_pspbtcnf(data: bytes) -> tuple[list[ModeRecord], list[ModuleRecord]]:
    header = {
        "magic": read_u32(data, 0x00),
        "devkit": read_u32(data, 0x04),
        "mode_offset": read_u32(data, 0x10),
        "mode_count": read_u32(data, 0x14),
        "module_offset": read_u32(data, 0x20),
        "module_count": read_u32(data, 0x24),
        "string_offset": read_u32(data, 0x30),
        "end_offset": read_u32(data, 0x34),
    }
    if header != BTCNF_HEADER:
        raise LayoutError(f"unexpected pspbtcnf header: {header!r}")
    if len(data) != BTCNF_HEADER["end_offset"]:
        raise LayoutError(f"pspbtcnf size {len(data)} does not match end offset")

    modes: list[ModeRecord] = []
    for index in range(header["mode_count"]):
        offset = header["mode_offset"] + index * 0x20
        raw = struct.unpack_from("<8I", data, offset)
        if any(raw[3:]):
            raise LayoutError(f"mode {index} reserved words are nonzero")
        modes.append(ModeRecord(index, raw[0], raw[1], raw[2], raw))

    modules: list[ModuleRecord] = []
    for index in range(header["module_count"]):
        offset = header["module_offset"] + index * 0x20
        raw = struct.unpack_from("<8I", data, offset)
        path_offset = raw[0]
        path = read_c_string(
            data, header["string_offset"] + path_offset, header["end_offset"])
        if not path.startswith("/"):
            raise LayoutError(f"module {index} path is not absolute within flash0: {path}")
        modules.append(ModuleRecord(index, path_offset, raw, path, raw[2]))
    return modes, modules


def parse_elf32(path: Path) -> dict[str, Any]:
    data = path.read_bytes()
    if len(data) < 0x34 or data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise LayoutError(f"not an ELF32 little-endian file: {path}")
    entry = read_u32(data, 0x18)
    phoff = read_u32(data, 0x1C)
    phentsize = struct.unpack_from("<H", data, 0x2A)[0]
    phnum = struct.unpack_from("<H", data, 0x2C)[0]
    if phentsize != 32:
        raise LayoutError(f"unexpected program-header size for {path}: {phentsize}")
    phdrs = []
    for index in range(phnum):
        offset = phoff + index * phentsize
        if offset + phentsize > len(data):
            raise LayoutError(f"program header {index} exceeds {path}")
        fields = struct.unpack_from("<IIIIIIII", data, offset)
        phdrs.append({
            "index": index,
            "type": hex32(fields[0]),
            "file_offset": hex32(fields[1]),
            "virtual_address": hex32(fields[2]),
            "physical_address": hex32(fields[3]),
            "file_size": fields[4],
            "memory_size": fields[5],
            "flags": hex32(fields[6]),
            "alignment": hex32(fields[7]),
        })
    return {"entry_offset": hex32(entry), "program_headers": phdrs}


def psp_path_to_host(flash0: Path, psp_path: str) -> Path:
    parts = [part for part in psp_path.split("/") if part]
    if not parts or any(part in {".", ".."} for part in parts):
        raise LayoutError(f"unsafe pspbtcnf path: {psp_path}")
    return flash0.joinpath(*parts)


def selected_module_input_status(descriptors: list[dict[str, Any]]) -> dict[str, Any]:
    present = [descriptor for descriptor in descriptors if descriptor["buffer_address"]]
    missing = [descriptor["psp_path"] for descriptor in descriptors if not descriptor["buffer_address"]]
    bad_magic = [
        {"psp_path": descriptor["psp_path"], "magic": descriptor["raw_magic"]}
        for descriptor in present
        if descriptor["raw_magic"] != "~PSP"
    ]
    return {
        "selected_present_count": len(present),
        "selected_missing": missing,
        "selected_bad_magic": bad_magic,
        "all_selected_predecrypt_wrappers": not missing and not bad_magic,
    }


def align(value: int, alignment: int) -> int:
    return (value + alignment - 1) & ~(alignment - 1)


def descriptor_attr(flags: int, file_present: bool) -> tuple[int, list[str]]:
    evidence = ["uOFW reboot sub_71A8 descriptor rule"]
    if not file_present:
        return 0x80000000, evidence + ["file-open failure path marks descriptor attr bit 31 and zero size"]
    class_bits = flags & 0x00FF0000
    attr = 0
    if class_bits == 0x00010000:
        evidence.append("btcnf class 0x10000 maps to base attr 0")
    elif class_bits == 0x00020000:
        attr = 1
        evidence.append("btcnf class 0x20000 maps to base attr 1")
    elif class_bits == 0x00040000:
        attr = 3
        evidence.append("btcnf class 0x40000 maps to base attr 3")
    else:
        raise LayoutError(f"unsupported module class bits 0x{class_bits:05x} in flags 0x{flags:08x}")
    attr |= 0x100
    evidence.append("successful descriptor path ORs attr with 0x100")
    return attr, evidence


def validate_module_buffer_span(start: int, end: int, unknown24: int) -> None:
    """Reject staging that makes original Init cleanup wrap or erase buffers.

    Owned 6.61 Init instructions at0x1aa8-0x1ac8 select the lower cleanup path
    when unk24's low byte is zero and the first buffer is below 0x89000000.
    uOFW init.c:933-950 supports the control flow, but its older memory.h has
    a different cutoff; use the actual 6.61 LUI/ORI and LBU operands here.
    That path needs the entire packed span inside [0x88600000,0x88800000].
    Otherwise Init clears that whole interval, so buffers must be outside it.
    This is a producer input constraint, not a change to firmware or RAM access.
    """
    if not (0x88000000 <= start <= end <= 0x8A000000):
        raise LayoutError("module buffer packing is outside 01g K0 Main RAM")
    if start == end:
        return  # Missing-file structural recipes remain explicitly negative.
    if (unknown24 & 0xFF) == 0 and start < 0x89000000:
        if start < 0x88600000 or end > 0x88800000:
            raise LayoutError("module buffer packing makes Init cleanup wrap outside its reboot interval")
    elif start < 0x88800000 and end > 0x88600000:
        raise LayoutError("module buffer packing overlaps Init's unconditional reboot cleanup")


def derive_module_descriptors(
    flash0: Path,
    modules: list[ModuleRecord],
    mode: ModeRecord,
    *,
    btcnf_guest_address: int,
    descriptor_base: int,
    module_buffer_base: int,
    unknown24: int,
) -> list[dict[str, Any]]:
    descriptors: list[dict[str, Any]] = []
    cursor = module_buffer_base
    selected = modules[:mode.module_count]
    for module in selected:
        if (module.flags & mode.mode_mask & 0xFFF) == 0:
            continue
        host_path = psp_path_to_host(flash0, module.path)
        present = host_path.is_file()
        size = host_path.stat().st_size if present else 0
        digest = sha256_file(host_path) if present else None
        if present:
            buffer_address = cursor
            cursor = align(cursor + size, 0x40)
        else:
            buffer_address = 0
        attr, attr_evidence = descriptor_attr(module.flags, present)
        boot_data = 0
        if present and (module.flags & 0x00FF0000) == 0x00040000 and (unknown24 & 0xFF) == 0:
            boot_data = 528
        descriptor_address = descriptor_base + len(descriptors) * 0x20
        descriptors.append({
            "source_index": module.index,
            "descriptor_address": hex32(descriptor_address),
            "psp_path": module.path,
            "path_pointer": hex32(btcnf_guest_address + BTCNF_HEADER["string_offset"] + module.path_offset),
            "raw_path": str(host_path),
            "raw_sha256": digest,
            "raw_size": size,
            "raw_magic": file_magic_label(host_path) if present else "missing",
            "raw_input_contract": (
                "valid pre-decrypt ~PSP wrapper for reboot loadModule"
                if file_magic_label(host_path) == "~PSP"
                else "known negative for reboot pre-decrypt producer when raw_magic is not ~PSP; reboot's validator rejects ~SCE and decrypted ELF here"
            ) if present else "missing Flash0 input",
            "buffer_address": hex32(buffer_address) if present else None,
            "buffer_size": size,
            "btcnf_flags": hex32(module.flags),
            "attr": hex32(attr),
            "boot_data": boot_data,
            "arg_size": 0,
            "arg_part_id": 0,
            "field_sources": {
                "+0x00": "btcnf string pointer rewritten by reboot parser; pspbtcnf buffer is cleared after parse",
                "+0x04": "module buffer loaded by reboot sub_5204 from local Flash0 path",
                "+0x08": "module byte size reported by reboot sub_5204; zero on open/load failure",
                "+0x0c": "zero from parser; descriptor 0 overwritten with reboot_info.memBase by sub_4FB4; descriptor 1 overwritten after SysMem returns",
                "+0x10": "; ".join(attr_evidence),
                "+0x14": "zero except 0x210 for class 0x40000 when reboot_info byte +0x18 is zero",
                "+0x18": "zero from reboot parser",
                "+0x1c": "zero from reboot parser",
            },
        })
    validate_module_buffer_span(module_buffer_base, cursor, unknown24)
    return descriptors


def option_words(fields: dict[int, int]) -> list[dict[str, Any]]:
    rows = []
    for offset in range(0, 0x80, 4):
        rows.append({"offset": hex(offset), "value": hex32(fields.get(offset, 0))})
    return rows


def sourced_option_words(sources: dict[int, dict[str, str]]) -> list[dict[str, Any]]:
    rows = []
    for offset in range(0, 0x80, 4):
        row: dict[str, Any] = {"offset": hex(offset)}
        if offset in sources:
            row.update(sources[offset])
        else:
            row["source"] = "zero unless written by guest SysMem callback"
        rows.append(row)
    return rows


def build_recipe(args: argparse.Namespace) -> dict[str, Any]:
    repo = Path(args.repo_root).resolve()
    flash0 = (repo / FLASH0_PATH).resolve()
    module_input_kind = getattr(args, "module_input", "decrypted")
    if getattr(args, "module_input_root", None):
        module_input_root = Path(args.module_input_root).resolve()
        module_input_kind = "custom"
    elif module_input_kind == "encrypted":
        module_input_root = (repo / EXTRACT_ONLY_FLASH0_PATH).resolve()
    else:
        module_input_root = flash0
    reboot = (repo / REBOOT_PATH).resolve()
    profile = (repo / PROFILE_PATH).resolve()
    btcnf = flash0 / "kd" / "pspbtcnf.bin"
    sysmem = flash0 / "kd" / "sysmem.prx"
    loadcore = flash0 / "kd" / "loadcore.prx"

    if not profile.is_file():
        raise LayoutError(f"missing profile: {profile}")
    profile_json = json.loads(profile.read_text(encoding="utf-8"))
    if profile_json.get("model_generation") != "01g" or profile_json.get("ram_size_bytes") != 0x02000000:
        raise LayoutError("profile is not the locked 01g 32 MiB machine profile")

    if not reboot.is_file() or reboot.stat().st_size != REBOOT_SIZE or sha256_file(reboot) != REBOOT_SHA256:
        raise LayoutError("local reboot image differs from the reviewed 01g/6.61 input")
    reboot_data = reboot.read_bytes()
    reboot_words = list(struct.unpack_from("<7I", reboot_data, 0))
    if reboot_words != REBOOT_PREFIX_WORDS:
        raise LayoutError("reboot entry prefix changed")
    bss_clear = derive_bss_clear_bounds(reboot_data)
    local_reboot = dict(LOCAL_REBOOT)
    local_reboot["bss_clear_start"] = bss_clear["start"]["value"]
    local_reboot["bss_clear_end"] = bss_clear["end"]["value"]
    for path, expected in [(btcnf, PSPBTCNF_SHA256), (sysmem, SYSMEM_SHA256), (loadcore, LOADCORE_SHA256)]:
        if not path.is_file() or sha256_file(path) != expected:
            raise LayoutError(f"unexpected firmware input identity: {path}")
    encrypted_source_inventory = inventory_encrypted_module_sources(repo, reboot.parent)

    modes, modules = parse_pspbtcnf(btcnf.read_bytes())
    matches = [mode for mode in modes if mode.mode_id == args.mode_id]
    if len(matches) != 1:
        raise LayoutError(f"mode id {args.mode_id} not found uniquely")
    mode = matches[0]
    predecrypt_profile: dict[str, Any] | None = None
    predecrypt_binding: dict[str, Any] | None = None
    if module_input_kind in {"encrypted", "custom"}:
        predecrypt_profile = load_predecrypt_profile(repo, getattr(args, "predecrypt_profile", None))
        predecrypt_binding = verify_predecrypt_inputs(module_input_root, modules, mode, predecrypt_profile)
        if not predecrypt_binding["exact_selected_match"]:
            raise LayoutError(
                "selected encrypted module input root does not match the pinned "
                "01g/6.61 pre-decrypt profile inventory")

    boot_random = u32(args.reboot_a3 + args.cp0_count)
    if args.protect:
        raise LayoutError("nonempty protect entries are not enabled for the 0x88605088 boundary until reboot sub_4f48/sub_28d0 stride normalization is derived")
    protect_address = args.protect_address
    protect_entries: list[dict[str, Any]] = []
    btcnf_data = btcnf.read_bytes()
    # Local 6.61 01g pspbtcnf's string pool has a leading sentinel NUL.
    # The selected mode's config-file offset is zero; the audited reboot path
    # treats that as the first real string in this firmware table.
    config_mode_string_offset = BTCNF_HEADER["string_offset"] + mode.raw_words[3] + 1
    config_mode_string = read_c_string(
        btcnf_data, config_mode_string_offset, BTCNF_HEADER["end_offset"])
    reboot_info = {
        "+0x00 memBase": args.mem_base,
        "+0x04 memSize": args.mem_size,
        "+0x08 loadedModules": 0,
        "+0x0c numModules": None,
        "+0x10 startAddr": STRUCT_LAYOUT["boot_module_descriptors"],
        "+0x14 endAddr": None,
        "+0x18 unknown24": args.unknown24,
        "+0x1c numProtects": len(protect_entries),
        "+0x20 protects": protect_address if protect_entries else 0,
        "+0x2c model": args.model,
        "+0x30 buildVersion": args.build_version,
        "+0x38 configFile": STRUCT_LAYOUT["config_file_destination"],
        "+0x3c bootMode": args.mode_id,
        "+0x40 dipsLo": args.dips_lo,
        "+0x44 dipsHi": args.dips_hi,
        "+0x48 unknown72": 0,
        "+0x4c unknown76": 0,
        "+0x50 cpTime": args.cp_time,
    }

    descriptors = derive_module_descriptors(
        module_input_root,
        modules,
        mode,
        btcnf_guest_address=STRUCT_LAYOUT["cleared_pspbtcnf_buffer"],
        descriptor_base=STRUCT_LAYOUT["boot_module_descriptors"],
        module_buffer_base=STRUCT_LAYOUT["module_buffer_base"],
        unknown24=args.unknown24,
    )
    module_input_status = selected_module_input_status(descriptors)
    module_buffers_known_negative = not module_input_status["all_selected_predecrypt_wrappers"]
    module_input_contract_status = (
        "format_and_provenance_valid_predecrypt_module_inputs_available"
        if predecrypt_binding is not None and predecrypt_binding["exact_selected_match"]
        else encrypted_source_inventory["contract_status"]
    )
    reboot_info["+0x0c numModules"] = len(descriptors)
    reboot_info["+0x14 endAddr"] = STRUCT_LAYOUT["boot_module_descriptors"] + len(descriptors) * 0x20

    descriptor0_patch = args.mem_base
    descriptor1_patch = "produced by SysMem through loadCoreOpt+0x28 before LoadCore loadModule call"
    sysmem_fields = {
        0x04: args.mem_base,
        0x08: 0,
        0x0C: 3,
        0x10: 6,
        0x14: args.model,
        0x18: args.mode_id,
        0x3C: u32(args.dips_lo | args.dips_mask_lo),
        0x40: u32(args.dips_hi | args.dips_mask_hi),
        0x44: args.cp_time,
        0x48: len(protect_entries),
        0x4C: protect_address if protect_entries else 0,
        0x50: local_reboot["put_char_to_uart4"],
        0x54: next(item["raw_size"] for item in descriptors if item["psp_path"] == "/kd/loadcore.prx"),
        0x58: local_reboot["loadcore_opt"],
        0x60: args.mem_size,
        0x64: boot_random,
    }
    loadcore_fields_before = {}
    loadcore_fields_after_sysmem = {0x30: boot_random}
    loadcore_static_patches_after_type1_parse = {
        0x40: {
            "source": "LoadCore PRX import-table address parsed into reboot ElfInfo+0x78 by sub_5d0c",
            "value": "guest-produced",
        },
        0x44: {
            "source": "LoadCore PRX import-table byte size parsed into reboot ElfInfo+0x7c by sub_5d0c",
            "value": "guest-produced",
        },
        0x4C: {
            "source": "reboot loadModule(type=1) stores address of ElfInfo[0]",
            "value": hex32(local_reboot["elf_info_workspace"]),
        },
        0x50: {
            "source": "reboot loadModule(type=1) stores address of ElfInfo[1]",
            "value": hex32(local_reboot["elf_info_workspace"] + 0xC0),
        },
        0x54: {"source": "static reboot callback compare_subtype", "value": hex32(0x88601844)},
        0x58: {"source": "static reboot callback compare_latest_subtype", "value": hex32(0x88601858)},
        0x5C: {"source": "static reboot callback set_mask_function", "value": hex32(0x8860178C)},
        0x64: {"source": "static reboot callback get_length_function", "value": hex32(0x88600D3C)},
        0x68: {"source": "static reboot callback prepare_get_length_function", "value": hex32(0x88601620)},
    }
    sysmem_prx_evidence = "01g/6.61 SysMem PRX; relocate in memory with prx-loader reboot dialect; flat digest is concatenated relocated segment bytes"
    loadcore_prx_evidence = "01g/6.61 LoadCore PRX; relocate in memory with prx-loader reboot dialect; flat digest is concatenated relocated segment bytes"
    sysmem_prx_manifest = (
        f"prx {hex32(SYSMEM_LOAD_ADDRESS)} {sysmem.stat().st_size} {SYSMEM_SHA256} "
        f"{manifest_string(sysmem.as_posix())} {manifest_string(sysmem_prx_evidence)} "
        f"reboot {SYSMEM_RELOCATED_SHA256}"
    )
    loadcore_prx_manifest = (
        f"prx {hex32(LOADCORE_LOAD_ADDRESS)} {loadcore.stat().st_size} {LOADCORE_SHA256} "
        f"{manifest_string(loadcore.as_posix())} {manifest_string(loadcore_prx_evidence)} "
        f"reboot {LOADCORE_RELOCATED_SHA256}"
    )

    return {
        "schema": "psprecomp.boot-layout.v1",
        "recipe": "01g-661-reboot-sysmem-loadcore-producer-v1",
        "beads_issue": "beads-ditz",
        "enabled_as_default": False,
        "review_status": "structural_pending_runtime_boundary_input_installation",
        "purpose": "pre-kernel handoff to local reboot's SysMem/LoadCore producer after pspbtcnf/module descriptor preparation",
        "locked_inputs": {
            "profile": {"path": str(profile), "model_generation": "01g", "ram_size_bytes": profile_json["ram_size_bytes"]},
            "reboot": {"path": str(reboot), "address": hex32(REBOOT_ENTRY), "size": REBOOT_SIZE, "sha256": REBOOT_SHA256},
            "pspbtcnf": {"path": str(btcnf), "size": len(btcnf.read_bytes()), "sha256": PSPBTCNF_SHA256, "header": {k: hex32(v) if k.endswith("offset") or k == "magic" or k == "devkit" else v for k, v in BTCNF_HEADER.items()}},
            "sysmem": {"path": str(sysmem), "size": sysmem.stat().st_size, "sha256": SYSMEM_SHA256, "magic": file_magic_label(sysmem), "elf": parse_elf32(sysmem)},
            "loadcore": {"path": str(loadcore), "size": loadcore.stat().st_size, "sha256": LOADCORE_SHA256, "magic": file_magic_label(loadcore), "elf": parse_elf32(loadcore)},
            "module_input_root": {
                "path": str(module_input_root),
                "kind": module_input_kind,
                "default_decrypted_flash0": module_input_root == flash0,
                "selected_module_status": module_input_status,
                "predecrypt_profile_binding": predecrypt_binding,
            },
        },
        "module_input_contract": {
            "consumer": "reboot loadModule pre-decrypt validator at/after local 0x88606048",
            "accepted_wrappers": ["~PSP"],
            "known_rejected_wrappers": ["~SCE"],
            "module_input_root": str(module_input_root),
            "module_input_kind": module_input_kind,
            "default_flash0_out_tree": "decrypted ELF PRX files from PSARDUMPER/pspdecrypt normal extraction",
            "current_raw_elf_module_buffers_known_negative": module_buffers_known_negative,
            "selected_module_status": module_input_status,
            "predecrypt_profile_binding": predecrypt_binding,
            "observed_negative_frontier": {
                "recipe": "reboot-producer",
                "retired_instructions": 468,
                "reset_error": "0x80020148",
                "reset_branch_pc": "0x886055b8",
                "first_failure_pc": "0x886056d0",
                "first_failure_address": "0xbc100040",
                "cause": "descriptor 0 points to decrypted ELF SysMem bytes (0x464c457f) where reboot expects an encrypted ~PSP wrapper",
            },
            "valid_predecrypt_input_status": module_input_contract_status,
            "crypto_frontier": {
                "status": "format_valid_wrappers_reach_pre_KIRK_cache_maintenance_cmd8_contract_unresolved",
                "observed_frontier_with_config_0x480": {
                    "retired_instructions": 4128,
                    "pc": "0x88600b30",
                    "word": "0xbcf40000",
                    "cause": "CACHE selector/geometry/cross-agent behavior is pending HW-CACHE-001/HW-CACHE-002",
                },
                "next_crypto_contract_from_root_trace": {
                    "kirk_command": "CMD8",
                    "a2": "0x00000008",
                    "call_source": "reboot 0x88606130 -> 0x886061b0 callbacks -> 0x886061e8 JALR global 0x88612b8c = 0x88601620; callback copies ~PSP header bytes 0x80..0x14f xor constants before 0x886015c4/0x88600b10",
                },
                "constraint": "do not synthesize console-unique keys, fake CMD8 success, or treat wrapper-format validity as proven canonical crypto validity",
            },
            "required_next_step": (
                "use this verified module_input_root for an opt-in producer run through the next real crypto/cache frontier"
                if predecrypt_binding is not None and predecrypt_binding["exact_selected_match"]
                else encrypted_source_inventory["required_next_step"]
            ),
        },
        "available_encrypted_sources": encrypted_source_inventory,
        "raw_reboot_derivations": {
            "bss_clear": {
                "start": hex32(bss_clear["start"]["value"]),
                "end": hex32(bss_clear["end"]["value"]),
                "size": hex32(bss_clear["size"]),
                "start_decode": bss_clear["start"],
                "end_decode": bss_clear["end"],
                "evidence": bss_clear["evidence"],
            },
            "config_file_destination": {
                "address": hex32(STRUCT_LAYOUT["config_file_destination"]),
                "copied_mode_string": config_mode_string,
                "pspbtcnf_string_offset": hex32(config_mode_string_offset),
                "mode_config_offset_word": hex32(mode.raw_words[3]),
                "string_pool_leading_sentinel": btcnf_data[BTCNF_HEADER["string_offset"]] == 0,
                "caller_words_0x88604fb8_0x88604fc8": [hex32(read_instruction(reboot_data, address)) for address in range(0x88604FB8, 0x88604FCC, 4)],
                "copy_path_words_0x886071d4_0x88607450": [hex32(read_instruction(reboot_data, address)) for address in [0x886071D4, 0x8860720C, 0x88607244, 0x88607440, 0x8860744C]],
                "evidence": "raw caller passes a3=0x88613370 at 0x88604fb8/0x88604fbc; pspbtcnf parser copies the selected mode string there and stores that pointer at reboot_info+0x38; local pspbtcnf string pool starts with a sentinel NUL and the first real string is used for selected mode offset zero",
            },
        },
        "entry": {
            "address": hex32(local_reboot["sysmem_loadcore_producer_entry"]),
            "kind": "reboot_sysmem_loadcore_producer",
            "gpr": {"4": hex32(STRUCT_LAYOUT["reboot_info"]), "5": hex32(boot_random)},
            "stack_pointer": hex32(args.stack_pointer),
            "return_address": None,
            "return_address_evidence": "sub_4FB4 success path enters LoadCore and is not expected to return; SysMem callback return is handled by real nested reboot loadModule frames created after this entry",
        },
        "struct_layout": {k: hex32(v) for k, v in STRUCT_LAYOUT.items()},
        "local_reboot_store_destinations": {k: hex32(v) for k, v in local_reboot.items()},
        "boundary_prerequisite_audit": {
            "required_before_entry_0x88605088": [
                {
                    "kind": "zeroed_reboot_bss",
                    "guest_range": {
                        "start": hex32(local_reboot["bss_clear_start"]),
                        "end_exclusive": hex32(local_reboot["bss_clear_end"]),
                        "size": hex32(bss_clear["size"]),
                    },
                    "source": "same raw reboot memset operands used at 0x8860298c..0x886029a0",
                },
                {
                    "kind": "reboot_info_pointer",
                    "register": "a0",
                    "value": hex32(STRUCT_LAYOUT["reboot_info"]),
                    "source": "synthetic pre-kernel structure equivalent to reboot_info after pspbtcnf parsing",
                },
                {
                    "kind": "boot_random",
                    "register": "a1",
                    "value": hex32(boot_random),
                    "source": "u32(reboot_a3 + CP0 Count) sampled before sub_4FB4",
                },
                {
                    "kind": "dips_mask_globals",
                    "writes": [
                        {"address": hex32(local_reboot["dips_mask_lo_global"]), "value": hex32(args.dips_mask_lo)},
                        {"address": hex32(local_reboot["dips_mask_hi_global"]), "value": hex32(args.dips_mask_hi)},
                    ],
                    "source": "explicit external seeds for globals read at 0x886050fc..0x88605108; zero is the BSS default when reboot's 0x40000000 path is not taken",
                },
                {
                    "kind": "reset_vector_info_global",
                    "writes": [
                        {"address": hex32(local_reboot["reset_vector_info_global"]), "value": hex32(STRUCT_LAYOUT["reboot_info"])},
                        {"address": hex32(local_reboot["reset_vector_addr_global"]), "value": hex32(0)},
                    ],
                    "source": "required for reboot failure/reset paths that reload resetVectorInfo before copying the reset stub",
                },
                {
                    "kind": "loader_callback_globals",
                    "writes": [
                        {
                            "name": item["name"],
                            "address": hex32(item["global_address"]),
                            "value": hex32(item["value"]),
                            "setter": hex32(item["setter"]),
                        }
                        for item in CALLBACK_GLOBALS
                    ],
                    "source": "same stores made by the pspbtcnf load path at 0x88604f64..0x88604f9c before 0x88605088",
                },
                {
                    "kind": "raw_module_buffers",
                    "source": "descriptor +0x04/+0x08 entries must reference pre-decrypt Flash0 module wrapper bytes installed at their planned buffer addresses; the current out/F0 files are decrypted ELF and are retained only as a known-negative regression for this boundary",
                },
            ],
            "not_proven_by_helper": [
                "The helper validates raw-input identities and structural derivations; it does not prove that explicit external seeds match hardware.",
                "The helper does not execute 0x88605088 or validate callback side effects; native runtime installation and interpreter execution must do that.",
            ],
        },
        "seed_inputs": {
            "mem_base": {"value": hex32(args.mem_base), "kind": "profile-derived kernel virtual base"},
            "mem_size": {"value": hex32(args.mem_size), "kind": "profile-derived 01g RAM size"},
            "model": {"value": args.model, "kind": "profile-derived PSP-1000 model id"},
            "mode_id": {"value": args.mode_id, "kind": "selected pspbtcnf boot mode"},
            "dips_lo": {"value": hex32(args.dips_lo), "kind": "explicit external seed"},
            "dips_hi": {"value": hex32(args.dips_hi), "kind": "explicit external seed"},
            "dips_mask_lo": {"value": hex32(args.dips_mask_lo), "kind": "explicit external seed for reboot mask globals"},
            "dips_mask_hi": {"value": hex32(args.dips_mask_hi), "kind": "explicit external seed for reboot mask globals"},
            "build_version": {"value": hex32(args.build_version), "kind": "explicit external seed for reboot_info+0x30"},
            "cp_time": {"value": hex32(args.cp_time), "kind": "explicit external seed for reboot_info+0x50"},
            "reboot_a3": {"value": hex32(args.reboot_a3), "kind": "explicit external seed"},
            "cp0_count_at_sub_4fb4": {"value": hex32(args.cp0_count), "kind": "explicit external seed"},
            "boot_random": {"value": hex32(boot_random), "kind": "u32(reboot_a3 + CP0 Count)"},
            "protect_entries": {"value": protect_entries, "kind": "explicit external seed; empty means no IPL-provided protected blocks"},
        },
        "reboot_info_fields": {name: (hex32(value) if isinstance(value, int) else value) for name, value in reboot_info.items()},
        "expected_reboot_store_map": {
            "sysMemOpt_address": hex32(LOCAL_REBOOT["sysmem_opt"]),
            "sysMemOpt_words_before_SysMem_callback": option_words(sysmem_fields),
            "loadCoreOpt_address": hex32(LOCAL_REBOOT["loadcore_opt"]),
            "loadCoreOpt_words_before_SysMem_callback": option_words(loadcore_fields_before),
            "loadCoreOpt_words_after_SysMem_return_before_LoadCore_loadModule": option_words(loadcore_fields_after_sysmem),
            "loadCoreOpt_reboot_static_patches_after_LoadCore_parse": sourced_option_words(
                loadcore_static_patches_after_type1_parse),
            "loadCoreOpt_guest_produced_by_SysMem_callback": "SysMem receives sysMemOpt+0x58 as SysMemThreadConfig and fills export libraries, allocation callbacks, initThreadStack, Kprintf, and loadCoreAddr before returning to reboot; the helper records these as guest-produced, not host-fabricated.",
            "descriptor_patches": [
                {"descriptor_index": 0, "offset": "+0x0c", "value": hex32(descriptor0_patch), "source": "sub_4FB4 writes reboot_info.memBase for SysMem loadModule"},
                {"descriptor_index": 1, "offset": "+0x0c", "value": descriptor1_patch, "source": "sub_4FB4 copies loadCoreOpt+0x28 after SysMem fills threadConf"},
            ],
        },
        "pspbtcnf_modes": [{"index": m.index, "module_count": m.module_count, "mode_mask": hex32(m.mode_mask), "mode_id": m.mode_id} for m in modes],
        "selected_mode": {"index": mode.index, "mode_id": mode.mode_id, "mode_mask": hex32(mode.mode_mask), "scanned_module_count": mode.module_count, "selected_descriptor_count": len(descriptors)},
        "boot_module_descriptors": descriptors,
        "protect_entries": protect_entries,
        "native_runtime_integration_record_v1": {
            "schema": "psprecomp.native-boot-inputs.v1",
            "records": [
                {"kind": "raw_image", "guest_address": hex32(REBOOT_ENTRY), "path": str(reboot), "sha256": REBOOT_SHA256, "size": REBOOT_SIZE},
                {"kind": "generated_struct_layout", "source": "psprecomp.boot-layout.v1", "guest_ranges": [
                    {"name": "reboot_info", "address": hex32(STRUCT_LAYOUT["reboot_info"]), "size": 0x1000},
                    {"name": "config_file_destination", "address": hex32(STRUCT_LAYOUT["config_file_destination"]), "size": 0x100, "copied_mode_string": config_mode_string},
                    {"name": "cleared_pspbtcnf_buffer", "address": hex32(STRUCT_LAYOUT["cleared_pspbtcnf_buffer"]), "size": BTCNF_HEADER["end_offset"]},
                    {"name": "boot_module_descriptors", "address": hex32(STRUCT_LAYOUT["boot_module_descriptors"]), "size": len(descriptors) * 0x20},
                    {"name": "protect_entries", "address": hex32(protect_address), "size": 0, "enabled": False, "blocked_on": "reboot sub_4f48/sub_28d0 protect stride normalization audit"},
                ]},
                {"kind": "zero_fill", "guest_address": hex32(local_reboot["bss_clear_start"]), "size": bss_clear["size"], "evidence": "raw reboot BSS clear range derived from signed LUI/ADDIU pairs"},
                {"kind": "generated_word_writes", "source": "boundary_prerequisite_audit", "writes": [
                    {"address": hex32(local_reboot["dips_mask_lo_global"]), "value": hex32(args.dips_mask_lo)},
                    {"address": hex32(local_reboot["dips_mask_hi_global"]), "value": hex32(args.dips_mask_hi)},
                    {"address": hex32(local_reboot["reset_vector_info_global"]), "value": hex32(STRUCT_LAYOUT["reboot_info"])},
                    {"address": hex32(local_reboot["reset_vector_addr_global"]), "value": hex32(0)},
                    *[
                        {"address": hex32(item["global_address"]), "value": hex32(item["value"])}
                        for item in CALLBACK_GLOBALS
                    ],
                ]},
                {"kind": "flash0_module_buffers", "source": "boot_module_descriptors", "known_negative": module_buffers_known_negative, "input_format": "verified ~PSP wrappers" if not module_buffers_known_negative else "decrypted ELF from current out/F0 tree", "expected_by_reboot": "~PSP wrapper bytes", "known_rejected_source_class": "~SCE", "copy_policy": "runtime reads original raw_path, verifies raw_sha256, installs bytes in memory; helper writes no copies"},
            ],
        },
        "isolated_debug_prx_records_v1": [
            {"kind": "prx", "manifest_line": sysmem_prx_manifest, "path": str(sysmem), "raw_size": sysmem.stat().st_size, "raw_sha256": SYSMEM_SHA256, "dialect": "reboot", "load_address": hex32(SYSMEM_LOAD_ADDRESS), "entry": hex32(SYSMEM_ENTRY), "expected_flat_segment_sha256": SYSMEM_RELOCATED_SHA256, "expected_digest_convention": "sha256(flat concatenation of psprecomp::baremetal::PrxImage::load segment byte vectors in segment order)", "producer_recipe_usage": "isolated debug only; do not preinstall for the 0x88605088 reboot producer path"},
            {"kind": "prx", "manifest_line": loadcore_prx_manifest, "path": str(loadcore), "raw_size": loadcore.stat().st_size, "raw_sha256": LOADCORE_SHA256, "dialect": "reboot", "load_address": hex32(LOADCORE_LOAD_ADDRESS), "entry": hex32(LOADCORE_ENTRY), "expected_flat_segment_sha256": LOADCORE_RELOCATED_SHA256, "expected_digest_convention": "sha256(flat concatenation of psprecomp::baremetal::PrxImage::load segment byte vectors in segment order)", "producer_recipe_usage": "isolated debug only; do not preinstall for the 0x88605088 reboot producer path"},
        ],
        "constraints": [
            "Nonempty protect entries are rejected until reboot sub_4f48/sub_28d0 protect stride normalization is derived for this boundary.",
            "No post-decryption RAM snapshot or Jpcsp HLE kernel object state is consumed.",
            "The SysMem callback return is handled only when entering the reboot producer at 0x88605088; a direct SysMem-entry recipe must additionally derive the nested reboot loadModule/sub_4FB4 stack frames.",
            "Native PRX records are isolated-debug records only for this recipe; preinstalling relocated SysMem/LoadCore would bypass the real reboot loadModule path and can be overwritten by it.",
            "The current reboot-producer module buffers are decrypted ELF files and intentionally reproduce reboot's 0x80020148 validator failure; they are not a valid pre-decrypt SysMem handoff producer input.",
            "No synthetic ~PSP wrapper may be generated for this boundary without deriving the full wrapper contract; the next valid producer input must come from original updater/PSAR extraction-only output or a proven later post-crypto boundary. ~SCE remains a recognized but rejected source class for this raw validator.",
            "Recovered extraction-only ~PSP wrappers are admitted only after exact pre-decrypt profile hash binding; this proves wrapper provenance and reboot validator format, not pre-KIRK cache behavior or device-personalized KIRK CMD8 success.",
        ],
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--output", type=Path, help="Write recipe JSON to this path; stdout is used when omitted")
    parser.add_argument("--module-input-root", type=Path,
                        help="Optional Flash0 root containing pre-decrypt ~PSP module buffers; defaults to decrypted out/F0 for the known-negative regression")
    parser.add_argument("--module-input", choices=["decrypted", "encrypted"], default="decrypted",
                        help="Select decrypted out/F0 known-negative buffers or the recovered extraction-only encrypted wrapper root")
    parser.add_argument("--predecrypt-profile", type=Path, default=PREDECRYPT_PROFILE_PATH,
                        help="Pinned 01g/6.61 pre-decrypt module inventory used to admit encrypted/custom roots")
    parser.add_argument("--mem-base", type=parse_int, default=0x88000000)
    parser.add_argument("--mem-size", type=parse_int, default=0x02000000)
    parser.add_argument("--model", type=parse_int, default=0)
    parser.add_argument("--mode-id", type=parse_int, default=2)
    parser.add_argument("--unknown24", type=parse_int, default=0)
    parser.add_argument("--dips-lo", type=parse_int, default=0)
    parser.add_argument("--dips-hi", type=parse_int, default=0)
    parser.add_argument("--dips-mask-lo", type=parse_int, default=0)
    parser.add_argument("--dips-mask-hi", type=parse_int, default=0)
    parser.add_argument("--build-version", type=parse_int, default=0x06060110)
    parser.add_argument("--cp-time", type=parse_int, default=0)
    parser.add_argument("--reboot-a3", type=parse_int, default=0)
    parser.add_argument("--cp0-count", type=parse_int, default=0)
    parser.add_argument("--stack-pointer", type=parse_int, default=0x887FFFC0)
    parser.add_argument("--protect-address", type=parse_int, default=0)
    parser.add_argument("--protect", type=parse_protect, action="append", default=[], help="Rejected for this boundary until protect stride normalization is derived")
    args = parser.parse_args()
    recipe = build_recipe(args)
    text = json.dumps(recipe, indent=2, sort_keys=True) + "\n"
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(text, encoding="utf-8", newline="\n")
    else:
        print(text, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
