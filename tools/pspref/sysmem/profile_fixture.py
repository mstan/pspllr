#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Add the partition-size getter actually reached by PAF to the allocator cases."""
from pathlib import Path


def source() -> str:
    text = Path(__file__).with_name('SysMemContractReference.java').read_text(encoding='utf-8')
    text = text.replace('SysMemContractReference', 'ProfileMemoryContractReference')
    text = text.replace('int[] wanted = { ALLOC, HEAD, FREE, TOTAL, LARGEST };',
                        'int[] wanted = { ALLOC, HEAD, FREE, TOTAL, LARGEST, 0xACBD88CA };')
    text = text.replace('if (!ram(library, 36))', 'if (!ram(library, 80))')
    text = text.replace('if (nid != target) continue;',
                        'if (nid != target) continue;\n'
                        '                            if (!isUserLibrary(memory, memory.internalRead32(library + 68))) continue;')
    text = text.replace('            query("before");',
                        '            call("profile.total_mem_size", 0xACBD88CA, 1);\n            query("before");')
    marker = '    private static void resolve() throws Exception {'
    helper = '''    private static boolean isUserLibrary(Memory memory, int address) {
        String expected = "SysMemUserForUser";
        if (!ram(address, expected.length() + 1)) return false;
        for (int index = 0; index < expected.length(); ++index) {
            if (memory.read8(address + index) != expected.charAt(index)) return false;
        }
        return memory.read8(address + expected.length()) == 0;
    }

'''
    if text.count(marker) != 1:
        raise ValueError('Profile-memory export resolver anchor changed')
    return text.replace(marker, helper + marker)
