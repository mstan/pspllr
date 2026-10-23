// SPDX-License-Identifier: GPL-3.0-or-later
// Selected read-only integer-key operations over the owned Registry image.
// This file is appended to the Kernel-owned Registry translation unit.

namespace {
std::string read_registry_key_name(psprecomp::GuestMemory &memory, std::uint32_t address) {
    std::string name;
    bool terminated = false;
    for (unsigned index = 0; index < 256; ++index) {
        const auto byte_address = std::uint64_t(address) + index;
        if (byte_address < 0x08000000u || byte_address >= 0x0A000000u ||
            !memory.contains(static_cast<std::uint32_t>(byte_address), 1))
            throw std::runtime_error("Registry key name outside compared mapped PSP RAM");
        const auto byte = memory.load8(static_cast<std::uint32_t>(byte_address));
        if (!byte) { terminated = true; break; }
        name.push_back(static_cast<char>(byte));
    }
    if (!terminated) throw std::runtime_error("Registry key name exceeds bounded string length");
    return name;
}

}

void Kernel::sceRegGetKeyInfoByName(Ctx &ctx) {
    if (current_uid_ <= 0 || current_thread_attributes() != 0x00104000u)
        throw std::runtime_error("Registry key query requires the compared scheduled worker");
    if (!registry_state_ || !registry_state_->references)
        throw std::runtime_error("unqualified Registry key root lifetime");
    const auto category_handle = ctx.gpr[4];
    const auto category = registry_state_->categories.find(category_handle);
    if (category == registry_state_->categories.end())
        throw std::runtime_error("unqualified Registry key category handle");

    auto &memory = rt_.memory();
    const auto name = read_registry_key_name(memory, ctx.gpr[5]);
    const auto type_output = ctx.gpr[6], size_output = ctx.gpr[7];
    require_user_span(memory, type_output, 4, true);
    require_user_span(memory, size_output, 4, true);
    if (type_output == size_output)
        throw std::runtime_error("Registry key metadata outputs overlap");
    const auto key = registry_state_->image->find_key(category->second.directory, name, registry_state_->directory);
    if (!key) {
        // The compared missing-name call clears these metadata outputs.
        memory.store32(type_output, 0);
        memory.store32(size_output, 0);
        finish(ctx, 0x8008271Du);
        return;
    }
    if (key->type != 2) throw std::runtime_error("Registry key type is outside read-only integer scope");
    memory.store32(type_output, 2);
    memory.store32(size_output, 4);
    finish(ctx, 0);
}

void Kernel::sceRegGetKeyValueByName(Ctx &ctx) {
    if (current_uid_ <= 0 || current_thread_attributes() != 0x00104000u)
        throw std::runtime_error("Registry key query requires the compared scheduled worker");
    if (!registry_state_ || !registry_state_->references)
        throw std::runtime_error("unqualified Registry key root lifetime");
    const auto category_handle = ctx.gpr[4];
    const auto category = registry_state_->categories.find(category_handle);
    if (category == registry_state_->categories.end())
        throw std::runtime_error("unqualified Registry key category handle");

    auto &memory = rt_.memory();
    const auto name = read_registry_key_name(memory, ctx.gpr[5]);
    const auto output = ctx.gpr[6], capacity = ctx.gpr[7];
    if (capacity != 2 && capacity != 4)
        throw std::runtime_error("Registry key value capacity is outside compared inputs");
    require_user_span(memory, output, capacity, true);
    const auto key = registry_state_->image->find_key(category->second.directory, name, registry_state_->directory);
    if (!key) {
        if (capacity != 4)
            throw std::runtime_error("missing Registry key with short output capacity is outside compared inputs");
        finish(ctx, 0x8008271Du);
        return;
    }
    if (key->type != 2) throw std::runtime_error("Registry key type is outside read-only integer scope");
    if (capacity < 4) {
        // The compared short-buffer call leaves the caller bytes unchanged.
        finish(ctx, 0x80082723u);
        return;
    }
    memory.store32(output, key->integer_value);
    finish(ctx, 0);
}
