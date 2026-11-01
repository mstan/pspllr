# SPDX-License-Identifier: GPL-3.0-only
"""Bounded controls for actual generated sync bodies, without an application build.

Windows uses a real temporary file and FlushFileBuffers behind a failure-injection
spy. POSIX fsync and libretro stream calls are explicit API doubles, not target
qualification. Mount routing uses the real GetSystem/NormalizePrefix bodies;
unrelated sceIoDevctl handling is an explicit return-marker double.
"""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from game_runtime_policy_test import DEFAULT_CXX, definition
from pspllr_registry_io import apply


COMMON = r'''
#include <cstdint>
#include <cstdio>
#include <cerrno>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
using u32=uint32_t;
constexpr int SCE_KERNEL_ERROR_ERRNO_IO_ERROR=(int)0x80010005;
constexpr int SCE_KERNEL_ERROR_ERRNO_INVALID_FILE_DESCRIPTOR=(int)0x80010009;
constexpr int SCE_KERNEL_ERROR_ERRNO_DEVICE_NOT_FOUND=(int)0x80010013;
constexpr int SCE_KERNEL_ERROR_ERRNO_INVALID_ARGUMENT=(int)0x80010016;
constexpr int SCE_KERNEL_ERROR_ERRNO_FUNCTION_NOT_SUPPORTED=(int)0x8001b000;
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"line %d: %s\n",__LINE__,#x); return 1; } } while(0)
'''

ROUTING = r'''
enum { FILEACCESS_READ=1, FILEACCESS_WRITE=2, FILEACCESS_APPEND=4 };
struct DirectoryFileHandle { int calls=0, error=0; bool writable=false;
    int Sync(bool w) { ++calls; writable=w; return error; } }; // Explicit native-driver double.
struct IFileSystem { virtual ~IFileSystem()=default; @@DEFAULT@@ };
struct DirectoryFileSystem : IFileSystem {
    struct Entry { DirectoryFileHandle hFile; int access=0; };
    std::map<u32,Entry> entries;
    int Ioctl(u32,u32,u32,u32,u32,u32,int&); int Sync() override;
};
bool startsWith(std::string_view s,std::string_view p){return s.substr(0,p.size())==p;}
bool equalsNoCase(std::string_view s,std::string_view p){
    return s.size()==p.size() && _strnicmp(s.data(),p.data(),s.size())==0;
}
struct MetaFileSystem {
    struct Mount { std::string prefix; std::shared_ptr<IFileSystem> system; };
    std::vector<Mount> fileSystems; std::recursive_mutex lock;
    std::string_view NormalizePrefix(std::string_view)const;
    IFileSystem *GetSystem(std::string_view); int SyncDevice(std::string_view);
} pspFileSystem;
namespace Log { enum { sceIo }; }
template<class... A> u32 hleLogError(int,int e,A...){return e;}
u32 hleLogDebug(int,int result){return result;}
'''

ROUTING_MAIN = r'''
int main() {
    auto selected=std::make_shared<DirectoryFileSystem>();
    auto other=std::make_shared<DirectoryFileSystem>();
    pspFileSystem.fileSystems={{"flash0:",other},{"flash1:",selected}};
    auto &entries=selected->entries;
    entries[1].access=FILEACCESS_WRITE; entries[2].access=FILEACCESS_READ;
    entries[3].access=FILEACCESS_APPEND;
    int usec=17;
    CHECK(selected->Ioctl(99,0x5001,0,0,0,0,usec)==SCE_KERNEL_ERROR_ERRNO_INVALID_FILE_DESCRIPTOR);
    CHECK(selected->Ioctl(1,0x5001,0,1,0,0,usec)==SCE_KERNEL_ERROR_ERRNO_INVALID_ARGUMENT);
    CHECK(selected->Ioctl(1,0x5001,0,0,0,1,usec)==SCE_KERNEL_ERROR_ERRNO_INVALID_ARGUMENT);
    CHECK(entries[1].hFile.calls==0);
    CHECK(selected->Ioctl(1,0x1234,0,0,0,0,usec)==SCE_KERNEL_ERROR_ERRNO_FUNCTION_NOT_SUPPORTED);
    CHECK(selected->Ioctl(1,0x5001,0xdeadbeef,0,0xffffffff,0,usec)==0);
    CHECK(entries[1].hFile.calls==1 && entries[1].hFile.writable && usec==17);
    entries[1].hFile.error=SCE_KERNEL_ERROR_ERRNO_IO_ERROR;
    CHECK(selected->Ioctl(1,0x5001,0,0,0,0,usec)==SCE_KERNEL_ERROR_ERRNO_IO_ERROR);
    CHECK(sceIoDevctl("flash1:",0x5802,0,0,0,0)==(u32)SCE_KERNEL_ERROR_ERRNO_IO_ERROR);
    CHECK(entries[2].hFile.calls==1 && !entries[2].hFile.writable);
    CHECK(entries[3].hFile.calls==1 && entries[3].hFile.writable);
    CHECK(other->entries.empty());
    entries[1].hFile.error=0;
    CHECK(sceIoDevctl("FLASH1:",0x5802,7,0,8,0)==0);
    auto calls=entries[1].hFile.calls;
    CHECK(sceIoDevctl("flash1:",0x5802,0,-1,0,0)==(u32)SCE_KERNEL_ERROR_ERRNO_INVALID_ARGUMENT);
    CHECK(sceIoDevctl("flash1:",0x5802,0,0,0,4)==(u32)SCE_KERNEL_ERROR_ERRNO_INVALID_ARGUMENT);
    CHECK(sceIoDevctl(nullptr,0x5802,0,0,0,0)==(u32)SCE_KERNEL_ERROR_ERRNO_INVALID_ARGUMENT);
    CHECK(entries[1].hFile.calls==calls);
    CHECK(sceIoDevctl("flash0:",0x5802,0,0,0,0)==77);
    CHECK(sceIoDevctl("flash1:",0x1111,0,0,0,0)==77);
    CHECK(pspFileSystem.SyncDevice("flash1:/bad")==SCE_KERNEL_ERROR_ERRNO_INVALID_ARGUMENT);
    CHECK(pspFileSystem.SyncDevice(":")==SCE_KERNEL_ERROR_ERRNO_INVALID_ARGUMENT);
    CHECK(pspFileSystem.SyncDevice("missing:")==SCE_KERNEL_ERROR_ERRNO_DEVICE_NOT_FOUND);
    pspFileSystem.fileSystems={{"flash1:",std::make_shared<IFileSystem>()}};
    CHECK(sceIoDevctl("flash1:",0x5802,0,0,0,0)==(u32)SCE_KERNEL_ERROR_ERRNO_FUNCTION_NOT_SUPPORTED);
    return 0;
}
'''


class RegistryIoTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        donor = os.environ.get('PSPLLR_ENTRY_DONOR_ROOT')
        if not donor:
            raise unittest.SkipTest('Set PSPLLR_ENTRY_DONOR_ROOT to the pinned private donor')
        cls.files = {k: v.decode() for k, v in apply({}, donor).items()}
        cls.tmp = tempfile.TemporaryDirectory(prefix='registry-io-', dir=os.environ.get('PSPLLR_REGISTRY_TEST_TMP'))
        cls.addClassCleanup(cls.tmp.cleanup)

    def compile_run(self, label, source):
        folder = Path(self.tmp.name) / label
        folder.mkdir()
        cpp, exe = folder / 'control.cpp', folder / 'control.exe'
        cpp.write_text(source, encoding='utf-8')
        flags = getattr(subprocess, 'CREATE_NO_WINDOW', 0)
        result = subprocess.run([str(DEFAULT_CXX), '/nologo', '/std:c++17', '/EHsc', '/W3', str(cpp),
                                 '/Fe:' + str(exe), '/Fo:' + str(folder / 'control.obj')],
                                cwd=folder, text=True, capture_output=True, creationflags=flags)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return subprocess.run([str(exe)], cwd=folder, text=True, capture_output=True, creationflags=flags)

    def routing_source(self):
        f = self.files
        default = definition(f['Core/FileSystems/FileSystem.h'], 'virtual int Sync()')
        directory = f['Core/FileSystems/DirectoryFileSystem.cpp']
        meta = f['Core/FileSystems/MetaFileSystem.cpp']
        devctl = definition(f['Core/HLE/sceIo.cpp'], 'static u32 sceIoDevctl(')
        # Preserve the generated prefix; the original unrelated handler is a marker double.
        devctl = devctl[:devctl.index('\n\tif (strcmp(name, "emulator:"))')] + '\nreturn 77;\n}'
        return (COMMON + ROUTING.replace('@@DEFAULT@@', default)
                + definition(directory, 'int DirectoryFileSystem::Ioctl(')
                + definition(directory, 'int DirectoryFileSystem::Sync()')
                + definition(meta, 'std::string_view MetaFileSystem::NormalizePrefix(')
                + definition(meta, 'IFileSystem *MetaFileSystem::GetSystem(')
                + definition(meta, 'int MetaFileSystem::SyncDevice(') + devctl + ROUTING_MAIN)

    def test_admission_selected_backend_and_error_propagation(self):
        result = self.compile_run('routing', self.routing_source())
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_mutants_are_rejected(self):
        source = self.routing_source()
        for label, old, new in (
            ('ignore-native-error', 'return it->second.hFile.Sync(writable);', 'return 0;'),
            ('ignore-device-error', 'return system->Sync();', 'return 0;'),
            ('ignore-payload', 'if (inlen != 0 || outlen != 0)', 'if (false)'),
        ):
            with self.subTest(mutant=label):
                self.assertEqual(source.count(old), 1)
                self.assertNotEqual(self.compile_run(label, source.replace(old, new)).returncode, 0)

    def test_windows_real_file_cursor_truncation_and_errors(self):
        body = definition(self.files['Core/FileSystems/DirectoryFileSystem.cpp'], 'int DirectoryFileHandle::Sync(')
        source = COMMON + r'''
#include <windows.h>
int calls=0; bool fail=false;
BOOL HostFlushSpy(HANDLE h) { ++calls; if(fail)return FALSE; return ::FlushFileBuffers(h); }
struct DirectoryFileHandle { HANDLE hFile=INVALID_HANDLE_VALUE; long long needsTrunc_=-1; int Sync(bool); };
#define FlushFileBuffers HostFlushSpy
''' + body + r'''
#undef FlushFileBuffers
int main() {
    DirectoryFileHandle file;
    CHECK(file.Sync(true)==SCE_KERNEL_ERROR_ERRNO_INVALID_FILE_DESCRIPTOR && calls==0);
    file.hFile=CreateFileW(L"owned-sync.tmp",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                         nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    CHECK(file.hFile!=INVALID_HANDLE_VALUE);
    DWORD done=0; CHECK(WriteFile(file.hFile,"abcdef",6,&done,nullptr) && done==6);
    CHECK(SetFilePointer(file.hFile,2,nullptr,FILE_BEGIN)==2); file.needsTrunc_=4;
    CHECK(file.Sync(true)==0 && calls==1);
    CHECK(SetFilePointer(file.hFile,0,nullptr,FILE_CURRENT)==2 && GetFileSize(file.hFile,nullptr)==6);
    CHECK(file.needsTrunc_==4);
    HANDLE reader=CreateFileW(L"owned-sync.tmp",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                             nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    CHECK(reader!=INVALID_HANDLE_VALUE); char bytes[6]{};
    CHECK(ReadFile(reader,bytes,6,&done,nullptr) && done==6 && memcmp(bytes,"abcdef",6)==0);
    DirectoryFileHandle readOnly; readOnly.hFile=reader;
    CHECK(readOnly.Sync(false)==0 && calls==1); CloseHandle(reader);
    fail=true; CHECK(file.Sync(true)==SCE_KERNEL_ERROR_ERRNO_IO_ERROR && calls==2);
    CloseHandle(file.hFile); return 0;
}
'''
        result = self.compile_run('windows', source)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_posix_and_vfs_api_branches(self):
        body = definition(self.files['Core/FileSystems/DirectoryFileSystem.cpp'], 'int DirectoryFileHandle::Sync(')
        for label, prefix, main in (
            ('posix', r'''
#undef _WIN32
int calls=0, failures=0; bool fail=false;
int fsync(int) { ++calls; if(fail){errno=EIO;return -1;} if(failures++==0){errno=EINTR;return -1;}return 0; }
struct DirectoryFileHandle { int hFile=-1; long long needsTrunc_=7; int Sync(bool); };
''', r'''
int main(){DirectoryFileHandle f; CHECK(f.Sync(true)==SCE_KERNEL_ERROR_ERRNO_INVALID_FILE_DESCRIPTOR);
f.hFile=4; CHECK(f.Sync(false)==0 && calls==0); CHECK(f.Sync(true)==0 && calls==2 && f.needsTrunc_==7);
fail=true; CHECK(f.Sync(true)==SCE_KERNEL_ERROR_ERRNO_IO_ERROR && calls==3); return 0;}
'''),
            ('vfs', r'''
#define HAVE_LIBRETRO_VFS
int calls=0; bool fail=false;
int StreamFlushDouble(FILE*){++calls;return fail?-1:0;}
#define fflush StreamFlushDouble
struct DirectoryFileHandle { FILE *hFile=nullptr; long long needsTrunc_=7; int Sync(bool); };
''', r'''
int main(){DirectoryFileHandle f; CHECK(f.Sync(true)==SCE_KERNEL_ERROR_ERRNO_INVALID_FILE_DESCRIPTOR);
f.hFile=(FILE*)1; CHECK(f.Sync(false)==0 && calls==0); CHECK(f.Sync(true)==0 && calls==1 && f.needsTrunc_==7);
fail=true; CHECK(f.Sync(true)==SCE_KERNEL_ERROR_ERRNO_IO_ERROR && calls==2); return 0;}
'''),
        ):
            with self.subTest(branch=label):
                result = self.compile_run(label, COMMON + prefix + body + main)
                self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == '__main__':
    unittest.main()
