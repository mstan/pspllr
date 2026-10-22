// SPDX-License-Identifier: MIT
// Build-selected PSP-1000 VSH contract. Uses the running Kernel's caller domain.
#pragma once
#include "kernel.hpp"
#include <stdexcept>

inline void install_vsh_profile(psprecomp::Runtime &runtime, pspweb::Kernel &kernel) {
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
}
