#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Inspect a reached provider export without executing an unidentified call."""
from pathlib import Path


def source() -> str:
    from profile_fixture import source as memory_source
    text = memory_source().replace('ProfileMemoryContractReference', 'ProviderExportReference')
    text = text.replace('int[] wanted = { ALLOC, HEAD, FREE, TOTAL, LARGEST, 0xACBD88CA };',
                        'int[] wanted = { 0x21C243FE };')
    text = text.replace('String expected = "SysMemUserForUser";', 'String expected = "sceVshBridge";')
    begin = text.index('    private static void run() throws Exception {')
    end = text.index('    public static void boundary(', begin)
    body = '''    private static void run() throws Exception {
        resolve();
        boundarySp = Emulator.getProcessor().cpu._sp;
        boundaryK1 = Emulator.getProcessor().cpu._k1;
        int address = exports.get(0x21C243FE);
        if (!ram(address, 256)) throw new IllegalStateException("invalid inspection window");
        java.io.FileOutputStream bytes = new java.io.FileOutputStream(OUTPUT + ".entry.bin");
        try {
            for (int index = 0; index < 256; index += 4) {
                int word = Memory.getInstance().internalRead32(address + index);
                for (int shift = 0; shift < 32; shift += 8) bytes.write(word >>> shift);
            }
        } finally { bytes.close(); }
    }

'''
    text = text[:begin] + body + text[end:]
    text = text.replace('psprecomp.sysmem.reference.v1', 'psprecomp.provider-export-inspection.v1')
    text = text.replace('original-firmware-interpreter', 'inspection-only-no-tested-call')
    anchor = '            writer.print("],\\\"last_instructions\\\":[");'
    replacement = '''            writer.print("],\\\"inspected_export\\\":{\\\"nid\\\":\\\"0x21c243fe\\\",\\\"address\\\":\\\""
                + hex(exports.get(0x21C243FE)) + "\\\",\\\"bytes\\\":256},\\\"last_instructions\\\":[");'''
    if text.count(anchor) != 1:
        raise ValueError('Inspection output anchor changed')
    return text.replace(anchor, replacement)
