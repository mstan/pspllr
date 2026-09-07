#!/usr/bin/env python3
import argparse
import hashlib
import json
import pathlib
import struct
import sys

import generate_build_id as BUILD

MAGIC0 = 0x4B505350
MAGIC1 = 0x31504D43
END_MAGIC = 0x31504D4B
SHA1_SIZE = 20
LINE_SIZE = 64
INPUT_SIZE = 4 + len(BUILD.PAYLOAD_BYTES)
HEADER_FORMAT = "<IIII64s64s64s64s64s64siIIIIiIIIIIIIIII"
HEADER_SIZE = struct.calcsize(HEADER_FORMAT)
SNAPSHOT_SIZE = 4 + BUILD.REG_COUNT * 8
MAIN_RAM_BASE = 0x08000000
PROTECTED_C_END = 0x08400000
TABLE_LIMIT = 0x08800000
PHYS_MASK = 0x1FFFFFFF


class NormalizeError(ValueError):
    """The KIRK memory-protection probe record violates its frozen schema."""


def cstring(raw):
    text = raw.decode("ascii")
    if len(text) != 64 or any(ch not in "0123456789abcdef" for ch in text):
        raise NormalizeError(f"invalid sha256 string {text!r}")
    return text


def expected_service_input():
    return bytes([len(BUILD.PAYLOAD_BYTES), 0, 0, 0]) + BUILD.PAYLOAD_BYTES


def expected_line(base):
    return bytes(((base + index) & 0xFF) for index in range(LINE_SIZE))


def ensure_k0_to_physical(cached, physical, label):
    if cached & 0xE0000000 != 0x80000000:
        raise NormalizeError(f"{label} is not a K0 cached pointer")
    if (cached & PHYS_MASK) != physical:
        raise NormalizeError(f"{label} physical mapping mismatch")
    if cached % LINE_SIZE != 0:
        raise NormalizeError(f"{label} is not 64-byte aligned")


def ensure_service_span(physical, size, label):
    if not (MAIN_RAM_BASE <= physical and physical + size <= PROTECTED_C_END and physical + size >= physical):
        raise NormalizeError(f"{label} service span is outside first 4 MiB")
    start_slot = (physical - MAIN_RAM_BASE) >> 18
    end_slot = (physical + size - 1 - MAIN_RAM_BASE) >> 18
    if start_slot != end_slot:
        raise NormalizeError(f"{label} service span crosses protection slot")
    return start_slot


def table_words(snapshot):
    by_address = {int(entry["address"], 16): int(entry["value"], 16) for entry in snapshot["entries"]}
    return [by_address[0xBC000000], by_address[0xBC000004], by_address[0xBC000008], by_address[0xBC00000C]]


def nibble_from_words(words, slot):
    if slot < 0 or slot >= 32:
        raise NormalizeError("slot outside four protection words")
    return (words[slot >> 3] >> ((slot & 7) * 4)) & 0xF


def parse_record(data):
    if len(data) != BUILD.RECORD_SIZE_BYTES:
        raise NormalizeError(f"record size mismatch: expected {BUILD.RECORD_SIZE_BYTES}, got {len(data)}")
    fields = struct.unpack_from(HEADER_FORMAT, data, 0)
    (magic0, magic1, schema_version, payload_version,
     source_sha, profile_sha, memoryop_sha, memlmd_sha, kirk_rom_sha, input_payload_sha,
     module_uid, record_size, completed_snapshots, fatal_stage, issued_service,
     service_result, input_size, payload_size, input_cached, input_physical,
     output_cached, output_physical, input_slot, input_nibble, output_slot, output_nibble) = fields
    if (magic0, magic1) != (MAGIC0, MAGIC1):
        raise NormalizeError("magic mismatch")
    if schema_version != 1 or payload_version != BUILD.PAYLOAD_VERSION:
        raise NormalizeError("schema or payload version mismatch")
    if record_size != BUILD.RECORD_SIZE_BYTES:
        raise NormalizeError("embedded record size mismatch")
    if completed_snapshots != BUILD.SNAPSHOT_COUNT:
        raise NormalizeError("record did not complete both snapshots")
    if input_size != INPUT_SIZE or payload_size != len(BUILD.PAYLOAD_BYTES):
        raise NormalizeError("input size mismatch")
    hashes = {
        "source_bundle_sha256": cstring(source_sha),
        "trace_profile_sha256": cstring(profile_sha),
        "uofw_memoryop_sha256": cstring(memoryop_sha),
        "uofw_memlmd_sha256": cstring(memlmd_sha),
        "uofw_kirk_rom_sha256": cstring(kirk_rom_sha),
        "input_payload_sha256": cstring(input_payload_sha),
    }
    if hashes["input_payload_sha256"] != BUILD.PAYLOAD_SHA256:
        raise NormalizeError("input payload digest mismatch")
    offset = HEADER_SIZE
    snapshots = []
    for snapshot_index in range(BUILD.SNAPSHOT_COUNT):
        recorded_index = struct.unpack_from("<I", data, offset)[0]
        offset += 4
        if recorded_index != snapshot_index:
            raise NormalizeError("snapshot index mismatch")
        entries = []
        for expected_address in BUILD.REG_ADDRESSES:
            address, value = struct.unpack_from("<II", data, offset)
            offset += 8
            if address != expected_address:
                raise NormalizeError(f"address mismatch: expected 0x{expected_address:08X}, got 0x{address:08X}")
            entries.append({"address": f"0x{address:08X}", "value": f"0x{value:08X}"})
        snapshots.append({"snapshot_index": snapshot_index, "entries": entries})
    expected_sha1 = data[offset:offset + SHA1_SIZE]; offset += SHA1_SIZE
    output_before = data[offset:offset + SHA1_SIZE]; offset += SHA1_SIZE
    output_after = data[offset:offset + SHA1_SIZE]; offset += SHA1_SIZE
    input_middle_before = data[offset:offset + LINE_SIZE]; offset += LINE_SIZE
    input_middle_after = data[offset:offset + LINE_SIZE]; offset += LINE_SIZE
    output_middle_before = data[offset:offset + LINE_SIZE]; offset += LINE_SIZE
    output_middle_after = data[offset:offset + LINE_SIZE]; offset += LINE_SIZE
    guard_names = [
        "input_prefix_guard_before", "input_prefix_guard_after",
        "input_suffix_guard_before", "input_suffix_guard_after",
        "output_prefix_guard_before", "output_prefix_guard_after",
        "output_suffix_guard_before", "output_suffix_guard_after",
    ]
    guards = {}
    for name in guard_names:
        guards[name] = data[offset:offset + LINE_SIZE]
        offset += LINE_SIZE
    tail_size, end_magic = struct.unpack_from("<II", data, offset)
    offset += 8
    if offset != len(data):
        raise NormalizeError("parser did not consume full record")
    if tail_size != BUILD.RECORD_SIZE_BYTES or end_magic != END_MAGIC:
        raise NormalizeError("tail mismatch")
    host_sha1 = hashlib.sha1(BUILD.PAYLOAD_BYTES).digest()
    if expected_sha1 != host_sha1:
        raise NormalizeError("embedded expected SHA1 mismatch")
    if output_before != bytes([0xA5]) * SHA1_SIZE:
        raise NormalizeError("output seed mismatch")
    if output_after != output_middle_after[:SHA1_SIZE]:
        raise NormalizeError("output digest mirror mismatch")
    expected_input_middle = expected_service_input() + bytes([0x5A]) * (LINE_SIZE - INPUT_SIZE)
    expected_output_middle_before = bytes([0xA5]) * LINE_SIZE
    expected_output_middle_after = host_sha1 + bytes([0xA5]) * (LINE_SIZE - SHA1_SIZE)
    if input_middle_before != expected_input_middle or input_middle_after != expected_input_middle:
        raise NormalizeError("input middle line was modified")
    if output_middle_before != expected_output_middle_before:
        raise NormalizeError("output middle seed mismatch")
    if fatal_stage == 0 and output_middle_after != expected_output_middle_after:
        raise NormalizeError("output middle line mismatch")
    if fatal_stage != 0 and output_middle_after != expected_output_middle_before:
        raise NormalizeError("fatal output middle line changed without service")
    expected_guards = {
        "input_prefix_guard_before": expected_line(0x31),
        "input_prefix_guard_after": expected_line(0x31),
        "input_suffix_guard_before": expected_line(0x71),
        "input_suffix_guard_after": expected_line(0x71),
        "output_prefix_guard_before": expected_line(0xB1),
        "output_prefix_guard_after": expected_line(0xB1),
        "output_suffix_guard_before": expected_line(0xD1),
        "output_suffix_guard_after": expected_line(0xD1),
    }
    for name, expected in expected_guards.items():
        if guards[name] != expected:
            raise NormalizeError(f"guard mismatch: {name}")
    ensure_k0_to_physical(input_cached, input_physical, "input")
    ensure_k0_to_physical(output_cached, output_physical, "output")
    if abs(input_physical - output_physical) < LINE_SIZE:
        raise NormalizeError("input and output service lines overlap")
    derived_input_slot = ensure_service_span(input_physical, INPUT_SIZE, "input")
    derived_output_slot = ensure_service_span(output_physical, SHA1_SIZE, "output")
    if input_slot != derived_input_slot or output_slot != derived_output_slot:
        raise NormalizeError("recorded protection slot mismatch")
    words0 = table_words(snapshots[0])
    words1 = table_words(snapshots[1])
    if words0 != words1:
        raise NormalizeError("protection words changed during probe")
    derived_input_nibble = nibble_from_words(words0, derived_input_slot)
    derived_output_nibble = nibble_from_words(words0, derived_output_slot)
    if input_nibble != derived_input_nibble or output_nibble != derived_output_nibble:
        raise NormalizeError("recorded protection nibble mismatch")
    command_succeeded = issued_service == 1 and service_result == 0 and output_after == host_sha1
    if fatal_stage == 0 and not command_succeeded:
        raise NormalizeError("KIRK SHA1 service did not produce expected output")
    if fatal_stage == 0 and (derived_input_nibble != 0xC or derived_output_nibble != 0xC):
        raise NormalizeError("successful record did not prove C-nibble source and destination")
    return {
        "schema": "psprecomp.kirk-memory-protection.normalized.v1",
        "probe_id": BUILD.PROBE_ID,
        "payload_version": BUILD.PAYLOAD_VERSION,
        "module_uid": f"0x{module_uid & 0xFFFFFFFF:08X}",
        "fatal_stage": fatal_stage,
        "issued_service_call": issued_service,
        "service_result": service_result,
        "command_succeeded": command_succeeded,
        "input_cached_address": f"0x{input_cached:08X}",
        "input_physical_address": f"0x{input_physical:08X}",
        "output_cached_address": f"0x{output_cached:08X}",
        "output_physical_address": f"0x{output_physical:08X}",
        "input_protection_slot_index": derived_input_slot,
        "input_protection_nibble": f"0x{derived_input_nibble:08X}",
        "output_protection_slot_index": derived_output_slot,
        "output_protection_nibble": f"0x{derived_output_nibble:08X}",
        "hashes": hashes,
        "snapshots": snapshots,
        "expected_sha1": expected_sha1.hex(),
        "output_before": output_before.hex(),
        "output_after": output_after.hex(),
        "input_middle_before": input_middle_before.hex(),
        "input_middle_after": input_middle_after.hex(),
        "output_middle_before": output_middle_before.hex(),
        "output_middle_after": output_middle_after.hex(),
        "guard_sha256": {name: hashlib.sha256(value).hexdigest() for name, value in guards.items()},
        "evidence_boundary": "KIRK CMD11 over an owned kernel buffer in recorded C-nibble source/destination slots; no raw KIRK or memory-controller writes by probe code",
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("raw", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    args = parser.parse_args()
    try:
        result = parse_record(args.raw.read_bytes())
    except (OSError, UnicodeDecodeError, struct.error, NormalizeError) as error:
        print(f"KIRK memory-protection normalize failed: {error}", file=sys.stderr)
        return 2
    text = json.dumps(result, indent=2, sort_keys=True) + "\n"
    if args.output:
        args.output.write_bytes(text.encode("utf-8"))
    else:
        print(text, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
