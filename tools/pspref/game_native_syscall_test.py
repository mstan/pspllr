# SPDX-License-Identifier: GPL-3.0-only
"""Exercise emitted syscall control flow against the pinned donor function.

The compiled tests extract actual Int_Syscall, verify its source hash and bind
both it and the generated boundary to the same explicit native HLE spies. The
small caller models the existing post-semantic cycle/delay completion, including
its unconditional AOT PC increment. This checks integration control flow, not
guest firmware behavior, independent LLE correctness or game performance.

Run from an MSVC developer environment with process-local TEMP/TMP:
  python -B game_native_syscall_test.py --donor-root <selected source tree>
PSPLLR_SYSCALL_DONOR_ROOT / PSPLLR_SYSCALL_CXX configure the same inputs;
PSPLLR_POLICY_DONOR_ROOT / PSPLLR_POLICY_CXX are accepted fallbacks. Without a
donor root the compiled integration class explicitly skips; admission tests run.
No donor source is changed or built. Only one tiny temporary spy binary is made.
"""
from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest

from game_native_syscall import expression
from game_runtime_policy_test import DEFAULT_CXX, definition


REFERENCE_FUNCTION_SHA256 = '23328f498a599fec93228e2bbcce4584a3703c87260956b6ef8c6cf7071675ce'
FIXTURE_WORD = 0x0001234c

PREFIX = r'''
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
using u32=std::uint32_t;
struct MIPSOpcode { u32 encoding; explicit MIPSOpcode(u32 value):encoding(value){} };
enum { MIPS_REG_V0=2 };
enum class ExecExceptionType { ILLEGAL };
struct MIPSState {
    u32 pc=0x8800, nextPC=0x9900, r[32]{}, fcr31=3;
    int downcount=100;
    bool inDelaySlot=false;
    bool IsMediaEngine() const { return false; }
};
namespace MeCore { bool SyscallDoesNothing(MIPSOpcode,u32) { return false; } }
void Core_ExecException(u32,u32,ExecExceptionType) {}
struct Witness {
    int phase=0, restores=0, applies=0, calls=0, atCallDowncount=0;
    bool valid=true, atCallDelay=false;
    u32 atCallPC=0, atCallNext=0, syscallPC=0, word=0, applyFcr31=0;
};
Witness witness;
int mode=0, hostRounding=3;
void RestoreHostRoundingMode() {
    witness.valid &= witness.phase==0;
    witness.phase=1; ++witness.restores; hostRounding=0;
}
void CallSyscallWithPC(MIPSState *m,MIPSOpcode op,u32 pc) {
    witness.valid &= witness.phase==1 && hostRounding==0;
    witness.phase=2; ++witness.calls;
    witness.atCallPC=m->pc; witness.atCallNext=m->nextPC;
    witness.atCallDelay=m->inDelaySlot; witness.atCallDowncount=m->downcount;
    witness.syscallPC=pc; witness.word=op.encoding;
    m->downcount-=17;  // Native HLE guest-time cost, not the instruction cycle.
    m->r[2]=0x13579;
    if (mode==1) {  // A native scheduler installed another thread's CPU state.
        m->pc=0xaa00; m->nextPC=0xbb00; m->inDelaySlot=false;
        m->downcount=700; m->fcr31=2; m->r[4]=0x9988;
    } else if (mode==2) {
        m->r[2]=0x8002013c;  // Native HLE rejection must remain a real error.
    } else if (mode==3) {
        m->r[31]=m->pc; m->pc=0xcc00; m->fcr31=1;  // Queued guest callback.
    }
}
void ApplyHostRoundingMode(const MIPSState *m) {
    witness.valid &= witness.phase==2;
    witness.phase=3; ++witness.applies; witness.applyFcr31=m->fcr31;
    hostRounding=m->fcr31 & 3;
}
'''


SUFFIX = r'''
static void FinishCaller(MIPSState *m,bool wasDelay) {
    --m->downcount;  // Pinned fixed syscall cycle, charged after native HLE.
    if (m->inDelaySlot && wasDelay) { m->pc=m->nextPC; m->inDelaySlot=false; }
    // The real caller's StepIRBlock classifies syscall as IRBlockEnd::NOW.
}
static bool SameState(const MIPSState &a,const MIPSState &b) {
    if (a.pc!=b.pc || a.nextPC!=b.nextPC || a.downcount!=b.downcount ||
        a.inDelaySlot!=b.inDelaySlot || a.fcr31!=b.fcr31) return false;
    for (int r=0;r<32;++r) if (a.r[r]!=b.r[r]) return false;
    return true;
}
static bool SameWitness(const Witness &a,const Witness &b) {
    return a.phase==b.phase && a.restores==b.restores && a.applies==b.applies &&
        a.calls==b.calls && a.valid==b.valid && a.atCallDelay==b.atCallDelay &&
        a.atCallDowncount==b.atCallDowncount && a.atCallPC==b.atCallPC &&
        a.atCallNext==b.atCallNext && a.syscallPC==b.syscallPC &&
        a.word==b.word && a.applyFcr31==b.applyFcr31;
}
static void ResetSpies() { witness=Witness{}; hostRounding=3; }
int main(int argc,char **argv) {
    if (argc!=3) return 2;
    std::string variant=argv[1], scenario=argv[2];
    MIPSState initial;
    initial.r[5]=0xabc;
    initial.inDelaySlot=scenario.find("delay")!=std::string::npos;
    mode=scenario.find("reschedule")!=std::string::npos ? 1 :
         scenario.find("error")!=std::string::npos ? 2 :
         scenario.find("callback")!=std::string::npos ? 3 : 0;
    MIPSState floor=initial, actual=initial;
    ResetSpies();
    const bool wasDelay=floor.inDelaySlot;
    Int_Syscall(&floor,MIPSOpcode(@@WORD@@u));
    FinishCaller(&floor,wasDelay);
    Witness expectedWitness=witness; const int expectedRounding=hostRounding;
    if (!witness.valid || witness.phase!=3 || witness.restores!=1 || witness.applies!=1 ||
        witness.calls!=1 || witness.atCallDelay || witness.atCallDowncount!=100 ||
        witness.syscallPC!=initial.pc-4 || witness.word!=@@WORD@@u ||
        witness.atCallPC!=(initial.inDelaySlot ? initial.nextPC : initial.pc+4)) {
        std::fputs("reference provider/caller precondition failed\n",stderr); return 3;
    }
    ResetSpies();
    @@SELECT@@
    if (!SameState(floor,actual) || !SameWitness(expectedWitness,witness) ||
        expectedRounding!=hostRounding || !witness.valid) {
        std::fputs("native syscall boundary differs from pinned control flow\n",stderr);
        return 1;
    }
    return 0;
}
'''


def harness(reference):
    body = expression(SimpleNamespace(op='syscall', word=FIXTURE_WORD))
    variants = {
        'native': body,
        'wrong_syscall_pc': body.replace('mips->pc - 4;', 'mips->pc;'),
        'uncleared_delay': body.replace('mips->inDelaySlot = false;', ''),
        'no_round_restore': body.replace('RestoreHostRoundingMode();', ''),
        'no_pc_compensation': body.replace('mips->pc -= 4;', ''),
        'stale_pc_restore': body + '\nmips->pc = nativeSyscallPC + 4;',
        'precharge': body,
    }
    generated = []
    for name, variant in variants.items():
        precharge = '--mips->downcount;\n' if name == 'precharge' else ''
        postcharge = '' if name == 'precharge' else '--mips->downcount;\n'
        generated.append(f'void Native_{name}(MIPSState *mips) {{\n'
                         'const bool wasDelay=mips->inDelaySlot;\n' + precharge + variant +
                         '\nmips->pc += 4;\n' + postcharge +
                         'if (mips->inDelaySlot && wasDelay) { mips->pc=mips->nextPC; mips->inDelaySlot=false; }\n}\n')
    selector = '\n'.join(('if' if index == 0 else 'else if') +
                         f' (variant=="{name}") Native_{name}(&actual);'
                         for index, name in enumerate(variants)) + '\nelse return 2;'
    suffix = SUFFIX.replace('@@WORD@@', str(FIXTURE_WORD)).replace('@@SELECT@@', selector)
    return '\n'.join([PREFIX, reference, *generated, suffix])


class SyscallEmissionTests(unittest.TestCase):
    def test_admission_requires_a_real_constant_syscall(self):
        for word in (0x0000000c, FIXTURE_WORD, 0x03ffffcc):
            with self.subTest(word=word):
                body = expression(SimpleNamespace(op='syscall', word=word))
                self.assertIn(f'CallSyscallWithPC(mips, MIPSOpcode(0x{word:08x}u), nativeSyscallPC);', body)
        for op, word in (('addu', FIXTURE_WORD), ('syscall', 0), ('syscall', 0x8000000c),
                         ('syscall', -1), ('syscall', 0x10000000c), ('syscall', True),
                         ('syscall', '0x0000000c')):
            with self.subTest(op=op, word=word), self.assertRaises(ValueError):
                expression(SimpleNamespace(op=op, word=word))


class CompiledSyscallTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root = os.environ.get('PSPLLR_SYSCALL_DONOR_ROOT') or os.environ.get('PSPLLR_POLICY_DONOR_ROOT')
        if not root:
            raise unittest.SkipTest('Set PSPLLR_SYSCALL_DONOR_ROOT or --donor-root for compiled semantic spies')
        donor = Path(root).resolve(strict=True)
        source = (donor / 'Core/MIPS/Interpreter.cpp').read_text(encoding='utf-8')
        reference = definition(source, 'void Int_Syscall(MIPSState *mips, MIPSOpcode op) {')
        if hashlib.sha256(reference.encode()).hexdigest() != REFERENCE_FUNCTION_SHA256:
            raise ValueError('Pinned Int_Syscall control flow changed; review before updating its reference hash')
        compiler = Path(os.environ.get('PSPLLR_SYSCALL_CXX') or
                        os.environ.get('PSPLLR_POLICY_CXX') or str(DEFAULT_CXX)).resolve(strict=True)
        cls.temporary = tempfile.TemporaryDirectory(prefix='pspllr-native-syscall-')
        cls.addClassCleanup(cls.temporary.cleanup)
        folder = Path(cls.temporary.name)
        cpp = folder / 'syscall_spy.cpp'
        cls.exe = folder / 'syscall_spy.exe'
        cpp.write_text(harness(reference), encoding='utf-8')
        result = subprocess.run([str(compiler), '/nologo', '/std:c++17', '/EHsc', '/Od',
                                 str(cpp), '/Fe:' + str(cls.exe), '/link', '/INCREMENTAL:NO'],
                                cwd=folder, capture_output=True, text=True, encoding='utf-8',
                                errors='replace', timeout=60,
                                creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)

    def probe(self, variant, scenario):
        return subprocess.run([str(self.exe), variant, scenario], cwd=self.exe.parent,
                              capture_output=True, text=True, encoding='utf-8', errors='replace',
                              timeout=10, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))

    def test_native_continuations_preserve_hle_observations_and_rescheduled_state(self):
        for scenario in ('ordinary', 'delay', 'reschedule', 'delay-reschedule',
                         'error', 'delay-error', 'callback', 'delay-callback'):
            with self.subTest(scenario=scenario):
                result = self.probe('native', scenario)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_original_spies_reject_pc_delay_rounding_and_cycle_faults(self):
        for variant, scenario in (('wrong_syscall_pc', 'ordinary'), ('uncleared_delay', 'delay'),
                                  ('no_round_restore', 'delay'), ('no_pc_compensation', 'reschedule'),
                                  ('stale_pc_restore', 'delay-reschedule'), ('precharge', 'delay')):
            with self.subTest(variant=variant):
                result = self.probe(variant, scenario)
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                self.assertIn('boundary differs from pinned control flow', result.stderr)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(add_help=False)
    parser.add_argument('--donor-root', type=Path)
    parser.add_argument('--compiler', type=Path)
    args, remaining = parser.parse_known_args()
    if args.donor_root:
        os.environ['PSPLLR_SYSCALL_DONOR_ROOT'] = str(args.donor_root)
    if args.compiler:
        os.environ['PSPLLR_SYSCALL_CXX'] = str(args.compiler)
    unittest.main(argv=[sys.argv[0], *remaining])
