# SPDX-License-Identifier: GPL-3.0-only
"""Differential: every static VFPU/cache/sync binding against the interpreter.

Both sides run in the real runtime, linked from an existing native build
directory (PSPLLR_HOST_BUILD, the `build` folder beside `Source`). The native
side is the emitted statement plus the generated caller's `pc += 4`; the
reference is MIPSInterpret on the same word. The complete MIPSState bytes and
the memory window must match. States mix IEEE edge values, random bits, and
default and random operand prefixes. A wrong binding must be detected.
"""
import os
from pathlib import Path
import random
import subprocess
import tempfile
import unittest

from game_native_cpu import FAMILIES, Family, StaticPrimitive, static_primitive

STATES = 256
WINDOW = 0x08900000
MAIN = r'''
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "Core/MemMap.h"
#include "Core/Core.h"
#include "Core/MIPS/MIPS.h"
#include "Core/MIPS/Interpreter.h"
#include "Core/MIPS/InterpreterVFPU.h"
#include "Core/MIPS/MIPSTables.h"
struct Site { u32 word; const char *name; void (*native)(MIPSState *); bool wrong; };
@@SITES@@
static u64 seed;
static u32 Random() { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (u32)(seed >> 16); }
static u32 Value() {
    static const u32 edges[] = {0, 0x80000000, 0x3f800000, 0xbf800000, 0x7f800000, 0xff800000, 0x7fc00000, 0xffc00001,
        0x7f800001, 0xff812345, 1, 0x80000001, 0x007fffff, 0x807fffff, 0x00800000, 0x7f7fffff, 0xff7fffff, 0x4f000000,
        0xcf000000, 0x4effffff, 0x5f000000, 0x3f000000, 0x40000000, 0x40800000, 0x3effffff, 0x7fffffff, 0xffffffff, 0x00010001};
    switch (Random() % 4) {
    case 0: case 1: return edges[Random() % (sizeof(edges) / 4)];
    case 2: return Random();
    default: { const float f = (float)((s32)Random() >> (Random() % 31)) / 256.0f; u32 v; std::memcpy(&v, &f, 4); return v; }
    }
}
int main() {
    Memory::g_MemorySize = Memory::RAM_NORMAL_SIZE;
    if (!Memory::Init(Memory::MemMapSetupFlags::Default)) { std::puts("memory"); return 2; }
    MIPSState &cpu = mipsr4k;
    cpu.space = &Memory::g_mainSpace;
    const u32 window = @@WINDOW@@u, bytes = 0x400;
    u8 *memory = Memory::GetPointerWriteUnchecked(window);
    std::vector<u8> before(sizeof(MIPSState)), native(sizeof(MIPSState)), original(sizeof(MIPSState));
    std::vector<u8> memoryBefore(bytes), memoryNative(bytes);
    u64 states = 0, changed = 0; int failures = 0, caught = 0, controls = 0;
    for (const Site &site : sites) {
        const MIPSOpcode op(site.word);
        if (std::string(MIPSGetName(op)) != site.name) { std::printf("%08x is %s, not %s\n", site.word, MIPSGetName(op), site.name); ++failures; continue; }
        bool different = false;
        for (int n = 0; n < @@STATES@@; ++n) {
            seed = 0x9e3779b97f4a7c15ull * ((u64)site.word * 1024 + n + 1) | 1;
            for (u32 &v : cpu.vi) v = Value();
            for (u32 &v : cpu.fi) v = Value();
            for (int i = 1; i < 32; ++i) cpu.r[i] = Random();
            cpu.r[0] = 0;
            for (int i = 0; i < 16; ++i) cpu.vfpuCtrl[i] = Random();
            const bool plain = n % 3 == 0;
            cpu.vfpuCtrl[VFPU_CTRL_SPREFIX] = plain ? 0xe4 : Random() & 0xfffff;
            cpu.vfpuCtrl[VFPU_CTRL_TPREFIX] = plain ? 0xe4 : Random() & 0xfffff;
            cpu.vfpuCtrl[VFPU_CTRL_DPREFIX] = plain ? 0 : Random() & 0xfff;
            cpu.vfpuCtrl[VFPU_CTRL_CC] = Random() & 0x3f;
            cpu.pc = 0x08804000; cpu.nextPC = Random() & ~3u; cpu.inDelaySlot = n % 5 == 0;
            cpu.lo = Random(); cpu.hi = Random(); cpu.downcount = (int)Random();
            const u32 kind = site.word >> 26;
            const u32 align = kind == 50 || kind == 58 || kind == 53 || kind == 61 ? 4 : 16;
            if (kind == 47 || kind == 50 || kind == 53 || kind == 54 || kind == 58 || kind == 61 || kind == 62)
                cpu.r[(site.word >> 21) & 31] = window + 0x200 + Random() % 8 * align;
            for (u32 i = 0; i < bytes; i += 4) { const u32 v = Value(); std::memcpy(memory + i, &v, 4); }
            std::memcpy(before.data(), (void *)&cpu, before.size());
            std::memcpy(memoryBefore.data(), memory, bytes);
            site.native(&cpu); cpu.pc += 4;
            std::memcpy(native.data(), (void *)&cpu, native.size());
            std::memcpy(memoryNative.data(), memory, bytes);
            std::memcpy((void *)&cpu, before.data(), before.size());
            std::memcpy(memory, memoryBefore.data(), bytes);
            coreState = CORE_RUNNING_CPU;
            MIPSInterpret(&cpu, op);
            std::memcpy(original.data(), (void *)&cpu, original.size());
            if (coreState != CORE_RUNNING_CPU) { std::printf("%08x %s stopped the interpreter\n", site.word, site.name); ++failures; break; }
            ++states; const u32 pc = cpu.pc; cpu.pc = 0x08804000; const bool registers = std::memcmp((void *)&cpu, before.data(), before.size()) != 0; cpu.pc = pc;
            changed += registers || std::memcmp(memory, memoryBefore.data(), bytes) != 0;
            if (native != original || std::memcmp(memory, memoryNative.data(), bytes) != 0) { different = true; break; }
        }
        if (site.wrong) { ++controls; caught += different; }
        else if (different) { std::printf("%08x %s differs\n", site.word, site.name); ++failures; }
    }
    if (caught != controls || !controls) { std::printf("controls: %d of %d detected\n", caught, controls); ++failures; }
    std::printf("words %d states %llu changed %llu controls %d failures %d\n", (int)(sizeof(sites) / sizeof(sites[0])) - controls,
        (unsigned long long)states, (unsigned long long)changed, controls, failures);
    return failures != 0;
}
'''


def encodings(entry, word):
    """Every selectable table entry below one primary opcode, as (word, mnemonic)."""
    if isinstance(entry, Family):
        for selector, child in entry.operations.items():
            yield from encodings(child, word | selector << entry.shift)
    else:
        yield word, entry[0]


def words(rng):
    """Every binding, all vector sizes, with random operand fields."""
    for opcode, family in FAMILIES.items():
        for word, mnemonic in encodings(family, opcode << 26):
            if opcode in (50, 53, 54, 58, 61, 62):
                draws = [word | rng.randrange(1, 32) << 21 | rng.randrange(32) << 16 |
                         (rng.randrange(-16, 16) * 16 & 0xfffc) | rng.randrange(4 if opcode in (50, 58) else 2)
                         for _ in range(24)]
            elif opcode == 18:
                draws = [word | rng.randrange(32) << 16 | rng.randrange(256) for _ in range(48)]
            elif opcode == 55:
                draws = [word | rng.randrange(1 << 23) for _ in range(32)]
            elif opcode == 63:
                draws = [0xffff0000, 0xffff0320, 0xffff040d] + [word | rng.randrange(1 << 26) for _ in range(5)]
            else:
                # Bits 16 up hold vt, a scale or a constant where the table does not select with them.
                selector = (word >> 21) & 31
                free = 7 if opcode in (24, 25, 27) else 5 if opcode == 60 and selector != 28 or opcode == 52 and selector > 2 else 0
                draws = [word | size | rng.randrange(1 << 16) & 0x7f7f | rng.randrange(1 << free) << 16
                         for size in (0, 0x80, 0x8000, 0x8080) for _ in range(6)]
            for draw in draws:
                yield draw, static_primitive('vfpu', draw)
    for function in range(32):
        word = 47 << 26 | rng.randrange(1, 32) << 21 | function << 16 | rng.randrange(-256, 256) & 0xffff
        yield word, static_primitive('cache', word)
    yield 15, static_primitive('sync', 15)


@unittest.skipUnless(os.environ.get('PSPLLR_HOST_BUILD'), 'Set PSPLLR_HOST_BUILD to a native build directory')
class StaticPrimitiveDifferential(unittest.TestCase):
    def commands(self, build):
        """The build's own compile flags and link line."""
        lines = subprocess.check_output(['ninja', '-t', 'commands', 'PPSSPPHeadless'], cwd=build, text=True).splitlines()
        host = [line for line in lines if line.rstrip().endswith('Headless.cpp') and ' -c ' in line]
        link = [line for line in lines if 'Headless.cpp' in line and ' -c ' not in line and ' -o ' in line]
        self.assertEqual((len(host), len(link)), (1, 1), 'unexpected build commands')
        return host[0], link[0]

    def build(self, build, folder, text):
        """Compile one test program with the build's own flags and link it to the real runtime."""
        compile_line, link_line = StaticPrimitiveDifferential.commands(self, build)
        source, unit, host, program = (folder / x for x in ('test.cpp', 'test.obj', 'host.obj', 'test.exe'))
        source.write_text(text, encoding='utf-8')
        tokens = compile_line.split()
        object_name = tokens[tokens.index('-o') + 1]
        command = compile_line.replace(tokens[-1], str(source)).replace('-o ' + object_name, '-o ' + str(unit))
        command = command.replace(object_name + '.d', str(folder / 'test.d')).replace('-MT ' + object_name, '')
        subprocess.run(command, cwd=build, check=True)
        subprocess.run(['objcopy', '--redefine-sym', 'main=headless_main', str(build / object_name), str(host)], check=True)
        # cmd /C "cd . && g++ ... && cd ." wraps the linker on Windows.
        link = next(part for part in link_line.split('&&') if ' -o ' in part).strip()
        target = link.split(' -o ', 1)[1].split()[0]
        link = link.replace(object_name, f'{host} {unit}').replace(' -o ' + target, ' -o ' + str(program))
        link = ' '.join(t for t in link.split() if not t.startswith('-Wl,--out-implib'))
        subprocess.run(link, cwd=build, check=True)
        return program

    def test_every_binding_matches_the_interpreter(self):
        build = Path(os.environ['PSPLLR_HOST_BUILD']).resolve()
        rng = random.Random(20261228)
        sites = [(word, operation, False) for word, operation in words(rng)]
        self.assertTrue(all(operation for _, operation, _ in sites))
        covered = {operation.mnemonic for _, operation, _ in sites}
        expected = {name for opcode, family in FAMILIES.items() for _, name in encodings(family, opcode << 26)}
        self.assertEqual(covered, expected | {'cache', 'sync'})
        # Negative controls: a neighbouring primitive and a missing prefix effect.
        vadd, vpfx = 24 << 26 | 0x8080, 55 << 26 | 0x1b
        sites += [(vadd, StaticPrimitive('vadd', 'Int_VDot', vadd), True), (vpfx, StaticPrimitive('vpfxs', 'Int_Sync', vpfx), True)]
        text = ''.join(f'static void Site{i}(MIPSState *mips) {{ {operation.expression}\n}}\n'
                       for i, (_, operation, _) in enumerate(sites))
        text += 'static const Site sites[] = {\n' + ''.join(
            f'{{0x{word:08x}u,"{operation.mnemonic}",Site{i},{str(wrong).lower()}}},\n'
            for i, (word, operation, wrong) in enumerate(sites)) + '};\n'
        with tempfile.TemporaryDirectory(prefix='pspllr-static-') as name:
            folder = Path(name)
            program = self.build(build, folder, MAIN.replace('@@SITES@@', text).replace('@@WINDOW@@', hex(WINDOW))
                                 .replace('@@STATES@@', str(STATES)))
            result = subprocess.run([str(program)], cwd=folder, capture_output=True, text=True, timeout=1200)
        print('\n' + result.stdout.strip())
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
