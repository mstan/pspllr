#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Validate a pair of complete callback-probe BSS snapshots and module maps."""

from __future__ import annotations

import argparse
import copy
import hashlib
import json
import struct
import sys
from pathlib import Path
from typing import Any


PACKAGE = Path(__file__).resolve().parents[1]
SOURCE_PINS = {
    "callback_probe.c": "b12b401666e17d3b41fc842c323348885e37271c8457895a64a88aade778fe2a",
    "callback_entry.S": "8a6b341f8f8a783f783f58971e81dc79b8c583d264eb1a1ada78dd9955e5b155",
    "exports.exp": "00fe5d98b6d45b2845ea9e408e03c65e2428d2dd7bf5b01e1534ba9388baf22a",
    "host/host_test.c": "829d56f010f83ddfe5afd0629abfefb647b4ef753288147dd565957cf2747681",
    "host/include/pspkernel.h": "7c75b63a5d4fb4150465704cefc93072081a139ca92076b867ab0f3dae4b619e",
    "host/include/pspthreadman.h": "18c09e821f996b1568460e65426c1514620e1f7e554a25a997c88b3034aed9c6",
    "host/include/pspmoduleinfo.h": "cc52b1a73d68f42cfda841fa894c61996045149a384430cfcc13c26da5b7a612",
}
EXPECTED_ELF_SHA256 = "5d438e9ce116f0940dfa33a7e02ab3ff86a81f2efa0f9db735b09a792edd46bb"
EXPECTED_PRX_SHA256 = "05dde2c5a13a55b31d0235711aecb0d8ed0c2d35a193608646b05de666b5c8e8"
EXPECTED_LAYOUT_SHA256 = "65d210c0402cd47e897758d19a45b978b101c476b35ff690cd24951114ba1425"
EXPECTED_MODULE_NAME = "psprecomp_cbprobe"
ELFCLASS32 = 1
ELFDATA2LSB = 1
EM_MIPS = 8
PT_LOAD = 1
PF_X = 1
PF_W = 2
SHT_NOBITS = 8
SHT_SYMTAB = 2
SHT_DYNSYM = 11
STT_OBJECT = 1
STT_FUNC = 2
U32_MAX = 0xFFFFFFFF


class ContractError(ValueError):
    """A rejected artifact, snapshot or module-identity contract."""


def require(condition: bool, message: str) -> None:
    if not condition:
        raise ContractError(message)


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def verify_source_pins() -> dict[str, str]:
    actual: dict[str, str] = {}
    for relative, expected in SOURCE_PINS.items():
        path = PACKAGE / relative
        require(path.is_file(), f"pinned source file is missing: {relative}")
        digest = sha256_file(path)
        require(digest == expected, f"source hash mismatch for {relative}")
        actual[relative] = digest
    return actual


def read_c_string(blob: bytes, offset: int) -> str:
    require(0 <= offset < len(blob), "ELF string offset is outside its table")
    end = blob.find(b"\0", offset)
    require(end >= 0, "ELF string is not NUL terminated")
    return blob[offset:end].decode("ascii", errors="strict")


def parse_elf32(path: Path, sections_required: bool = True) -> dict[str, Any]:
    data = path.read_bytes()
    require(len(data) >= 52, "ELF header is truncated")
    ident = data[:16]
    require(ident[:4] == b"\x7fELF", "input is not ELF")
    require(ident[4] == ELFCLASS32 and ident[5] == ELFDATA2LSB,
            "ELF must be 32-bit little-endian")
    header = struct.unpack_from("<HHIIIIIHHHHHH", data, 16)
    (elf_type, machine, _version, entry, phoff, shoff, _flags, ehsize,
     phentsize, phnum, shentsize, shnum, shstrndx) = header
    require(machine == EM_MIPS, "ELF machine is not MIPS")
    require(ehsize >= 52 and phentsize >= 32 and shentsize >= 40,
            "ELF header entry sizes are unsupported")
    require(phoff + phentsize * phnum <= len(data), "ELF program headers are truncated")
    sections = []
    if shnum:
        require(shoff + shentsize * shnum <= len(data), "ELF section headers are truncated")
        raw_sections = []
        for index in range(shnum):
            offset = shoff + index * shentsize
            name, kind, flags, address, file_offset, size, link, info, align, entsize = \
                struct.unpack_from("<IIIIIIIIII", data, offset)
            raw_sections.append({
                "index": index, "name_offset": name, "type": kind, "flags": flags,
                "address": address, "offset": file_offset, "size": size,
                "link": link, "info": info, "alignment": align,
                "entry_size": entsize,
            })
        require(0 <= shstrndx < len(raw_sections), "ELF section-name table index is invalid")
        shstr = raw_sections[shstrndx]
        shstr_data = data[shstr["offset"]:shstr["offset"] + shstr["size"]]
        require(len(shstr_data) == shstr["size"], "ELF section-name table is truncated")
        for section in raw_sections:
            section = dict(section)
            section["name"] = read_c_string(shstr_data, section.pop("name_offset"))
            if section["type"] != SHT_NOBITS:
                require(section["offset"] + section["size"] <= len(data),
                        f"ELF section {section['name']} is truncated")
            sections.append(section)
    else:
        require(not sections_required, "ELF section headers are required")
    bss_matches = [section for section in sections
                   if section["name"] == ".bss" and section["type"] == SHT_NOBITS]
    if sections_required:
        require(len(bss_matches) == 1, "ELF must contain exactly one NOBITS .bss section")
    bss = bss_matches[0] if bss_matches else None

    programs = []
    for index in range(phnum):
        offset = phoff + index * phentsize
        kind, file_offset, vaddr, paddr, filesz, memsz, flags, align = \
            struct.unpack_from("<IIIIIIII", data, offset)
        if kind != PT_LOAD:
            continue
        require(filesz <= memsz, "ELF load segment file size exceeds memory size")
        require(file_offset + filesz <= len(data), "ELF load segment is truncated")
        programs.append({
            "index": index, "file_offset": file_offset, "vaddr": vaddr,
            "paddr": paddr, "file_size": filesz, "memory_size": memsz,
            "flags": flags, "alignment": align,
        })
    require(programs, "ELF has no PT_LOAD segments")

    symbols: dict[str, list[dict[str, int]]] = {}
    for section in sections:
        if section["type"] not in (SHT_SYMTAB, SHT_DYNSYM):
            continue
        stride = section["entry_size"] or 16
        require(stride >= 16 and section["size"] % stride == 0,
                "ELF symbol table has an invalid entry size")
        require(0 <= section["link"] < len(sections), "ELF symbol string-table link is invalid")
        string_section = sections[section["link"]]
        strings = data[string_section["offset"]:string_section["offset"] + string_section["size"]]
        for position in range(section["offset"], section["offset"] + section["size"], stride):
            name_offset, value, size, info, _other, shndx = struct.unpack_from("<IIIBBH", data, position)
            if name_offset == 0:
                continue
            name = read_c_string(strings, name_offset)
            symbols.setdefault(name, []).append({
                "value": value, "size": size, "type": info & 0x0F,
                "binding": info >> 4, "section_index": shndx,
            })

    return {
        "path": str(path), "type": elf_type, "entry": entry,
        "sections": sections, "bss": bss, "load_segments": programs,
        "symbols": symbols,
    }


def get_symbol(elf: dict[str, Any], name: str, symbol_type: int) -> dict[str, int]:
    candidates = elf["symbols"].get(name, [])
    # The static and dynamic tables can repeat a symbol; collapse identical entries.
    unique = {tuple(sorted(symbol.items())): symbol for symbol in candidates}
    matches = list(unique.values())
    require(len(matches) == 1, f"ELF symbol {name} is missing or ambiguous")
    symbol = matches[0]
    require(symbol["type"] == symbol_type, f"ELF symbol {name} has the wrong type")
    require(symbol["size"] > 0, f"ELF symbol {name} has zero size")
    return symbol


def verify_source_derived_layout(layout: dict[str, Any]) -> None:
    require(layout.get("schema") == 1, "unsupported C-derived layout schema")
    require(layout.get("module_name") == EXPECTED_MODULE_NAME, "layout module name mismatch")
    types = layout.get("types")
    constants = layout.get("constants")
    rec = layout.get("record_fields")
    common = layout.get("common_fields")
    event = layout.get("event_fields")
    flags = layout.get("private_flags")
    require(all(isinstance(value, dict) for value in (types, constants, rec, common, event)),
            "layout JSON is missing a required object")
    require(isinstance(flags, list) and len(flags) == 6,
            "layout must describe six private lifetime flags")
    require(types.get("record_size", 0) > 0 and types.get("common_size", 0) > 0,
            "layout record/common size is invalid")
    require(types.get("common_header_size") == 16, "source common header size is not 16")
    require(types.get("event_capacity") == 16 and types.get("event_size") == 72,
            "source event ring dimensions changed")
    require(types.get("callback_info_size") == 56,
            "source callback status structure size changed")
    for key in ("probe_magic", "probe_schema", "common_tag",
                "event_guard_a", "event_guard_b", "event_guard_c", "event_guard_d"):
        require(isinstance(constants.get(key), int), f"layout constant {key} is missing")
    needed_record = {
        "magic", "schema", "record_size", "completed", "owner_create_result",
        "owner_thread_created", "owner_thread_started", "owner_thread_retired",
        "owner_thread_uid", "owner_start_result", "owner_wait_result",
        "owner_delete_result", "owner_delete_attempted", "owner_completed",
        "callback_create_result", "callback_created", "callback_retired",
        "callback_uid", "callback_function_address", "callback_common_address",
        "callback_common_initial", "callback_common_after", "delete_callback_result",
        "event_count", "event_overflow_count", "event_guard_before_initial",
        "event_guard_before_after", "event_guard_after_initial", "event_guard_after_after",
        "events", "checksum",
    }
    needed_common = {
        "tag", "sequence", "owner_thread_uid", "reserved", "event_count",
        "event_overflow_count", "event_active_count", "event_guard_before", "events",
        "event_guard_after",
    }
    needed_event = {
        "published_sequence", "callback_arg1", "callback_arg2", "callback_common",
        "helper_thread_uid", "entry_gp", "entry_sp", "entry_ra", "entry_s", "entry_fp",
        "callback_return_value",
    }
    require(needed_record <= rec.keys(), "layout is missing source record field offsets")
    require(needed_common <= common.keys(), "layout is missing source common field offsets")
    require(needed_event <= event.keys(), "layout is missing source event field offsets")
    for field_name, offset in rec.items():
        require(isinstance(offset, int) and 0 <= offset < types["record_size"],
                f"record offset is invalid: {field_name}")
    for field_name, offset in common.items():
        require(isinstance(offset, int) and 0 <= offset < types["common_size"],
                f"common offset is invalid: {field_name}")
    for field_name, offset in event.items():
        require(isinstance(offset, int) and 0 <= offset < types["event_size"],
                f"event offset is invalid: {field_name}")
    require(rec["events"] + types["event_capacity"] * types["event_size"] <= types["record_size"],
            "record event ring exceeds source record size")
    require(common["events"] + types["event_capacity"] * types["event_size"] <= types["common_size"],
            "common event ring exceeds source common size")
    expected_names = {
        "g_probe_sequence_resolved", "g_module_start_completed",
        "g_owner_thread_created", "g_owner_thread_retired",
        "g_callback_created", "g_callback_retired",
    }
    actual_names = {item.get("name") for item in flags if isinstance(item, dict)}
    require(actual_names == expected_names, "layout private flag names do not match pinned source")
    require(all(item.get("size") == 4 for item in flags),
            "layout private flags are not 32-bit words")


def verify_elf_layout(elf: dict[str, Any], prx: dict[str, Any],
                      layout: dict[str, Any]) -> dict[str, Any]:
    bss = elf["bss"]
    bss_index = bss["index"]
    record = get_symbol(elf, "g_record", STT_OBJECT)
    common = get_symbol(elf, "g_callback_common", STT_OBJECT)
    callback_entry = get_symbol(elf, "psprecomp_callback_entry", STT_FUNC)
    require(record["section_index"] == bss_index and
            bss["address"] <= record["value"] and
            record["value"] + record["size"] <= bss["address"] + bss["size"],
            "g_record is outside ELF .bss")
    require(record["size"] == layout["types"]["record_size"],
            "ELF g_record size differs from source-derived sizeof")
    require(common["section_index"] == bss_index and
            common["size"] == layout["types"]["common_size"],
            "ELF common state differs from source-derived layout")
    symbol_records = [(record["value"], record["size"], "g_record"),
                     (common["value"], common["size"], "g_callback_common")]
    flag_symbols: dict[str, dict[str, int]] = {}
    for flag in layout["private_flags"]:
        symbol = get_symbol(elf, flag["name"], STT_OBJECT)
        require(symbol["section_index"] == bss_index and symbol["size"] == flag["size"],
                f"ELF private flag does not match source-derived size: {flag['name']}")
        symbol_records.append((symbol["value"], symbol["size"], flag["name"]))
        flag_symbols[flag["name"]] = symbol
    symbol_records.sort()
    cursor = bss["address"]
    for address, size, name in symbol_records:
        require(address == cursor, f"ELF .bss has a gap/overlap before {name}")
        cursor += size
    require(cursor == bss["address"] + bss["size"],
            "ELF .bss contains bytes outside the exact record/common/flag set")
    require(callback_entry["section_index"] != 0 and callback_entry["value"] != 0,
            "callback entry is not defined in the ELF")
    require(any(section["index"] == callback_entry["section_index"] and
                (section["flags"] & 0x4) != 0
                for section in elf["sections"]),
            "callback entry is not in an executable ELF section")
    require(bss["size"] == layout["types"]["record_size"] +
            layout["types"]["common_size"] + sum(item["size"] for item in layout["private_flags"]),
            "ELF .bss size differs from source-derived owned objects")
    require(len(prx["load_segments"]) == 1,
            "pinned callback PRX must have exactly one PT_LOAD segment")
    prx_load = prx["load_segments"][0]
    require(prx_load["index"] == 0 and prx_load["vaddr"] == 0 and
            prx_load["file_size"] == 0x14D8 and prx_load["memory_size"] == 0x25E4 and
            prx_load["flags"] == 0x5 and prx_load["file_offset"] == 0x60 and
            prx_load["paddr"] == 0x1350,
            "pinned callback PRX load mapping differs from reviewed artifact")
    require(bss["address"] == prx_load["file_size"] and
            bss["address"] + bss["size"] == prx_load["memory_size"],
            "ELF BSS extent does not match the PRX single-segment memory layout")
    require(all(symbol["value"] >= prx_load["vaddr"] and
                symbol["value"] + symbol["size"] <= prx_load["vaddr"] + prx_load["memory_size"]
                for symbol in (record, common, callback_entry, *flag_symbols.values())),
            "an owned symbol does not fit the reviewed PRX segment")
    return {
        "bss": bss, "record": record, "common": common,
        "callback_entry": callback_entry, "flags": flag_symbols,
        "prx_load": prx_load,
    }


def uint32(value: Any, field_name: str) -> int:
    if isinstance(value, str):
        try:
            number = int(value, 0)
        except ValueError as error:
            raise ContractError(f"{field_name} is not a number") from error
    elif isinstance(value, int) and not isinstance(value, bool):
        number = value
    else:
        raise ContractError(f"{field_name} is not an integer")
    require(0 <= number <= U32_MAX, f"{field_name} is outside uint32 range")
    return number


def parse_metadata(path: Path) -> dict[str, Any]:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise ContractError(f"cannot read module metadata {path}: {error}") from error
    require(isinstance(value, dict), f"module metadata is not an object: {path}")
    return value


def resolve_symbol_address(prx: dict[str, Any], segment_address: int,
                           address: int, size: int) -> int:
    load = prx["load_segments"][0]
    require(load["vaddr"] <= address and address + size <= load["vaddr"] + load["memory_size"],
            "ELF symbol does not fit PRX's single loaded module segment")
    runtime = segment_address + address - load["vaddr"]
    require(runtime + size <= U32_MAX + 1, "loaded symbol range exceeds PSP address space")
    return runtime


def normalize_metadata(prx: dict[str, Any], metadata: dict[str, Any],
                       artifact_hashes: dict[str, str], symbols: dict[str, Any],
                       allow_synthetic: bool = False) -> dict[str, Any]:
    require(metadata.get("schema") == 1, "unsupported module metadata schema")
    artifact = metadata.get("artifact")
    module = metadata.get("module")
    require(isinstance(artifact, dict) and isinstance(module, dict),
            "module metadata lacks artifact/module objects")
    require(artifact.get("elf_sha256", "").lower() == artifact_hashes["elf_sha256"],
            "module metadata ELF identity mismatch")
    require(artifact.get("prx_sha256", "").lower() == artifact_hashes["prx_sha256"],
            "module metadata PRX identity mismatch")
    require(module.get("name") == EXPECTED_MODULE_NAME, "module name mismatch")
    uid = uint32(module.get("uid"), "module.uid")
    require(uid > 0, "module UID is not a live positive PSP UID")

    segments = module.get("segments")
    require(isinstance(segments, list) and len(segments) == 1,
            "metadata must contain exactly PSPLink Segment 0 for the pinned PRX")
    supplied = segments[0]
    require(isinstance(supplied, dict), "PSPLink Segment 0 is not an object")
    prx_load = symbols["prx_load"]
    require(uint32(supplied.get("index"), "segment.index") == 0,
            "loaded PRX segment index is not zero")
    segment_address = uint32(supplied.get("address"), "segment.address")
    segment_size = uint32(supplied.get("size"), "segment.size")
    require(segment_size == prx_load["memory_size"],
            "PSPLink Segment 0 size differs from pinned PRX memory size")
    require(segment_address + segment_size <= U32_MAX + 1,
            "loaded PRX segment range exceeds PSP address space")
    loaded_segment = {"index": 0, "address": segment_address, "size": segment_size}

    text = module.get("text")
    require(isinstance(text, dict), "module text range is missing")
    text_address = uint32(text.get("address"), "text.address")
    text_size = uint32(text.get("size"), "text.size")
    data_size = uint32(module.get("data_size"), "module.data_size")
    bss_size = uint32(module.get("bss_size"), "module.bss_size")
    require(text_size > 0 and text_address + text_size <= U32_MAX + 1,
            "module text range is invalid")
    require(text_address == segment_address,
            "PSPLink TextAddr does not equal the pinned PRX Segment 0 base")
    require(text_size <= prx_load["file_size"] and data_size <= prx_load["file_size"] and
            bss_size == symbols["bss"]["size"],
            "module TextSize/DataSize/BssSize is inconsistent with pinned PRX extent")
    callback_runtime = resolve_symbol_address(
        prx, segment_address, symbols["callback_entry"]["value"],
        symbols["callback_entry"]["size"])
    require(text_address <= callback_runtime and
            callback_runtime + symbols["callback_entry"]["size"] <= text_address + text_size,
            "callback entry symbol is outside declared module text")

    bss_source = symbols["bss"]
    bss_address = resolve_symbol_address(prx, segment_address,
                                         bss_source["address"], bss_source["size"])
    bss = module.get("bss")
    require(isinstance(bss, dict), "module BSS range is missing")
    require(uint32(bss.get("address"), "bss.address") == bss_address and
            uint32(bss.get("size"), "bss.size") == bss_source["size"],
            "declared loaded BSS range differs from ELF .bss mapping")
    capture = metadata.get("capture")
    require(isinstance(capture, dict), "capture result/diagnostics metadata is missing")
    method = capture.get("method")
    require(method == "psplink_savemem" or
            (allow_synthetic and method == "synthetic_selftest"),
            "capture method is not an accepted PSPLink memory snapshot")
    require(isinstance(capture.get("exit_code"), int) and
            not isinstance(capture.get("exit_code"), bool) and capture.get("exit_code") == 0,
            "PSPLink save-memory command did not complete successfully")
    diagnostics = capture.get("diagnostics")
    require(isinstance(diagnostics, list) and not diagnostics,
            "PSPLink memory snapshot has diagnostics or warnings")
    require(uint32(capture.get("requested_address"), "capture.requested_address") == bss_address and
            uint32(capture.get("requested_size"), "capture.requested_size") == bss_source["size"] and
            uint32(capture.get("bytes_written"), "capture.bytes_written") == bss_source["size"],
            "PSPLink memory capture does not prove the complete BSS byte range")
    common_runtime = resolve_symbol_address(
        prx, segment_address, symbols["common"]["value"], symbols["common"]["size"])
    require(segment_address <= bss_address and
            bss_address + symbols["bss"]["size"] <= segment_address + segment_size and
            segment_address <= common_runtime and
            common_runtime + symbols["common"]["size"] <= segment_address + segment_size,
            "BSS/common object is outside PSPLink-owned Segment 0")

    return {
        "artifact": {"elf_sha256": artifact_hashes["elf_sha256"],
                     "prx_sha256": artifact_hashes["prx_sha256"]},
        "uid": uid, "name": module["name"],
        "text": {"address": text_address, "size": text_size},
        "data_size": data_size, "bss_size": bss_size,
        "bss": {"address": bss_address, "size": bss_source["size"]},
        "capture": {"method": method, "exit_code": 0,
                    "requested_address": bss_address,
                    "requested_size": bss_source["size"],
                    "bytes_written": bss_source["size"]},
        "segments": [loaded_segment],
        "callback_entry_runtime": callback_runtime,
        "callback_common_runtime": common_runtime,
    }


def read_u32(blob: bytes | bytearray, offset: int, label: str) -> int:
    require(offset >= 0 and offset + 4 <= len(blob), f"{label} offset is outside snapshot")
    return struct.unpack_from("<I", blob, offset)[0]


def read_i32(blob: bytes | bytearray, offset: int, label: str) -> int:
    require(offset >= 0 and offset + 4 <= len(blob), f"{label} offset is outside snapshot")
    return struct.unpack_from("<i", blob, offset)[0]


def write_u32(blob: bytearray, offset: int, value: int) -> None:
    struct.pack_into("<I", blob, offset, value & U32_MAX)


def write_i32(blob: bytearray, offset: int, value: int) -> None:
    struct.pack_into("<i", blob, offset, value)


def fnv1a_record(record_bytes: bytes | bytearray, checksum_offset: int) -> int:
    digest = 2166136261
    for index, byte in enumerate(record_bytes):
        if checksum_offset <= index < checksum_offset + 4:
            byte = 0
        digest = ((digest ^ byte) * 16777619) & U32_MAX
    return digest


def validate_snapshots(layout: dict[str, Any], elf: dict[str, Any],
                       symbols: dict[str, Any], artifact_hashes: dict[str, str],
                       first: bytes, second: bytes,
                       before_metadata: dict[str, Any],
                       after_metadata: dict[str, Any],
                       allow_synthetic: bool = False) -> dict[str, Any]:
    require(first == second, "complete BSS snapshots differ")
    require(len(first) == symbols["bss"]["size"],
            "raw snapshot is not the complete ELF .bss extent")
    before = normalize_metadata(elf["prx"], before_metadata, artifact_hashes,
                                symbols, allow_synthetic)
    after = normalize_metadata(elf["prx"], after_metadata, artifact_hashes,
                               symbols, allow_synthetic)
    require(before == after, "module identity/mapping changed between BSS reads")

    bss_vaddr = symbols["bss"]["address"]
    record_start = symbols["record"]["value"] - bss_vaddr
    common_start = symbols["common"]["value"] - bss_vaddr
    record_size = layout["types"]["record_size"]
    common_size = layout["types"]["common_size"]
    record = first[record_start:record_start + record_size]
    common = first[common_start:common_start + common_size]
    require(len(record) == record_size and len(common) == common_size,
            "source-derived record/common object lies outside BSS snapshot")
    rec = layout["record_fields"]
    com = layout["common_fields"]
    event = layout["event_fields"]
    constants = layout["constants"]
    getr = lambda name: read_u32(record, rec[name], f"record.{name}")
    geti = lambda name: read_i32(record, rec[name], f"record.{name}")
    getc = lambda name: read_u32(common, com[name], f"common.{name}")

    require(getr("magic") == constants["probe_magic"], "probe record magic mismatch")
    require(getr("schema") == constants["probe_schema"], "probe record schema mismatch")
    require(getr("record_size") == record_size, "probe record size field mismatch")
    require(getr("completed") == 1 and getr("owner_completed") == 1,
            "probe owner sequence is incomplete")
    for flag in symbols["flags"].values():
        offset = flag["value"] - bss_vaddr
        require(read_u32(first, offset, "private lifetime flag") == 1,
                "a private probe lifecycle flag is not complete")

    require(geti("owner_create_result") > 0 and
            geti("owner_create_result") == geti("owner_thread_uid") and
            getr("owner_thread_created") == 1 and
            getr("owner_thread_started") == 1 and getr("owner_thread_retired") == 1,
            "owner thread creation/start/retirement is incomplete")
    require(geti("owner_thread_uid") > 0 and geti("owner_start_result") == 0 and
            geti("owner_wait_result") == 0 and geti("owner_delete_result") == 0 and
            getr("owner_delete_attempted") == 1,
            "owner thread successful start/join/delete results are not present")
    require(getr("callback_created") == 1 and getr("callback_retired") == 1 and
            geti("callback_create_result") > 0 and geti("callback_uid") > 0 and
            geti("callback_create_result") == geti("callback_uid") and
            geti("delete_callback_result") == 0,
            "callback successful create/delete retirement is incomplete")

    capacity = layout["types"]["event_capacity"]
    event_count = getr("event_count")
    overflow = getr("event_overflow_count")
    require(event_count <= capacity and overflow == 0,
            "callback event ring is full/overflowed or count is invalid")
    require(getc("event_count") == event_count and getc("event_overflow_count") == 0 and
            getc("event_active_count") == 0,
            "live callback common counters are not quiescent/consistent")
    require(getc("tag") == constants["common_tag"], "callback common tag mismatch")
    require(read_i32(common, com["owner_thread_uid"], "common.owner_thread_uid") ==
            geti("owner_thread_uid"), "common owner UID differs from record")

    record_ring = record[rec["events"]:rec["events"] + capacity * layout["types"]["event_size"]]
    common_ring = common[com["events"]:com["events"] + capacity * layout["types"]["event_size"]]
    require(record_ring == common_ring, "record event ring differs from live common ring")
    before_guards = [constants["event_guard_a"], constants["event_guard_b"]]
    after_guards = [constants["event_guard_c"], constants["event_guard_d"]]
    for key, expected in (("event_guard_before_initial", before_guards),
                          ("event_guard_before_after", before_guards),
                          ("event_guard_after_initial", after_guards),
                          ("event_guard_after_after", after_guards)):
        actual = [read_u32(record, rec[key] + index * 4, f"record.{key}")
                  for index in range(2)]
        require(actual == expected, f"record {key} canary mismatch")
    for key, expected in (("event_guard_before", before_guards),
                          ("event_guard_after", after_guards)):
        actual = [read_u32(common, com[key] + index * 4, f"common.{key}")
                  for index in range(2)]
        require(actual == expected, f"live common {key} canary mismatch")
    record_common_after = record[rec["callback_common_after"]:
                                 rec["callback_common_after"] + layout["types"]["common_header_size"]]
    common_header = common[:layout["types"]["common_header_size"]]
    require(record_common_after == common_header,
            "record common-after header differs from live common header")

    expected_function = before["callback_entry_runtime"]
    expected_common = before["callback_common_runtime"]
    callback_function = getr("callback_function_address")
    callback_common = getr("callback_common_address")
    require(callback_function == expected_function,
            "record callback entry pointer differs from loaded ELF symbol")
    require(callback_common == expected_common,
            "record callback common pointer differs from loaded ELF symbol")
    module_segment = before["segments"][0]
    module_ranges = [(module_segment["address"],
                      module_segment["address"] + module_segment["size"])]
    require(any(start <= callback_function and
                callback_function + symbols["callback_entry"]["size"] <= end
                for start, end in module_ranges),
            "callback entry pointer is outside loaded module memory")
    require(any(start <= callback_common and callback_common + common_size <= end
                for start, end in module_ranges),
            "callback common pointer is outside loaded module memory")
    require(before["text"]["address"] <= callback_function and
            callback_function < before["text"]["address"] + before["text"]["size"],
            "callback entry pointer is outside the captured module text range")
    require(before["bss"]["address"] <= callback_common and
            callback_common + common_size <= before["bss"]["address"] + before["bss"]["size"],
            "callback common pointer is outside the captured module BSS range")

    raw_callback_a2: list[int] = []
    for index in range(event_count):
        event_start = com["events"] + index * layout["types"]["event_size"]
        raw_callback_a2.append(read_u32(
            common, event_start + event["callback_common"],
            f"event[{index}].callback_common"))

    checksum_offset = rec["checksum"]
    stored_checksum = read_u32(record, checksum_offset, "record.checksum")
    calculated_checksum = fnv1a_record(record, checksum_offset)
    require(stored_checksum == calculated_checksum, "probe record FNV-1a checksum mismatch")

    return {
        "module_uid": before["uid"], "module_name": before["name"],
        "bss_address": before["bss"]["address"], "bss_size": len(first),
        "record_size": record_size, "common_size": common_size,
        "callback_event_count": event_count, "callback_overflow_count": overflow,
        "raw_callback_a2_observed": raw_callback_a2,
        "callback_entry_address": callback_function,
        "callback_common_address": callback_common,
        "record_fnv1a": f"0x{stored_checksum:08x}",
        "snapshot_sha256": hashlib.sha256(first).hexdigest(),
        "artifact_sha256": artifact_hashes,
    }


def load_inputs(layout_path: Path, elf_path: Path, prx_path: Path) -> tuple[dict[str, Any], dict[str, Any], dict[str, str]]:
    source_hashes = verify_source_pins()
    elf_hash = sha256_file(elf_path)
    prx_hash = sha256_file(prx_path)
    require(elf_hash == EXPECTED_ELF_SHA256, "pinned public ELF SHA-256 mismatch")
    require(prx_hash == EXPECTED_PRX_SHA256, "pinned public PRX SHA-256 mismatch")
    try:
        layout = json.loads(layout_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise ContractError(f"cannot read C-derived layout: {error}") from error
    require(isinstance(layout, dict), "C-derived layout is not a JSON object")
    verify_source_derived_layout(layout)
    elf = parse_elf32(elf_path)
    prx = parse_elf32(prx_path, sections_required=False)
    symbols = verify_elf_layout(elf, prx, layout)
    tool_hashes = {
        relative: sha256_file(PACKAGE / relative)
        for relative in ("host/bss_layout.c", "host/generate_bss_layout.sh", "host/bss_inspector.py")
    }
    layout_hash = sha256_file(layout_path)
    require(layout_hash == EXPECTED_LAYOUT_SHA256,
            "C-derived layout SHA-256 differs from the pinned layout generator output")
    return layout, {**elf, "prx": prx, "symbols_checked": symbols, "source_hashes": source_hashes,
                    "tool_hashes": tool_hashes,
                    "layout_sha256": layout_hash}, {
        "elf_sha256": elf_hash, "prx_sha256": prx_hash,
    }


def get_field_bytes(blob: bytearray, offset: int, size: int) -> bytes:
    return bytes(blob[offset:offset + size])


def synthetic_metadata(elf: dict[str, Any], symbols: dict[str, Any],
                       artifact_hashes: dict[str, str]) -> dict[str, Any]:
    segment_address = 0x08804000
    load = symbols["prx_load"]
    segment = {"index": 0, "address": segment_address, "size": load["memory_size"]}
    callback_runtime = resolve_symbol_address(
        elf["prx"], segment_address, symbols["callback_entry"]["value"],
        symbols["callback_entry"]["size"])
    bss_address = resolve_symbol_address(
        elf["prx"], segment_address, symbols["bss"]["address"], symbols["bss"]["size"])
    common_address = resolve_symbol_address(
        elf["prx"], segment_address, symbols["common"]["value"], symbols["common"]["size"])
    return {
        "schema": 1,
        "artifact": dict(artifact_hashes),
        "capture": {
            "method": "synthetic_selftest", "exit_code": 0, "diagnostics": [],
            "requested_address": bss_address,
            "requested_size": symbols["bss"]["size"],
            "bytes_written": symbols["bss"]["size"],
        },
        "module": {
            "uid": 0x2345, "name": EXPECTED_MODULE_NAME,
            "text": {"address": segment_address, "size": load["file_size"]},
            "data_size": 0,
            "bss_size": symbols["bss"]["size"],
            "segments": [segment],
            "bss": {"address": bss_address, "size": symbols["bss"]["size"]},
        },
        "_synthetic_addresses": {"callback_entry": callback_runtime,
                                  "callback_common": common_address},
    }


def synthetic_bss(layout: dict[str, Any], symbols: dict[str, Any], metadata: dict[str, Any],
                  event_count: int = 1) -> bytes:
    bss_size = symbols["bss"]["size"]
    bss_start = symbols["bss"]["address"]
    record_start = symbols["record"]["value"] - bss_start
    common_start = symbols["common"]["value"] - bss_start
    record = bytearray(layout["types"]["record_size"])
    common = bytearray(layout["types"]["common_size"])
    rec = layout["record_fields"]
    com = layout["common_fields"]
    event = layout["event_fields"]
    constants = layout["constants"]
    typ = layout["types"]
    rt = metadata["_synthetic_addresses"]

    record_values = {
        "magic": constants["probe_magic"], "schema": constants["probe_schema"],
        "record_size": typ["record_size"], "completed": 1,
        "owner_create_result": 41, "owner_thread_created": 1,
        "owner_thread_started": 1, "owner_thread_retired": 1,
        "owner_thread_uid": 41, "owner_start_result": 0,
        "owner_wait_result": 0, "owner_delete_result": 0,
        "owner_delete_attempted": 1, "owner_completed": 1,
        "callback_create_result": 51, "callback_created": 1,
        "callback_retired": 1, "callback_uid": 51,
        "callback_function_address": rt["callback_entry"],
        "callback_common_address": rt["callback_common"],
        "event_count": event_count, "event_overflow_count": 0,
    }
    for key, value in record_values.items():
        write_u32(record, rec[key], value)
    write_i32(record, rec["owner_create_result"], 41)
    write_i32(record, rec["owner_thread_uid"], 41)
    write_i32(record, rec["owner_start_result"], 0)
    write_i32(record, rec["owner_wait_result"], 0)
    write_i32(record, rec["owner_delete_result"], 0)
    write_i32(record, rec["callback_create_result"], 51)
    write_i32(record, rec["callback_uid"], 51)
    write_i32(record, rec["delete_callback_result"], 0)
    write_u32(common, com["tag"], constants["common_tag"])
    write_u32(common, com["sequence"], event_count)
    write_i32(common, com["owner_thread_uid"], 41)
    write_u32(common, com["event_count"], event_count)
    write_u32(common, com["event_overflow_count"], 0)
    write_u32(common, com["event_active_count"], 0)
    write_u32(common, com["event_guard_before"], constants["event_guard_a"])
    write_u32(common, com["event_guard_before"] + 4, constants["event_guard_b"])
    write_u32(common, com["event_guard_after"], constants["event_guard_c"])
    write_u32(common, com["event_guard_after"] + 4, constants["event_guard_d"])

    if event_count:
        event_at = com["events"]
        for key, value in {
            "published_sequence": 1, "callback_arg1": 0x13579BDF,
            "callback_arg2": 0xA2468ACE, "callback_common": rt["callback_common"],
            "helper_thread_uid": 41, "entry_gp": rt["callback_common"],
            "entry_sp": 0x09FF0000, "entry_ra": rt["callback_entry"],
            "entry_fp": 0, "callback_return_value": 0,
        }.items():
            write_u32(common, event_at + event[key], value)
        for index in range(8):
            write_u32(common, event_at + event["entry_s"] + index * 4, index)

    for key, values in (
        ("event_guard_before_initial", (constants["event_guard_a"], constants["event_guard_b"])),
        ("event_guard_before_after", (constants["event_guard_a"], constants["event_guard_b"])),
        ("event_guard_after_initial", (constants["event_guard_c"], constants["event_guard_d"])),
        ("event_guard_after_after", (constants["event_guard_c"], constants["event_guard_d"])),
    ):
        write_u32(record, rec[key], values[0])
        write_u32(record, rec[key] + 4, values[1])
    record[rec["events"]:rec["events"] + typ["event_capacity"] * typ["event_size"]] = \
        common[com["events"]:com["events"] + typ["event_capacity"] * typ["event_size"]]
    header = common[:typ["common_header_size"]]
    record[rec["callback_common_initial"]:rec["callback_common_initial"] + len(header)] = header
    record[rec["callback_common_after"]:rec["callback_common_after"] + len(header)] = header
    checksum = fnv1a_record(record, rec["checksum"])
    write_u32(record, rec["checksum"], checksum)

    bss = bytearray(bss_size)
    bss[record_start:record_start + len(record)] = record
    bss[common_start:common_start + len(common)] = common
    for name, symbol in symbols["flags"].items():
        write_u32(bss, symbol["value"] - bss_start, 1)
    return bytes(bss)


def synthetic_tests(layout: dict[str, Any], elf: dict[str, Any], symbols: dict[str, Any],
                    artifact_hashes: dict[str, str]) -> dict[str, Any]:
    before = synthetic_metadata(elf, symbols, artifact_hashes)
    after = copy.deepcopy(before)
    raw = synthetic_bss(layout, symbols, before)

    def check(first: bytes, second: bytes, before_meta: dict[str, Any],
              after_meta: dict[str, Any]) -> dict[str, Any]:
        return validate_snapshots(layout, elf, symbols, artifact_hashes,
                                  first, second, before_meta, after_meta,
                                  allow_synthetic=True)

    positives = 0
    check(raw, raw, before, after)
    positives += 1

    cases: list[tuple[str, Any]] = []
    cases.append(("unequal_second_snapshot", lambda: check(
        raw, raw[:-1] + bytes([raw[-1] ^ 1]), before, after)))
    cases.append(("short_clamped_bss_dump", lambda: check(raw[:-1], raw[:-1], before, after)))
    bad_meta = copy.deepcopy(after)
    bad_meta["module"]["uid"] += 1
    cases.append(("module_uid_changed", lambda: check(raw, raw, before, bad_meta)))
    bad_meta = copy.deepcopy(after)
    bad_meta["module"]["uid"] = 0
    cases.append(("module_uid_zero", lambda: check(raw, raw, before, bad_meta)))
    bad_meta = copy.deepcopy(after)
    bad_meta["module"]["text"]["address"] += 4
    cases.append(("module_text_base_changed", lambda: check(raw, raw, before, bad_meta)))
    bad_meta = copy.deepcopy(after)
    bad_meta["module"]["segments"][0]["address"] += 4
    cases.append(("module_segment_changed", lambda: check(raw, raw, before, bad_meta)))
    bad_meta = copy.deepcopy(after)
    bad_meta["artifact"]["prx_sha256"] = "0" * 64
    cases.append(("artifact_identity_changed", lambda: check(raw, raw, before, bad_meta)))
    bad_meta = copy.deepcopy(after)
    bad_meta["capture"]["diagnostics"] = ["write failed"]
    cases.append(("capture_diagnostic_present", lambda: check(raw, raw, before, bad_meta)))
    bad_meta = copy.deepcopy(after)
    bad_meta["capture"]["bytes_written"] -= 1
    cases.append(("capture_short_write", lambda: check(raw, raw, before, bad_meta)))

    def corrupt_raw(mutate: Any) -> Any:
        damaged = bytearray(raw)
        mutate(damaged)
        return lambda: check(bytes(damaged), bytes(damaged), before, after)

    record_start = symbols["record"]["value"] - symbols["bss"]["address"]
    common_start = symbols["common"]["value"] - symbols["bss"]["address"]
    rec = layout["record_fields"]
    com = layout["common_fields"]
    event = layout["event_fields"]
    types = layout["types"]

    def set_record_u32(blob: bytearray, field: str, value: int, resign: bool) -> None:
        start = record_start
        write_u32(blob, start + rec[field], value)
        if resign:
            record = blob[start:start + types["record_size"]]
            write_u32(blob, start + rec["checksum"], fnv1a_record(record, rec["checksum"]))

    flag_name = "g_owner_thread_retired"
    flag_offset = symbols["flags"][flag_name]["value"] - symbols["bss"]["address"]
    cases.append(("private_retirement_flag_clear", corrupt_raw(
        lambda blob: write_u32(blob, flag_offset, 0))))
    cases.append(("record_checksum_corrupt", corrupt_raw(
        lambda blob: blob.__setitem__(record_start + rec["checksum"],
                                      blob[record_start + rec["checksum"]] ^ 1))))
    cases.append(("owner_delete_failed", corrupt_raw(
        lambda blob: set_record_u32(blob, "owner_delete_result", -1, True))))

    def zero_owner_uid(blob: bytearray) -> None:
        set_record_u32(blob, "owner_create_result", 0, False)
        set_record_u32(blob, "owner_thread_uid", 0, False)
        write_i32(blob, common_start + com["owner_thread_uid"], 0)
        record_bytes = blob[record_start:record_start + types["record_size"]]
        write_u32(blob, record_start + rec["checksum"],
                  fnv1a_record(record_bytes, rec["checksum"]))

    cases.append(("owner_thread_uid_zero", corrupt_raw(zero_owner_uid)))

    def zero_callback_uid(blob: bytearray) -> None:
        set_record_u32(blob, "callback_create_result", 0, False)
        set_record_u32(blob, "callback_uid", 0, False)
        record_bytes = blob[record_start:record_start + types["record_size"]]
        write_u32(blob, record_start + rec["checksum"],
                  fnv1a_record(record_bytes, rec["checksum"]))

    cases.append(("callback_uid_zero", corrupt_raw(zero_callback_uid)))
    cases.append(("active_callback_writer", corrupt_raw(
        lambda blob: write_u32(blob, common_start + com["event_active_count"], 1))))
    cases.append(("ring_overflow", corrupt_raw(
        lambda blob: (write_u32(blob, common_start + com["event_overflow_count"], 1),
                      set_record_u32(blob, "event_overflow_count", 1, True)))))
    cases.append(("event_count_over_capacity", corrupt_raw(
        lambda blob: (write_u32(blob, common_start + com["event_count"],
                                types["event_capacity"] + 1),
                      set_record_u32(blob, "event_count",
                                     types["event_capacity"] + 1, True)))))
    cases.append(("callback_entry_pointer_outside_module", corrupt_raw(
        lambda blob: set_record_u32(blob, "callback_function_address",
                                    0xDEADBEEF, True))))
    cases.append(("callback_common_pointer_wrong", corrupt_raw(
        lambda blob: set_record_u32(blob, "callback_common_address",
                                    before["_synthetic_addresses"]["callback_common"] + 4, True))))
    cases.append(("live_common_ring_disagrees", corrupt_raw(
        lambda blob: blob.__setitem__(
            common_start + com["events"] + 4,
            blob[common_start + com["events"] + 4] ^ 1))))

    observation = bytearray(raw)
    observed_a2 = before["_synthetic_addresses"]["callback_common"] + 4
    for start, event_offset in ((record_start, rec["events"]),
                                (common_start, com["events"])):
        write_u32(observation, start + event_offset + event["callback_common"], observed_a2)
    observed_record = observation[record_start:record_start + types["record_size"]]
    write_u32(observation, record_start + rec["checksum"],
              fnv1a_record(observed_record, rec["checksum"]))
    a2_result = check(bytes(observation), bytes(observation), before, after)
    require(a2_result["raw_callback_a2_observed"] == [observed_a2],
            "raw callback A2 observation was not preserved for later comparison")
    positives += 1

    rejected = []
    for name, attempt in cases:
        try:
            attempt()
        except ContractError:
            rejected.append(name)
        else:
            raise ContractError(f"synthetic negative was accepted: {name}")
    return {
        "status": "passed", "evidence_kind": "synthetic_validation_only",
        "positive_cases": positives, "rejected_negative_cases": rejected,
        "negative_count": len(rejected),
        "raw_a2_observation_case": {
            "accepted": True, "observed_values": a2_result["raw_callback_a2_observed"],
            "owned_pointer_check": "record.callback_common_address only",
        },
        "hardware_or_callback_behavior_claim": False,
    }


def run_inspect(args: argparse.Namespace, layout: dict[str, Any],
                elf: dict[str, Any], artifact_hashes: dict[str, str]) -> dict[str, Any]:
    symbols = elf["symbols_checked"]
    first = args.bss_before.read_bytes()
    second = args.bss_after.read_bytes()
    before = parse_metadata(args.module_before)
    after = parse_metadata(args.module_after)
    result = validate_snapshots(layout, elf, symbols, artifact_hashes,
                                first, second, before, after)
    return {
        "status": "accepted_consistency_check",
        "evidence_kind": "caller_supplied_raw_memory_and_module_metadata",
        "qualification": "layout/lifetime consistency only; not callback API or hardware qualification",
        **result,
    }


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    for name in ("inspect", "selftest"):
        sub = subparsers.add_parser(name)
        sub.add_argument("--layout", type=Path, required=True)
        sub.add_argument("--elf", type=Path, required=True)
        sub.add_argument("--prx", type=Path, required=True)
        if name == "inspect":
            sub.add_argument("--bss-before", type=Path, required=True)
            sub.add_argument("--bss-after", type=Path, required=True)
            sub.add_argument("--module-before", type=Path, required=True)
            sub.add_argument("--module-after", type=Path, required=True)
    return parser


def main() -> int:
    args = build_parser().parse_args()
    try:
        layout, elf, artifact_hashes = load_inputs(args.layout, args.elf, args.prx)
        if args.command == "selftest":
            result = synthetic_tests(layout, elf, elf["symbols_checked"], artifact_hashes)
            result["source_hashes"] = elf["source_hashes"]
            result["tool_hashes"] = elf["tool_hashes"]
            result["layout_sha256"] = elf["layout_sha256"]
            result["elf_sha256"] = artifact_hashes["elf_sha256"]
            result["prx_sha256"] = artifact_hashes["prx_sha256"]
        else:
            result = run_inspect(args, layout, elf, artifact_hashes)
            result["source_hashes"] = elf["source_hashes"]
            result["tool_hashes"] = elf["tool_hashes"]
            result["layout_sha256"] = elf["layout_sha256"]
        print(json.dumps(result, sort_keys=True, separators=(",", ":")))
        return 0
    except (ContractError, OSError, struct.error, UnicodeError) as error:
        print(json.dumps({"status": "rejected", "reason": str(error)},
                         sort_keys=True, separators=(",", ":")), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
