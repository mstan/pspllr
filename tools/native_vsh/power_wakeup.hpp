// SPDX-License-Identifier: MIT
// Narrow native model of the reached C949966C -> Power BA566CD0 operation.
#pragma once

#include "kernel.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace native_vsh_power_wakeup {

inline constexpr std::uint32_t kExportNid = 0xC949966Cu;

struct Call {
    std::array<std::uint32_t, 4> args{};
    std::uint32_t user_level{};
    std::uint32_t result{};
    bool before_valid{};
    std::uint32_t before_value{};
    bool after_valid{};
    std::uint32_t after_value{};
};

// The original module's private word is not part of the native ABI.
// Represent its native value as invalid until the first qualified write; the
// exposed state after a write is the logical wakeup value.
struct State {
    bool value_valid{};
    std::uint32_t wakeup_value{};
};

inline void install_power_wakeup_profile(
    psprecomp::Runtime &runtime, pspweb::Kernel &kernel,
    std::shared_ptr<State> observed,
    std::shared_ptr<std::vector<Call>> calls = {}) {
    if (!observed) throw std::invalid_argument("Power wakeup state is required");
    runtime.register_hle("sceVshBridge", kExportNid,
        [&kernel, observed = std::move(observed), calls = std::move(calls)]
        (psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            const unsigned level = kernel.current_user_level();
            // Only the reached level-8 caller has a paired original capture.
            if (level != 8u)
                throw std::runtime_error("C949966C Power wakeup profile requires witnessed user level 8");
            if (calls && calls->size() >= 1u)
                throw std::runtime_error("Power wakeup fixture observation limit exceeded");

            Call call{};
            for (unsigned index = 0; index < call.args.size(); ++index)
                call.args[index] = ctx.gpr[4u + index];
            call.user_level = level;
            call.before_valid = observed->value_valid;
            if (call.before_valid) call.before_value = observed->wakeup_value;

            // HLE collapses the wrapper and the four-instruction Power export.
            // Its CPU-register effect is limited to v0 and the continuation;
            // the logical wakeup-state write above is a separate guest-visible
            // effect. Preserve K1, GP, SP, RA and all other register state.
#if !defined(PSPRECOMP_POWER_INJECT_OMITTED_GLOBAL_STORE)
            observed->wakeup_value = ctx.gpr[4];
            observed->value_valid = true;
#endif
            std::uint32_t result = 0u;
#if defined(PSPRECOMP_POWER_INJECT_WRONG_RETURN)
            if (result == 0u) result = 1u;
#endif
            call.result = result;
            call.after_valid = observed->value_valid;
            if (call.after_valid) call.after_value = observed->wakeup_value;
            if (calls) calls->push_back(call);
            ctx.gpr[2] = result;
            ctx.pc = ctx.gpr[31];
        });
}

} // namespace native_vsh_power_wakeup
