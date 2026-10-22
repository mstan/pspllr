// SPDX-License-Identifier: MIT
// PSPRecomp adaptation of the retained MIT Kernel object/dispatch boundary.
// Guest workarea words remain authoritative, as in the original user library.
#include "kernel.hpp"
#include <limits>
#include <stdexcept>

namespace pspweb {
namespace {
constexpr std::uint32_t kIllegalCount = 0x800201BD;
constexpr std::uint32_t kFastLocked = 0x800201C4;
constexpr std::uint32_t kUnknownLightweightMutex = 0x800201CA;
constexpr std::uint32_t kLightweightUnlocked = 0x800201CC;
constexpr std::uint32_t kLightweightOverflow = 0x800201CD;
constexpr std::uint32_t kLightweightWrongOwner = 0x800201CB;

void require_workarea(psprecomp::GuestMemory &memory, std::uint32_t area) {
    const auto physical = area & 0x1FFFFFFF;
    if ((area & 3) != 0 || physical < 0x08800000 || physical > 0x0A000000 - 32 ||
        !memory.contains(area, 32)) throw std::runtime_error("invalid lightweight mutex workarea");
}
}

void Kernel::sceKernelCreateLwMutex(Ctx &ctx) {
    auto &memory = rt_.memory();
    const auto area = ctx.gpr[4];
    require_workarea(memory, area);
    if (current_uid_ <= 0) throw std::runtime_error("lightweight mutex requires a running Kernel thread");
    const auto attr = ctx.gpr[6];
    const auto count = static_cast<std::int32_t>(ctx.gpr[7]);
    if ((attr & ~0x300u) != 0 || ctx.gpr[8] != 0)
        throw std::runtime_error("unsupported lightweight mutex attributes/options");
    if (count < 0 || ((attr & 0x200u) == 0 && count > 1)) {
        finish(ctx, kIllegalCount);
        return;
    }
    const auto name = read_string(ctx.gpr[5], 32);
    const auto uid = new_uid();
    lw_mutexes_.emplace(uid, LightweightMutex{name, area});
    for (unsigned index = 0; index < 8; ++index) memory.store32(area + index * 4, 0);
    memory.store32(area, static_cast<std::uint32_t>(count));
    memory.store32(area + 4, count != 0 ? static_cast<std::uint32_t>(current_uid_) : 0);
    memory.store32(area + 8, attr);
    memory.store32(area + 16, static_cast<std::uint32_t>(uid));
    finish(ctx, 0);
}

void Kernel::sceKernelDeleteLwMutex(Ctx &ctx) {
    auto &memory = rt_.memory();
    const auto area = ctx.gpr[4];
    require_workarea(memory, area);
    const auto uid = static_cast<std::int32_t>(memory.load32(area + 16));
    const auto found = lw_mutexes_.find(uid);
    if (found == lw_mutexes_.end() || found->second.workarea != area) {
        finish(ctx, kUnknownLightweightMutex);
        return;
    }
    if (memory.load32(area + 12) != 0)
        throw std::runtime_error("unsupported lightweight mutex deletion with waiters");
    lw_mutexes_.erase(found);
    memory.store32(area, 0);
    memory.store32(area + 4, 0xFFFFFFFF);
    memory.store32(area + 16, 0xFFFFFFFF);
    finish(ctx, 0);
}

std::uint32_t Kernel::try_lwmutex(std::uint32_t area, std::int32_t count) {
    auto &memory = rt_.memory();
    require_workarea(memory, area);
    if (current_uid_ <= 0) throw std::runtime_error("lightweight mutex requires a running Kernel thread");
    const auto level = static_cast<std::int32_t>(memory.load32(area));
    const auto owner = static_cast<std::int32_t>(memory.load32(area + 4));
    const auto attr = memory.load32(area + 8);
    if (count <= 0 || ((attr & 0x200u) == 0 && count > 1)) return kIllegalCount;
    if (static_cast<std::int32_t>(memory.load32(area + 16)) <= 0) return kFastLocked;
    if (level == 0) {
        memory.store32(area, static_cast<std::uint32_t>(count));
        memory.store32(area + 4, static_cast<std::uint32_t>(current_uid_));
        return 0;
    }
    if (owner != current_uid_ || (attr & 0x200u) == 0) return kFastLocked;
    if (level > std::numeric_limits<std::int32_t>::max() - count) return kLightweightOverflow;
    memory.store32(area, static_cast<std::uint32_t>(level + count));
    return 0;
}

void Kernel::sceKernelTryLockLwMutex(Ctx &ctx) {
    finish(ctx, try_lwmutex(ctx.gpr[4], static_cast<std::int32_t>(ctx.gpr[5])));
}

void Kernel::sceKernelLockLwMutex(Ctx &ctx) {
    const auto result = try_lwmutex(ctx.gpr[4], static_cast<std::int32_t>(ctx.gpr[5]));
    if (result == kFastLocked)
        throw std::runtime_error("unsupported contended lightweight mutex lock");
    finish(ctx, result);
}

void Kernel::sceKernelUnlockLwMutex(Ctx &ctx) {
    auto &memory = rt_.memory();
    const auto area = ctx.gpr[4];
    require_workarea(memory, area);
    const auto count = static_cast<std::int32_t>(ctx.gpr[5]);
    const auto level = static_cast<std::int32_t>(memory.load32(area));
    const auto attr = memory.load32(area + 8);
    if (count <= 0 || ((attr & 0x200u) == 0 && count > 1)) { finish(ctx, kIllegalCount); return; }
    if (level == 0) { finish(ctx, kLightweightUnlocked); return; }
    if (static_cast<std::int32_t>(memory.load32(area + 4)) != current_uid_) { finish(ctx, kLightweightWrongOwner); return; }
    if (count > level) { finish(ctx, 0x800201CE); return; }
    if (count == level && memory.load32(area + 12) != 0)
        throw std::runtime_error("unsupported lightweight mutex waiter handoff");
    memory.store32(area, static_cast<std::uint32_t>(level - count));
    if (count == level) memory.store32(area + 4, 0);
    finish(ctx, 0);
}
} // namespace pspweb
