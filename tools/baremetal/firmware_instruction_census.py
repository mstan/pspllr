#!/usr/bin/env python3
"""Classify instructions in executable ELF program-segment file bytes."""

import argparse
import collections
import importlib.util
import json
import pathlib
import struct
import sys
import unicodedata


ELF_MAGIC = b"\x7fELF"
ELF32_HEADER_SIZE = 52
ELF32_PROGRAM_HEADER_SIZE = 32
EM_MIPS = 8
ET_EXEC = 2
ET_DYN = 3
ET_SCE_PRX = 0xFFA0
PT_LOAD = 1
PF_X = 1


def load_spec(path):
    module_spec = importlib.util.spec_from_file_location(
        "firmware_census_isa", path)
    if module_spec is None or module_spec.loader is None:
        raise ValueError("cannot load ISA specification")
    module = importlib.util.module_from_spec(module_spec)
    sys.modules[module_spec.name] = module
    module_spec.loader.exec_module(module)
    return module


def _require(condition, message):
    if not condition:
        raise ValueError(message)


def executable_segment_words(data, display_path):
    """Yield words from word-aligned file bytes of executable PT_LOADs."""
    _require(len(data) >= ELF32_HEADER_SIZE,
             "truncated ELF header: %s" % display_path)
    _require(data[:4] == ELF_MAGIC and data[4] == 1 and data[5] == 1,
             "expected ELF32 little-endian input: %s" % display_path)
    _require(data[6] == 1, "unsupported ELF ident version: %s" % display_path)
    _require(struct.unpack_from("<H", data, 16)[0] in
             (ET_EXEC, ET_DYN, ET_SCE_PRX),
             "expected executable or PSP PRX ELF input: %s" % display_path)
    _require(struct.unpack_from("<H", data, 18)[0] == EM_MIPS,
             "expected MIPS ELF input: %s" % display_path)
    _require(struct.unpack_from("<I", data, 20)[0] == 1,
             "unsupported ELF version: %s" % display_path)

    program_offset = struct.unpack_from("<I", data, 28)[0]
    header_size, program_size, program_count = struct.unpack_from(
        "<HHH", data, 40)
    _require(header_size == ELF32_HEADER_SIZE,
             "invalid ELF header size: %s" % display_path)
    _require(header_size <= len(data),
             "truncated declared ELF header: %s" % display_path)
    _require(program_size == ELF32_PROGRAM_HEADER_SIZE,
             "invalid ELF program-header size: %s" % display_path)
    table_end = program_offset + program_size * program_count
    _require(table_end <= len(data),
             "truncated ELF program-header table: %s" % display_path)

    segment_count = 0
    words = []
    load_file_ranges = []
    load_virtual_ranges = []
    for index in range(program_count):
        offset = program_offset + index * program_size
        (kind, file_offset, virtual_address, _physical_address, file_size,
         memory_size, flags, _alignment) = struct.unpack_from(
             "<IIIIIIII", data, offset)
        if kind != PT_LOAD:
            continue
        _require(file_size <= memory_size,
                 "PT_LOAD filesz exceeds memsz: %s" % display_path)
        _require(flags & ~7 == 0,
                 "PT_LOAD has unsupported flag bits: %s" % display_path)
        file_end = file_offset + file_size
        virtual_end = virtual_address + memory_size
        _require(file_end <= len(data),
                 "truncated PT_LOAD: %s" % display_path)
        _require(virtual_end <= 1 << 32,
                 "PT_LOAD virtual range overflows: %s" % display_path)
        _require(_alignment <= 1 or
                 (_alignment & (_alignment - 1)) == 0,
                 "PT_LOAD alignment is not a power of two: %s" %
                 display_path)
        _require(_alignment <= 1 or
                 file_offset % _alignment == virtual_address % _alignment,
                 "PT_LOAD alignment congruence is invalid: %s" % display_path)
        for start, end in load_file_ranges:
            _require(file_size == 0 or file_end <= start or end <= file_offset,
                     "overlapping PT_LOAD file ranges: %s" % display_path)
        for start, end in load_virtual_ranges:
            _require(memory_size == 0 or virtual_end <= start or
                     end <= virtual_address,
                     "overlapping PT_LOAD virtual ranges: %s" % display_path)
        if file_size:
            load_file_ranges.append((file_offset, file_end))
        if memory_size:
            load_virtual_ranges.append((virtual_address, virtual_end))

        if flags & PF_X == 0:
            continue
        segment_count += 1
        _require(virtual_address % 4 == 0 and file_offset % 4 == 0 and
                 file_size % 4 == 0,
                 "executable PT_LOAD file bytes are not word-aligned: %s" %
                 display_path)
        words.extend(struct.unpack_from("<I", data, word_offset)[0]
                     for word_offset in range(file_offset, file_end, 4))
    return segment_count, words


def _classifier(spec):
    groups_by_primary = {opcode: {} for opcode in range(64)}
    for row in spec.ROWS:
        if "main" in row.profiles:
            groups = groups_by_primary[row.match >> 26]
            matches = groups.setdefault(row.mask, {})
            _require(row.match not in matches,
                     "declarative Main-CPU ISA contains duplicate decodes")
            matches[row.match] = row
    cache = {}

    def decode(word):
        if word in cache:
            return cache[word]
        found = None
        for mask, matches in groups_by_primary[word >> 26].items():
            row = matches.get(word & mask)
            if row is None:
                continue
            if found is not None:
                raise ValueError(
                    "declarative Main-CPU ISA contains an ambiguous decode")
            found = row
        cache[word] = found
        return found

    return decode


def _empty_counts(spec):
    readiness = {name: 0 for name in spec.READINESS}
    readiness["unknown"] = 0
    return readiness, {}


def _classify(words, decode, spec):
    readiness, mnemonics = _empty_counts(spec)
    for word, count in collections.Counter(words).items():
        row = decode(word)
        if row is None:
            readiness["unknown"] += count
            continue
        readiness[row.readiness] += count
        mnemonics[row.name] = mnemonics.get(row.name, 0) + count
    return readiness, mnemonics


def _add_counts(destination, source):
    for name, count in source.items():
        destination[name] = destination.get(name, 0) + count


def census(corpus_root, isa_path, include_files=False):
    _require(corpus_root.is_dir(), "corpus root is not a directory")
    spec = load_spec(isa_path)
    decode = _classifier(spec)
    readiness, mnemonics = _empty_counts(spec)
    files = []
    elf_files = 0
    executable_files = 0
    executable_segments = 0
    total_words = 0

    candidates = []
    seen_relative_paths = set()
    seen_casefold_paths = set()
    for path in corpus_root.rglob("*"):
        raw_relative = path.relative_to(corpus_root).as_posix()
        if path.is_symlink():
            raise ValueError("symlink candidate is not permitted: %s" %
                             unicodedata.normalize("NFC", raw_relative))
        if not path.is_file():
            continue
        relative = unicodedata.normalize("NFC", raw_relative)
        _require(relative == raw_relative,
                 "candidate path is not NFC-normalized")
        components = relative.split("/")
        _require(all(component not in ("", ".", "..") and
                     not component.endswith((" ", ".")) and
                     ":" not in component and "\\" not in component and
                     all(not unicodedata.category(character).startswith("C")
                         for character in component)
                     for component in components),
                 "candidate path is not portable")
        _require(relative not in seen_relative_paths,
                 "paths collide after Unicode normalization")
        folded = relative.casefold()
        _require(folded not in seen_casefold_paths,
                 "candidate paths collide after case folding")
        seen_relative_paths.add(relative)
        seen_casefold_paths.add(folded)
        candidates.append((folded, relative, path))
    candidates.sort(key=lambda item: (item[0], item[1]))
    for _folded, relative, path in candidates:
        try:
            with path.open("rb") as candidate:
                if candidate.read(4) != ELF_MAGIC:
                    continue
            data = path.read_bytes()
        except OSError:
            raise ValueError("cannot read candidate: %s" % relative) from None
        elf_files += 1
        segment_count, words = executable_segment_words(data, relative)
        file_readiness, file_mnemonics = _classify(
            words, decode, spec)
        executable_segments += segment_count
        if segment_count:
            executable_files += 1
        total_words += len(words)
        _add_counts(readiness, file_readiness)
        _add_counts(mnemonics, file_mnemonics)
        if include_files:
            files.append({
                "executable_segments": segment_count,
                "mnemonics": dict(sorted(file_mnemonics.items())),
                "path": relative,
                "readiness": file_readiness,
                "total_words": len(words),
            })

    _require(elf_files != 0, "corpus contains no ELF inputs")
    _require(executable_segments != 0,
             "ELF inputs contain no executable PT_LOAD segments")

    report = {
        "elf_files": elf_files,
        "executable_files": executable_files,
        "executable_segments": executable_segments,
        "mnemonics": dict(sorted(mnemonics.items())),
        "profile": "main",
        "readiness": readiness,
        "schema": "psprecomp.firmware-instruction-census.v1",
        "total_words": total_words,
    }
    if include_files:
        report["files"] = files
    return report


def main():
    parser = argparse.ArgumentParser(
        description="Classify executable PT_LOAD file words without emitting "
                    "firmware bytes")
    parser.add_argument("corpus_root", type=pathlib.Path)
    parser.add_argument("isa_spec", type=pathlib.Path)
    parser.add_argument(
        "--per-file", action="store_true",
        help="include relative-path aggregate counts for each ELF input")
    arguments = parser.parse_args()
    try:
        report = census(arguments.corpus_root, arguments.isa_spec,
                        arguments.per_file)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(json.dumps(report, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
