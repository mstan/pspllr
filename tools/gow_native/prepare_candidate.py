#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Guard the pinned exact-game donor and adapt observed allocator contracts.

The donor remains a separate GPL candidate. This tool neither links it into
strict targets nor claims game, performance or full HLE conformance.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess


PIN = 'ef886b037bf936921835f563e03008dea87dfa3e'
NEW_OBJECTS = '''static struct { ObjKind kind; int uid; void *p; } g_obj[MAX_OBJ];
static uint32_t g_next_object_uid = 1;

int k_obj_new(ObjKind kind, void *p) {
    for (int attempt = 0; attempt < MAX_OBJ; ++attempt) {
        if (g_next_object_uid > 0x7FFFFFFFu) return (int)SCE_ERR_NO_MEMORY;
        uint32_t uid = g_next_object_uid++;
        unsigned index = uid & (MAX_OBJ - 1u);
        if (index != 0 && g_obj[index].kind == OBJ_FREE) {
            g_obj[index].uid = (int)uid;
            g_obj[index].kind = kind;
            g_obj[index].p = p;
            return (int)uid;
        }
    }
    return (int)SCE_ERR_NO_MEMORY;
}

void *k_obj_get(int uid, ObjKind kind) {
    unsigned index = (unsigned)uid & (MAX_OBJ - 1u);
    return uid > 0 && g_obj[index].uid == uid && g_obj[index].kind == kind ? g_obj[index].p : NULL;
}

void k_obj_free(int uid) {
    unsigned index = (unsigned)uid & (MAX_OBJ - 1u);
    if (uid > 0 && g_obj[index].uid == uid) {
        g_obj[index].kind = OBJ_FREE;
        g_obj[index].uid = 0;
        g_obj[index].p = NULL;
    }
}

'''


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--git', type=Path, default=Path('C:/Program Files/Git/mingw64/bin/git.exe'))
    parser.add_argument('--cc', type=Path, default=Path('C:/msys64/mingw64/bin/cc.exe'))
    args = parser.parse_args()
    source = args.source.resolve()
    output = args.output.resolve()
    if output.drive.upper() not in {'F:', 'G:'}:
        parser.error('Use F:/G: output')
    output.mkdir(parents=True, exist_ok=False)
    for key, name in (('TEMP', 'tmp'), ('TMP', 'tmp'), ('APPDATA', 'appdata'),
                      ('LOCALAPPDATA', 'localappdata'), ('HOME', 'home')):
        directory = output / name
        directory.mkdir(exist_ok=True)
        os.environ[key] = str(directory)
    head = subprocess.run([str(args.git), '-C', str(source), 'rev-parse', 'HEAD'], capture_output=True, check=True).stdout.decode().strip()
    if head != PIN:
        raise ValueError('Exact-game donor revision changed')
    records = []
    for relative in ('runtime/rt_thread.c', 'runtime/rt_hle.c'):
        original = subprocess.run([str(args.git), '-C', str(source), 'show', 'HEAD:' + relative], capture_output=True, check=True).stdout
        path = source / relative
        if path.read_bytes() != original:
            raise ValueError('Preserve source edits before preparing candidate: ' + relative)
        text = original.decode('utf-8')
        if relative.endswith('rt_hle.c'):
            begin = text.index('        c->r[2] = 0;\n        c->r[3] = 0;')
            end = text.index('\n    }\n}', begin)
            text = text[:begin] + '        rt_abort(RT_ABORT_HLE, nid, c->r[31], name);' + text[end:]
            text = text.replace('Unimplemented functions return 0 and are logged the first time they are called.',
                                'Unimplemented functions abort before returning a fabricated result.')
        else:
            begin = text.index('static struct { ObjKind kind; void *p; } g_obj[MAX_OBJ];')
            end = text.index('/* --- user memory partition', begin)
            old_objects = text[begin:end]
            text = text[:begin] + NEW_OBJECTS + text[end:]
            old_head = 'RET(b ? b->addr : SCE_ERR_UNKNOWN_UID);'
            if text.count(old_head) != 1:
                raise ValueError('Block-head source anchor changed')
            text = text.replace(old_head, 'RET(b ? b->addr : 0);')
            # Compile the actual old/new object functions with unchanged donor
            # declarations. The stale identity negative must fail on upstream.
            test = '''
int main(void) {
    void *first = (void *)(uintptr_t)0x12345678u;
    void *second = (void *)(uintptr_t)0x76543210u;
    int old_uid = k_obj_new(OBJ_BLOCK, first);
    k_obj_free(old_uid);
    int new_uid = k_obj_new(OBJ_BLOCK, second);
    if (k_obj_get(old_uid, OBJ_BLOCK) != NULL) return 1;
    if (new_uid <= 0 || k_obj_get(new_uid, OBJ_BLOCK) != second) return 2;
    k_obj_free(old_uid);
    if (k_obj_get(new_uid, OBJ_BLOCK) != second) return 3;
    return 0;
}
'''
            for label, functions in (('upstream', old_objects), ('corrected', NEW_OBJECTS)):
                probe = output / (label + '-uid.c')
                probe.write_text('#include "rt_kernel.h"\n#define MAX_OBJ 4096\n' + functions + test,
                                 encoding='utf-8', newline='\n')
                executable = output / (label + '-uid.exe')
                command = [str(args.cc), '-std=c11', '-O2', '-I' + str(source / 'runtime'), str(probe), '-o', str(executable)]
                subprocess.run(command, check=True, capture_output=True)
                result = subprocess.run([str(executable)], capture_output=True)
                expected = 1 if label == 'upstream' else 0
                if result.returncode != expected:
                    raise RuntimeError('UID lifetime probe returned unexpected result')
                records.append({'probe': label, 'exit_code': result.returncode, 'source_sha256': sha(probe.read_bytes())})
        data = text.encode('utf-8')
        path.write_bytes(data)
        records.append({'path': relative, 'original_sha256': sha(original), 'derived_sha256': sha(data)})
    receipt = {'schema': 'psprecomp.exact-game-adaptation.v1', 'pin': PIN, 'source': str(source),
               'changes': records, 'scope': 'unknown HLE rejection; stale UID rejection and null block-head semantics; full dispatcher comparison still required',
               'license': 'GPL-3.0 donor and derivative; per-component terms and notices retained; no source linked into strict targets',
               'tool_sha256': sha(Path(__file__).read_bytes())}
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8', newline='\n')
    print(json.dumps(receipt))


if __name__ == '__main__':
    main()
