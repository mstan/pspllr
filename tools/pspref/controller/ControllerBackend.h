// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <atomic>
#include <cstring>
#include <string_view>
#include "Core/HLE/PspllrControllerPacket.h"

class PointerWrap;
namespace PspllrController {
inline constexpr bool original = @ORIGINAL@;
inline constexpr int flag = 1 << 18;
inline constexpr const char *providerLibrary = "PSPLLRControllerProviders";
inline int moduleId = 0;
inline std::atomic<bool> startFailed{false};
inline int SelectFlags(int flags) { return original ? flags | flag : flags & ~flag; }
inline bool AdmittedFlags(int flags) { return (flags & flag) == (original ? flag : 0); }
inline bool IsRequired(int uid) { return original && moduleId > 0 && uid == moduleId; }
inline bool ScopedProvider(int uid, std::string_view library, unsigned nid) {
    if (!IsRequired(uid)) return false;
    if (library == "KDebugForKernel") return nid == 0xF339073C;
    if (library == "InterruptManagerForKernel")
        return nid == 0x4023E1A7 || nid == 0xD61E6961 || nid == 0xFB8E22EC || nid == 0xFFA8B183;
    if (library == "sceSyscon_driver") return nid == 0x3AC3D2A4;
    if (library == "SysTimerForKernel") {
        return nid == 0x893DEC1A || nid == 0x93B952D1 || nid == 0x4BC8C61C ||
            nid == 0x973104D0 || nid == 0xCAC43FEB || nid == 0xEEE11CA5;
    }
    return false;
}
bool OwnerLive();
bool OwnsCode(unsigned address);
unsigned VblankRegister(unsigned intr, unsigned sub, unsigned callback, unsigned argument);
unsigned VblankRelease(unsigned intr, unsigned sub);
unsigned VblankEnable(unsigned intr, unsigned sub);
unsigned VblankDisable(unsigned intr, unsigned sub);
RawInput ReadRawInput();
void Init();
void Shutdown();
void UnloadModule(int uid);
void ReleaseModuleInterrupts();
void DoState(PointerWrap &p);
void RegisterProviders();

template <typename Wrap> bool StateSelection(Wrap &p, int version) {
    if (p.Failed()) return false;
    if (p.mode == p.MODE_READ && version < 8) { p.SetError(p.ERROR_FAILURE); return false; }
    int selected = original ? 1 : 0;
    Do(p, selected);
    if (p.Failed() || (p.mode == p.MODE_READ && selected != (original ? 1 : 0))) {
        p.SetError(p.ERROR_FAILURE); return false;
    }
    int savedModule = moduleId;
    Do(p, savedModule);
    if (p.Failed() || (p.mode == p.MODE_READ && (original ? savedModule < 0 : savedModule != 0))) {
        p.SetError(p.ERROR_FAILURE); return false;
    }
    if (p.mode == p.MODE_READ) moduleId = savedModule;
    return true;
}
}
