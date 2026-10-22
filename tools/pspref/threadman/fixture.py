#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Derive a lightweight-mutex fixture using the qualified interpreter driver.

No shipping runtime imports this module. Shared fetch, export resolution, ABI
checks and bounded-call mechanics remain identical to the allocator fixture.
"""
from pathlib import Path


RUN = r'''
    private static final List<String> workareas = new ArrayList<String>();
    private static final java.util.Set<Integer> userExportPages = new java.util.HashSet<Integer>();
    private static int area;

    private static String libraryName(Memory memory, int address) {
        if (!ram(address, 64)) throw new IllegalStateException("invalid library name pointer");
        StringBuilder name = new StringBuilder();
        for (int index = 0; index < 64; ++index) {
            int value = memory.read8(address + index);
            if (value == 0) return name.toString();
            name.append((char) value);
        }
        throw new IllegalStateException("unterminated library name");
    }

    private static void mutexCall(String name, int nid, int... arguments) {
        call(name, nid, arguments);
        StringBuilder values = new StringBuilder();
        for (int index = 0; index < 8; ++index) {
            if (index != 0) values.append(',');
            values.append('"').append(hex(Memory.getInstance().read32(area + index * 4))).append('"');
        }
        workareas.add("{\"case\":\"" + name + "\",\"after_call\":" + calls.size()
            + ",\"words\":[" + values + "]}");
    }

    private static void run() throws Exception {
        resolve();
        Processor processor = Emulator.getProcessor();
        boundarySp = processor.cpu._sp;
        boundaryK1 = processor.cpu._k1;
        int physicalSp = boundarySp & 0x1FFFFFFF;
        if (physicalSp < 0x08802000 || physicalSp >= 0x0A000000) {
            throw new IllegalStateException("fixture requires an existing user-partition caller stack");
        }
        Memory memory = Memory.getInstance();
        nameAddress = boundarySp - 128;
        area = boundarySp - 64;
        byte[] saved = new byte[128];
        for (int index = 0; index < saved.length; ++index) saved[index] = (byte) memory.read8(nameAddress + index);
        byte[] name = "PSPRecomp-lwmutex\0".getBytes("US-ASCII");
        for (int index = 0; index < name.length; ++index) memory.write8(nameAddress + index, name[index]);
        for (int index = 0; index < 8; ++index) memory.write32(area + index * 4, 0xA5A5A5A5);
        CpuState savedCpu = new CpuState(processor.cpu);
        processor.cpu._sp = boundarySp - 256;
        try {
            call("caller.thread_id", 0x293B45B8);
            mutexCall("plain.create", 0x19CFF145, area, nameAddress, 0, 0, 0);
            mutexCall("plain.try", 0xDC692EE3, area, 1);
            mutexCall("plain.try_recursive", 0xDC692EE3, area, 1);
            mutexCall("plain.unlock_excess", 0x15B6446B, area, 2);
            mutexCall("plain.unlock", 0x15B6446B, area, 1);
            mutexCall("plain.unlock_unowned", 0x15B6446B, area, 1);
            mutexCall("plain.delete", 0x60107536, area);
            mutexCall("deleted.try", 0xDC692EE3, area, 1);
            mutexCall("deleted.delete", 0x60107536, area);
            mutexCall("recursive.create", 0x19CFF145, area, nameAddress, 0x200, 2, 0);
            mutexCall("recursive.lock", 0xBEA46419, area, 3, 0);
            mutexCall("recursive.unlock_two", 0x15B6446B, area, 2);
            mutexCall("recursive.unlock_three", 0x15B6446B, area, 3);
            mutexCall("recursive.delete", 0x60107536, area);
        } finally {
            processor.cpu.copy(savedCpu);
            for (int index = 0; index < saved.length; ++index) memory.write8(nameAddress + index, saved[index]);
        }
    }

'''


def source() -> str:
    text = (Path(__file__).resolve().parents[1] / 'sysmem/SysMemContractReference.java').read_text(encoding='utf-8')
    text = text.replace('SysMemContractReference', 'ThreadManContractReference')
    text = text.replace('int[] wanted = { ALLOC, HEAD, FREE, TOTAL, LARGEST };',
                        'int[] wanted = { 0x293B45B8, 0x19CFF145, 0x60107536, 0xDC692EE3, 0xBEA46419, 0x15B6446B };')
    text = text.replace('physical >= 0x08400000',
                        '(physical >= 0x08400000 && !userExportPages.contains(physical & ~0xFFF))')
    text = text.replace('if (!ram(library, 36))', 'if (!ram(library, 80))')
    text = text.replace('int table = memory.internalRead32(library + 32);',
                        'int table = memory.internalRead32(library + 32);\n'
                        '                String libName = libraryName(memory, memory.internalRead32(library + 68));')
    text = text.replace('if (nid != target) continue;',
                        'if (nid != target) continue;\n'
                        '                            String requiredLibrary = (target == 0x293B45B8 || target == 0x19CFF145 || target == 0x60107536)\n'
                        '                                ? "ThreadManForUser" : "Kernel_Library";\n'
                        '                            if (!requiredLibrary.equals(libName)) continue;')
    text = text.replace('Integer previous = exports.put(target, address);',
                        'Integer previous = exports.put(target, address);\n'
                        '                            if ((address & 0x1FFFFFFF) >= 0x08800000) userExportPages.add((address & 0x1FFFFFFF) & ~0xFFF);')
    start = text.index('    private static void run() throws Exception {')
    end = text.index('    public static void boundary(', start)
    text = text[:start] + RUN + text[end:]
    text = text.replace('psprecomp.sysmem.reference.v1', 'psprecomp.lwmutex.reference.v1')
    text = text.replace('SysMem exports missing', 'lightweight mutex exports missing')
    anchor = '            writer.print("],\\\"last_instructions\\\":[");'
    replacement = '''            writer.print("],\\\"workareas\\\":[");
            for (int index = 0; index < workareas.size(); ++index) {
                if (index != 0) writer.print(',');
                writer.print(workareas.get(index));
            }
            writer.print("],\\\"last_instructions\\\":[");'''
    if text.count(anchor) != 1:
        raise ValueError('Reference workarea output anchor changed')
    return text.replace(anchor, replacement)
