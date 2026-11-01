# SPDX-License-Identifier: GPL-3.0-only
"""Main-kernel SysEvent registration/list ownership, without starting the ME.

This supplies Registry's reached registration dependency. Event dispatch and
physical suspend/resume remain unqualified. The ME's existing synthetic handler
joins this same list; its stored pointer is only its owned record identity.
"""
import subprocess

from xmb_native_leaf import replace_once


EVENTS = r'''
// One kernel-owned list, independent of whether an ME processor exists.
static u32 g_sysEventHandlers = 0;
static constexpr int SYS_EVENT_ALREADY_REGISTERED = (int)0x80020067;
static constexpr int SYS_EVENT_NOT_REGISTERED = (int)0x80020068;
// More than the current kernel partition can hold as disjoint 64-byte nodes.
static constexpr size_t SYS_EVENT_MAX_HANDLERS = 0x10000;

static bool SysEventNode(u32 handler) {
    return handler && !(handler & 3) && Memory::IsValidRange(handler, 0x40) &&
        Memory::ReadUnchecked_U32(handler) >= 0x40;
}

static int SysEventChain(u32 head, u32 sought, bool &found) {
    found = false;
    std::unordered_set<u32> visited;
    for (u32 current = head; current; current = Memory::ReadUnchecked_U32(current + 0x18)) {
        if (!SysEventNode(current) || visited.size() >= SYS_EVENT_MAX_HANDLERS ||
            !visited.insert(current).second)
            return SCE_KERNEL_ERROR_ILLEGAL_ADDR;
        found = found || current == sought;
    }
    return 0;
}

void __SysEventInit() { g_sysEventHandlers = 0; }
void __SysEventShutdown() { g_sysEventHandlers = 0; }

void __SysEventDoState(PointerWrap &p) {
    auto s = p.Section("SysEvent", 1);
    if (!s) return;
    u32 head = g_sysEventHandlers;
    Do(p, head);
    if (p.Failed()) return;
    if (p.mode == p.MODE_READ) {
        bool ignored;
        if (SysEventChain(head, 0, ignored) < 0) {
            p.SetError(p.ERROR_FAILURE);
            return;
        }
        g_sysEventHandlers = head;
    }
}

// Pure internal entry: KernelInit can link its existing ME-owned record without
// going through HLE logging or allocating/starting an ME address space.
int __KernelRegisterSysEventHandler(MIPSState *mips, u32 handler) {
    if (!mips || !SysEventNode(handler)) return SCE_KERNEL_ERROR_ILLEGAL_ADDR;
    bool found;
    const int result = SysEventChain(g_sysEventHandlers, handler, found);
    if (result < 0) return result;
    if (found) return SYS_EVENT_ALREADY_REGISTERED;
    Memory::WriteUnchecked_U32(mips->r[MIPS_REG_GP], handler + 0x10);
    // The busy flag is one byte; keep the caller's padding/reserved bytes.
    Memory::WriteUnchecked_U8(0, handler + 0x14);
    Memory::WriteUnchecked_U32(g_sysEventHandlers, handler + 0x18);
    g_sysEventHandlers = handler;
    return 0;
}

static int sceKernelRegisterSysEventHandler(MIPSState *mips, u32 handler) {
    return hleLogDebug(Log::ME, __KernelRegisterSysEventHandler(mips, handler));
}

static u32 sceKernelReferSysEventHandler() {
    return hleLogDebug(Log::ME, g_sysEventHandlers);
}

static int sceKernelUnregisterSysEventHandler(u32 handler) {
    if (!SysEventNode(handler)) return hleLogWarning(Log::ME, SCE_KERNEL_ERROR_ILLEGAL_ADDR);
    bool found;
    const int result = SysEventChain(g_sysEventHandlers, handler, found);
    if (result < 0) return hleLogWarning(Log::ME, result);
    if (Memory::ReadUnchecked_U8(handler + 0x14)) return hleLogWarning(Log::ME, -1, "busy");
    if (!found) return hleLogWarning(Log::ME, SYS_EVENT_NOT_REGISTERED);
    u32 previous = 0;
    for (u32 current = g_sysEventHandlers; current; current = Memory::ReadUnchecked_U32(current + 0x18)) {
        if (current == handler) {
            const u32 next = Memory::ReadUnchecked_U32(current + 0x18);
            if (previous) Memory::WriteUnchecked_U32(next, previous + 0x18);
            else g_sysEventHandlers = next;
            return hleLogDebug(Log::ME, 0);
        }
        previous = current;
    }
    return hleLogWarning(Log::ME, SYS_EVENT_NOT_REGISTERED);
}
'''


def apply(files, root):
    from xmb_build import GIT
    files = dict(files)

    def read(name):
        if name in files:
            return files[name].decode().replace('\r\n', '\n')
        return subprocess.check_output(
            [str(GIT), '-C', str(root), 'show', 'HEAD:' + name]).decode().replace('\r\n', '\n')

    name = 'Core/HLE/sceSysreg.cpp'
    text = read(name)
    text = '#include <unordered_set>\n#include "Common/Serialize/Serializer.h"\n#include "Common/Serialize/SerializeFuncs.h"\n#include "Core/HLE/ErrorCodes.h"\n' + text
    first = text.index('// Custom-core homebrew (mcidclan')
    end = text.index('const HLEFunction sceSysEventForKernel[] = {', first)
    text = text[:first] + EVENTS + '\n' + text[end:]
    text = replace_once(text, 'const HLEFunction sceSysEventForKernel[] = {',
        'const HLEFunction sceSysEventForKernel[] = {\n'
        '\t{0xCD9E4BB5, &WrapI_U<sceKernelRegisterSysEventHandler>, "sceKernelRegisterSysEventHandler", \'i\', "x", HLE_KERNEL_SYSCALL},')
    files[name] = text.encode()

    name = 'Core/HLE/sceSysreg.h'
    text = read(name)
    text += ('\n#include "Common/CommonTypes.h"\n'
             '\nclass PointerWrap;\nclass MIPSState;\n'
             'void __SysEventInit();\nvoid __SysEventShutdown();\n'
             'void __SysEventDoState(PointerWrap &p);\n'
             'int __KernelRegisterSysEventHandler(MIPSState *mips, u32 handler);\n')
    files[name] = text.encode()

    name = 'Core/HLE/sceKernel.cpp'
    text = '#include "Core/HLE/sceSysreg.h"\n' + read(name)
    text = replace_once(text, '\t__KernelMemoryInit();', '\t__KernelMemoryInit();\n\t__SysEventInit();')
    text = replace_once(text, '\t__KernelMemoryShutdown();', '\t__SysEventShutdown();\n\t__KernelMemoryShutdown();')
    text = replace_once(text, '\t\t__KernelMemoryDoState(p);', '\t\t__KernelMemoryDoState(p);\n\t\t__SysEventDoState(p);')
    files[name] = text.encode()

    name = 'Core/MIPS/MeCore.cpp'
    text = '#include "Core/HLE/sceSysreg.h"\n' + read(name)
    anchor = '\tg_meState->sysEventHandlers = CreateSysEventHandler("SceMeRpc");'
    text = replace_once(text, anchor, anchor + '\n'
        '\tif (g_meState->sysEventHandlers && __KernelRegisterSysEventHandler(&mipsr4k, g_meState->sysEventHandlers) < 0)\n'
        '\t\tWARN_LOG(Log::ME, "Failed to link existing SceMeRpc SysEvent handler");')
    files[name] = text.encode()

    name = 'Core/MIPS/MeCore.h'
    text = replace_once(read(name), '\tu32 sysEventHandlers = 0;',
        '\t// Owned SceMeRpc record identity; sceSysreg owns the single kernel list head.\n'
        '\tu32 sysEventHandlers = 0;')
    files[name] = text.encode()
    return files
