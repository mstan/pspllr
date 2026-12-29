# SPDX-License-Identifier: GPL-3.0-only
"""Data-access admission, import binding and profile storage of generated code."""
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest

from input_generate import link_modules
from xmb_aot import RUNTIME

# MaxSizeAtAddress/IsValidRange and IsMediaEngine: PPSSPP Core/MemMap.h and
# Core/MIPS/MIPS.h (GPL-2.0-or-later).
HOST = r'''
#include <cstdint>
#include <cstdio>
using u32=std::uint32_t; using u64=std::uint64_t;
namespace Memory {
u32 g_MemorySize=0x02000000;
u32 MaxSizeAtAddress(u32 a) {
    if ((a&0x3E000000)==0x08000000) return 0x08000000+g_MemorySize-(a&0x3FFFFFFF);
    if ((a&0xBF800000)==0x04000000) return 0x04800000-(a&0x3FFFFFFF);
    if ((a&0x3FFFC000)==0x00010000) return 0x00014000-(a&0x3FFFFFFF);
    if ((a&0x3FFFFFFF)>=0x08000000 && (a&0x3FFFFFFF)<0x08000000+g_MemorySize) return 0x08000000+g_MemorySize-(a&0x3FFFFFFF);
    return 0;
}
bool IsValidRange(u32 a,u32 size) { return size<=MaxSizeAtAddress(a); }
struct AddressSpace { u32 edramSize=0; bool IsMediaEngine() const { return edramSize!=0; } };
}
struct MIPSState { Memory::AddressSpace *space; bool IsMediaEngine() const { return space && space->IsMediaEngine(); } };
u64 unsupportedData=0;
'''
MAIN = r'''
int main() {
    Memory::AddressSpace cpu, me; me.edramSize=0x00200000;
    MIPSState main{&cpu}, media{&me};
    struct { u32 address, size, alignment; bool cpu, me; } cases[] = {
        {0x08804000,4,4,true,true}, {0x48804000,4,4,true,true}, {0x88000000,4,4,true,true},
        {0x09fffffc,4,4,true,true}, {0x09fffff0,16,16,true,true}, {0x0a000000,4,4,false,false},
        {0x04000000,4,4,true,false}, {0x44154000,16,16,true,false}, {0x047ffffc,4,4,true,false},
        {0x04800000,4,4,false,false}, {0x84000000,4,4,false,false},
        {0x00010000,4,4,true,false}, {0x00013ffc,4,4,true,false}, {0x00013ffc,16,4,false,false},
        {0x00014000,4,4,false,false}, {0x0000fffc,4,4,false,false}, {0,4,4,false,false},
        {0x04000002,4,4,false,false}, {0x00010001,2,2,false,false}, {0x08804001,4,4,false,false},
        {0xbc000000,4,4,false,false}, {0x04000001,1,1,true,false}};
    int failed=0; u64 rejected=0;
    for (auto &c : cases) {
        const bool a=Data(&main,c.address,c.size,c.alignment), b=Data(&media,c.address,c.size,c.alignment);
        rejected+=!c.cpu; rejected+=!c.me;
        if (a!=c.cpu || b!=c.me) { std::printf("%08x size %u: cpu %d me %d\\n",c.address,c.size,a,b); ++failed; }
    }
    if (unsupportedData!=rejected) { std::puts("rejection count"); ++failed; }
    return failed;
}
'''


class AdmissionTests(unittest.TestCase):
    def test_data_admits_only_plain_memory_of_the_running_cpu(self):
        compiler = os.environ.get('CXX') or shutil.which('g++')
        if not compiler:
            self.skipTest('no C++ compiler')
        start = RUNTIME.index('static bool Data(')
        body = RUNTIME[start:RUNTIME.index('\n}\n', start) + 3]
        with tempfile.TemporaryDirectory() as folder:
            source, program = Path(folder) / 'data.cpp', Path(folder) / 'data.exe'
            source.write_text(HOST + body + MAIN, encoding='utf-8')
            subprocess.run([compiler, '-std=c++17', '-O2', '-static', str(source), '-o', str(program)], check=True)
            run = subprocess.run([str(program)], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stdout)

    def test_import_binding(self):
        """Service HLE, original export, preferred-but-absent library, unknown."""
        def module(imports, exports=()):
            return dict(address=0x1000, imports=imports, exports=exports), bytearray(64)
        nids = [1, 2, 3]
        game = module([dict(name='Plain', stub=0x1000, nids=nids), dict(name='Preferred', stub=0x1018, nids=nids)])
        abi = {'Plain': {1: 0x100c, 2: 0x104c}, 'Preferred': {1: 0x200c, 2: 0x204c}}
        library = module([], [dict(name='Preferred', functions=[(1, 0x08900000)])])

        def words(modules):
            counts = link_modules(modules, abi, {'Preferred'})
            return counts, [struct.unpack_from('<II', game[1], i * 8) for i in range(6)]
        invalid = (0x03e00008, 0x03ffffcc)
        counts, alone = words(dict(game=game))
        self.assertEqual(alone, [(0x03e00008, 0x100c), (0x03e00008, 0x104c), invalid,
                                 (0x03e00008, 0x200c), (0x03e00008, 0x204c), invalid])
        self.assertEqual(counts, dict(exports=0, hle=4, unresolved=2))
        counts, linked = words(dict(game=game, library=library))
        self.assertEqual(linked[3], (0x08000000 | (0x08900000 >> 2), 0))
        self.assertEqual(counts['exports'], 1)

    def test_profile_storage_is_not_emitted_per_unit(self):
        header = (Path(__file__).parent / 'runtime/Core/MIPS/NativeXmbProfile.h').read_text(encoding='utf-8')
        self.assertNotRegex(header, r'inline (?:std::array<u32, 0x00800000>|PcCounts) pcCounts')


if __name__ == '__main__':
    unittest.main()
