# SPDX-License-Identifier: MIT
"""Pin the generated-unit split with a synthetic unit shaped like the generator's."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

import aot_units

UNIT = r'''#include <cstdio>
#include <cstdint>
// Prelude declarations bound by the including unit.
static bool CheckExec(int pc);
#ifdef _MSC_VER
#pragma float_control(precise, on, push)
#endif
namespace NativeXmbAot {
struct Result { bool executed=false; int value=0; };
using u32 = std::uint32_t;
// Totals stay single objects shared by every unit.
std::uint64_t instructions = 0, codeMisses = 0;
inline bool faultDone = false;
static int cycleCache[8];
static const u32 bias[2] = {7u, 9u};
static constexpr u32 kMask = 0xffu;
bool observing = false;
void BeginWitness() { observing = true; const char *text = "{ not a brace }"; (void)text; }
static int Counter() { static int calls = 0; return ++calls; }
static bool Before(int pc) {
    /* a } inside a comment */
    if (CheckExec(pc)) return false;
    ++instructions; return true;
}
static void Unused() {}
static int metadataReady = 0;
static void PrepareMetadata() { static const int words[] = {1,2,3,4,5,6,7,8}; for (int i=0;i<8;++i) cycleCache[i]=words[i]; metadataReady=1; }
static Result Group0(int pc) {
Result result; if (!Before(pc)) return result;
result.value = cycleCache[0] + (int)bias[0] + Counter(); result.executed = true; return result;
}
static Result Group1(int pc) {
Result result; if (!Before(pc)) return result;
static const u32 local[] = {3u, 4u};
result.value = cycleCache[1] + (int)(local[1] & kMask) + Counter(); result.executed = true; return result;
}
static Result Group2(int pc) {
Result result; if (!Before(pc)) return result;
result.value = cycleCache[2] + (int)bias[1] + Counter(); result.executed = true; return result;
}
using Entry = Result (*)(int);
static const Entry entries[] = {&Group0, &Group1, &Group2};
static Result Run(int pc) { if (!metadataReady) PrepareMetadata(); return entries[pc](pc); }
}
#ifdef _MSC_VER
#pragma float_control(pop)
#endif
'''

HOST = r'''#include <cstdio>
static bool CheckExec(int pc) { return pc < 0; }
#include "Core/MIPS/NativeXmbAot.inl"
namespace NativeXmbAotHost { bool CheckExec(int pc) { return ::CheckExec(pc); } }
int main() {
    int total = 0;
    for (int pc = 0; pc < 3; ++pc) total = total * 100 + NativeXmbAot::Run(pc).value;
    NativeXmbAot::BeginWitness();
    std::printf("%d %llu %d\n", total, (unsigned long long)NativeXmbAot::instructions, NativeXmbAot::observing);
    return 0;
}
'''

CONTEXT = r'''#pragma once
namespace NativeXmbAotHost { bool CheckExec(int pc); }
static inline bool CheckExec(int pc) { return NativeXmbAotHost::CheckExec(pc); }
'''


class SplitTests(unittest.TestCase):
    def split(self, budget=1):
        return aot_units.split(UNIT.encode(), shard_bytes=budget)

    def test_groups_are_sharded_in_order_and_listed(self):
        files = self.split()
        shards = sorted(name for name in files if 'Shard' in name)
        self.assertEqual(shards, [aot_units.SHARD.format(i) for i in range(3)])
        for index, name in enumerate(shards):
            text = files[name].decode()
            self.assertIn('Result Group%d(int pc) {' % index, text)
            self.assertNotIn('static Result', text)
            self.assertTrue(text.rstrip().endswith('#endif'))
        units = files[aot_units.UNITS].decode()
        self.assertEqual([line.strip() for line in units.splitlines()[2:5]],
                         ['"${CMAKE_CURRENT_LIST_DIR}/NativeXmbAotShard%03d.cpp"' % i for i in range(3)])
        self.assertEqual(len([n for n in self.split(10 ** 9) if 'Shard' in n]), 1)

    def test_state_has_one_definition_and_helpers_are_copied(self):
        files = self.split()
        header = files[aot_units.SHARED].decode()
        main = files[aot_units.MAIN].decode()
        self.assertIn('extern std::uint64_t instructions, codeMisses;', header)
        self.assertIn('extern int cycleCache[8];', header)
        self.assertIn('extern const u32 bias[2];', header)
        self.assertIn('static constexpr u32 kMask', header)
        self.assertIn('static inline bool Before(int pc)', header)
        self.assertIn('Result Group2(int pc);', header)
        # Function-local state is never duplicated across units.
        self.assertIn('int Counter();', header)
        self.assertIn('\nint Counter() { static int calls', main)
        self.assertIn('extern const u32 bias[2] = {7u, 9u};', main)
        self.assertIn('\nint cycleCache[8];', main)
        self.assertIn('std::uint64_t instructions = 0, codeMisses = 0;', main)
        self.assertNotIn('Unused', header)
        self.assertNotIn('PrepareMetadata', header)
        self.assertNotIn('Group0(int pc) {', main)
        self.assertEqual(self.split(), files)

    def test_generated_paths(self):
        for name in self.split():
            self.assertTrue(aot_units.generated(name), name)
        self.assertFalse(aot_units.generated('Core/MIPS/MIPSTables.cpp'))
        self.assertFalse(aot_units.generated('Core/MIPS/NativeXmbAotShard1.cpp'))

    def test_rejects_unshardable_input(self):
        with self.assertRaises(aot_units.SplitError):
            aot_units.split(b'namespace NativeXmbAot {\nint x = 0;\n}\n')
        broken = UNIT.replace('static Result Group1', '#define X 1\nstatic Result Group1')
        with self.assertRaises(aot_units.SplitError):
            aot_units.split(broken.encode())

    def test_install_removes_stale_shards(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            aot_units.install(UNIT.encode(), root, shard_bytes=1)
            self.assertTrue((root / aot_units.SHARD.format(2)).is_file())
            aot_units.install(UNIT.encode(), root, shard_bytes=10 ** 9)
            self.assertTrue((root / aot_units.SHARD.format(0)).is_file())
            self.assertFalse((root / aot_units.SHARD.format(1)).exists())

    def test_split_program_matches_single_unit(self):
        compiler = os.environ.get('PSPLLR_TEST_CXX') or shutil.which('g++')
        if not compiler:
            self.skipTest('no C++ compiler: set PSPLLR_TEST_CXX or put g++ on PATH')
        outputs = []
        with tempfile.TemporaryDirectory() as name:
            for budget in (None, 1):
                root = Path(name) / ('single' if budget is None else 'split')
                (root / 'Core/MIPS').mkdir(parents=True)
                (root / 'host.cpp').write_text(HOST)
                sources = [root / 'host.cpp']
                if budget is None:
                    (root / aot_units.MAIN).write_text(UNIT)
                else:
                    (root / aot_units.UNIT_CONTEXT).write_text(CONTEXT)
                    for relative, data in aot_units.split(UNIT.encode(), budget).items():
                        (root / relative).write_bytes(data)
                        if relative.endswith('.cpp'):
                            sources.append(root / relative)
                program = root / 'program.exe'
                subprocess.run([compiler, '-std=c++17', '-O2', '-Wall', '-Werror', '-Wno-unused-function',
                                '-I', str(root), *map(str, sources), '-o', str(program)], check=True)
                outputs.append(subprocess.run([str(program)], check=True, capture_output=True, text=True).stdout)
        self.assertEqual(outputs[0], outputs[1])
        self.assertEqual(outputs[1], '90815 3 1\n')


if __name__ == '__main__':
    unittest.main()
