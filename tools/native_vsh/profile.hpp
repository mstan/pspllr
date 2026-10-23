// SPDX-License-Identifier: MIT
// Build-selected PSP-1000 VSH contract. Uses the running Kernel's caller domain.
#pragma once
#include "kernel.hpp"
#include <stdexcept>

#if defined(PSPRECOMP_VSH_BRIDGE_REGISTRATION_PROFILE)
#include "bridge_registration.hpp"
#include <memory>
#include <utility>
#endif

#if defined(PSPRECOMP_VSH_BRIDGE_REGISTRATION_PROFILE)
inline void install_vsh_profile(
    psprecomp::Runtime &runtime, pspweb::Kernel &kernel,
    std::shared_ptr<native_vsh_bridge_registration::State> bridge_state = {},
    std::shared_ptr<std::vector<native_vsh_bridge_registration::Call>> bridge_calls = {}) {
#else
inline void install_vsh_profile(psprecomp::Runtime &runtime, pspweb::Kernel &kernel) {
#endif
    runtime.register_hle("ThreadManForKernel", 0xF6427665,
        [&kernel](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            ctx.gpr[2] = kernel.current_user_level();
            ctx.pc = ctx.gpr[31];
        });
    runtime.register_hle("sceVshBridge", 0x21C243FE,
        [&kernel](psprecomp::Runtime &, psprecomp::AllegrexContext &ctx) {
            if (kernel.current_user_level() < 4)
                throw std::runtime_error("unsupported VSH model query from an unprivileged caller");
            ctx.gpr[2] = 0; // PSP-1000 physical model; original privileged call returns zero.
            ctx.pc = ctx.gpr[31];
        });
#if defined(PSPRECOMP_VSH_BRIDGE_REGISTRATION_PROFILE)
    if (!bridge_state) bridge_state = std::make_shared<native_vsh_bridge_registration::State>();
    native_vsh_bridge_registration::install_vsh_bridge_registration_profile(
        runtime, kernel, std::move(bridge_state), std::move(bridge_calls));
#endif
}
