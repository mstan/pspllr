// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2025-2026 the psp-recomp authors
// Derived from sal063/PSP-recompilation-project (GPL-2.0-or-later).
// Modified by Nakagawa Recomp contributors, 2026-08-11.
// Derived from PPSSPP (https://github.com/hrydgard/ppsspp), GPL-2.0-or-later.
// PSPRecomp adaptation: Kernel-owned state and memory, bounded RegParam and
// backing-image admission, measured handle semantics. See REGISTRY_NOTICE.md.
#include "kernel.hpp"
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>

namespace pspweb {
struct Kernel::RegistryState {
    std::uint32_t references{};
    std::vector<std::uint8_t> directory, values;
};

namespace {
void require_user_span(psprecomp::GuestMemory &memory, std::uint32_t address, std::uint32_t size) {
    if ((address & 3) != 0 || address < 0x08800000 ||
        std::uint64_t(address) + size > 0x0A000000 || !memory.contains(address, size))
        throw std::runtime_error("unsupported Registry argument span");
}

std::vector<std::uint8_t> read_image(const std::filesystem::path &path) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size == 0 || size > 16u * 1024u * 1024u)
        throw std::runtime_error("Registry backing image missing or outside bounded input size");
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open private Registry backing image");
    std::vector<std::uint8_t> result{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (input.bad() || result.size() != size) throw std::runtime_error("Registry backing image read incomplete");
    return result;
}
}

void Kernel::sceRegOpenRegistry(Ctx &ctx) {
    if (current_uid_ <= 0 || current_user_level() != 4)
        throw std::runtime_error("Registry family requires the compared scheduled VSH caller");
    auto &memory = rt_.memory();
    const auto param = ctx.gpr[4], mode = ctx.gpr[5], output = ctx.gpr[6];
    require_user_span(memory, param, 0x110);
    require_user_span(memory, output, 4);
    if (memory.load32(param) != 1 || memory.load32(param + 0x108) != 1 ||
        memory.load32(param + 0x10C) != 1)
        throw std::runtime_error("unsupported Registry RegParam type/options");
    for (unsigned index = 4; index < 0x108; ++index)
        if (memory.load8(param + index) != 0)
            throw std::runtime_error("unsupported Registry name/length");
    if (mode == 0x7FFFFFFF) {
        finish(ctx, 0x80084E27);
        return;
    }
    if (mode != 2) throw std::runtime_error("unqualified Registry open mode");
    if (!registry_state_) {
        if (flash1_root_.empty()) throw std::runtime_error("Registry requires an explicit private flash1 mount");
        auto state = std::make_shared<RegistryState>();
        state->directory = read_image(flash1_root_ / "registry/system.dreg");
        state->values = read_image(flash1_root_ / "registry/system.ireg");
        registry_state_ = std::move(state);
    }
    // The compared empty-root sequence returns 0 for every open and behaves
    // like shared references. This does not assert firmware's private layout.
    if (registry_state_->references == std::numeric_limits<std::uint32_t>::max())
        throw std::runtime_error("Registry reference-count limit is outside compared inputs");
    ++registry_state_->references;
    memory.store32(output, 0);
    finish(ctx, 0);
}

void Kernel::sceRegCloseRegistry(Ctx &ctx) {
    if (current_uid_ <= 0 || current_user_level() != 4)
        throw std::runtime_error("Registry family requires the compared scheduled VSH caller");
    const auto handle = ctx.gpr[4];
    if (handle != 0 && handle != 0x7FFFFFFF)
        throw std::runtime_error("unqualified Registry close handle");
    if (handle != 0 || !registry_state_ || registry_state_->references == 0) {
        finish(ctx, 0x80082715);
        return;
    }
    --registry_state_->references;
    finish(ctx, 0);
}
} // namespace pspweb
