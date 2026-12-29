# SPDX-License-Identifier: GPL-3.0-only
"""Derive relocated compilation inputs from original ISO or NAND files.

Coverage guides contain addresses/extents, never guest instruction bytes.
Decryption/relocation and import linking use pinned, committed public source.
No release archive, captured module memory or old executable is an input.
"""
from pathlib import Path
import hashlib
import json
import os
import struct

HERE = Path(__file__).resolve().parent


def build_loader(engine, upstream, cache, toolchain, jobs):
    from native_build import run, tool
    from native_source import copy_changed
    source = cache / 'input-loader-source'
    for relative in ('tools/pspref/input_loader/CMakeLists.txt','tools/pspref/input_loader/input_loader.cpp',
                     'tools/baremetal/prx_loader.cpp','tools/baremetal/prx_loader.hpp'):
        copy_changed(engine/relative,source/relative)
    # CMake source paths remain stable when another recursive clone shares cache.
    build = cache / 'input-loader-v2'
    flags = '-Og -g0 -ffile-prefix-map=' + engine.as_posix() + '=/pspllr-engine'
    flags += ' -ffile-prefix-map=' + cache.as_posix() + '=/pspllr-cache'
    flags += ' -ffile-prefix-map=' + toolchain.as_posix() + '=/mingw'
    env = dict(os.environ, PATH=str(toolchain / 'bin') + os.pathsep + os.environ['PATH'])
    run([tool('cmake', toolchain), '-S', source / 'tools/pspref/input_loader', '-B', build, '-G', 'Ninja',
         '-DPSPLLR_UPSTREAM=' + str(upstream), '-DCMAKE_BUILD_TYPE=Debug',
         '-DCMAKE_C_COMPILER=' + str(tool('gcc', toolchain)),
         '-DCMAKE_CXX_COMPILER=' + str(tool('g++', toolchain)),
         '-DCMAKE_C_FLAGS_DEBUG=' + flags, '-DCMAKE_CXX_FLAGS_DEBUG=' + flags,
         '-DCMAKE_PREFIX_PATH=' + str(toolchain)], env=env)
    run([tool('cmake', toolchain), '--build', build, '-j', jobs], env=env)
    return build / ('pspllr-input-loader'+('.exe' if os.name=='nt' else '')), env


def link_modules(modules, abi, native_imports=()):
    """Match ImportFuncSymbol: selected HLE first, then original exports.

    The J/NOP and JR-RA/syscall encodings are HLE.cpp's WriteFuncStub and
    WriteHLESyscall. An import that prefers an original library, but whose
    program carries no such library, can only bind to the runtime's HLE service.
    Unavailable imports retain an explicit invalid syscall. The live word guard
    still rejects any stub the runtime binds differently.
    """
    exports = {}
    for metadata, _ in modules.values():
        for library in metadata['exports']:
            for nid, address in library['functions']:
                exports.setdefault((library['name'], nid), address)
    counts = dict(exports=0, hle=0, unresolved=0)
    for metadata, data in modules.values():
        for library in metadata['imports']:
            for index, nid in enumerate(library['nids']):
                offset = library['stub'] + index * 8 - metadata['address']
                if offset < 0 or offset + 8 > len(data):
                    raise ValueError('Import stub is outside its original module')
                exported = exports.get((library['name'], nid))
                functions=abi.get(library['name'],{})
                if library['name'] not in native_imports and nid in functions:
                    words = (0x03e00008, 0 if nid==0 else functions[nid])
                    counts['hle'] += 1
                elif exported is not None:
                    words = (0x08000000 | ((exported >> 2) & 0x03ffffff), 0)
                    counts['exports'] += 1
                elif functions.get(nid):
                    words = (0x03e00008, functions[nid])
                    counts['hle'] += 1
                else:
                    words = (0x03e00008, 0x03ffffcc)
                    counts['unresolved'] += 1
                struct.pack_into('<II', data, offset, *words)
    return counts


def link_variables(modules):
    """Original variable exports and MIPS32/HI16/LO16 import relocations.

    Follows the pinned sceKernelModule.cpp WriteVarSymbol contract, including
    multiple high halves and the signed low-half carry. No captured RAM input.
    """
    exports={}
    for metadata,_ in modules.values():
        for library in metadata['exports']:
            for nid,address in library['variables']:exports.setdefault((library['name'],nid),address)
    def location(address):
        address&=0x3fffffff
        for metadata,data in modules.values():
            offset=address-metadata['address']
            if 0<=offset<=len(data)-4 and offset%4==0:return data,offset
        raise ValueError('Variable relocation leaves original loaded modules')
    def read(address):
        data,offset=location(address);return struct.unpack_from('<I',data,offset)[0]
    def write(address,word):
        data,offset=location(address);struct.pack_into('<I',data,offset,word&0xffffffff)
    counts=dict(relocations=0,unresolved=0)
    for metadata,_ in modules.values():
        for library in metadata['imports']:
            for nid,refs in library['variables']:
                exported=exports.get((library['name'],nid))
                if exported is None:counts['unresolved']+=1;continue
                highs=[]
                for index in range(0x01000000//4):
                    reference=read(refs+index*4)
                    if not reference:break
                    address=(reference&0x03ffffff)<<2;kind=reference>>26;word=read(address)
                    if kind==0:continue
                    if kind==2:write(address,word+exported)
                    elif kind==5:highs.append((address,word))
                    elif kind==6:
                        low=(word&0xffff)-(0x10000 if word&0x8000 else 0)
                        full=exported+low
                        for high_address,high_word in highs:
                            full=((high_word<<16)+low+exported)&0xffffffff
                            high=((full>>16)+(1 if full&0x8000 else 0))&0xffff
                            write(high_address,(high_word&0xffff0000)|high)
                        write(address,(word&0xffff0000)|(full&0xffff))
                    else:raise ValueError('Unsupported original variable relocation '+str(kind))
                    counts['relocations']+=1
                else:raise ValueError('Unterminated original variable relocation list')
    return counts


def generate_inputs(engine, upstream, cache, toolchain, jobs, coverage, *, image=None, nand=None):
    from game_input import Iso
    from image_source import open_image
    from input_hle_abi import read_abi, native_imports
    from native_build import run
    from pspllr_title import source_file
    plan = json.loads(Path(coverage).read_text(encoding='utf-8'))
    if plan.get('schema') != 'pspllr.recompile-coverage.v1' or not 0 < len(plan['groups']) <= 32768:
        raise ValueError('Unsupported compilation coverage guide')
    identity = hashlib.sha256(Path(coverage).read_bytes())
    for relative in ('input_generate.py', 'input_hle_abi.py', 'input_loader/input_loader.cpp',
                     'input_loader/CMakeLists.txt', '../baremetal/prx_loader.cpp', '../baremetal/prx_loader.hpp'):
        identity.update((HERE / relative).read_bytes())
    originals = []
    if image:
        with open_image(image) as source:
            image_sha = source.sha256()
            identity.update(image_sha.encode())
            before = os.fstat(source.file.fileno()); iso = Iso(source)
            for module in plan['modules']:
                originals.append(iso.file(module['input'], 64 * 1024 * 1024))
            after = os.fstat(source.file.fileno())
            if (before.st_size, before.st_mtime_ns) != (after.st_size, after.st_mtime_ns):
                raise ValueError('Original ISO changed during generation')
    elif nand:
        for module in plan['modules']:
            originals.append(source_file(Path(nand), module['input'], 64 * 1024 * 1024))
    else:
        raise ValueError('Generation requires the original ISO or NAND input')
    for data in originals: identity.update(hashlib.sha256(data).digest())
    from upstream_source import RUNTIME_REVISION
    identity.update(RUNTIME_REVISION.encode())
    output = cache / 'input-generation' / identity.hexdigest()
    marker = output / 'inputs.json'
    if not marker.is_file():
        decoder, env = build_loader(engine, upstream, cache, toolchain, jobs)
        output.mkdir(parents=True, exist_ok=True); modules = {}
        for index, (spec, raw) in enumerate(zip(plan['modules'], originals)):
            raw_path = output / ('input-' + str(index) + '.prx')
            raw_path.write_bytes(raw); folder = output / ('module-' + str(index))
            run([decoder, raw_path, folder, hex(spec['address'])], env=env)
            metadata = json.loads((folder / 'module.json').read_text())
            if metadata['name'] != spec['name'] or metadata['address'] != spec['address']:
                raise ValueError('Original module identity/load address differs from coverage guide')
            modules[spec['name']] = (metadata, bytearray((folder / 'module.bin').read_bytes()))
        bindings = link_modules(modules, read_abi(upstream), native_imports(upstream))
        bindings['variables']=link_variables(modules)
        for index, spec in enumerate(plan['modules']):
            (output / ('module-' + str(index)) / 'module-linked.bin').write_bytes(modules[spec['name']][1])
        marker.write_text(json.dumps(dict(schema='pspllr.original-inputs.v1',
            input_sha256=image_sha if image else None, compilation_key=identity.hexdigest(),
            bindings=bindings, modules=plan['modules']), indent=2) + '\n')
    modules = {}
    for index, spec in enumerate(plan['modules']):
        folder = output / ('module-' + str(index))
        modules[spec['name']] = (json.loads((folder / 'module.json').read_text()),
                                 (folder / 'module-linked.bin').read_bytes())
    targets = []
    for group in plan['groups']:
        metadata, raw = modules[group['module']]
        offset = group['address'] - metadata['address']; size = group['size']
        if size <= 0 or size % 4 or offset < 0 or offset + size > len(raw):
            raise ValueError('Compilation extent is outside original relocated input')
        targets.append(dict(address=group['address'], size=size, module=group['module'],
            module_info=metadata, words=list(struct.unpack_from('<' + 'I' * (size // 4), raw, offset))))
    module = max((x[0] for x in modules.values()), key=lambda x: x['size'])
    return plan, module, targets, marker
