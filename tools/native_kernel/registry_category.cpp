// SPDX-License-Identifier: GPL-3.0-or-later
// PSPRecomp's selected Registry category adapter. Appended to the private
// registry.cpp translation unit so the state remains owned by that Kernel.
// No category setting defaults or guest-pointer seeds are supplied here.

void Kernel::sceRegOpenCategory(Ctx &ctx) {
    if (current_uid_ <= 0 || current_thread_attributes() != 0x00104000u)
        throw std::runtime_error("Registry category requires the compared scheduled worker");
    auto &memory = rt_.memory();
    const auto root = ctx.gpr[4], address = ctx.gpr[5], mode = ctx.gpr[6], output = ctx.gpr[7];
    require_user_span(memory, output, 4, true);
    std::string path;
    bool terminated = false;
    for (unsigned index = 0; index < 256; ++index) {
        const auto byte_address = std::uint64_t(address) + index;
        if (byte_address < 0x08000000u || byte_address >= 0x0A000000u ||
            !memory.contains(static_cast<std::uint32_t>(byte_address), 1))
            throw std::runtime_error("Registry category string outside compared mapped PSP RAM");
        const auto byte = memory.load8(static_cast<std::uint32_t>(byte_address));
        if (!byte) { terminated = true; break; }
        path.push_back(static_cast<char>(byte));
    }
    if (!terminated) throw std::runtime_error("Registry category path exceeds bounded string length");
    if (root != 0 || !registry_state_ || !registry_state_->references)
        throw std::runtime_error("unqualified Registry category root lifetime");
    if (path != "/CONFIG/SYSTEM" && path != "/CONFIG/PSPRECOMP_MISSING")
        throw std::runtime_error("unqualified Registry category path or mode");
    if (mode == 0x7FFFFFFFu && path == "/CONFIG/SYSTEM") {
        finish(ctx, 0x80082719u);
        return;
    }
    if (mode != 2) throw std::runtime_error("unqualified Registry category mode");
    const auto directory = registry_state_->image->find_directory(path);
    if (!directory) {
        if (path != "/CONFIG/PSPRECOMP_MISSING")
            throw std::runtime_error("compared Registry category absent from owned backing image");
        finish(ctx, 0x80082718u);
        return;
    }
    if (path != "/CONFIG/SYSTEM")
        throw std::runtime_error("compared missing category unexpectedly exists in backing image");
    for (auto &[handle, category] : registry_state_->categories) {
        if (category.path != path) continue;
        if (category.references == std::numeric_limits<std::uint32_t>::max())
            throw std::runtime_error("Registry category reference limit outside compared inputs");
        ++category.references;
        memory.store32(output, handle);
        finish(ctx, 0);
        return;
    }
    const auto handle = new_uid();
    if (handle <= 0) throw std::runtime_error("Registry category UID exhausted");
    registry_state_->retired_category.reset();
    registry_state_->categories.emplace(static_cast<std::uint32_t>(handle),
        RegistryState::Category{path, *directory, 1});
    memory.store32(output, static_cast<std::uint32_t>(handle));
    finish(ctx, 0);
}

void Kernel::sceRegCloseCategory(Ctx &ctx) {
    if (current_uid_ <= 0 || current_thread_attributes() != 0x00104000u)
        throw std::runtime_error("Registry category requires the compared scheduled worker");
    if (!registry_state_)
        throw std::runtime_error("unqualified Registry category close handle");
    const auto handle = ctx.gpr[4];
    const auto found = registry_state_->categories.find(handle);
    if (found == registry_state_->categories.end()) {
        if (handle != 0x7FFFFFFFu && registry_state_->retired_category != handle)
            throw std::runtime_error("unqualified Registry category close handle");
        finish(ctx, 0x8008272Eu);
        return;
    }
    if (--found->second.references == 0) {
        registry_state_->retired_category = handle;
        registry_state_->categories.erase(found);
    }
    finish(ctx, 0);
}
