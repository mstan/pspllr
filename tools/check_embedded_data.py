#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Read-only PSP release audit: original-image runs versus compiled code.

  check_embedded_data.py --image original.iso --package app --json audit.json \
      --generated-source cache/guest-source/<key>/NativeXmbAot.inl

Index aligned 32-byte image windows, excluding only uniform padding. Scan
every package-file byte offset and extend matching seeds in both directions;
report original runs of 64 bytes or more with image/file offsets and PE/ELF
section names. A section or decoded-code match never grants an exemption:
every non-padding finding needs review of its producer and actual use.

This is a long-run check, not proof that every short constant is absent. A run
needs a non-uniform aligned seed; padding-dominated boundaries and transformed
assets need source review. The accompanying source check binds the generated
code to build.json and verifies that its original-word array is instruction
metadata used by the compiler's scheduling guards, not a guest asset array.
No image bytes or generated code are written to the report. RAM-only index;
allow approximately 3 GiB for a 470 MiB image and run through the build queue.
Exit 1: finding/incomplete source evidence; 0: bounded checks pass; 2: bad input.
"""
import argparse
from array import array
import hashlib
import json
import mmap
from pathlib import Path
import re
import struct
import sys

SEED, MINIMUM = 32, 64


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def sections(data):
    """On-disk offsets only; labels aid review and never imply code/data safety."""
    result = []
    if data[:2] == b'MZ' and len(data) >= 64:
        pe = struct.unpack_from('<I', data, 60)[0]
        if data[pe:pe + 4] != b'PE\0\0':
            return result
        count, optional = struct.unpack_from('<H', data, pe + 6)[0], struct.unpack_from('<H', data, pe + 20)[0]
        for i in range(count):
            at = pe + 24 + optional + 40 * i
            name = data[at:at + 8].split(b'\0')[0].decode('ascii', 'replace')
            size, offset = struct.unpack_from('<II', data, at + 16)
            result.append((offset, offset + size, name))
    elif data[:6] == b'\x7fELF\x02\x01' and len(data) >= 64:
        base, width, count, strings = struct.unpack_from('<Q', data, 40)[0], *struct.unpack_from('<HHH', data, 58)
        table = base + width * strings
        names_at, names_size = struct.unpack_from('<QQ', data, table + 24)
        names = data[names_at:names_at + names_size]
        for i in range(count):
            at = base + width * i
            label, kind = struct.unpack_from('<II', data, at)
            offset, size = struct.unpack_from('<QQ', data, at + 24)
            if kind != 8:
                name = names[label:].split(b'\0')[0].decode('utf-8', 'replace')
                result.append((offset, offset + size, name))
    return result


def generated_audit(path, record):
    if not path:
        return dict(pass_=False, reason='Generated source was not supplied; only the long-run scan is qualified')
    text = path.read_text(encoding='utf-8')
    pairs = re.findall(r'const u32 pc\s*=\s*(\d+)u\s*,\s*word\s*=\s*(\d+)u\s*;', text)
    metadata = re.search(r'static const u32 words\[\]\s*=\s*\{([^}]*)\};', text)
    words = [int(value) for value in re.findall(r'(\d+)u', metadata[1])] if metadata else []
    decoded = {int(pc): int(word) for pc, word in pairs}
    scalar = re.findall(r'static const u32 scalarWords\[\]\s*=\s*\{([^}]*)\};\s*if \(ScalarJobReady\(mips,block,checks,(\d+)u,scalarWords,(\d+)u,', text)
    scalar_valid = True
    for body, address, count in scalar:
        values = [int(value) for value in re.findall(r'(\d+)u', body)]
        scalar_valid &= len(values) == int(count) and 6 <= len(values) <= 16 and all(
            decoded.get(int(address) + 4 * i) == value for i, value in enumerate(values))
    jobs = re.findall(r'static const u32 jobWords\[\]=\{([^}]*)\};\nif\(SameCode<(\d+)>\(mips,(\d+)u,jobWords\)\)', text)
    jobs_valid = True
    for body, count, address in jobs:
        values = [int(value) for value in re.findall(r'(\d+)u', body)]
        jobs_valid &= 0 < len(values) == int(count) and all(
            decoded.get(int(address) + 4 * i) == value for i, value in enumerate(values))
    arrays = re.findall(r'\b(?:u8|u16|u32|u64|uint8_t|uint16_t|uint32_t|char|NativeEntry)\s*(?:\*\s*const\s*)?(\w+)\s*\[[^]]*\]\s*=\s*\{', text)
    unknown = sorted({name for name in arrays if not re.fullmatch(r'words|scalarWords|jobWords|jobSpans|jobKinds|fields|nativeEntryPage\d+|nativeEntryPages|nativeEntries', name)})
    expected = record.get('generation', {}).get('compiled_instructions')
    checks = dict(source_digest=digest(path) == record.get('guest_source_sha256'),
                  instruction_count=bool(pairs) and len(pairs) == expected,
                  metadata_matches_decoded_instructions=bool(words) and words == [int(word) for _, word in pairs],
                  metadata_use='MIPSGetInstructionCycleEstimate(MIPSOpcode(words[i]))' in text and
                               'GetIRBlockEnd(MIPSOpcode(words[i]))' in text,
                  original_word_guard='ReadUnchecked_U32(pc) != word' in text,
                  scalar_guard_words=scalar_valid and len(scalar) == arrays.count('scalarWords'),
                  scalar_guard_use=not scalar or 'memcmp(mips->space->GetPointerUnchecked(pc), words, count * 4)' in text,
                  job_guard_words=jobs_valid and len(jobs) == arrays.count('jobWords'),
                  job_guard_use=not jobs or ('const u8 *live = mips->space->GetPointerUnchecked(pc);' in text and
                                             'jobSpans[i][0]+n' in text and 'jobKinds[i]==1' in text),
                  transcript_fields=not arrays.count('fields') or 'const u32 fields[]={pc,word,addr,value};' in text,
                  no_unknown_initialized_arrays=not unknown)
    return dict(pass_=all(checks.values()), sha256=digest(path), checks=checks,
                decoded_instruction_count=len(pairs), metadata_word_count=len(words), scalar_guard_arrays=len(scalar), job_guard_arrays=len(jobs), unknown_arrays=unknown,
                producer='tools/pspref/guest_generate.py:generate -> xmb_aot.py:render; '
                         'original words become native expressions and live-word guards; PrepareMetadata reads '
                         'the same decoded words for cycle/IR-boundary estimates. pspllr_scalar_jobs.py emits '
                         '6–16 decoded instruction words used only by ScalarJobReady live-code memcmp. '
                         'pspllr_block_jobs.py emits the decoded words of each job, used only by its SameCode live-word '
                         'comparison, and per-job slot ranges and per-word kinds. '
                         'Loads read guest memory at runtime; diagnostic fields are current PC/op/address/value.')


def make_index(image):
    index = {}
    for at in range(0, len(image) - SEED + 1, SEED):
        word = image[at:at + SEED]
        if word == word[:1] * SEED:
            continue
        key = hash(word)
        previous = index.get(key)
        if previous is None:
            index[key] = at
        elif isinstance(previous, int):
            index[key] = array('I', (previous, at))
        else:
            previous.append(at)
    return index


def iso_extents(image):
    sys.path.insert(0, str(Path(__file__).resolve().parent / 'pspref'))
    from game_input import Iso, SECTOR
    iso, result = Iso(image), []

    def visit(directory, prefix=''):
        data, position = iso.read(directory['offset'], directory['bytes']), 0
        while position < len(data):
            size = data[position]
            if not size:
                position = (position // SECTOR + 1) * SECTOR
                continue
            row = iso.record(data[position:position + size]); position += size
            if row['name'] in ('\0', '\1'):
                continue
            name = prefix + row['name']
            if row['directory']:
                visit(row, name + '/')
            else:
                result.append((row['offset'], row['offset'] + row['bytes'], name))
    visit(iso.root)
    return result


def scan(image, index, data):
    layouts = sections(data)
    findings, cursor = [], 0
    while cursor + SEED <= len(data):
        word = data[cursor:cursor + SEED]
        candidates = index.get(hash(word))
        if candidates is None or word == word[:1] * SEED:
            cursor += 1
            continue
        if isinstance(candidates, int):
            candidates = (candidates,)
        end = cursor + 1
        for at in candidates:
            if image[at:at + SEED] != word:
                continue  # Python hash collisions are verified against bytes.
            left = 0
            while at > left and cursor > left and image[at - left - 1] == data[cursor - left - 1]:
                left += 1
            right = SEED
            while at + right < len(image) and cursor + right < len(data) and image[at + right] == data[cursor + right]:
                right += 1
            if left + right < MINIMUM:
                continue
            start, stop = cursor - left, cursor + right
            findings.append(dict(image_offset=at - left, file_offset=start, bytes=left + right,
                                 section=next((name for first, last, name in layouts if first <= start < last), 'not a mapped section'),
                                 classification='Review required; section and code-word similarity do not establish asset use'))
            end = max(end, stop - SEED + 1)
            break
        cursor = end
    return findings


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--image', type=Path, required=True)
    parser.add_argument('--package', type=Path, required=True)
    parser.add_argument('--generated-source', type=Path)
    parser.add_argument('--json', type=Path, required=True)
    args = parser.parse_args()
    try:
        record = json.loads((args.package / 'build.json').read_text(encoding='utf-8'))
        title = json.loads((args.package / 'title.json').read_text(encoding='utf-8'))
        identity = digest(args.image)
        if identity != title['input']['sha256'] or args.image.stat().st_size != title['input']['byte_size']:
            raise ValueError('Original image does not match the package title admission')
        if args.image.stat().st_size >= 2**32:
            raise ValueError('PSP image exceeds the index offset range')
        source = generated_audit(args.generated_source, record)
        result = dict(schema='pspllr.embedded-data.v1', image_sha256=identity, engine_commit=record.get('engine_commit'),
                      method=dict(image_seed_stride=SEED, seed_bytes=SEED, minimum_reported_run=MINIMUM,
                                  ignored='uniform seed padding only', binary_offsets='every byte; overlapping confirmed runs coalesced'),
                      limits='Exact long runs with a non-uniform aligned image seed; no assertion about arbitrary short '
                             'constants, padding-dominated boundaries or transformed assets. Generated-source audit supplies the producer/use evidence.',
                      generated_source=source, files=[])
        print('Indexing the admitted original image (RAM only)', flush=True)
        with args.image.open('rb') as original, mmap.mmap(original.fileno(), 0, access=mmap.ACCESS_READ) as image:
            extents = iso_extents(args.image)
            index = make_index(image)
            result['image_index_keys'] = len(index)
            seen = {}
            for path in sorted(args.package.rglob('*')):
                if not path.is_file() or not path.stat().st_size:
                    continue
                name = path.relative_to(args.package).as_posix()
                checksum = digest(path)
                if checksum not in seen:
                    with path.open('rb') as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as data:
                        seen[checksum] = scan(image, index, data)
                findings = seen[checksum]
                for finding in findings:
                    finding['original_file'] = next((name for first, last, name in extents
                                                     if first <= finding['image_offset'] < last), 'ISO metadata/padding')
                result['files'].append(dict(file=name, bytes=path.stat().st_size, sha256=checksum, findings=findings))
                print(name + ': ' + str(len(findings)) + ' original-run findings', flush=True)
        result['pass'] = source['pass_'] and not any(row['findings'] for row in result['files'])
        args.json.write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
        print('PASS: bounded long-run and instruction-source checks' if result['pass'] else 'REVIEW: see the exact findings/source checks in ' + str(args.json))
        return 0 if result['pass'] else 1
    except (OSError, ValueError, KeyError, struct.error) as error:
        parser.exit(2, 'check_embedded_data: ' + str(error) + '\n')


if __name__ == '__main__':
    sys.exit(main())
