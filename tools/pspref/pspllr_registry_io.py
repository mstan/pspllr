# SPDX-License-Identifier: GPL-3.0-only
"""Native host-file sync used by the build-selected Registry counterpart.

This is file persistence/visibility, not a physical flash or power-loss model.
Unrelated device commands and backends retain their unsupported behavior.
"""
import subprocess

from xmb_native_leaf import replace_once


def apply(files, root):
    from xmb_build import GIT
    files = dict(files)

    def read(name):
        data = files.get(name)
        if data is None:
            data = subprocess.check_output([str(GIT), '-C', str(root), 'show', 'HEAD:' + name])
        return data.decode()

    name = 'Core/FileSystems/DirectoryFileSystem.h'
    text = replace_once(read(name), '\tvoid Close();', '\tint Sync(bool writable);\n\tvoid Close();')
    text = replace_once(text, '\tFileSystemFlags Flags() const override { return flags; }',
                        '\tint Sync() override;\n\tFileSystemFlags Flags() const override { return flags; }')
    files[name] = text.encode()

    name = 'Core/FileSystems/DirectoryFileSystem.cpp'
    text = replace_once(read(name), '#include <ctime>', '#include <ctime>\n#include <cerrno>')
    text = replace_once(text, 'void DirectoryFileHandle::Close() {', '''int DirectoryFileHandle::Sync(bool writable) {
#ifdef HAVE_LIBRETRO_VFS
    if (hFile == nullptr)
        return SCE_KERNEL_ERROR_ERRNO_INVALID_FILE_DESCRIPTOR;
    if (!writable)
        return 0;
    return fflush(hFile) == 0 ? 0 : SCE_KERNEL_ERROR_ERRNO_IO_ERROR;
#elif defined(_WIN32)
    if (hFile == nullptr || hFile == INVALID_HANDLE_VALUE)
        return SCE_KERNEL_ERROR_ERRNO_INVALID_FILE_DESCRIPTOR;
    // A read-only handle has no pending writes; FlushFileBuffers requires write access.
    if (!writable)
        return 0;
    return FlushFileBuffers(hFile) ? 0 : SCE_KERNEL_ERROR_ERRNO_IO_ERROR;
#else
    if (hFile < 0)
        return SCE_KERNEL_ERROR_ERRNO_INVALID_FILE_DESCRIPTOR;
    if (!writable)
        return 0;
    int result;
    do {
        result = fsync(hFile);
    } while (result < 0 && errno == EINTR);
    return result == 0 ? 0 : SCE_KERNEL_ERROR_ERRNO_IO_ERROR;
#endif
    // Do not seek or consume needsTrunc_: truncation remains the existing Close policy.
}

void DirectoryFileHandle::Close() {''')
    text = replace_once(text, '''int DirectoryFileSystem::Ioctl(u32 handle, u32 cmd, u32 indataPtr, u32 inlen, u32 outdataPtr, u32 outlen, int &usec) {
\treturn SCE_KERNEL_ERROR_ERRNO_FUNCTION_NOT_SUPPORTED;
}''', '''int DirectoryFileSystem::Ioctl(u32 handle, u32 cmd, u32 indataPtr, u32 inlen, u32 outdataPtr, u32 outlen, int &usec) {
    if (cmd != 0x5001)
        return SCE_KERNEL_ERROR_ERRNO_FUNCTION_NOT_SUPPORTED;
    auto it = entries.find(handle);
    if (it == entries.end())
        return SCE_KERNEL_ERROR_ERRNO_INVALID_FILE_DESCRIPTOR;
    // This command has no input or output payload. Zero-length pointers are not dereferenced.
    if (inlen != 0 || outlen != 0)
        return SCE_KERNEL_ERROR_ERRNO_INVALID_ARGUMENT;
    const bool writable = (it->second.access & (FILEACCESS_WRITE | FILEACCESS_APPEND)) != 0;
    return it->second.hFile.Sync(writable);
}

int DirectoryFileSystem::Sync() {
    int result = 0;
    // Closed files have already handed their writes to the host. Flush every open file,
    // retaining the first failure while still giving the other handles their sync.
    for (auto &entry : entries) {
        const bool writable = (entry.second.access & (FILEACCESS_WRITE | FILEACCESS_APPEND)) != 0;
        const int error = entry.second.hFile.Sync(writable);
        if (error != 0 && result == 0)
            result = error;
    }
    return result;
}''')
    files[name] = text.encode()

    name = 'Core/FileSystems/FileSystem.h'
    text = replace_once(read(name), '\tvirtual PSPDevType DevType(u32 handle) = 0;',
                        '\t// Sync this backend only; read-only or unsupported backends must opt in.\n'
                        '\tvirtual int Sync() { return SCE_KERNEL_ERROR_ERRNO_FUNCTION_NOT_SUPPORTED; }\n'
                        '\tvirtual PSPDevType DevType(u32 handle) = 0;')
    files[name] = text.encode()

    name = 'Core/FileSystems/MetaFileSystem.h'
    text = replace_once(read(name), '\tIFileSystem *GetSystem(std::string_view prefix);',
                        '\tIFileSystem *GetSystem(std::string_view prefix);\n'
                        '\tint SyncDevice(std::string_view device);')
    files[name] = text.encode()

    name = 'Core/FileSystems/MetaFileSystem.cpp'
    anchor = 'int MetaFileSystem::Ioctl(u32 handle, u32 cmd, u32 indataPtr, u32 inlen, u32 outdataPtr, u32 outlen, int &usec)'
    text = replace_once(read(name), anchor, '''int MetaFileSystem::SyncDevice(std::string_view device) {
    std::lock_guard<std::recursive_mutex> guard(lock);
    if (device.empty() || device.find(':') != device.size() - 1 || device.size() == 1)
        return SCE_KERNEL_ERROR_ERRNO_INVALID_ARGUMENT;
    // Keep the authoritative mount alive under the same lock used by normal I/O.
    IFileSystem *system = GetSystem(device);
    if (!system)
        return SCE_KERNEL_ERROR_ERRNO_DEVICE_NOT_FOUND;
    return system->Sync();
}

''' + anchor)
    files[name] = text.encode()

    name = 'Core/HLE/sceIo.cpp'
    anchor = 'static u32 sceIoDevctl(const char *name, int cmd, u32 argAddr, int argLen, u32 outPtr, int outLen) {'
    text = replace_once(read(name), anchor, anchor + '''
    if (cmd == 0x5802) {
        if (!name)
            return hleLogError(Log::sceIo, SCE_KERNEL_ERROR_ERRNO_INVALID_ARGUMENT, "missing sync device");
        if (equalsNoCase(name, "flash1:")) {
            if (argLen != 0 || outLen != 0)
                return hleLogError(Log::sceIo, SCE_KERNEL_ERROR_ERRNO_INVALID_ARGUMENT, "sync has no payload");
            return hleLogDebug(Log::sceIo, pspFileSystem.SyncDevice("flash1:"));
        }
    }
''')
    files[name] = text.encode()
    return files
