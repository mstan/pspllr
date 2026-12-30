# SPDX-License-Identifier: GPL-3.0-only
"""Execute the unchanged profiler with old/new instruction call boundaries.

Observe and MIPSState are explicit recording doubles. This checks diagnostic
dispatch, real profiler outputs and flag transitions, not Allegrex/LLE behavior.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from game_runtime_policy_test import DEFAULT_CXX
from pspllr_diagnostics import (AOT, PROFILE, PROFILE_GATE, OLD_INSTRUCTION,
                                NEW_INSTRUCTION, apply_instruction_calls)

PREAMBLE = r'''
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <vector>
using u32=uint32_t;using u64=uint64_t;
struct HLEFunction{u32 ID;const char *name;};
struct MIPSState{
 u32 r[32]{};bool me=false;mutable int meReads=0;
 bool IsMediaEngine()const{++meReads;return me;}
};
void Require(bool ok,const char *what){if(!ok)throw std::runtime_error(what);}
'''

STATE = r'''
namespace NativeXmbAot{bool observing=false;}
u64 instructions=0;int mutation=0;
std::vector<std::tuple<u32,u32,u64,bool,bool>> trace;
void NativeXmbAot::Observe(MIPSState *m,u32 pc,u32 op){
 trace.emplace_back(pc,op,NativeXmbProfile::total,NativeXmbProfile::enabled,m->me);
 if(mutation&1)NativeXmbProfile::enabled=!NativeXmbProfile::enabled;
 if(mutation&2)observing=!observing;
 if(mutation&4)m->me=!m->me;
 m->r[1]^=0x1234u;
}
void Step(MIPSState *mips,u32 pc,u32 word){using NativeXmbAot::observing;
@@CALL@@
}
void Reset(bool enabled,bool observing,u32 pc,u32 initial){
 if(!NativeXmbProfile::Allocate())throw std::runtime_error("profile storage");
 NativeXmbProfile::enabled=enabled;NativeXmbAot::observing=observing;
 NativeXmbProfile::total=NativeXmbProfile::outside=NativeXmbProfile::saturated=0;
 NativeXmbProfile::opCounts.fill(0);NativeXmbProfile::edges.clear();
 if(pc>=0x08000000u&&pc<0x0a000000u&&!(pc&3))(*NativeXmbProfile::pcCounts)[(pc-0x08000000u)>>2]=initial;
 instructions=std::numeric_limits<u64>::max()-1;trace.clear();
}
'''

CASES = r'''
int main(){try{
 u64 cases=0;
 for(bool me:{false,true})for(int flags=0;flags<4;++flags)for(int mutation=0;mutation<8;++mutation)
 for(u32 pc:{0x08800000u,0x08800001u,0x0a000000u,0x07fffffcu})
 for(u32 word:{0x24020001u,0x00200008u,0x0020f809u})for(u32 initial:{0u,0xffffffffu}){
  Original::Reset(flags&1,flags&2,pc,initial);Candidate::Reset(flags&1,flags&2,pc,initial);
  Original::mutation=Candidate::mutation=mutation;
  MIPSState a,b;a.me=b.me=me;a.r[1]=b.r[1]=0x08900000u;
  for(int step=0;step<4;++step){
   if(step==1){Original::NativeXmbProfile::enabled=Candidate::NativeXmbProfile::enabled=!(flags&1);}
   if(step==2){Original::NativeXmbAot::observing=Candidate::NativeXmbAot::observing=!(flags&2);}
   Original::Step(&a,pc,word);Candidate::Step(&b,pc,word);
   Require(Original::instructions==Candidate::instructions,"instruction counter mismatch");
   Require(Original::trace==Candidate::trace,"Observe order/arguments mismatch");
   Require(Original::NativeXmbProfile::enabled==Candidate::NativeXmbProfile::enabled&&Original::NativeXmbAot::observing==Candidate::NativeXmbAot::observing,"flag transition mismatch");
   Require(a.me==b.me&&a.meReads==b.meReads&&a.r[1]==b.r[1],"ME/input effects mismatch");
   Require(Original::NativeXmbProfile::total==Candidate::NativeXmbProfile::total&&Original::NativeXmbProfile::outside==Candidate::NativeXmbProfile::outside&&Original::NativeXmbProfile::saturated==Candidate::NativeXmbProfile::saturated,"profile total/saturation mismatch");
   Require(Original::NativeXmbProfile::opCounts==Candidate::NativeXmbProfile::opCounts&&Original::NativeXmbProfile::edges==Candidate::NativeXmbProfile::edges,"op/edge profile mismatch");
   if(pc>=0x08000000u&&pc<0x0a000000u&&!(pc&3))Require((*Original::NativeXmbProfile::pcCounts)[(pc-0x08000000u)>>2]==(*Candidate::NativeXmbProfile::pcCounts)[(pc-0x08000000u)>>2],"PC profile mismatch");
  }
  ++cases;
 }
 std::cout<<"cases="<<cases<<" flags/Observe/ME/profile/counters exact\n";return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 1;}}
'''


class InstructionDiagnosticTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        profile = os.environ.get('PSPLLR_DIAGNOSTIC_PROFILE')
        aot = os.environ.get('PSPLLR_DIAGNOSTIC_AOT')
        if not profile or not aot:
            raise unittest.SkipTest('Set frozen PSPLLR_DIAGNOSTIC_PROFILE/AOT and MSVC environment')
        cls.profile = Path(profile).read_text(encoding='utf-8')
        cls.original = Path(aot).read_bytes()
        cls.sites = cls.original.decode().count(OLD_INSTRUCTION)
        cls.files = {PROFILE: cls.profile.encode(), AOT: cls.original}
        cls.tmp = tempfile.TemporaryDirectory(prefix='pspllr-diagnostics-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.folder = Path(cls.tmp.name)
        header = '\n'.join(line for line in cls.profile.splitlines()
                           if not line.startswith('#include') and line != '#pragma once')
        variants = {
            'normal': NEW_INSTRUCTION,
            'profile-only': NEW_INSTRUCTION.replace('if (NativeXmbProfile::enabled || observing) {', 'if (NativeXmbProfile::enabled) {', 1),
            'observer-only': NEW_INSTRUCTION.replace('if (NativeXmbProfile::enabled || observing) {', 'if (observing) {', 1),
            'stale-counter': NEW_INSTRUCTION.replace('if (NativeXmbProfile::enabled || observing) ++instructions;', '++instructions;'),
            'skip-me-observer': NEW_INSTRUCTION.replace('if (NativeXmbProfile::enabled || observing) {', 'if (!mips->IsMediaEngine() && (NativeXmbProfile::enabled || observing)) {', 1),
        }
        for name, call in variants.items():
            source = PREAMBLE
            for namespace, boundary in [('Original', OLD_INSTRUCTION), ('Candidate', call)]:
                source += '\nnamespace '+namespace+'{\n'+header+'\n'+STATE.replace('@@CALL@@', boundary)+'\n}\n'
            source += CASES
            cpp = cls.folder/(name+'.cpp')
            cpp.write_bytes(source.encode())
            result = subprocess.run([str(DEFAULT_CXX), '/nologo', '/std:c++17', '/EHsc', '/O2', str(cpp),
                                     '/Fe'+str(cls.folder/(name+'.exe')), '/Fo'+str(cls.folder/(name+'.obj'))],
                                    cwd=cls.folder, capture_output=True, text=True, timeout=60,
                                    creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
            if result.returncode:
                raise AssertionError(result.stdout+result.stderr)

    def run_case(self, name):
        return subprocess.run([str(self.folder/(name+'.exe'))], capture_output=True, text=True,
                              timeout=20, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))

    def test_actual_profiler_flags_observe_me_saturation_edges_and_counts(self):
        result = self.run_case('normal')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('cases=1536 ', result.stdout)

    def test_lost_observer_profile_and_post_call_flag_changes_reject(self):
        for name in ['profile-only', 'observer-only', 'stale-counter', 'skip-me-observer']:
            with self.subTest(name=name):
                result = self.run_case(name)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('mismatch', result.stderr)

    def test_full_source_delta_is_only_exact_call_sites_and_is_reversible(self):
        result = apply_instruction_calls(self.files, self.sites)
        self.assertEqual(result[PROFILE], self.files[PROFILE])
        self.assertEqual(result[AOT].decode().count(NEW_INSTRUCTION), self.sites)
        self.assertEqual(result[AOT].decode().replace(NEW_INSTRUCTION, OLD_INSTRUCTION).encode(), self.original)
        self.assertEqual(self.sites, 68550)

    def test_missing_duplicate_partly_changed_sites_and_unknown_no_op_body_reject(self):
        for text, sites in [(self.original.decode().replace(OLD_INSTRUCTION, '', 1), self.sites),
                            (self.original.decode()+OLD_INSTRUCTION, self.sites),
                            (self.original.decode().replace(OLD_INSTRUCTION, NEW_INSTRUCTION, 1), self.sites),
                            (self.original.decode(), 0)]:
            with self.subTest(sites=sites, size=len(text)), self.assertRaises(ValueError):
                apply_instruction_calls(dict(self.files, **{AOT: text.encode()}), sites)
        with self.assertRaises(ValueError):
            apply_instruction_calls(dict(self.files, **{PROFILE: self.profile.replace(PROFILE_GATE, PROFILE_GATE+'\n    Unknown();').replace('if (!enabled || mips->IsMediaEngine()) return;', 'if (mips->IsMediaEngine()) return;', 1).encode()}), self.sites)


if __name__ == '__main__':
    unittest.main()
