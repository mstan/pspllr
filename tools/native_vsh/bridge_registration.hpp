// SPDX-License-Identifier: MIT
// Narrow native model of the witnessed sceVshBridge registration branch.
#pragma once

#include "kernel.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace native_vsh_bridge_registration {

inline constexpr std::uint32_t kExportNid = 0xDB7C3D5Au;
inline constexpr std::uint32_t kInvalidSlot = 0x80000102u;
inline constexpr std::uint32_t kOccupiedSlot = 0x80000020u;

struct Call {
    std::uint32_t slot{};
    std::uint32_t callback_id{};
    std::uint32_t user_level{};
    std::uint32_t result{};
    std::array<std::uint32_t, 4> before{};
    std::array<std::uint32_t, 4> after{};
};

struct State {
    std::array<std::uint32_t, 4> slots{};
};

inline void install_vsh_bridge_registration_profile(psprecomp::Runtime &runtime,
                                                     pspweb::Kernel &kernel,
                                                     std::shared_ptr<State> observed,
                                                     std::shared_ptr<std::vector<Call>> calls = {}) {
    if (!observed) throw std::invalid_argument("bridge registration state is required");
    runtime.register_hle("sceVshBridge", kExportNid,
        [&kernel, observed = std::move(observed), calls = std::move(calls)]
        (psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            const unsigned level = kernel.current_user_level();
            // Only level 8 was witnessed by the paired original reference.
            // Do not silently extend this registration model to other caller profiles.
            if (level != 8u)
                throw std::runtime_error("sceVshBridge registration profile requires witnessed user level 8");

            const std::uint32_t slot = ctx.gpr[4];
            const std::uint32_t callback_id = ctx.gpr[5];
            if (callback_id == 0u)
                throw std::runtime_error("zero callback identity is outside the qualified registration fixture");

            Call call{};
            call.slot = slot;
            call.callback_id = callback_id;
            call.user_level = level;
            call.before = observed->slots;

            std::uint32_t result{};
            if (slot >= observed->slots.size()) {
                result = kInvalidSlot;
            } else if (observed->slots[slot] != 0u) {
                result = kOccupiedSlot;
            } else {
#if !defined(PSPRECOMP_BRIDGE_INJECT_OMITTED_STORE)
                observed->slots[slot] = callback_id;
#endif
                result = 0u;
            }

#if defined(PSPRECOMP_BRIDGE_INJECT_WRONG_RETURN)
            if (slot == 1u && callback_id == 0x122u && result == 0u)
                result = 1u;
#endif

            call.result = result;
            call.after = observed->slots;
            if (calls) {
                if (calls->size() >= 3u)
                    throw std::runtime_error("bridge fixture observation limit exceeded");
                calls->push_back(call);
            }
            ctx.gpr[2] = result;
            ctx.pc = ctx.gpr[31];
        });
}

} // namespace native_vsh_bridge_registration
