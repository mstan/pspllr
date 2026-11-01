# SPDX-License-Identifier: GPL-3.0-only
"""Actual generated SysEvent bodies with explicit memory/ME/snapshot doubles.

No firmware, CPU, event dispatch or physical suspend behavior is exercised.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from game_runtime_policy_test import DEFAULT_CXX, definition
from pspllr_sysevent import apply, EVENTS


PREAMBLE = r'''
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>
#include <cstdio>
using u32=std::uint32_t; using u8=std::uint8_t;
static constexpr int SCE_KERNEL_ERROR_ILLEGAL_ADDR=(int)0x800200d3;
enum {MIPS_REG_GP=28}; struct MIPSState {u32 r[32]{};};
namespace Memory {
std::vector<u8> bytes(0x10000); bool g_kernelModeAnywhere=false;
bool IsValidRange(u32 a,u32 n){return a<bytes.size()&&n<=bytes.size()-a;}
u32 ReadUnchecked_U32(u32 a){u32 v;std::memcpy(&v,&bytes[a],4);return v;}
u8 ReadUnchecked_U8(u32 a){return bytes[a];}
void WriteUnchecked_U32(u32 v,u32 a){std::memcpy(&bytes[a],&v,4);}
void WriteUnchecked_U8(u8 v,u32 a){bytes[a]=v;}
}
struct PointerWrap {
enum {MODE_READ,MODE_WRITE,ERROR_FAILURE=1}; int mode=MODE_WRITE,error=0;
std::vector<u32> words;size_t pos=0;
bool Section(const char*,int){return !error;}
bool Failed()const{return error!=0;} void SetError(int e){error=e;}
};
void Do(PointerWrap &p,u32 &v){if(p.error)return;if(p.mode==p.MODE_WRITE)p.words.push_back(v);
else if(p.pos==p.words.size())p.error=1;else v=p.words[p.pos++];}
#define hleLogDebug(cat,result,...) (result)
#define hleLogWarning(cat,result,...) (result)
#define WARN_LOG(...) ((void)0)
void node(u32 a){std::memset(&Memory::bytes[a],0xa5,0x40);Memory::WriteUnchecked_U32(0x40,a);
Memory::WriteUnchecked_U32(0,a+0x18);Memory::WriteUnchecked_U8(0,a+0x14);}
MIPSState mipsr4k;
'''

ME_DOUBLES = r'''
namespace MeCore {
struct MEState {u32 sysEventHandlers=0;bool booting=false;};
MEState *g_meState=nullptr;bool pops=false;
bool PopsBootActive(){return pops;}u32 LoadFirmwareImage(){return 0;}
void BootFirmware(MEState*,u32){}
u32 CreateSysEventHandler(const char*){node(0x4000);return 0x4000;}
'''

CASES = r'''
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"failed line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(int argc,char **argv){if(argc!=2)return 2;std::string mode=argv[1];
__SysEventInit();MIPSState cpu;cpu.r[MIPS_REG_GP]=0x12345678;
node(0x1000);node(0x2000);node(0x3000);
if(mode=="register"){
 auto before=Memory::bytes;
 CHECK(sceKernelRegisterSysEventHandler(&cpu,0x1000)==0);
 CHECK(sceKernelReferSysEventHandler()==0x1000);
 CHECK(Memory::ReadUnchecked_U32(0x1010)==0x12345678);
 CHECK(Memory::ReadUnchecked_U8(0x1014)==0);
 for(u32 i=0;i<0x40;++i)if(!(i>=0x10&&i<=0x14)&&!(i>=0x18&&i<0x1c))CHECK(Memory::bytes[0x1000+i]==before[0x1000+i]);
 CHECK(sceKernelRegisterSysEventHandler(&cpu,0x2000)==0);
 CHECK(sceKernelReferSysEventHandler()==0x2000&&Memory::ReadUnchecked_U32(0x2018)==0x1000);
 before=Memory::bytes;CHECK(sceKernelRegisterSysEventHandler(&cpu,0x1000)==SYS_EVENT_ALREADY_REGISTERED);
 CHECK(Memory::bytes==before&&sceKernelReferSysEventHandler()==0x2000);
 Memory::WriteUnchecked_U8(1,0x2014);CHECK(sceKernelUnregisterSysEventHandler(0x2000)==-1);
 CHECK(sceKernelReferSysEventHandler()==0x2000);Memory::WriteUnchecked_U8(0,0x2014);
 CHECK(sceKernelUnregisterSysEventHandler(0x1000)==0&&Memory::ReadUnchecked_U32(0x2018)==0);
 CHECK(sceKernelUnregisterSysEventHandler(0x1000)==SYS_EVENT_NOT_REGISTERED);
 CHECK(sceKernelUnregisterSysEventHandler(0x2000)==0&&sceKernelReferSysEventHandler()==0);
}else if(mode=="invalid"){
 for(u32 a:{0u,1u,0xfff0u})CHECK(sceKernelRegisterSysEventHandler(&cpu,a)==SCE_KERNEL_ERROR_ILLEGAL_ADDR);
 CHECK(__KernelRegisterSysEventHandler(nullptr,0x1000)==SCE_KERNEL_ERROR_ILLEGAL_ADDR);
 Memory::WriteUnchecked_U32(0x20,0x1000);CHECK(sceKernelRegisterSysEventHandler(&cpu,0x1000)==SCE_KERNEL_ERROR_ILLEGAL_ADDR);node(0x1000);
 CHECK(sceKernelRegisterSysEventHandler(&cpu,0x1000)==0);CHECK(sceKernelRegisterSysEventHandler(&cpu,0x2000)==0);
 Memory::WriteUnchecked_U32(0x2000,0x1018);auto before=Memory::bytes;
 CHECK(sceKernelRegisterSysEventHandler(&cpu,0x3000)==SCE_KERNEL_ERROR_ILLEGAL_ADDR);
 CHECK(sceKernelUnregisterSysEventHandler(0x2000)==SCE_KERNEL_ERROR_ILLEGAL_ADDR&&Memory::bytes==before);
 __SysEventShutdown();CHECK(sceKernelReferSysEventHandler()==0);
}else if(mode=="state"){
 CHECK(sceKernelRegisterSysEventHandler(&cpu,0x1000)==0);PointerWrap saved;__SysEventDoState(saved);CHECK(saved.words==std::vector<u32>{0x1000});
 CHECK(sceKernelRegisterSysEventHandler(&cpu,0x2000)==0);PointerWrap restore;restore.mode=restore.MODE_READ;restore.words=saved.words;__SysEventDoState(restore);CHECK(!restore.Failed()&&sceKernelReferSysEventHandler()==0x1000);
 for(int bad=0;bad<3;++bad){PointerWrap p;p.mode=p.MODE_READ;p.words={0xfff0};if(bad==1)p.words.clear();if(bad==2){p.error=1;}
 __SysEventDoState(p);CHECK(p.Failed()&&sceKernelReferSysEventHandler()==0x1000);}
 __SysEventShutdown();CHECK(sceKernelReferSysEventHandler()==0);__SysEventInit();CHECK(sceKernelReferSysEventHandler()==0);
}else if(mode=="me"){
 CHECK(sceKernelRegisterSysEventHandler(&cpu,0x1000)==0);MeCore::KernelInit();
 CHECK(MeCore::g_meState==nullptr&&sceKernelReferSysEventHandler()==0x1000);
 MeCore::MEState me;MeCore::g_meState=&me;mipsr4k.r[MIPS_REG_GP]=0x55555555;MeCore::KernelInit();
 CHECK(me.sysEventHandlers==0x4000&&sceKernelReferSysEventHandler()==0x4000);
 CHECK(Memory::ReadUnchecked_U32(0x4018)==0x1000&&Memory::ReadUnchecked_U32(0x4010)==0x55555555);
 CHECK(sceKernelRegisterSysEventHandler(&cpu,0x2000)==0&&sceKernelReferSysEventHandler()==0x2000);
 CHECK(me.sysEventHandlers==0x4000&&Memory::ReadUnchecked_U32(0x2018)==0x4000);
 CHECK(sceKernelUnregisterSysEventHandler(0x4000)==0&&Memory::ReadUnchecked_U32(0x2018)==0x1000);
}else return 2;return 0;}
'''


class SysEventControls(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        donor = os.environ.get('PSPLLR_ENTRY_DONOR_ROOT')
        if not donor:
            raise unittest.SkipTest('Set PSPLLR_ENTRY_DONOR_ROOT and MSVC environment')
        cls.tmp = tempfile.TemporaryDirectory(prefix='sysevent-controls-', dir=os.environ.get('PSPLLR_REGISTRY_TEST_TMP'))
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.folder = Path(cls.tmp.name)
        cls.files = apply({}, Path(donor))
        cls.me = definition(cls.files['Core/MIPS/MeCore.cpp'].decode(), 'void KernelInit()')
        for variant in ('good', 'unpublished', 'busy-word', 'unlinked-me'):
            events = EVENTS
            me = cls.me
            if variant == 'unpublished':
                events = events.replace('g_sysEventHandlers = handler;', '(void)handler;')
            if variant == 'busy-word':
                events = events.replace('Memory::WriteUnchecked_U8(0, handler + 0x14);', 'Memory::WriteUnchecked_U32(0, handler + 0x14);')
            if variant == 'unlinked-me':
                me = me.replace('__KernelRegisterSysEventHandler(&mipsr4k, g_meState->sysEventHandlers)', '0')
            cpp = cls.folder/(variant+'.cpp')
            cpp.write_text(PREAMBLE+events+ME_DOUBLES+me+'\n}\n'+CASES, encoding='utf-8')
            r = subprocess.run([str(DEFAULT_CXX), '/nologo', '/std:c++17', '/EHsc', '/Od', str(cpp),
                '/Fe'+str(cls.folder/(variant+'.exe')), '/Fo'+str(cls.folder/(variant+'.obj'))],
                cwd=cls.folder, capture_output=True, text=True, timeout=60,
                creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
            if r.returncode:
                raise AssertionError(r.stdout+r.stderr)

    def probe(self, variant, mode, good=True):
        r = subprocess.run([str(self.folder/(variant+'.exe')), mode], capture_output=True, text=True,
            timeout=10, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        self.assertEqual(r.returncode, 0 if good else 1, r.stdout+r.stderr)
        if not good:
            self.assertIn('failed line', r.stderr)

    def test_registration_chain_and_ownership(self):
        self.probe('good', 'register')

    def test_invalid_and_cyclic_chains(self):
        self.probe('good', 'invalid')

    def test_current_list_reset_and_serialization(self):
        self.probe('good', 'state')
        source = self.files['Core/HLE/sceKernel.cpp'].decode()
        self.assertLess(source.index('__SysEventInit();'), source.index('MeCore::KernelInit();'))
        self.assertLess(source.index('__SysEventShutdown();'), source.index('__KernelMemoryShutdown();'))
        self.assertIn('__KernelMemoryDoState(p);\n\t\t__SysEventDoState(p);', source)

    def test_existing_me_record_joins_same_list(self):
        self.probe('good', 'me')
        self.assertNotIn('Init()', self.me.replace('KernelInit()', ''))

    def test_behavioral_mutants(self):
        for variant, mode in [('unpublished', 'register'), ('busy-word', 'register'), ('unlinked-me', 'me')]:
            with self.subTest(variant=variant):
                self.probe(variant, mode, False)


if __name__ == '__main__':
    unittest.main()
