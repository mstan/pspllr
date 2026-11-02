# SPDX-License-Identifier: GPL-3.0-only
"""Fixed original Ctrl frontend over functional native input/timer transport."""
import subprocess
from xmb_native_leaf import replace_once

BACKENDS = ('native', 'original-library')
TEMPLATES = ('ControllerBackend.h', 'ControllerRuntime.inl', 'ControllerSyscon.h')
LIBRARY_BYTES = 11706
LIBRARY_SHA256 = 'db368fd34a5ccdcdf64a4f233a8fd8892dbe53af2c3e931656af044c44d81459'


def apply(files, root, backend, templates):
    from xmb_build import GIT
    if backend not in BACKENDS or set(templates) != set(TEMPLATES):
        raise ValueError('Unsupported controller selection/template closure')
    files = dict(files)
    original = backend == 'original-library'
    files['Core/HLE/PspllrController.h'] = templates['ControllerBackend.h'].replace(b'@ORIGINAL@', b'true' if original else b'false')
    files['Core/HLE/PspllrController.inl'] = templates['ControllerRuntime.inl']
    files['Core/HLE/PspllrControllerPacket.h'] = templates['ControllerSyscon.h']

    def read(name):
        return files[name].decode() if name in files else subprocess.check_output([str(GIT), '-C', str(root), 'show', 'HEAD:' + name]).decode()

    name = 'Core/ConfigValues.h'
    files[name] = replace_once(read(name), '\tCount = 18,', '\tsceCtrl = (1 << 18),\n\tCount = 19,').encode()
    name = 'Core/HLE/HLE.cpp'
    text = '#include "Core/HLE/PspllrController.h"\n' + read(name)
    text = replace_once(text, 'static const HLEModuleMeta g_moduleMeta[] = {',
        'static const HLEModuleMeta g_moduleMeta[] = {\n'
        '\t{"sceController_Service", "sceCtrl", DisableHLEFlags::sceCtrl},\n'
        '\t{"sceController_Service", "sceCtrl_driver", DisableHLEFlags::sceCtrl},')
    anchor = '\treturn flags;\n}\n\nstatic DisableHLEFlags GetDisableHLEFlags()'
    text = replace_once(text, anchor, '\tflags = (DisableHLEFlags)PspllrController::SelectFlags((int)flags);\n' + anchor)
    text = replace_once(text, '\t\t\tg_effectiveDisableHLE = (DisableHLEFlags)disableHLE;',
        '\t\t\tif (!PspllrController::AdmittedFlags(disableHLE)) { p.SetError(p.ERROR_FAILURE); return; }\n'
        '\t\t\tg_effectiveDisableHLE = (DisableHLEFlags)disableHLE;')
    files[name] = text.encode()

    name = 'Core/HLE/sceKernelInterrupt.cpp'
    text = '#include "Core/HLE/PspllrController.h"\n#include "Core/HLE/sceKernelModule.h"\n' + read(name)
    anchor = '\tcurrentMIPS->r[MIPS_REG_A1] = handler->handlerArg;\n\t// RA is already taken care of'
    text = replace_once(text, anchor,
        '\tcurrentMIPS->r[MIPS_REG_A1] = handler->handlerArg;\n'
        '\tif (PspllrController::original && intrNumber == PSP_VBLANK_INTR && handler->subIntrNumber == 19 &&\n'
        '\t\t\tPspllrController::OwnsCode(handler->handlerAddress))\n'
        '\t\tcurrentMIPS->r[MIPS_REG_GP] = __KernelGetModuleGP(PspllrController::moduleId);\n'
        '\t// RA is already taken care of')
    text += '''
// The admitted kernel Ctrl owns Vblank slot 19. User registration/release
// restrictions above remain intact; no other module or slot gets this binding.
namespace PspllrController {
static bool ControllerSlot(unsigned intr, unsigned sub) {
    return OwnerLive() && intr == PSP_VBLANK_INTR && sub == 19;
}
unsigned VblankRegister(unsigned intr, unsigned sub, unsigned callback, unsigned argument) {
    if (!ControllerSlot(intr, sub) || !OwnsCode(callback)) return SCE_KERNEL_ERROR_ILLEGAL_INTRCODE;
    u32 error;
    __RegisterSubIntrHandler(intr, sub, callback, argument, error);
    return error;
}
unsigned VblankRelease(unsigned intr, unsigned sub) {
    if (!ControllerSlot(intr, sub)) return SCE_KERNEL_ERROR_ILLEGAL_INTRCODE;
    auto *handler = intrHandlers[intr]->get(sub);
    if (!handler) return SCE_KERNEL_ERROR_NOTFOUND_HANDLER;
    if (!OwnsCode(handler->handlerAddress)) return SCE_KERNEL_ERROR_ILLEGAL_INTRCODE;
    return __ReleaseSubIntrHandler(intr, sub);
}
unsigned VblankEnable(unsigned intr, unsigned sub) {
    if (!ControllerSlot(intr, sub)) return SCE_KERNEL_ERROR_ILLEGAL_INTRCODE;
    auto *handler = intrHandlers[intr]->get(sub);
    if (!handler) return SCE_KERNEL_ERROR_NOTFOUND_HANDLER;
    if (!OwnsCode(handler->handlerAddress)) return SCE_KERNEL_ERROR_ILLEGAL_INTRCODE;
    intrHandlers[intr]->enable(sub);
    return 0;
}
unsigned VblankDisable(unsigned intr, unsigned sub) {
    if (!ControllerSlot(intr, sub)) return SCE_KERNEL_ERROR_ILLEGAL_INTRCODE;
    auto *handler = intrHandlers[intr]->get(sub);
    if (!handler) return 0;
    if (!OwnsCode(handler->handlerAddress)) return SCE_KERNEL_ERROR_ILLEGAL_INTRCODE;
    intrHandlers[intr]->disable(sub);
    return 0;
}
// Retire only this selected provider's registrations and queued completions.
// Keep the private GPIO handler itself and every unrelated GPIO registration.
void ReleaseModuleInterrupts() {
    if (!OwnerLive()) return;
    VblankRelease(PSP_VBLANK_INTR, 19);
    for (auto it = pendingInterrupts.begin(); it != pendingInterrupts.end(); ) {
        if (it->intr == PSP_GPIO_INTR && it->subintr == 0x100)
            it = pendingInterrupts.erase(it);
        else
            ++it;
    }
}
}
'''
    files[name] = text.encode()

    name = 'Core/HLE/sceCtrl.cpp'
    text = '#include "Core/HLE/PspllrController.inl"\n' + read(name)
    anchor = 'u32 __CtrlPeekButtons()'
    text = replace_once(text, anchor, '''PspllrController::RawInput PspllrController::ReadRawInput() {
    std::lock_guard<std::mutex> guard(ctrlMutex);
    return {u32(ctrlCurrent.buttons), ctrlCurrent.analog[0][0], ctrlCurrent.analog[0][1]};
}

''' + anchor)
    text = replace_once(text, 'void __CtrlInit() {', 'void __CtrlInit() {\n\tPspllrController::Init();')
    text = replace_once(text, 'void __CtrlShutdown()\n{', 'void __CtrlShutdown()\n{\n\tPspllrController::Shutdown();')
    text = replace_once(text, 'void __CtrlDoState(PointerWrap &p)\n{', 'void __CtrlDoState(PointerWrap &p)\n{\n\tPspllrController::DoState(p);')
    text = replace_once(text, 'if (ctrlCycle == 0)\n\t\t__CtrlDoSample();', 'if (!PspllrController::original && ctrlCycle == 0)\n\t\t__CtrlDoSample();')
    text = replace_once(text, 'void Register_sceCtrl()\n{', 'void Register_sceCtrl()\n{\n\tPspllrController::RegisterProviders();')
    files[name] = text.encode()

    name = 'Core/HLE/sceVshBridge.cpp'
    text = read(name)
    if original:
        lines = text.splitlines(keepends=True)
        removed = [line for line in lines if '0XC6395C03' in line]
        if len(removed) != 1: raise ValueError('Controller bridge table changed')
        text = ''.join(line for line in lines if '0XC6395C03' not in line)
    files[name] = text.encode()

    name = 'Core/HLE/sceKernelModule.cpp'
    text = '#include "Core/HLE/PspllrController.h"\n#include "Common/Crypto/sha256.h"\n' + read(name)
    # Bind the real allocated UID before scoped import resolution, but only for
    # the immutable admitted image at its supported firmware profile path.
    digest = ','.join('0x' + LIBRARY_SHA256[i:i + 2] for i in range(0, 64, 2))
    anchor = 'static PSPModule *__KernelLoadELFFromPtr('
    image_guard = '''static bool ControllerReloadImage(const u8 *bytes, size_t size) {
    if (size != BYTES) return false;
    sha256_context c; uint8_t actual[32]; const uint8_t expected[32] = {DIGEST};
    sha256_starts(&c); sha256_update(&c, bytes, uint32_t(size)); sha256_finish(&c, actual);
    return !std::memcmp(actual, expected, sizeof(expected));
}

'''.replace('BYTES', str(LIBRARY_BYTES)).replace('DIGEST', digest)
    text = replace_once(text, anchor, image_guard + anchor)
    text = replace_once(text, '\t// The magic reads below need four bytes, and the ~SCE branch another four after that.',
        '\t// Failed/truncated loads also return a defined magic to their caller.\n'
        '\t*magic = 0;\n'
        '\t// The magic reads below need four bytes, and the ~SCE branch another four after that.')
    begin = text.index(anchor)
    end = text.index('bool KernelUnloadModuleByID(', begin)
    part = text[begin:end]
    anchor = '\tPSPModule *module = new PSPModule();\n\tkernelObjects.Create(module);'
    part = replace_once(part, anchor, '''    const bool selectedController = PspllrController::original && filename == "flash0:/kd/ctrl.prx";
    if (selectedController) *magic = Read32(ptr);
    if (selectedController && !ControllerReloadImage(ptr, elfSize)) {
        *error_string = "Selected controller image does not match the admitted profile";
        error = SCE_KERNEL_ERROR_UNSUPPORTED_PRX_TYPE;
        return nullptr;
    }
    if (selectedController && PspllrController::moduleId != 0) {
        *error_string = "Selected controller is already loaded";
        error = SCE_KERNEL_ERROR_EXCLUSIVE_LOAD;
        return nullptr;
    }
    // Loading cannot execute module_start. Roll back provisional ownership if
    // parsing/linking fails; never hook generic object destruction/state loads.
    struct ControllerLoadSelection {
        bool selected, accepted = false;
        int uid = 0;
        ~ControllerLoadSelection() {
            if (selected && !accepted && PspllrController::moduleId == uid)
                PspllrController::moduleId = 0;
        }
    } controllerLoad{selectedController};
''' + anchor + '''
    controllerLoad.uid = module->GetUID();
    if (selectedController) PspllrController::moduleId = module->GetUID();
''')
    if part.count('return module;') != 2: raise ValueError('Controller ELF success paths changed')
    part = part.replace('return module;', 'controllerLoad.accepted = true;\n\treturn module;')
    text = text[:begin] + part + text[end:]
    text = replace_once(text, 'void PSPModule::Cleanup() {',
        'void PSPModule::Cleanup() {\n\tPspllrController::UnloadModule(GetUID());')
    begin = text.index('void PSPModule::Cleanup() {')
    end = text.index('static bool KernelImportModuleFuncs(', begin)
    part = text[begin:end]
    anchor = '\tif (memoryBlockAddr != 0 && nm.text_addr != 0 && memoryBlockSize >= nm.data_size + nm.bss_size + nm.text_size) {'
    part = replace_once(part, anchor,
        '\t// Unexport the original bridge alias while the old UID still owns it.\n'
        '\tif (PspllrController::IsRequired(GetUID())) PspllrController::moduleId = 0;\n\n' + anchor)
    text = text[:begin] + part + text[end:]
    anchor = 'static bool FuncImportIsHLE(std::string_view module, u32 nid) {'
    text = replace_once(text, anchor, '''static bool ControllerBridgeImport(std::string_view name, u32 nid) {
    return PspllrController::original && name == "sceVshBridge" && nid == 0xC6395C03;
}
static bool ControllerReadExport(const FuncSymbolExport &func) {
    if (!PspllrController::original || std::string_view(func.moduleName) != "sceCtrl" || func.nid != 0x1F803938)
        return false;
    u32 error;
    auto *owner = kernelObjects.Get<PSPModule>(PspllrController::moduleId, error);
    return owner && !error && func.symAddr >= owner->textStart && func.symAddr < owner->textEnd;
}
static bool ControllerAliasMatches(const FuncSymbolExport &exp, const FuncSymbolImport &imp) {
    // Same read-buffer ABI; actual original Ctrl owns the result, not the native bridge alias.
    return ControllerReadExport(exp) && ControllerBridgeImport(imp.moduleName, imp.nid);
}

''' + anchor)
    anchor = 'void ImportFuncSymbol(const FuncSymbolImport &func, bool reimporting, const char *importingModule, SceUID importingModuleId) {'
    text = replace_once(text, anchor, anchor + '''
    if (std::string_view(func.moduleName) == PspllrController::providerLibrary) {
        WriteFuncMissingStub(func.stubAddr, func.nid);
        currentMIPS->InvalidateICacheRangeDeferred(func.stubAddr, 8);
        return;
    }
    if (PspllrController::ScopedProvider(importingModuleId, func.moduleName, func.nid)) {
        WriteHLESyscall(PspllrController::providerLibrary, func.nid, func.stubAddr);
        currentMIPS->InvalidateICacheRangeDeferred(func.stubAddr, 8);
        return;
    }
''')
    begin = text.index('void ImportFuncSymbol(const FuncSymbolImport &func, bool reimporting, const char *importingModule, SceUID importingModuleId) {')
    end = text.index('// The VSH launches games', begin)
    part = text[begin:end]
    part = replace_once(part, '!module->ImportsOrExportsModuleName(func.moduleName)',
        '(!module->ImportsOrExportsModuleName(func.moduleName) && !(ControllerBridgeImport(func.moduleName, func.nid) && module->GetUID() == PspllrController::moduleId))')
    part = replace_once(part, 'if (it->Matches(func)) {', 'if (it->Matches(func) || ControllerAliasMatches(*it, func)) {\n'
        '\t\t\t\tif (ControllerBridgeImport(func.moduleName, func.nid) && !ControllerReadExport(*it)) continue;')
    text = text[:begin] + part + text[end:]
    begin = text.index('void ExportFuncSymbol(const FuncSymbolExport &func) {')
    end = text.index('// Used to add detail', begin)
    part = text[begin:end]
    needle = '!module->ImportsOrExportsModuleName(func.moduleName)'
    if part.count(needle) != 2: raise ValueError('Function export loops changed')
    part = part.replace(needle, '(!module->ImportsOrExportsModuleName(func.moduleName) && !(ControllerReadExport(func) && module->ImportsOrExportsModuleName("sceVshBridge")))')
    if part.count('if (func.Matches(*it)) {') != 2: raise ValueError('Function export matching changed')
    part = part.replace('if (func.Matches(*it)) {', 'if (func.Matches(*it) || ControllerAliasMatches(func, *it)) {\n'
        '\t\t\t\tif (PspllrController::ScopedProvider(module->GetUID(), it->moduleName, it->nid)) continue;\n'
        '\t\t\t\tif (ControllerBridgeImport(it->moduleName, it->nid) && !ControllerReadExport(func)) continue;')
    text = text[:begin] + part + text[end:]
    text = replace_once(text, '\t__KernelModuleInit();\n\t__KernelInit();',
        '\tPspllrController::moduleId = 0; PspllrController::startFailed = false;\n\t__KernelModuleInit();\n\t__KernelInit();')
    anchor = '\tif (PspllrRegistry::original) {\n'
    text = replace_once(text, anchor, '''    if (PspllrController::original) {
        const SceUID controller = KernelLoadModule("flash0:/kd/ctrl.prx", error_string, false, &PspllrController::moduleId);
        if (controller < 0 || PspllrController::moduleId != controller) {
            PspllrController::startFailed = true;
            delete[] param_argp; delete[] param_key; return false;
        }
        g_vshModulesToStart.push_back(controller);
    }
''' + anchor)
    text = replace_once(text, '(g_runningVSH || PspllrRegistry::original) && StartNextVshKernelModule',
        '(g_runningVSH || PspllrRegistry::original || PspllrController::original) && StartNextVshKernelModule')
    text = replace_once(text, '\t\tif (result < 0) {\n\t\t\tif (PspllrRegistry::RequiredFailure(moduleId, result)) {',
        '\t\tif (result < 0) {\n\t\t\tif (PspllrController::IsRequired(moduleId)) { PspllrController::startFailed = true; Core_Stop(); return false; }\n\t\t\tif (PspllrRegistry::RequiredFailure(moduleId, result)) {')
    text = replace_once(text, '\t\tif (PspllrRegistry::IsRequired(moduleId) && (!needsWait || !module)) {',
        '\t\tif (PspllrController::IsRequired(moduleId) && (!needsWait || !module)) { PspllrController::startFailed = true; Core_Stop(); return false; }\n'
        '\t\tif (PspllrRegistry::IsRequired(moduleId) && (!needsWait || !module)) {')
    anchor = '\tif (leftModuleID == g_vshModuleStarting && PspllrRegistry::RequiredFailure(leftModuleID, exitStatus)) {'
    text = replace_once(text, anchor,
        '\tif (leftModuleID == g_vshModuleStarting && PspllrController::IsRequired(leftModuleID) && exitStatus < 0) {\n'
        '\t\tPspllrController::startFailed = true; Core_Stop(); hleNoLogVoid(); return;\n\t}\n' + anchor)
    anchor = '\n\tif (leftModuleID == g_vshModuleStarting && PspllrRegistry::IsRequired(leftModuleID))'
    text = replace_once(text, anchor,
        '\n\tif (leftModuleID == g_vshModuleStarting && PspllrController::IsRequired(leftModuleID))\n'
        '\t\tmodule->nm.status = MODULE_STATUS_STARTED;\n' + anchor)
    text = replace_once(text, 'leftModuleID == g_vshModuleStarting && PspllrRegistry::IsRequired(leftModuleID)) {',
        'leftModuleID == g_vshModuleStarting && (PspllrRegistry::IsRequired(leftModuleID) || PspllrController::IsRequired(leftModuleID))) {')
    text = replace_once(text, '\t\t\tPspllrRegistry::startFailed = true; Core_Stop();\n\t\t}\n\t\tERROR_LOG_REPORT',
        '\t\t\tPspllrRegistry::startFailed = PspllrRegistry::IsRequired(leftModuleID);\n'
        '\t\t\tPspllrController::startFailed = PspllrController::IsRequired(leftModuleID); Core_Stop();\n\t\t}\n\t\tERROR_LOG_REPORT')
    text = replace_once(text, 'if (PspllrRegistry::startFailed) { delete[] param_argp; delete[] param_key; return false; }',
        'if (PspllrRegistry::startFailed || PspllrController::startFailed) { delete[] param_argp; delete[] param_key; return false; }')
    files[name] = text.encode()

    name = 'Core/SaveState.cpp'
    text = '#include "Core/HLE/PspllrController.h"\n' + read(name)
    text = replace_once(text, 'auto s = p.Section("SaveStart", 1, 7);', 'auto s = p.Section("SaveStart", 1, 8);')
    text = replace_once(text, '\t\tif (!PspllrRegistry::StateSelection(p, s.Version())) return;',
        '\t\tif (!PspllrRegistry::StateSelection(p, s.Version())) return;\n\t\tif (!PspllrController::StateSelection(p, s.Version())) return;')
    files[name] = text.encode()

    name = 'headless/Headless.cpp'
    text = '#include "Core/HLE/PspllrController.h"\n' + read(name)
    digest = ','.join('0x' + LIBRARY_SHA256[i:i + 2] for i in range(0, 64, 2))
    assets = '''
static std::string ControllerLibrary(const Session &s) {
    return (std::filesystem::u8path(s.nand) / "flash0/kd/ctrl.prx").u8string();
}
static bool ControllerAssets(const Session &s) {
    if (!PspllrController::original) return true;
    if (!std::filesystem::u8path(s.nand).is_absolute()) return false;
    std::ifstream f(std::filesystem::u8path(ControllerLibrary(s)), std::ios::binary | std::ios::ate);
    if (!f || f.tellg() != BYTES) return false;
    std::vector<uint8_t> bytes(BYTES); f.seekg(0);
    if (!f.read((char *)bytes.data(), bytes.size())) return false;
    sha256_context c; uint8_t actual[32]; const uint8_t expected[32] = {DIGEST};
    sha256_starts(&c); sha256_update(&c, bytes.data(), uint32_t(bytes.size())); sha256_finish(&c, actual);
    return !std::memcmp(actual, expected, sizeof(expected));
}
'''.replace('BYTES', str(LIBRARY_BYTES)).replace('DIGEST', digest)
    text = replace_once(text, 'static bool Text(const JsonValue &root,', assets + '\nstatic bool Text(const JsonValue &root,')
    text = replace_once(text, '"debugger_port", "registry_backend",', '"debugger_port", "registry_backend", "controller_backend",')
    anchor = "    // Whole-game 'lle' remains unavailable; Registry is fixed by this build."
    text = replace_once(text, anchor, '    std::string controller = "' + backend + '";\n'
        '    if (!Text(root, "controller_backend", controller, false) || controller != "' + backend + '") return false;\n' + anchor)
    anchor = '    if (PspllrRegistry::original) inputNames.push_back(RegistryLibrary(s));'
    text = replace_once(text, anchor, anchor + '\n    if (PspllrController::original) inputNames.push_back(ControllerLibrary(s));')
    text = replace_once(text, '    if (!RegistryAssets(s)) {',
        '    if (!ControllerAssets(s)) { std::fprintf(stderr, "PSPLLR: selected controller requires the exact owned module\\n"); return 2; }\n    if (!RegistryAssets(s)) {')
    identity = r'\"hleOptOutAvailable\":false,'
    if text.count(identity) != 2: raise ValueError('Controller report identity changed')
    text = text.replace(identity, identity + r'\"controllerBackend\":\"' + backend + r'\",')
    text = replace_once(text, 'PspllrRegistry::startFailed ? 2 : hostResult', '(PspllrRegistry::startFailed || PspllrController::startFailed) ? 2 : hostResult')
    files[name] = text.encode()
    return files
