// SPDX-License-Identifier: GPL-3.0-only
// Functional Syscon input transport and timer providers for the admitted Ctrl.
// Original code owns its packet completion, sampling, ring and waiting readers.
#include <algorithm>
#include <map>
#include <vector>
#include "Common/Serialize/Serializer.h"
#include "Common/Serialize/SerializeFuncs.h"
#include "Core/Core.h"
#include "Core/CoreTiming.h"
#include "Core/MIPS/MIPS.h"
#include "Core/MemMapHelpers.h"
#include "Core/HLE/HLE.h"
#include "Core/HLE/FunctionWrappers.h"
#include "Core/HLE/ErrorCodes.h"
#include "Core/HLE/sceKernel.h"
#include "Core/HLE/sceKernelInterrupt.h"
#include "Core/HLE/sceKernelModule.h"
#include "Core/HLE/sceKernelVTimer.h"
#include "Core/HLE/PspllrController.h"

namespace PspllrController {
namespace {
// Private HLE transport subinterrupt, not a physical GPIO pin. All other GPIO
// handlers keep the existing IntrHandler path. Timer0/1 are never replaced.
constexpr int completionSub = 0x100;
constexpr unsigned maxJobs = 16;
constexpr u32 completionDelayUs = 100;  // Declared functional transport profile.
// Same fixed AC/WLAN-power/power-switch status as the admitted Jpcsp input
// reference; a functional fixture, not a host or PSP power-state observation.
constexpr u8 responseStatus = 0x13;
struct Job {
    u64 id = 0;
    u32 packet = 0, callback = 0, argument = 0, generation = 0;
    u8 command = 0, length = 0, mode = 0;
    bool timer = false;
    void DoState(PointerWrap &p) {
        Do(p, id); Do(p, packet); Do(p, callback); Do(p, argument); Do(p, generation);
        Do(p, command); Do(p, length); Do(p, mode); Do(p, timer);
    }
};
std::map<u64, Job> jobs;
std::vector<u64> ready;
u64 nextJob = 1;
u8 polling = 0;
int completionEvent = -1, timerEvent = -1;
SceUID timerUid = 0;
u32 timerGeneration = 0, timerPeriod = 0, timerHandler = 0, timerArgument = 0;
u64 timerDue = 0;
bool timerRunning = false;

PSPModule *Owner() {
    if (!original || moduleId <= 0) return nullptr;
    u32 error;
    auto *m = kernelObjects.Get<PSPModule>(moduleId, error);
    return m && !error && !std::strcmp(m->nm.name, "sceController_Service") ? m : nullptr;
}
bool OwnCode(u32 address) {
    auto *m = Owner();
    return m && !(address & 3) && address >= m->textStart && address < m->textEnd;
}
bool OwnPacket(u32 address) {
    auto *m = Owner();
    return m && !(address & 3) && Memory::IsValidRange(address, 96) &&
        address >= m->memoryBlockAddr && u64(address) + 96 <= u64(m->memoryBlockAddr) + m->memoryBlockSize;
}
bool TimerLive(SceUID uid) {
    if (!Owner() || uid != timerUid || !kernelObjects.IsValid(uid)) return false;
    auto *object = kernelObjects.GetFast<KernelObject>(uid);
    return object->GetIDType() == SCE_KERNEL_TMID_VTimer &&
        !std::strcmp(object->GetName(), "PSPLLR Ctrl sampling");
}
void Fault(const char *reason) {
    ERROR_LOG(Log::sceCtrl, "PSPLLR original controller: %s", reason);
    startFailed = true;
    Core_Stop();
}
u64 TimerToken() { return (u64(timerGeneration) << 32) | u32(timerUid); }
void ScheduleTimer() {
    if (!timerRunning || !timerPeriod || !timerHandler) return;
    const s64 left = s64(timerDue) - s64(CoreTiming::GetTicks(currentMIPS));
    CoreTiming::ScheduleEvent(std::max<s64>(1, left), timerEvent, TimerToken());
}
void Complete(u64 id, int) {
    if (jobs.find(id) == jobs.end()) return;
    ready.push_back(id);
    __TriggerInterrupt(PSP_INTR_IMMEDIATE, PSP_GPIO_INTR, completionSub);
}
void TimerFire(u64 token, int) {
    if (token != TimerToken() || !timerRunning || !TimerLive(timerUid)) return;
    if (jobs.size() >= maxJobs) { Fault("completion queue exhausted"); return; }
    Job j;
    j.id = nextJob++; j.timer = true; j.generation = timerGeneration;
    j.callback = timerHandler; j.argument = timerArgument;
    jobs.emplace(j.id, j);
    ready.push_back(j.id);
    __TriggerInterrupt(PSP_INTR_IMMEDIATE, PSP_GPIO_INTR, completionSub);
}
class CompletionInterrupt final : public IntrHandler {
public:
    CompletionInterrupt() : IntrHandler(PSP_GPIO_INTR) {
        auto *s = add(completionSub);
        s->handlerAddress = FIRMWARE_HANDLER;
        s->enabled = true;
    }
    bool run(PendingInterrupt &pend) override {
        if (pend.subintr != completionSub) return IntrHandler::run(pend);
        if (ready.empty()) return false;
        const u64 id = ready.front();
        auto it = jobs.find(id);
        if (it == jobs.end() || !OwnCode(it->second.callback)) {
            ready.erase(ready.begin()); jobs.erase(id); return false;
        }
        const Job &j = it->second;
        if (j.timer) {
            if (!TimerLive(timerUid) || j.generation != timerGeneration || !timerRunning) {
                ready.erase(ready.begin()); jobs.erase(id); return false;
            }
            currentMIPS->r[MIPS_REG_A0] = timerUid;
            currentMIPS->r[MIPS_REG_A1] = u32(sceKernelGetVTimerTimeWide(timerUid));
            currentMIPS->r[MIPS_REG_A2] = j.argument;
            currentMIPS->r[MIPS_REG_A3] = currentMIPS->pc;
        } else {
            if (!OwnPacket(j.packet) || Memory::ReadUnchecked_U8(j.packet + 12) != j.command ||
                    Memory::ReadUnchecked_U8(j.packet + 13) != j.length ||
                    (j.command == 0x33 && Memory::ReadUnchecked_U8(j.packet + 14) != j.mode)) {
                ready.erase(ready.begin()); jobs.erase(id); Fault("queued packet ownership/content changed"); return false;
            }
            ControllerReply reply;
            const u8 newPolling = j.command == 0x33 ? j.mode : polling;
            if (!ControllerResponse(j.command, j.length, newPolling,
                    responseStatus, ReadRawInput(), reply)) {
                ready.erase(ready.begin()); jobs.erase(id); Fault("unsupported controller packet"); return false;
            }
            for (unsigned i = 0; i < reply.length; ++i)
                Memory::WriteUnchecked_U8(reply.bytes[i], j.packet + 28 + i);
            polling = newPolling;
            currentMIPS->r[MIPS_REG_A0] = j.packet;
            currentMIPS->r[MIPS_REG_A1] = j.argument;
        }
        currentMIPS->r[MIPS_REG_GP] = __KernelGetModuleGP(moduleId);
        currentMIPS->pc = j.callback;
        return true;
    }
    void handleResult(PendingInterrupt &pend) override {
        if (pend.subintr != completionSub) { IntrHandler::handleResult(pend); return; }
        if (ready.empty()) return;
        const u64 id = ready.front();
        ready.erase(ready.begin());
        auto it = jobs.find(id);
        if (it == jobs.end()) return;
        const Job j = it->second;
        jobs.erase(it);
        // Syscon callbacks ignore their return. System timers continue only on -1
        // (uOFW sceSystimer: systimerhandler), unlike Alarm/VTimer callbacks.
        if (j.timer && j.generation == timerGeneration && TimerLive(timerUid) && timerRunning) {
            if (s32(currentMIPS->r[MIPS_REG_V0]) != -1) {
                timerRunning = false;
                sceKernelStopVTimer(timerUid);
            } else {
                timerDue += usToCycles(int(timerPeriod));
                ScheduleTimer();
            }
        }
    }
};
// No DECI2 debug driver is installed or admitted in this selected profile.
// ReferOperations is therefore a null optional table, as in the admitted
// Jpcsp KDebug module before registration. This is not a fabricated table.
u32 ReferDebugOperations() { return 0; }
u32 Submit(u32 packet, u32 flags, u32 callback, u32 argument) {
    if (!OwnPacket(packet) || !OwnCode(callback)) return SCE_KERNEL_ERROR_ILLEGAL_ADDR;
    const u8 command = Memory::ReadUnchecked_U8(packet + 12), length = Memory::ReadUnchecked_U8(packet + 13);
    if ((command != 7 && command != 8 && command != 0x33) ||
            length != (command == 0x33 ? 3 : 2) || flags != (command == 0x33 ? 0u : 1u)) {
        Fault("unsupported Syscon request"); return SCE_KERNEL_ERROR_ILLEGAL_ARGUMENT;
    }
    for (const auto &it : jobs)
        if (!it.second.timer && it.second.packet == packet) return SCE_KERNEL_ERROR_BUSY;
    if (jobs.size() >= maxJobs) return SCE_KERNEL_ERROR_NO_MEMORY;
    Job j;
    j.id = nextJob++; j.packet = packet; j.callback = callback; j.argument = argument;
    j.command = command; j.length = length; j.mode = Memory::ReadUnchecked_U8(packet + 14);
    jobs.emplace(j.id, j);
    CoreTiming::ScheduleEvent(usToCycles(int(completionDelayUs)), completionEvent, j.id);
    return 0;  // A validated owned packet is actually queued, never a no-op.
}
u32 TimerAlloc() {
    if (!Owner()) return SCE_KERNEL_ERROR_ILLEGAL_ARGUMENT;
    if (timerUid) return SCE_KERNEL_ERROR_NO_MEMORY;
    const s32 uid = s32(sceKernelCreateVTimer("PSPLLR Ctrl sampling", 0));
    if (uid < 0) { Fault("timer allocation failed"); return uid; }
    timerUid = uid; ++timerGeneration;
    return uid;
}
u32 TimerStop(u32 uid) {
    if (!TimerLive(uid)) return SCE_KERNEL_ERROR_UNKNOWN_VTID;
    CoreTiming::UnscheduleEvent(timerEvent, TimerToken());
    timerRunning = false; ++timerGeneration;
    const s32 result = s32(sceKernelStopVTimer(uid));
    return result < 0 ? u32(result) : 0;
}
u32 TimerFree(u32 uid) {
    if (!TimerLive(uid)) return SCE_KERNEL_ERROR_UNKNOWN_VTID;
    TimerStop(uid);
    const u32 result = sceKernelDeleteVTimer(uid);
    timerUid = 0; timerPeriod = timerHandler = timerArgument = 0;
    return result;
}
u32 TimerPrescale(u32 uid, u32 numerator, u32 denominator) {
    if (!TimerLive(uid)) return SCE_KERNEL_ERROR_UNKNOWN_VTID;
    // The admitted Ctrl sets its 48MHz system timer to a one-microsecond count.
    if (numerator != 1 || denominator != 48) {
        Fault("unsupported timer prescaler"); return SCE_KERNEL_ERROR_ILLEGAL_ARGUMENT;
    }
    return 0;
}
u32 TimerSetHandler(u32 uid, u32 period, u32 callback, u32 argument) {
    if (!TimerLive(uid)) return SCE_KERNEL_ERROR_UNKNOWN_VTID;
    if (!callback) {
        TimerStop(uid);
        sceKernelSetVTimerTimeWide(uid, 0);
        timerPeriod = timerHandler = timerArgument = 0;
        return 0;
    }
    if (period && (!OwnCode(callback) || period > 20000)) return SCE_KERNEL_ERROR_ILLEGAL_ARGUMENT;
    CoreTiming::UnscheduleEvent(timerEvent, TimerToken()); ++timerGeneration;
    sceKernelSetVTimerTimeWide(uid, 0);
    timerPeriod = period; timerHandler = period ? callback : 0; timerArgument = argument;
    timerDue = CoreTiming::GetTicks(currentMIPS) + usToCycles(int(period));
    ScheduleTimer();
    return 0;
}
u32 TimerStart(u32 uid) {
    if (!TimerLive(uid)) return SCE_KERNEL_ERROR_UNKNOWN_VTID;
    const s32 result = s32(sceKernelStartVTimer(uid));
    if (result < 0) return result;
    timerRunning = true;
    CoreTiming::UnscheduleEvent(timerEvent, TimerToken());
    timerDue = CoreTiming::GetTicks(currentMIPS) + usToCycles(int(timerPeriod));
    ScheduleTimer();
    return 0;
}
}  // namespace

bool OwnerLive() { return Owner() != nullptr; }
bool OwnsCode(unsigned address) { return OwnCode(address); }

void Init() {
    if (!original) return;
    jobs.clear(); ready.clear(); nextJob = 1; polling = 0;
    timerUid = 0; timerGeneration = timerPeriod = timerHandler = timerArgument = 0;
    timerDue = 0; timerRunning = false;
    completionEvent = CoreTiming::RegisterEvent("PSPLLRControllerSyscon", Complete);
    timerEvent = CoreTiming::RegisterEvent("PSPLLRControllerTimer", TimerFire);
    // __CtrlInit follows __InterruptsInit and precedes firmware module loading.
    // GPIO has its default handler here; subsequent base/sub registrations use
    // this inherited handler normally, except our private transport subinterrupt.
    __RegisterIntrHandler(PSP_GPIO_INTR, new CompletionInterrupt());
}
// Called only by explicit Module::Cleanup while the owner and its code still
// exist. KernelObjectPool::Clear/serializer destruction does not call this.
void UnloadModule(int uid) {
    if (!IsRequired(uid)) return;
    ReleaseModuleInterrupts();
    if (TimerLive(timerUid)) TimerFree(timerUid);
    if (completionEvent >= 0) CoreTiming::RemoveEvent(completionEvent);
    if (timerEvent >= 0) CoreTiming::RemoveEvent(timerEvent);
    jobs.clear(); ready.clear(); polling = 0;
    timerUid = 0; ++timerGeneration;
    timerPeriod = timerHandler = timerArgument = 0;
    timerDue = 0; timerRunning = false;
    // Cleanup retains the old UID through UnexportFuncSymbol so the original
    // read-buffer bridge alias is unlinked, then clears it before freeing code.
}
void Shutdown() {
    if (!original) return;
    if (completionEvent >= 0) CoreTiming::RemoveEvent(completionEvent);
    if (timerEvent >= 0) CoreTiming::RemoveEvent(timerEvent);
    if (TimerLive(timerUid)) sceKernelDeleteVTimer(timerUid);
    jobs.clear(); ready.clear(); timerUid = 0; timerRunning = false;
}
void DoState(PointerWrap &p) {
    if (!original) return;
    auto section = p.Section("PSPLLRControllerTransport", 1);
    if (!section) return;
    Do(p, completionEvent); Do(p, timerEvent);
    Do(p, nextJob); Do(p, polling);
    Do(p, timerUid); Do(p, timerGeneration); Do(p, timerPeriod); Do(p, timerHandler);
    Do(p, timerArgument); Do(p, timerDue); Do(p, timerRunning);
    u32 count = u32(jobs.size()); Do(p, count);
    if (count > maxJobs) { p.SetError(p.ERROR_FAILURE); return; }
    if (p.mode == p.MODE_READ) {
        jobs.clear();
        for (u32 i = 0; i < count; ++i) {
            Job j; j.DoState(p);
            if (!j.id || j.id >= nextJob || jobs.count(j.id)) { p.SetError(p.ERROR_FAILURE); return; }
            jobs.emplace(j.id, j);
        }
    } else {
        for (auto &it : jobs) it.second.DoState(p);
    }
    u32 readyCount = u32(ready.size()); Do(p, readyCount);
    if (readyCount > maxJobs) { p.SetError(p.ERROR_FAILURE); return; }
    if (p.mode == p.MODE_READ) ready.resize(readyCount);
    for (u64 &id : ready) Do(p, id);
    const auto eventCount = CoreTiming::GetEventTypes().size();
    if (!nextJob || completionEvent < 0 || timerEvent < 0 || completionEvent == timerEvent ||
            size_t(completionEvent) >= eventCount || size_t(timerEvent) >= eventCount) {
        p.SetError(p.ERROR_FAILURE); return;
    }
    for (size_t i = 0; i < ready.size(); ++i) {
        if (!jobs.count(ready[i]) || std::find(ready.begin(), ready.begin() + i, ready[i]) != ready.begin() + i) {
            p.SetError(p.ERROR_FAILURE); return;
        }
    }
    if (!moduleId && (!jobs.empty() || !ready.empty() || polling || timerUid ||
            timerPeriod || timerHandler || timerArgument || timerDue || timerRunning)) {
        p.SetError(p.ERROR_FAILURE); return;
    }
    if (p.mode == p.MODE_READ && !p.Failed()) {
        CoreTiming::RestoreRegisterEvent(completionEvent, "PSPLLRControllerSyscon", Complete);
        CoreTiming::RestoreRegisterEvent(timerEvent, "PSPLLRControllerTimer", TimerFire);
    }
}
void RegisterProviders() {
    if (!original) return;
    static const HLEFunction table[] = {
        {0xF339073C, &WrapU_V<ReferDebugOperations>, "PSPLLRControllerReferDebugOperations", 'x', "", HLE_KERNEL_SYSCALL},
        {0xFFA8B183, &WrapU_UUUU<VblankRegister>, "PSPLLRControllerVblankRegister", 'x', "xxxx", HLE_KERNEL_SYSCALL},
        {0xD61E6961, &WrapU_UU<VblankRelease>, "PSPLLRControllerVblankRelease", 'x', "xx", HLE_KERNEL_SYSCALL},
        {0xFB8E22EC, &WrapU_UU<VblankEnable>, "PSPLLRControllerVblankEnable", 'x', "xx", HLE_KERNEL_SYSCALL},
        {0x4023E1A7, &WrapU_UU<VblankDisable>, "PSPLLRControllerVblankDisable", 'x', "xx", HLE_KERNEL_SYSCALL},
        {0x3AC3D2A4, &WrapU_UUUU<Submit>, "PSPLLRControllerSysconAsync", 'x', "xxxx", HLE_KERNEL_SYSCALL},
        {0x893DEC1A, &WrapU_V<TimerAlloc>, "PSPLLRControllerTimerAlloc", 'x', "", HLE_KERNEL_SYSCALL},
        {0x93B952D1, &WrapU_U<TimerFree>, "PSPLLRControllerTimerFree", 'x', "x", HLE_KERNEL_SYSCALL},
        {0x4BC8C61C, &WrapU_U<TimerStart>, "PSPLLRControllerTimerStart", 'x', "x", HLE_KERNEL_SYSCALL},
        {0x973104D0, &WrapU_U<TimerStop>, "PSPLLRControllerTimerStop", 'x', "x", HLE_KERNEL_SYSCALL},
        {0xCAC43FEB, &WrapU_UUU<TimerPrescale>, "PSPLLRControllerTimerPrescale", 'x', "xxx", HLE_KERNEL_SYSCALL},
        {0xEEE11CA5, &WrapU_UUUU<TimerSetHandler>, "PSPLLRControllerTimerHandler", 'x', "xxxx", HLE_KERNEL_SYSCALL},
    };
    RegisterHLEModule(providerLibrary, ARRAY_SIZE(table), table);
}
}  // namespace PspllrController
