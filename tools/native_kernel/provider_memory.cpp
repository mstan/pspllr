// SPDX-License-Identifier: MIT
// PSP-1000 primary user-partition query reached by the genuine PAF initializer.
#include "kernel.hpp"
#include <stdexcept>

namespace pspweb {
void Kernel::sceKernelTotalMemSize(Ctx &ctx) {
    finish(ctx, kUserPartitionEnd - kUserPartitionStart);
}

void Kernel::sceKernelSetCompiledSdkVersion660(Ctx &ctx) {
    // This versioned entry was exercised by owned 6.61 VSH with this SDK.
    // Other version families include firmware assertion paths, not success.
    if (ctx.gpr[4] != 0x06060110)
        throw std::runtime_error("unsupported SDK version for the reached 6.60 SysMem entry");
    compiled_sdk_version_ = ctx.gpr[4];
    compiled_sdk_known_ = true;
    finish(ctx, 0);
}

void Kernel::sceKernelGetCompiledSdkVersion(Ctx &ctx) {
    if (!compiled_sdk_known_)
        throw std::runtime_error("compiled SDK version has not been established by the guest");
    finish(ctx, compiled_sdk_version_);
}

void Kernel::sceKernelSetCompilerVersion(Ctx &ctx) {
    if (ctx.gpr[4] != 0x00030306)
        throw std::runtime_error("unsupported compiler version for the reached VSH profile");
    compiler_version_ = ctx.gpr[4];
    compiler_version_known_ = true;
    finish(ctx, 0);
}
} // namespace pspweb
