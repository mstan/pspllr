#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Add the reached privileged VSH model query to the allocator profile fixture."""
from profile_fixture import source as memory_source


def source() -> str:
    text = memory_source().replace('ProfileMemoryContractReference', 'VshProfileContractReference')
    text = text.replace('LARGEST, 0xACBD88CA };',
                        'LARGEST, 0xACBD88CA, 0xF6427665, 0x21C243FE, 0x358CA1BB, 0xFC114573, 0xF77D77CB };')
    text = text.replace('isUserLibrary(memory, memory.internalRead32(library + 68))',
                        'isUserLibrary(memory, memory.internalRead32(library + 68), target)')
    text = text.replace('isUserLibrary(Memory memory, int address)',
                        'isUserLibrary(Memory memory, int address, int nid)')
    text = text.replace('String expected = "SysMemUserForUser";',
                        'String expected = nid == 0xF6427665 ? "ThreadManForKernel" :\n'
                        '            nid == 0x21C243FE ? "sceVshBridge" : "SysMemUserForUser";')
    text = text.replace('            call("profile.total_mem_size", 0xACBD88CA, 1);',
                        '            call("vsh.caller_user_level", 0xF6427665);\n'
                        '            call("vsh.get_model", 0x21C243FE, 1, 1, 0x20, 0, 0x4FD08);\n'
                        '            call("profile.total_mem_size", 0xACBD88CA, 1);\n'
                        '            call("vsh.sdk.set", 0x358CA1BB, 0x06060110);\n'
                        '            call("vsh.sdk.get", 0xFC114573);\n'
                        '            call("vsh.compiler.set", 0xF77D77CB, 0x00030306);')
    text = text.replace('boolean preserved = cpu._sp == saved._sp',
                        'boolean preserved = cpu._k1 == saved._k1 && cpu._sp == saved._sp')
    return text
