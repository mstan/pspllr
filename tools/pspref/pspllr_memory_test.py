# SPDX-License-Identifier: GPL-3.0-only
"""Execute actual old/new AOT guards and donor address predicates.

Word storage and debugger callbacks are explicit recording doubles. This is
guard equivalence, not memory-device, Allegrex, hardware or LLE qualification.
"""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

from game_runtime_policy_test import DEFAULT_CXX, definition
from pspllr_memory import AOT, HEADER, MAIN_DELEGATE, OLD, apply
from xmb_build import git

PREAMBLE = r'''
#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
using u32=uint32_t;using u64=uint64_t;
void Require(bool ok,const char *label){if(!ok)throw std::runtime_error(label);}
namespace Memory {
u32 g_MemorySize=0;
@@CONSTANTS@@
@@PREDICATES@@
struct AddressSpace {
 u32 edramSize=0,word=0;mutable int validations=0,reads=0;
 bool IsMediaEngine()const{return edramSize!=0;}
 bool IsValid4AlignedAddress(u32 address)const;
 u32 ReadUnchecked_U32(u32)const{++reads;return word;}
};
@@SPACE_VALIDATOR@@
}
struct MIPSState{u32 pc=0;bool inDelaySlot=false;Memory::AddressSpace *space=nullptr;};
struct MIPSOpcode{u32 word;explicit MIPSOpcode(u32 w):word(w){}};
struct Info{} info;
u32 flags=0;std::vector<int> trace;
const Info *MIPSGetInstruction(MIPSOpcode){trace.push_back(1);return flags&32?nullptr:&info;}
bool CheckExecBreakpoints(MIPSState*,u32){trace.push_back(2);return flags&4;}
bool CheckMemBreakpoints(MIPSState*,const Info*,MIPSOpcode){trace.push_back(3);return flags&8;}
bool CheckRegBreakpoints(MIPSState*,const Info*,MIPSOpcode,u32){trace.push_back(4);return flags&16;}
struct Breakpoints{bool HasMemChecks(){return flags&1;}u32 GetRegBreakpointMask(){return flags&2;}}g_breakpoints;
'''

CASES = r'''
u64 cases=0,fast=0,fallback=0;
void Case(u32 pc,u32 size,u32 edram,u32 options){
 Memory::g_MemorySize=size;Memory::AddressSpace a,b;a.edramSize=b.edramSize=edram;
 a.word=b.word=0x01234567;flags=options>>5;
 MIPSState ma{pc,bool(options&1),&a},mb=ma;mb.space=&b;
 const u32 requested=options&2?pc+4:pc;const u32 word=options&4?a.word^1:a.word;
 const bool control=options&8,checks=options&16;
 Original::Result ra;Candidate::Result rb;Original::codeMisses=Candidate::codeMisses=0;
 trace.clear();bool va=Original::Before(&ma,requested,word,control,checks,ra);auto ta=trace;
 trace.clear();bool vb=Candidate::Before(&mb,requested,word,control,checks,rb);
 Require(va==vb && ra.stopped==rb.stopped && ra.executed==rb.executed && ra.ended==rb.ended,"guard mismatch");
 Require(a.reads==b.reads && ta==trace && Original::codeMisses==Candidate::codeMisses,"read/callback/error mismatch");
 Require(ma.pc==mb.pc && ma.inDelaySlot==mb.inDelaySlot && a.word==b.word,"guest input mutated");
 const bool reached=!(options&2)&&!(control&&ma.inDelaySlot);
 const bool selected=reached&&edram==0&&(pc&0x3E000003u)==0x08000000u;
 Require(a.validations==(reached?1:0) && b.validations==(reached&&!selected?1:0),"selected fast/fallback path mismatch");
 if(selected)++fast;else if(reached)++fallback;++cases;
}
int main(){try{
 std::vector<u32> addresses;
 for(u32 base:{0u,0x10000u,0x14000u,0x04000000u,0x04800000u,0x08000000u,0x0A000000u,0x0C000000u,0x1FFFFFFCu,0xBFC00000u})
  for(u32 alias:{0u,0x40000000u,0x80000000u,0xC0000000u})for(int delta=-4;delta<=4;++delta)addresses.push_back((base|alias)+delta);
 for(u32 size:{0u,0x01000000u,0x02000000u,0x04000000u})for(u32 edram:{0u,0x40000u,0x200000u})
  for(u32 pc:addresses)for(u32 option:{0u,1u,2u,3u,4u,8u,9u,16u,16u|32u,16u|64u,16u|128u,16u|32u|256u,16u|64u|512u,16u|32u|64u|1024u})Case(pc,size,edram,option);
 u32 rng=0x5a173b29;for(int i=0;i<100000;++i){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;Case(rng,0x02000000u,0,0);Case(rng,0x04000000u,0x40000u,16);}
 Require(fast>0&&fallback>0,"both paths required");
 // A legal code write must be seen on the very next guard invocation.
 Memory::AddressSpace memory;memory.word=0x01234567;MIPSState m{0x08800000u,false,&memory};flags=0;
 Candidate::Result r;Require(Candidate::Before(&m,m.pc,memory.word,false,false,r),"initial live code");
 memory.word^=1;Require(!Candidate::Before(&m,m.pc,0x01234567,false,false,r),"changed code must reject");
 Require(memory.reads==2,"word must be re-read each time");
 std::cout<<"cases="<<cases<<" fast="<<fast<<" fallback="<<fallback<<" live-change-rejected\n";return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 1;}}
'''


class CompiledMemoryGuardTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root, aot = os.environ.get('PSPLLR_ENTRY_DONOR_ROOT'), os.environ.get('PSPLLR_MEMORY_AOT')
        if not root or not aot:
            raise unittest.SkipTest('Set pinned PSPLLR_ENTRY_DONOR_ROOT, PSPLLR_MEMORY_AOT and an MSVC environment')
        cls.tmp = tempfile.TemporaryDirectory(prefix='pspllr-memory-')
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.folder = Path(cls.tmp.name)
        root = Path(root)
        cls.old = Path(aot).read_text(encoding='utf-8')
        cls.header = git(root, 'show', 'HEAD:' + HEADER) + '\n'
        cls.new = apply({AOT: cls.old.encode()}, root)[AOT].decode()
        functions = git(root, 'show', 'HEAD:Core/MemMapFunctions.cpp')
        predicates = definition(functions, 'bool IsScratchpadAddress(const u32 address)') + '\n'
        predicates += definition(cls.header, 'inline bool IsValid4AlignedAddress(const u32 address)') + '\n'
        for name in ['IsValidNAlignedAddress', 'IsValidMENAlignedAddress']:
            predicates += 'template<int A>\n' + definition(cls.header, 'inline bool ' + name + '(') + '\n'
        constants = ''
        for name in ['SCRATCHPAD_SIZE', 'BOOT_PAGE_ADDRESS', 'BOOT_PAGE_SIZE']:
            match = re.search(r'\b' + name + r'\s*=\s*(0x[0-9A-Fa-f]+)', cls.header)
            if not match:
                raise AssertionError('Missing original memory constant ' + name)
            constants += 'constexpr u32 ' + name + '=' + match[1] + ';\n'
        # Count invocations around the actual pure validator, not in product code.
        validator = MAIN_DELEGATE.replace('{\n', '{\n\t++validations;\n', 1)
        cls.prefix = PREAMBLE.replace('@@CONSTANTS@@', constants).replace('@@PREDICATES@@', predicates).replace('@@SPACE_VALIDATOR@@', validator)
        cls.compile('normal', cls.new)
        cls.compile('bad-alignment', cls.new.replace('(pc & 0x3E000003u)', '(pc & 0x3E000000u)', 1))
        cls.compile('bad-live-word', cls.new.replace('mips->space->ReadUnchecked_U32(pc) != word', 'false', 1))

    @classmethod
    def compile(cls, name, candidate):
        signature = 'static bool Before('
        text = cls.prefix
        for namespace, source in [('Original', cls.old), ('Candidate', candidate)]:
            text += '\nnamespace ' + namespace + '{\nstruct Result{bool executed=false,ended=false,stopped=false;};u64 codeMisses=0;\n'
            text += definition(source, signature) + '\n}\n'
        text += CASES
        cpp = cls.folder/(name + '.cpp')
        cpp.write_text(text, encoding='utf-8')
        result = subprocess.run([str(DEFAULT_CXX), '/nologo', '/std:c++17', '/EHsc', '/O2',
            str(cpp), '/Fe'+str(cls.folder/(name+'.exe')), '/Fo'+str(cls.folder/(name+'.obj'))],
            cwd=cls.folder, capture_output=True, text=True, timeout=60,
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        if result.returncode:
            raise AssertionError(result.stdout + result.stderr)

    def run_case(self, name):
        return subprocess.run([str(self.folder/(name+'.exe'))], capture_output=True,
            text=True, timeout=20, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))

    def test_real_predicates_guards_aliases_debugger_and_live_code(self):
        result = self.run_case('normal')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('cases=260480 ', result.stdout)
        self.assertIn('live-change-rejected', result.stdout)

    def test_broadened_alignment_is_rejected(self):
        result = self.run_case('bad-alignment')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('mismatch', result.stderr)

    def test_removed_live_word_check_is_rejected(self):
        result = self.run_case('bad-live-word')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('mismatch', result.stderr)

    def test_changed_source_predicate_is_not_silently_specialized(self):
        from unittest.mock import patch
        with patch('xmb_build.git', return_value=self.header.replace('0x3E000003', '0x3E000007')):
            with self.assertRaisesRegex(ValueError, 'validation predicates'):
                apply({AOT: self.old.encode()}, Path('.'))


if __name__ == '__main__':
    unittest.main()
