# SPDX-License-Identifier: GPL-3.0-only
"""Compile Registry policy and actual startup bodies with explicit kernel doubles.

The required UID, queues, status changes and failure branches are product code.
Kernel scheduling/object lookup, native-store and export-scan resolver tails
are driver doubles. These controls establish failure propagation/selection and
scoped host binding, not PSP instruction, scheduler or filesystem behavior.
Run in the existing MSVC developer environment with PSPLLR_ENTRY_DONOR_ROOT.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from game_runtime_policy_test import DEFAULT_CXX, definition
from pspllr_entry import CPP
from pspllr_registry import apply, HEADER_PATH, LIBRARY_BYTES, LIBRARY_SHA256


PREAMBLE = r'''
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <type_traits>
#include <vector>
using u32=std::uint32_t; using SceUID=int;
struct PointerWrap {
    enum { MODE_READ, MODE_WRITE, ERROR_FAILURE=1 };
    int mode=MODE_WRITE,error=0; size_t pos=0; std::vector<int> words;
    bool Failed() const {return error!=0;} void SetError(int e){error=e;}
};
void Do(PointerWrap &p,int &value) {
    if(p.Failed())return;
    if(p.mode==p.MODE_WRITE)p.words.push_back(value);
    else if(p.pos==p.words.size())p.SetError(p.ERROR_FAILURE);
    else value=p.words[p.pos++];
}
'''

KERNEL_DOUBLES = r'''
#define WARN_LOG(...) ((void)0)
#define ERROR_LOG(...) ((void)0)
#define ERROR_LOG_REPORT(...) ((void)0)
#define INFO_LOG(...) ((void)0)
#define hleCall(lib,ret,fn,...) fn(__VA_ARGS__)
enum {MODULE_STATUS_LOADED, MODULE_STATUS_STARTING, MODULE_STATUS_STARTED,
      MODULE_STATUS_STOPPING, MODULE_STATUS_STOPPED, MODULE_STATUS_UNLOADING};
enum {WAITTYPE_MODULE,WAITTYPE_PLUGIN};
int privateWrites=0,icacheCalls=0,legacyImports=0,missingStubs=0,genericLookups=0;
u32 boundNid=0,boundStub=0,icacheAddress=0,icacheLength=0;
std::string boundLibrary;
struct MIPSState {
    void InvalidateICacheRangeDeferred(u32 address,u32 length) {
        ++icacheCalls;icacheAddress=address;icacheLength=length;
    }
} recordingMips;
MIPSState *currentMIPS=&recordingMips;
struct FuncSymbolImport {const char *moduleName;u32 nid=0,stubAddr=0;};
void WriteHLESyscall(const char *library,u32 nid,u32 stub) {
    ++privateWrites;boundLibrary=library;boundNid=nid;boundStub=stub;
}
void WriteFuncMissingStub(u32 stub,u32 nid) {++missingStubs;boundStub=stub;boundNid=nid;}
// The private host table is visible to generic lookup: this models the actual bypass.
bool ShouldHLEModuleByImportName(std::string_view library) {return library=="PSPLLRRegistryThreadMan";}
bool GetHLEFunc(std::string_view library,u32) {++genericLookups;return library=="PSPLLRRegistryThreadMan";}
const char *GetHLEFuncName(const char*,u32) {return "native-mutex-driver";}
u32 GetSyscallOp(const char*,u32) {return 0x123456;}
struct Waiter {int threadID=9;u32 statusPtr=0;};
struct PSPModule {
    struct {int status=MODULE_STATUS_LOADED;} nm;
    std::vector<int> startingPlugins;std::vector<Waiter> waitingThreads;
    int pluginWaitingThread=0; void Cleanup(){}
};
struct PSPThread {int moduleId=8;};
PSPModule required,waiting;PSPThread waitingThread;
bool objectPresent=true,needsWait=true,stopped=false;
int startResult=0,callbackUid=42,callbackResult=0,consumerResumes=0,storeTouches=0;
struct Objects {
    template<class T> T *Get(int uid,u32 &error) {
        error=0;
        if constexpr(std::is_same_v<T,PSPThread>)return uid==9?&waitingThread:nullptr;
        else return uid==8?&waiting:(objectPresent&&uid==callbackUid?&required:nullptr);
    }
    template<class T>void Destroy(int){}
} kernelObjects;
std::vector<int> g_vshModulesToStart;int g_vshModuleStarting=0;bool g_runningVSH=false;
int __KernelStartModule(int,int,int,int,void*,bool *wait){*wait=needsWait;return startResult;}
void Core_Stop(){stopped=true;}
void hleSkipDeadbeef(){} void hleNoLogVoid(){}
void __KernelReturnFromThread(MIPSState*){} void __KernelReSchedule(const char*){}
int __KernelGetCurThreadModuleId(){return callbackUid;}
int __KernelGetCurThread(){return 99;}
int __KernelGetThreadExitStatus(int){return callbackResult;}
const char *KernelErrorToString(int){return "driver-error";}
int sceKernelDeleteThread(int){return 0;}
int sceKernelTerminateDeleteThread(MIPSState*,int){return 0;}
void __KernelResumeThreadFromWait(int uid,int){if(uid==9)++consumerResumes;}
namespace HLEKernel {bool VerifyWait(int,int,int){return true;}}
namespace Memory {void WriteOrException_U32(int,u32){} u32 Read_Instruction(u32){return 0;}}
void reset() {
    PspllrRegistry::moduleId=42;PspllrRegistry::startFailed=false;
    objectPresent=true;needsWait=true;stopped=false;startResult=0;
    callbackUid=42;callbackResult=0;consumerResumes=0;storeTouches=0;
    required={};waiting={};waitingThread={};g_vshModulesToStart.clear();g_vshModuleStarting=0;g_runningVSH=true;
}
'''

IMPORT_CASE = r'''
bool Binding(SceUID ownerUid,const char *displayName,std::string_view library,u32 nid,bool allowed,bool reimporting) {
    privateWrites=icacheCalls=legacyImports=missingStubs=genericLookups=0;boundLibrary.clear();
    boundNid=boundStub=icacheAddress=icacheLength=0;
    std::string libraryName(library);
    FuncSymbolImport func{libraryName.c_str(),nid,0x08801000};
    ImportFuncSymbol(func,reimporting,displayName,ownerUid);
    if(library=="PSPLLRRegistryThreadMan") {
        if(privateWrites==1 && genericLookups==1)
            std::fputs("private bypass reached generic HLE\n",stderr);
        return privateWrites==0 && genericLookups==0 && missingStubs==1 && legacyImports==0 &&
            icacheCalls==1 && icacheAddress==func.stubAddr && icacheLength==8 &&
            boundNid==nid && boundStub==func.stubAddr;
    }
    const bool expected=PspllrRegistry::original && allowed;
    if(!expected)return privateWrites==0 && missingStubs==0 && icacheCalls==0 && legacyImports==1 && boundLibrary.empty();
    return privateWrites==1 && missingStubs==0 && genericLookups==0 && icacheCalls==1 && legacyImports==0 &&
        boundLibrary=="PSPLLRRegistryThreadMan" && boundNid==nid && boundStub==func.stubAddr &&
        icacheAddress==func.stubAddr && icacheLength==8;
}
'''

CASES = r'''
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"failed line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(int argc,char **argv) {
    if(argc!=2)return 2;std::string mode=argv[1];reset();
    const bool original=PspllrRegistry::original;
    if(mode=="flags") {
        for(int flags : {0,1,-1,1<<17,(1<<17)|0x15,0x40000000}) {
            int selected=PspllrRegistry::SelectFlags(flags);
            CHECK((selected&~PspllrRegistry::flag)==(flags&~PspllrRegistry::flag));
            CHECK(bool(selected&PspllrRegistry::flag)==original);
            CHECK(PspllrRegistry::AdmittedFlags(selected));
            CHECK(!PspllrRegistry::AdmittedFlags(selected^PspllrRegistry::flag));
        }
    } else if(mode=="state") {
        const int uid=original?42:0;PspllrRegistry::moduleId=uid;
        PointerWrap saved;CHECK(PspllrRegistry::StateSelection(saved,7));
        CHECK((saved.words==std::vector<int>{0x52454734,original?1:0,uid}));
        for(int fault=0;fault<7;++fault) {
            PointerWrap p;p.mode=p.MODE_READ;p.words=saved.words;int version=7;
            if(fault==0)version=6;
            if(fault==1)p.words[0]^=1;
            if(fault==2)p.words[1]^=1;
            if(fault==3)p.words[2]=original?0:42;
            if(fault==4)p.words[2]=-1;
            if(fault==5)p.words.resize(2);
            if(fault==6)p.error=p.ERROR_FAILURE;
            PspllrRegistry::moduleId=uid;bool restored=false;
            RestoreGate(p,version,restored);
            CHECK(!restored&&p.Failed());CHECK(PspllrRegistry::moduleId==uid);
            if(fault==0||fault==6)CHECK(p.pos==0);
            if(fault==1)CHECK(p.pos==1);if(fault==2)CHECK(p.pos==2);
        }
        PointerWrap p;p.mode=p.MODE_READ;p.words=saved.words;
        PspllrRegistry::moduleId=original?99:51;
        CHECK(PspllrRegistry::StateSelection(p,7));CHECK(PspllrRegistry::moduleId==uid);
    } else if(mode=="immediate") {
        startResult=-17;g_vshModulesToStart={42};
        bool proceed=LoadExecGate();CHECK(proceed!=original);
        CHECK(stopped==original&&bool(PspllrRegistry::startFailed)==original);CHECK(EntryStatus(0)==(original?2:0));
        reset();startResult=-17;callbackUid=43;g_vshModulesToStart={43};
        CHECK(LoadExecGate());CHECK(!stopped&&!PspllrRegistry::startFailed);
        for(int fault=0;fault<2;++fault) {
            reset();g_vshModulesToStart={42};needsWait=fault!=0;objectPresent=fault!=1;
            CHECK(LoadExecGate()!=original);CHECK(stopped==original);
        }
        reset();g_vshModulesToStart={42};CHECK(LoadExecGate());
        CHECK(!stopped&&!PspllrRegistry::startFailed&&g_vshModuleStarting==42);
    } else if(mode=="guest") {
        MIPSState mips;
        // Real internal starts leave status LOADED; pending UID owns startup.
        for(int missing=0;missing<2;++missing) {
            reset();g_vshModuleStarting=42;callbackResult=-17;objectPresent=!missing;
            required.pluginWaitingThread=9;waiting.startingPlugins={42};
            __KernelReturnFromModuleFunc(&mips);
            CHECK(stopped==original&&bool(PspllrRegistry::startFailed)==original);CHECK(EntryStatus(0)==(original?2:0));
            if(original)CHECK(consumerResumes==0&&required.nm.status==MODULE_STATUS_LOADED);
        }
        reset();g_vshModuleStarting=42;objectPresent=false;
        __KernelReturnFromModuleFunc(&mips);CHECK(stopped==original);
        reset();g_vshModuleStarting=43;callbackUid=43;callbackResult=-17;
        required.pluginWaitingThread=9;waiting.startingPlugins={43};
        __KernelReturnFromModuleFunc(&mips);CHECK(!stopped&&!PspllrRegistry::startFailed&&consumerResumes==1);
        reset();callbackResult=-17;required.nm.status=MODULE_STATUS_STOPPING;
        __KernelReturnFromModuleFunc(&mips);CHECK(!stopped&&!PspllrRegistry::startFailed&&required.nm.status==MODULE_STATUS_STOPPED);
        reset();g_vshModuleStarting=42;required.pluginWaitingThread=9;waiting.startingPlugins={42};
        __KernelReturnFromModuleFunc(&mips);CHECK(!stopped&&!PspllrRegistry::startFailed&&consumerResumes==1);
        if(original)CHECK(required.nm.status==MODULE_STATUS_STARTED);
    } else if(mode=="imports") {
        const char *names[]={nullptr,"","sceRegistry_Service","sceIdStorage_Service","sceRegistry_Service2","sceregistry_Service"};
        const std::string_view libraries[]={"","ThreadManForUser","ThreadManForKernel2","threadmanforkernel","PSPLLRRegistryThreadMan"};
        for(bool reimporting : {false,true}) {
            // Direct guest naming must fail even for the admitted Registry UID.
            for(SceUID uid : {42,43})
                CHECK(Binding(uid,"sceRegistry_Service","PSPLLRRegistryThreadMan",0xB7D098C6,false,reimporting));
            for(u32 nid : {0xB7D098C6u,0xF8170FBEu,0xB011B11Fu,0x6B30100Fu}) {
                for(const char *name:names) {
                    CHECK(Binding(42,name,"ThreadManForKernel",nid,true,reimporting));
                    for(SceUID wrongUid : {-1,0,41,43})
                        CHECK(Binding(wrongUid,name,"ThreadManForKernel",nid,false,reimporting));
                }
                for(auto library:libraries)CHECK(Binding(42,"sceRegistry_Service",library,nid,false,reimporting));
                for(SceUID missingRequired : {0,-1}) {
                    PspllrRegistry::moduleId=missingRequired;
                    CHECK(Binding(missingRequired,"sceRegistry_Service","ThreadManForKernel",nid,false,reimporting));
                    CHECK(Binding(42,"sceRegistry_Service","ThreadManForKernel",nid,false,reimporting));
                }
                PspllrRegistry::moduleId=42;
            }
            for(u32 nid : {0u,1u,0xB7D098C7u,0x446D8DE6u})
                CHECK(Binding(42,"sceRegistry_Service","ThreadManForKernel",nid,false,reimporting));
        }
    } else if(mode=="lifecycle") {
        PointerWrap p;__RegInit();__RegShutdown();__RegDoState(p);
        CHECK(storeTouches==(original?0:3));
    } else return 2;
    return 0;
}
'''


class RegistryControls(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        root = os.environ.get('PSPLLR_ENTRY_DONOR_ROOT')
        if not root:
            raise unittest.SkipTest('Set PSPLLR_ENTRY_DONOR_ROOT and an MSVC developer environment')
        cls.tmp = tempfile.TemporaryDirectory(prefix='registry-controls-',
                                             dir=os.environ.get('PSPLLR_REGISTRY_TEST_TMP'))
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.folder = Path(cls.tmp.name)
        cls.products = {}
        for backend in ('native', 'original-library'):
            files = apply({'headless/Headless.cpp': CPP.encode()}, Path(root), backend)
            cls.products[backend] = files
            cls.compile(backend, files)
        for name,kind in [('bad-immediate','immediate'),('bad-guest','guest'),
                          ('bad-state','state'),('bad-lifecycle','lifecycle'),('bad-import-owner','import-owner'),
                          ('bad-private-name','private-name')]:
            cls.compile(name, cls.products['original-library'], kind)

    @classmethod
    def compile(cls, name, files, mutant=None):
        header = files[HEADER_PATH].decode().replace('#pragma once', '')
        source = files['Core/HLE/sceKernelModule.cpp'].decode()
        start = definition(source, 'static bool StartNextVshKernelModule(')
        returned = definition(source, 'void __KernelReturnFromModuleFunc(')
        if mutant == 'immediate':
            start = start.replace('PspllrRegistry::RequiredFailure(moduleId, result)', 'false')
        if mutant == 'guest':
            returned = returned.replace('PspllrRegistry::RequiredFailure(leftModuleID, exitStatus)', 'false')
        if mutant == 'state':
            header = header.replace('Do(p, savedModuleId);',
                'Do(p, savedModuleId); if(p.mode==p.MODE_READ) moduleId=savedModuleId;')
        if mutant == 'import-owner':
            guard = 'importerUid == moduleId'
            if header.count(guard)!=1:raise AssertionError('Scoped importer ownership guard changed')
            header = header.replace(guard, 'true')
        imported = definition(source, 'void ImportFuncSymbol(const FuncSymbolImport &func, bool reimporting, const char *importingModule, SceUID importingModuleId) {')
        if mutant == 'private-name':
            guard = 'std::string_view(func.moduleName) == "PSPLLRRegistryThreadMan"'
            if imported.count(guard)!=1:raise AssertionError('Private guest-name rejection changed')
            imported = imported.replace(guard, 'false')
        # Retain actual entry and generic-HLE branch; only unrelated export scanning is doubled.
        legacy = '\n\tu32 error;\n\tfor (SceUID moduleId : loadedModules)'
        if imported.count(legacy)!=1:raise AssertionError('Export-scan resolver boundary changed')
        imported = imported[:imported.index(legacy)] + '\n++legacyImports;}\n'
        gate_start = source.index('\tbool waitForStarts = (g_runningVSH || PspllrRegistry::original) && StartNextVshKernelModule(')
        gate_end = source.index('\n\tif (HLEPlugins::Load', gate_start)
        gate = ('bool LoadExecGate(){char *param_argp=nullptr,*param_key=nullptr;'
                'PSPModule *module=&waiting;\n'+source[gate_start:gate_end]+'\nreturn true;}\n')
        lifecycle = ''
        for signature in ('void __RegInit()', 'void __RegShutdown()', 'void __RegDoState(PointerWrap &p)'):
            body = definition(files['Core/HLE/sceReg.cpp'].decode(), signature)
            guard = 'if (PspllrRegistry::original) return;'
            first = body.index('{')+1
            if not body[first:].lstrip().startswith(guard):
                raise AssertionError('Native store exclusion must precede its body')
            # Native-store tail is a driver counter; the actual guard is retained.
            prefix = body[:body.index(guard)+len(guard)]
            if mutant == 'lifecycle':prefix=prefix.replace(guard,'if(false) return;')
            lifecycle += prefix+'\n++storeTouches;}\n'
        restore_source = files['Core/SaveState.cpp'].decode()
        restore_line = 'if (!PspllrRegistry::StateSelection(p, s.Version())) return;'
        if restore_source.count(restore_line)!=1:raise AssertionError('State caller guard changed')
        restore = ('struct Section {int v;int Version(){return v;}};'
                   'void RestoreGate(PointerWrap &p,int version,bool &restored){Section s{version};'
                   +restore_line+'restored=true;}\n')
        entry_line = 'const int result = PspllrRegistry::startFailed ? 2 : hostResult;'
        if files['headless/Headless.cpp'].decode().count(entry_line)!=1:raise AssertionError('Entry failure status changed')
        entry = 'int EntryStatus(int hostResult){'+entry_line+'return result;}\n'
        text = (PREAMBLE + header + KERNEL_DOUBLES + start + returned + gate + lifecycle
                + restore + entry + imported + IMPORT_CASE + CASES)
        cpp = cls.folder/(name+'.cpp');cpp.write_text(text,encoding='utf-8')
        result = subprocess.run([str(DEFAULT_CXX),'/nologo','/std:c++17','/EHsc','/Od',
            str(cpp),'/Fe'+str(cls.folder/(name+'.exe')),'/Fo'+str(cls.folder/(name+'.obj'))],
            cwd=cls.folder,capture_output=True,text=True,timeout=60,
            creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
        if result.returncode:raise AssertionError(result.stdout+result.stderr)

    def probe(self, binary, case, passing=True):
        result = subprocess.run([str(self.folder/(binary+'.exe')),case],capture_output=True,
            text=True,timeout=10,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
        if passing:self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        else:
            self.assertEqual(result.returncode,1,result.stdout+result.stderr)
            self.assertIn('failed line',result.stderr,'Mutation did not fail its behavioral assertion')
        return result

    def test_fixed_flags_and_saved_profile(self):
        for binary in self.products:
            for case in ('flags','state'):
                with self.subTest(binary=binary,case=case):self.probe(binary,case)

    def test_required_start_failures_and_optional_modules(self):
        for binary in self.products:
            for case in ('immediate','guest'):
                with self.subTest(binary=binary,case=case):self.probe(binary,case)

    def test_original_excludes_native_store_lifecycle(self):
        for binary in self.products:self.probe(binary,'lifecycle')

    def test_private_mutex_import_binding_is_scoped(self):
        for binary in self.products:self.probe(binary,'imports')

    def test_failure_and_ownership_mutants_are_rejected(self):
        for binary,case in [('bad-immediate','immediate'),('bad-guest','guest'),
                            ('bad-state','state'),('bad-lifecycle','lifecycle'),('bad-import-owner','imports'),
                            ('bad-private-name','imports')]:
            with self.subTest(binary=binary):
                result=self.probe(binary,case,passing=False)
                if binary=='bad-private-name':self.assertIn('private bypass reached generic HLE',result.stderr)


class RegistryEntryControls(unittest.TestCase):
    """Reuse the real entry fixture/compiler, SHA implementation and lifecycle spy."""
    @classmethod
    def setUpClass(cls):
        root=os.environ.get('PSPLLR_ENTRY_DONOR_ROOT')
        library=os.environ.get('PSPLLR_REGISTRY_LIBRARY')
        if not root or not library:
            raise unittest.SkipTest('Set pinned donor and PSPLLR_REGISTRY_LIBRARY')
        cls.donor=Path(root);cls.library=Path(library)
        if (cls.library.stat().st_size!=LIBRARY_BYTES or
                hashlib.sha256(cls.library.read_bytes()).hexdigest()!=LIBRARY_SHA256):
            raise AssertionError('Owned Registry test input differs')
        cls.tmp=tempfile.TemporaryDirectory(prefix='registry-entry-',
            dir=os.environ.get('PSPLLR_REGISTRY_TEST_TMP'))
        cls.addClassCleanup(cls.tmp.cleanup);cls.folderRoot=Path(cls.tmp.name)
        import pspllr_services_test as compiler_fixture
        cls.binaries={}
        for backend in ('native','original-library'):
            files=apply({'headless/Headless.cpp':CPP.encode()},cls.donor,backend)
            folder=cls.folderRoot/backend;folder.mkdir()
            header=folder/HEADER_PATH;header.parent.mkdir(parents=True)
            header.write_bytes(files[HEADER_PATH])
            text=files['headless/Headless.cpp'].decode()
            cpp=text[text.index('// PSPLLR session entry.'):]
            source=('#include <cstdio>\n#define PPSSPP_PLATFORM(x) 0\n'
                '#include "Core/HLE/PspllrRegistry.h"\n#include "Common/Crypto/sha256.h"\n'
                'namespace PspllrCpuPolicy {const char *const name="aot-with-residual";}\n'
                'static int PspllrAdoptedHostMain(int,const char *[]) '
                '{std::puts("adopted-host-entered");return 0;}\n'+cpp)
            compile_fixture=compiler_fixture.CompiledServiceTests.compile.__func__
            extra=[cls.donor/'ext/gason/gason.cpp',cls.donor/'Common/Crypto/sha256.cpp']
            compile_fixture(cls,folder,'entry',source,extra)
            cls.binaries[backend]=folder/'entry.exe'
            if backend=='original-library':
                anchor='    if (PspllrRegistry::original) inputNames.push_back(RegistryLibrary(s));'
                if source.count(anchor)!=1:raise AssertionError('Library preservation anchor changed')
                compile_fixture(cls,folder,'bad-alias',source.replace(anchor,''),extra)
                cls.binaries['bad-alias']=folder/'bad-alias.exe'

    def session(self,backend):
        import pspllr_entry_test as fixture
        temporary=tempfile.TemporaryDirectory(prefix='case-',dir=self.folderRoot)
        self.addCleanup(temporary.cleanup);self.folder=Path(temporary.name)
        self.exe=self.binaries[backend]
        data=fixture.CompiledEntryTests.session(self)
        data.update(nand=str(self.folder/'nand'),memstick=str(self.folder/'memstick'),
                    screenshots='2:'+str(self.folder/'screen.png'))
        module=self.folder/'nand/flash0/kd/registry.prx'
        module.parent.mkdir(parents=True)
        if backend!='native':shutil.copyfile(self.library,module)
        return data

    def probe(self,args):
        import pspllr_entry_test as fixture
        return fixture.CompiledEntryTests.probe(self,args)

    def run_session(self,data):
        import pspllr_entry_test as fixture
        return fixture.CompiledEntryTests.run_session(self,data)

    def rejected(self,data):
        result=self.run_session(data)
        self.assertEqual(result.returncode,2,result.stdout+result.stderr)
        self.assertNotIn('adopted-host-entered',result.stdout)
        return result

    def test_default_and_matching_backend_admit_exact_original_or_module_free_native(self):
        for backend in ('native','original-library'):
            for explicit in (False,True):
                with self.subTest(backend=backend,explicit=explicit):
                    data=self.session(backend)
                    if explicit:data['registry_backend']=backend
                    result=self.run_session(data)
                    self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                    self.assertEqual(result.stdout.count('adopted-host-entered'),1)
                    report=json.loads(Path(data['entry_report']).read_bytes())
                    self.assertEqual(report['registryBackend'],backend)
                    self.assertEqual(report['status'],'completed')
                    if backend=='native':
                        self.assertFalse((Path(data['nand'])/'flash0/kd/registry.prx').exists())

    def test_wrong_typed_backend_rejects_before_lifecycle(self):
        for backend in ('native','original-library'):
            for selection in ('lle','',2,False,'native' if backend!='native' else 'original-library'):
                with self.subTest(backend=backend,selection=selection):
                    data=self.session(backend);data['registry_backend']=selection
                    self.rejected(data)
                    self.assertFalse(Path(data['entry_report']).exists())

    def test_missing_wrong_length_hash_and_relative_original_module_reject(self):
        for damage in ('missing','truncated','same-size-corruption','relative-nand'):
            with self.subTest(damage=damage):
                data=self.session('original-library');module=Path(data['nand'])/'flash0/kd/registry.prx'
                if damage=='missing':module.unlink()
                elif damage=='truncated':module.write_bytes(module.read_bytes()[:-1])
                elif damage=='same-size-corruption':
                    content=bytearray(module.read_bytes());content[-1]^=1;module.write_bytes(content)
                else:data['nand']='relative-nand'
                preserved=module.read_bytes() if module.exists() else None
                self.rejected(data);self.assertFalse(Path(data['entry_report']).exists())
                if preserved is not None:self.assertEqual(module.read_bytes(),preserved)

    def test_original_module_and_hardlink_output_aliases_preserve_inputs(self):
        for output in ('entry_report','cpu_report','dump_audio','screenshots'):
            for hardlink in (False,True):
                with self.subTest(output=output,hardlink=hardlink):
                    data=self.session('original-library');module=Path(data['nand'])/'flash0/kd/registry.prx'
                    preserved=module.read_bytes();target=module
                    if hardlink:target=self.folder/'alias';os.link(module,target)
                    data[output]=('2:' if output=='screenshots' else '')+str(target)
                    self.rejected(data);self.assertEqual(module.read_bytes(),preserved)

    def test_removed_library_alias_guard_is_detected(self):
        # The bad executable may corrupt only its disposable owned fixture copy.
        data=self.session('original-library');module=Path(data['nand'])/'flash0/kd/registry.prx'
        preserved=module.read_bytes();target=self.folder/'alias';os.link(module,target)
        self.exe=self.binaries['bad-alias'];data['entry_report']=str(target)
        result=self.run_session(data)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('adopted-host-entered',result.stdout)
        self.assertNotEqual(module.read_bytes(),preserved)
        self.assertEqual(self.library.read_bytes(),preserved)


if __name__=='__main__':
    unittest.main()
