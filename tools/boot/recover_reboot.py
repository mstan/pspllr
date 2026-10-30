#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Recover the exact reviewed 01g/6.61 reboot input from owned loadexec.

Offline input preparation only. Uses the pinned external pspdecrypt tool and
KL3E source; this neither executes firmware nor qualifies a device/reference.
No firmware, keys or decompression implementation are embedded here.
"""
from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys

LOADEXEC_SHA = 'a012893b96258b4f2646063a2292a1ed668edb96a490d70078fd19acf5a16136'
KL3E_SOURCE_SHA = '10d433cbc03c43cb0bc5d7b7c40ba39d0c3863825aa050c74e87c9ee990b120a'
COMPRESSED_SHA = '4c64069b50dd3f41319aaf38d44dd571c250da256090536b315328aa2c65ab3a'
REBOOT_SHA = '89a0a8e97fd32c3087e1f183857a7b2180ed67004be22ad4b441530e9f8238f4'
REBOOT_BYTES = 77320


def pin(path: Path) -> dict:
    data = path.read_bytes()
    return dict(path=str(path), bytes=len(data), sha256=hashlib.sha256(data).hexdigest())


def inner_reboot(data: bytes) -> tuple[int, bytes]:
    if hashlib.sha256(data).hexdigest() != LOADEXEC_SHA or data[:4] != b'\x7fELF':
        raise ValueError('loadexec is not the reviewed owned decrypted 01g/6.61 input')
    candidates = []
    for offset in range(0, len(data) - 0x150, 4):
        if data[offset:offset + 4] != b'~PSP':
            continue
        size = struct.unpack_from('<I', data, offset + 0x2c)[0]
        if size >= 0x150 and offset + size <= len(data):
            candidates.append((offset, data[offset:offset + size]))
    if len(candidates) != 1:
        raise ValueError('loadexec does not contain one bounded embedded reboot wrapper')
    return candidates[0]


def run(output: Path, name: str, argv: list[str], env: dict) -> None:
    (output / (name + '.argv.json')).write_text(json.dumps(argv, indent=2) + '\n', encoding='utf-8')
    result = subprocess.run(argv, env=env, cwd=output, capture_output=True, check=False)
    (output / (name + '.stdout')).write_bytes(result.stdout)
    (output / (name + '.stderr')).write_bytes(result.stderr)
    if result.returncode:
        raise RuntimeError(f'{name} failed with exit {result.returncode}; see retained logs')


def recover(loadexec: Path, decryptor: Path, kle_source: Path, compiler: Path, output: Path) -> dict:
    loadexec, decryptor, kle_source, compiler = [p.resolve(strict=True) for p in
                                               (loadexec, decryptor, kle_source, compiler)]
    output = output.resolve()
    if output.exists():
        raise ValueError('Use a fresh output directory; preserve inputs and existing evidence')
    source_identity = pin(loadexec)
    offset, embedded = inner_reboot(loadexec.read_bytes())
    kle_identity = pin(kle_source)
    if kle_identity['sha256'] != KL3E_SOURCE_SHA:
        raise ValueError('KL3E reference source differs from the reviewed donor')
    # All input admission precedes output creation or execution of external tools.
    decryptor_identity, compiler_identity = pin(decryptor), pin(compiler)
    output.mkdir(parents=True)
    temporary = output / 'tmp'
    temporary.mkdir()
    env = dict(os.environ, TEMP=str(temporary), TMP=str(temporary))
    wrapper, compressed = output / 'reboot-inner.prx', output / 'reboot.kl3e'
    wrapper.write_bytes(embedded)
    run(output, 'decrypt', [str(decryptor), '-o', str(compressed), str(wrapper)], env)
    packed = compressed.read_bytes()
    if hashlib.sha256(packed).hexdigest() != COMPRESSED_SHA or packed[:4] != b'KL3E':
        raise ValueError('Decrypted reboot does not match the reviewed compressed input')
    library = output / ('kle.dll' if os.name == 'nt' else 'kle.so')
    flags = ['-O2', '-shared', '-static-libgcc'] if os.name == 'nt' else ['-O2', '-shared', '-fPIC']
    run(output, 'compile', [str(compiler), *flags, '-o', str(library), str(kle_source)], env)
    codec = ctypes.CDLL(str(library))
    function = codec.decompress_kle
    function.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p,
                         ctypes.POINTER(ctypes.c_void_p), ctypes.c_int]
    function.restype = ctypes.c_int
    source = ctypes.create_string_buffer(packed)
    capacity = 0x20000
    destination = ctypes.create_string_buffer(b'\xa5' * (capacity + 64), capacity + 64)
    end = ctypes.c_void_p()
    size = function(destination, capacity, ctypes.byref(source, 4), ctypes.byref(end), 0)
    if destination.raw[capacity:] != b'\xa5' * 64 or size != REBOOT_BYTES:
        raise ValueError('KL3E returned an unexpected size or changed the output guard')
    result = destination.raw[:size]
    if hashlib.sha256(result).hexdigest() != REBOOT_SHA:
        raise ValueError('Recovered reboot differs from the exact reviewed firmware input')
    if pin(loadexec) != source_identity or pin(kle_source) != kle_identity:
        raise ValueError('A source input changed during recovery')
    target = output / 'reboot_01g.bin'
    target.write_bytes(result)
    receipt = dict(schema='psprecomp.reboot-recovery.v1', status='recovered-exact-reviewed-input',
                   source=source_identity, inner_offset=offset, inner=pin(wrapper),
                   decryptor=decryptor_identity, compiler=compiler_identity,
                   kle_source=kle_identity, kle_library=pin(library),
                   compressed=pin(compressed), recovered=pin(target),
                   original_input_preserved=True, runtime_boot_qualified=False)
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    return receipt


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('loadexec', 'decryptor', 'kle-source', 'compiler', 'output'):
        parser.add_argument('--' + name, type=Path, required=True)
    args = parser.parse_args()
    result = recover(args.loadexec, args.decryptor, args.kle_source, args.compiler, args.output)
    print(json.dumps(dict(status=result['status'], recovered=result['recovered'])))
    return 0


if __name__ == '__main__':
    sys.exit(main())
