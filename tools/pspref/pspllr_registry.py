# SPDX-License-Identifier: GPL-3.0-only
"""Fixed Registry frontend over one adopted kernel and filesystem domain.

Original firmware code owns Registry images in the original-library build.
ThreadMan, Sysclib and filesystem providers remain native; this is not full LLE.
"""
import subprocess
from xmb_native_leaf import replace_once

BACKENDS = ('native', 'original-library')
LIBRARY_BYTES = 30572
LIBRARY_SHA256 = 'ac77f98393154b248e93f713b52d2bdfec4900f88856c72336bdf5a0257e74ff'
HEADER_PATH = 'Core/HLE/PspllrRegistry.h'


def apply(files, root, backend):
    from xmb_build import GIT
    if backend not in BACKENDS:
        raise ValueError('Unsupported Registry frontend')
    files = dict(files)
    original = backend == 'original-library'
    files[HEADER_PATH] = ('''// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <atomic>
#include <cstring>
#include <string_view>
namespace PspllrRegistry {
inline constexpr bool original = ORIGINAL;
inline constexpr int flag = 1 << 17;
inline std::atomic<bool> startFailed{false};
inline int moduleId = 0;  // Identity in the one authoritative kernel object domain.
inline bool IsRequired(int uid) { return original && moduleId > 0 && uid == moduleId; }
inline bool RequiredFailure(int uid, int result) { return IsRequired(uid) && result < 0; }
inline int SelectFlags(int flags) { return original ? flags | flag : flags & ~flag; }
inline bool AdmittedFlags(int flags) { return (flags & flag) == (original ? flag : 0); }
inline bool ScopedMutexImport(int importerUid, std::string_view library, unsigned int nid) {
    // This bounded native provider serves the admitted original Registry only.
    // Other kernel drivers retain their explicit unsupported imports; exposing
    // these globally starts an unimplemented NAND controller in this scaffold.
    return original && moduleId > 0 && importerUid == moduleId &&
        library == "ThreadManForKernel" &&
        (nid == 0xB7D098C6 || nid == 0xF8170FBE || nid == 0xB011B11F || nid == 0x6B30100F);
}
template <typename Wrap> bool StateSelection(Wrap &p, int version) {
    if (p.Failed()) return false;
    if (p.mode == p.MODE_READ && version < 7) { p.SetError(p.ERROR_FAILURE); return false; }
    int profile = 0x52454734;  // Includes SysEvent state and UID-owned native import bindings.
    Do(p, profile);
    if (p.Failed() || (p.mode == p.MODE_READ && profile != 0x52454734)) { p.SetError(p.ERROR_FAILURE); return false; }
    int stored = original ? 1 : 0;
    Do(p, stored);
    if (p.Failed()) return false;
    if (p.mode == p.MODE_READ && stored != (original ? 1 : 0)) { p.SetError(p.ERROR_FAILURE); return false; }
    int savedModuleId = moduleId;
    Do(p, savedModuleId);
    if (p.Failed() || (p.mode == p.MODE_READ && (original ? savedModuleId <= 0 : savedModuleId != 0))) { p.SetError(p.ERROR_FAILURE); return false; }
    if (p.mode == p.MODE_READ) moduleId = savedModuleId;
    return true;
}
}
'''.replace('ORIGINAL', 'true' if original else 'false')).encode()

    def read(name):
        if name in files:
            return files[name].decode()
        return subprocess.check_output([str(GIT), '-C', str(root), 'show', 'HEAD:' + name]).decode()

    # Reached Registry mutex imports use the implemented bodies and one kernel
    # object domain. Keep the canonical kernel table's unsupported scope intact.
    name = 'Core/HLE/sceKernel.cpp'
    text = read(name)
    alias_rows = r"""
    {0xB7D098C6, &WrapI_CUIU<sceKernelCreateMutex>, "sceKernelCreateMutex", 'i', "sxip", HLE_KERNEL_SYSCALL},
    {0xF8170FBE, &WrapI_I<sceKernelDeleteMutex>, "sceKernelDeleteMutex", 'i', "i", HLE_KERNEL_SYSCALL},
    {0xB011B11F, &WrapI_IIU<sceKernelLockMutex>, "sceKernelLockMutex", 'i', "iix", HLE_KERNEL_SYSCALL | HLE_NOT_IN_INTERRUPT | HLE_NOT_DISPATCH_SUSPENDED},
    {0x6B30100F, &WrapI_II<sceKernelUnlockMutex>, "sceKernelUnlockMutex", 'i', "ii", HLE_KERNEL_SYSCALL},
"""
    anchor = 'void Register_ThreadManForKernel()\n{'
    text = replace_once(text, anchor,
        'static const HLEFunction PspllrRegistryThreadMan[] = {\n' + alias_rows + '\n};\n\n' + anchor)
    anchor = '\tRegisterHLEModule("ThreadManForKernel", ARRAY_SIZE(ThreadManForKernel), ThreadManForKernel);'
    text = replace_once(text, anchor, anchor + '\n'
        '\tRegisterHLEModule("PSPLLRRegistryThreadMan", ARRAY_SIZE(PspllrRegistryThreadMan), PspllrRegistryThreadMan);')
    files[name] = text.encode()

    name = 'Core/ConfigValues.h'
    text = read(name)
    text = replace_once(text, '\tCount = 17,', '\tsceReg = (1 << 17),\n\tCount = 18,')
    files[name] = text.encode()

    name = 'Core/HLE/HLE.cpp'
    text = '#include "Core/HLE/PspllrRegistry.h"\n' + read(name)
    text = replace_once(text, 'static const HLEModuleMeta g_moduleMeta[] = {',
        'static const HLEModuleMeta g_moduleMeta[] = {\n'
        '\t{"sceRegistry_Service", "sceReg", DisableHLEFlags::sceReg},\n'
        '\t{"sceRegistry_Service", "sceReg_driver", DisableHLEFlags::sceReg},')
    anchor = '\treturn flags;\n}\n\nstatic DisableHLEFlags GetDisableHLEFlags()'
    text = replace_once(text, anchor,
        '\tflags = (DisableHLEFlags)PspllrRegistry::SelectFlags((int)flags);\n' + anchor)
    text = replace_once(text, '\t\t\tg_effectiveDisableHLE = (DisableHLEFlags)disableHLE;',
        '\t\t\tif (!PspllrRegistry::AdmittedFlags(disableHLE)) { p.SetError(p.ERROR_FAILURE); return; }\n'
        '\t\t\tg_effectiveDisableHLE = (DisableHLEFlags)disableHLE;')
    files[name] = text.encode()

    name = 'Core/HLE/sceReg.cpp'
    text = '#include "Core/HLE/PspllrRegistry.h"\n' + read(name)
    for signature in ('void __RegInit() {', 'void __RegShutdown() {', 'void __RegDoState(PointerWrap &p) {'):
        text = replace_once(text, signature, signature + '\n\tif (PspllrRegistry::original) return;')
    files[name] = text.encode()

    name = 'Core/HLE/sceKernelModule.cpp'
    text = '#include "Core/HLE/PspllrRegistry.h"\n#include "Core/Core.h"\n' + read(name)
    signature = 'ImportFuncSymbol(const FuncSymbolImport &func, bool reimporting, const char *importingModule)'
    if text.count(signature) != 2:raise ValueError('Import resolver declaration/definition changed')
    text = text.replace(signature, signature[:-1] + ', SceUID importingModuleId)')
    text = replace_once(text, 'ImportFuncSymbol(func, reimporting, GetName());',
        'ImportFuncSymbol(func, reimporting, GetName(), GetUID());')
    anchor = 'const u8 *prxSeed = nullptr, const u32 *fuseId = nullptr) {'
    text = replace_once(text, anchor, anchor[:-3] + ', SceUID *earlyUid = nullptr) {')
    anchor = '\tkernelObjects.Create(module);\n\tloadedModules.insert(module->GetUID());'
    # This first occurrence is the real ELF loader; GEDump is unrelated.
    if text.count(anchor) != 2:raise ValueError('Module allocation sites changed')
    text = text.replace(anchor, '\tkernelObjects.Create(module);\n'
        '\tif (earlyUid) *earlyUid = module->GetUID();\n'
        '\tloadedModules.insert(module->GetUID());', 1)
    anchor = 'SceUID KernelLoadModule(const std::string &filename, std::string *error_string, bool fromTop) {'
    text = replace_once(text, anchor, anchor[:-3] + ', SceUID *earlyUid) {\n\tif (earlyUid) *earlyUid = 0;')
    anchor = '__KernelLoadELFFromPtr(&buffer[0], buffer.size(), 0, fromTop, error_string, &magic, filename, error);'
    text = replace_once(text, anchor, anchor[:-2] + ', nullptr, nullptr, earlyUid);')
    anchor = '\tif (module == nullptr)\n\t\treturn error;\n\treturn module->GetUID();'
    text = replace_once(text, anchor, '\tif (module == nullptr) {\n'
        '\t\tif (earlyUid) *earlyUid = 0;\n\t\treturn error;\n\t}\n\treturn module->GetUID();')
    anchor = '\t__KernelModuleInit();\n\t__KernelInit();'
    text = replace_once(text, anchor, '\tPspllrRegistry::moduleId = 0;\n'
        '\tPspllrRegistry::startFailed = false;\n' + anchor)
    anchor = 'void ImportFuncSymbol(const FuncSymbolImport &func, bool reimporting, const char *importingModule, SceUID importingModuleId) {'
    text = replace_once(text, anchor, anchor + '''
    if (std::string_view(func.moduleName) == "PSPLLRRegistryThreadMan") {
        // Host-only lookup table: guest imports cannot name it to bypass ownership.
        WriteFuncMissingStub(func.stubAddr, func.nid);
        currentMIPS->InvalidateICacheRangeDeferred(func.stubAddr, 8);
        return;
    }
    if (PspllrRegistry::ScopedMutexImport(importingModuleId, func.moduleName, func.nid)) {
        // Host import binding, not original ThreadMan execution or a second kernel.
        WriteHLESyscall("PSPLLRRegistryThreadMan", func.nid, func.stubAddr);
        currentMIPS->InvalidateICacheRangeDeferred(func.stubAddr, 8);
        return;
    }
''')
    # A later guest export/unexport must not override this fixed native binding.
    for verb in ('Resolving', 'Unresolving'):
        anchor = '\t\t\tif (func.Matches(*it)) {\n\t\t\t\tINFO_LOG(Log::Loader, "' + verb + ' function %s/%08x", func.moduleName, func.nid);'
        text = replace_once(text, anchor,
            '\t\t\tif (func.Matches(*it)) {\n'
            '\t\t\t\tif (PspllrRegistry::ScopedMutexImport(module->GetUID(), it->moduleName, it->nid)) continue;\n'
            '\t\t\t\tINFO_LOG(Log::Loader, "' + verb + ' function %s/%08x", func.moduleName, func.nid);')
    anchor = '\tif (g_runningVSH) {\n\t\t// NOTE: JPCSP\'s --vsh handler'
    text = replace_once(text, anchor, '''\tif (PspllrRegistry::original) {
        // The reference owns its real image and starts before the consumer.
        const SceUID registry = KernelLoadModule("flash0:/kd/registry.prx", error_string, false, &PspllrRegistry::moduleId);
        if (registry < 0 || PspllrRegistry::moduleId != registry) {
            PspllrRegistry::startFailed = true;
            delete[] param_argp;
            delete[] param_key;
            return false;
        }
        g_vshModulesToStart.push_back(registry);
    }
''' + anchor)
    text = replace_once(text,
        'bool waitForStarts = g_runningVSH && StartNextVshKernelModule(module, __KernelGetCurThread());',
        'bool waitForStarts = (g_runningVSH || PspllrRegistry::original) && StartNextVshKernelModule(module, __KernelGetCurThread());')
    # Only the required Registry is fatal; optional VSH module policy is unchanged.
    anchor = '\t\tif (result < 0) {\n\t\t\tWARN_LOG(Log::sceModule, "StartNextVshKernelModule: failed to start module %d", moduleId);'
    text = replace_once(text, anchor,
        '\t\tif (result < 0) {\n'
        '\t\t\tif (PspllrRegistry::RequiredFailure(moduleId, result)) {\n'
        '\t\t\t\tERROR_LOG(Log::sceModule, "PSPLLR required Registry start failed: uid=%d result=%08x", moduleId, result);\n'
        '\t\t\t\tPspllrRegistry::startFailed = true; Core_Stop(); return false;\n'
        '\t\t\t}\n'
        '\t\t\tWARN_LOG(Log::sceModule, "StartNextVshKernelModule: failed to start module %d", moduleId);')
    # The internal starter does not assign MODULE_STATUS_STARTING. Its actual
    # pending UID is authoritative, including completion after object removal.
    anchor = '\tu32 error;\n\tPSPModule *module = kernelObjects.Get<PSPModule>(leftModuleID, error);'
    text = replace_once(text, anchor,
        '\tif (leftModuleID == g_vshModuleStarting && PspllrRegistry::RequiredFailure(leftModuleID, exitStatus)) {\n'
        '\t\tERROR_LOG(Log::sceModule, "PSPLLR required Registry module_start failed: uid=%d result=%08x", leftModuleID, exitStatus);\n'
        '\t\tPspllrRegistry::startFailed = true; Core_Stop(); hleNoLogVoid(); return;\n'
        '\t}\n' + anchor)
    anchor = '\tif (!module) {\n\t\tERROR_LOG_REPORT(Log::sceModule, "Returned from deleted module start/stop func");'
    text = replace_once(text, anchor,
        '\tif (!module) {\n'
        '\t\tif (leftModuleID == g_vshModuleStarting && PspllrRegistry::IsRequired(leftModuleID)) {\n'
        '\t\t\tPspllrRegistry::startFailed = true; Core_Stop();\n'
        '\t\t}\n'
        '\t\tERROR_LOG_REPORT(Log::sceModule, "Returned from deleted module start/stop func");')
    anchor = "\t// We can't be starting and stopping at the same time, so no need to differentiate."
    text = replace_once(text, anchor,
        '\tif (leftModuleID == g_vshModuleStarting && PspllrRegistry::IsRequired(leftModuleID))\n'
        '\t\tmodule->nm.status = MODULE_STATUS_STARTED;\n\n' + anchor)
    anchor = '\t\tif (needsWait && module) {\n\t\t\tg_vshModuleStarting = moduleId;'
    text = replace_once(text, anchor,
        '\t\tif (PspllrRegistry::IsRequired(moduleId) && (!needsWait || !module)) {\n'
        '\t\t\tPspllrRegistry::startFailed = true; Core_Stop(); return false;\n'
        '\t\t}\n' + anchor)
    anchor = '\tbool waitForStarts = (g_runningVSH || PspllrRegistry::original) && StartNextVshKernelModule(module, __KernelGetCurThread());'
    text = replace_once(text, anchor, anchor + '\n\tif (PspllrRegistry::startFailed) { delete[] param_argp; delete[] param_key; return false; }')
    files[name] = text.encode()

    name = 'Core/HLE/sceKernelModule.h'
    text = replace_once(read(name), 'bool fromTop = false);', 'bool fromTop = false, SceUID *earlyUid = nullptr);')
    files[name] = text.encode()

    name = 'Core/SaveState.cpp'
    text = '#include "Core/HLE/PspllrRegistry.h"\n' + read(name)
    text = replace_once(text, 'auto s = p.Section("SaveStart", 1, 5);', 'auto s = p.Section("SaveStart", 1, 7);')
    text = replace_once(text, '\t\tif (s >= 2) {\n\t\t\t// This only increments on save,',
        '\t\tif (!PspllrRegistry::StateSelection(p, s.Version())) return;\n\n'
        '\t\tif (s >= 2) {\n\t\t\t// This only increments on save,')
    files[name] = text.encode()

    name = 'headless/Headless.cpp'
    text = '#include "Core/HLE/PspllrRegistry.h"\n#include "Common/Crypto/sha256.h"\n' + read(name)
    digest = ','.join('0x' + LIBRARY_SHA256[i:i+2] for i in range(0, 64, 2))
    assets = '''
static std::string RegistryLibrary(const Session &s) {
    return (std::filesystem::u8path(s.nand) / "flash0/kd/registry.prx").u8string();
}
static bool RegistryAssets(const Session &s) {
    if (!PspllrRegistry::original) return true;
    if (!std::filesystem::u8path(s.nand).is_absolute()) return false;
    std::ifstream file(std::filesystem::u8path(RegistryLibrary(s)), std::ios::binary | std::ios::ate);
    if (!file || file.tellg() != BYTES) return false;
    std::vector<uint8_t> bytes(BYTES);
    file.seekg(0);
    if (!file.read((char *)bytes.data(), bytes.size())) return false;
    sha256_context hash; uint8_t actual[32]; const uint8_t expected[32] = {DIGEST};
    sha256_starts(&hash); sha256_update(&hash, bytes.data(), (uint32_t)bytes.size()); sha256_finish(&hash, actual);
    return std::memcmp(actual, expected, sizeof(expected)) == 0;
}
'''.replace('BYTES', str(LIBRARY_BYTES)).replace('DIGEST', digest)
    text = replace_once(text, 'static bool Text(const JsonValue &root,', assets + '\nstatic bool Text(const JsonValue &root,')
    text = replace_once(text, '    for (const auto &name : {s.image, s.config, std::string(sessionFile)}) {',
        '    std::vector<std::string> inputNames = {s.image, s.config, std::string(sessionFile)};\n'
        '    if (PspllrRegistry::original) inputNames.push_back(RegistryLibrary(s));\n'
        '    for (const auto &name : inputNames) {')
    text = replace_once(text, '    if (!OutputsPreserveInputs(s, argv[2])) {',
        '    if (!RegistryAssets(s)) {\n'
        '        std::fprintf(stderr, "PSPLLR: selected Registry requires the exact owned module\\n"); return 2;\n'
        '    }\n    if (!OutputsPreserveInputs(s, argv[2])) {')
    text = replace_once(text, '"graphics", "debugger_port",', '"graphics", "debugger_port", "registry_backend",')
    text = replace_once(text, "    // 'lle' is unavailable, rather than a request to silently keep HLE enabled.",
        '    std::string registry = "' + backend + '";\n'
        '    if (!Text(root, "registry_backend", registry, false) || registry != "' + backend + '") return false;\n'
        "    // Whole-game 'lle' remains unavailable; Registry is fixed by this build.")
    identity = r'\"hleOptOutAvailable\":false,'
    if text.count(identity) != 2:raise ValueError('Registry report identity anchors changed')
    text = text.replace(identity, identity + r'\"registryBackend\":\"' + backend + r'\",')
    text = replace_once(text, '    const int result = PspllrAdoptedHostMain((int)pointers.size(), pointers.data());',
        '    const int hostResult = PspllrAdoptedHostMain((int)pointers.size(), pointers.data());\n'
        '    const int result = PspllrRegistry::startFailed ? 2 : hostResult;')
    files[name] = text.encode()
    for name in ('Common/Crypto/sha256.h', 'Common/Crypto/sha256.cpp'):
        files[name] = read(name).encode()
    return files
