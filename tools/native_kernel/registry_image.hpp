// SPDX-License-Identifier: GPL-3.0-or-later
// Read-only PSP Registry directory adapter. Format adapted from the GPL-3.0-or-
// later RegistryHeader/RegistryDirectoryHeader in Jpcsp sceReg.java at
// cd20cf312b358b4260f26f6754f9c62926c70ba6. No HLE defaults or Registry API
// semantics are imported. See the final integration's provenance notice.
#pragma once
#include "sha1.hpp"
#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace pspweb {
class RegistryImage {
    struct Directory { std::uint16_t parent; std::string name; };
    std::map<std::uint16_t, Directory> directories_;
    static std::uint32_t read(std::span<const std::uint8_t> bytes, std::size_t offset, unsigned width) {
        if (offset > bytes.size() || width > bytes.size() - offset)
            throw std::runtime_error("truncated Registry image field");
        std::uint32_t result = 0;
        for (unsigned i = 0; i < width; ++i) result |= std::uint32_t(bytes[offset + i]) << (8 * i);
        return result;
    }
public:
    RegistryImage(std::span<const std::uint8_t> index, std::span<const std::uint8_t> data) {
        constexpr std::size_t header_size = 92, entry_size = 58, block_size = 512;
        if (index.size() < header_size || read(index, 0, 4) != 0x46524900u ||
            read(index, 4, 4) != 0x10003u || read(index, 56, 4) != header_size)
            throw std::runtime_error("unsupported Registry index header");
        // This profile is PSP-1000/6.61, whose root parent sentinel is 0xFFFF.
        // Header SHA-1 is over the complete IREG with its 20-byte digest zeroed.
        psprecomp::crypto::Sha1 hash;
        const std::uint8_t zero_digest[20]{};
        hash.update(index.data(), 8);
        hash.update(zero_digest, sizeof(zero_digest));
        hash.update(index.data() + 28, index.size() - 28);
        const auto digest = hash.finish();
        if (!std::equal(digest.bytes.begin(), digest.bytes.end(), index.begin() + 8))
            throw std::runtime_error("Registry index checksum mismatch");
        const auto count = read(index, 36, 4);
        if (!count || count > 65535 || index.size() - header_size != std::size_t(count) * entry_size ||
            read(index, 52, 4) != std::size_t(count) * entry_size || data.size() % block_size)
            throw std::runtime_error("invalid Registry directory table bounds");
        for (std::uint32_t slot = 0; slot < count; ++slot) {
            const auto offset = header_size + slot * entry_size;
            const auto blocks = read(index, offset + 12, 2);
            if (!blocks) continue;
            if (blocks > 5) throw std::runtime_error("unsupported Registry directory block count");
            for (unsigned i = 0; i < blocks; ++i)
                if ((std::size_t(read(index, offset + 44 + 2 * i, 2)) + 1) * block_size > data.size())
                    throw std::runtime_error("Registry directory block outside backing data");
            std::string name;
            for (unsigned i = 0; i < 28 && index[offset + 14 + i]; ++i)
                name.push_back(static_cast<char>(index[offset + 14 + i]));
            if (name.empty() || name.find('/') != std::string::npos)
                throw std::runtime_error("invalid Registry directory name");
            directories_.emplace(static_cast<std::uint16_t>(slot),
                Directory{static_cast<std::uint16_t>(read(index, offset + 4, 2)), std::move(name)});
        }
        for (const auto &[slot, entry] : directories_) {
            auto parent = entry.parent;
            for (std::size_t depth = 0; parent != 0xFFFF; ++depth) {
                const auto found = directories_.find(parent);
                if (depth >= directories_.size() || found == directories_.end())
                    throw std::runtime_error("invalid or cyclic Registry directory parent");
                parent = found->second.parent;
            }
        }
    }
    [[nodiscard]] std::optional<std::uint16_t> find_directory(std::string_view path) const {
        if (path.empty() || path.size() > 255 || path.front() != '/') return std::nullopt;
        std::uint16_t parent = 0xFFFF;
        for (std::size_t start = 1; start < path.size();) {
            auto end = path.find('/', start);
            if (end == std::string_view::npos) end = path.size();
            if (end == start) return std::nullopt;
            std::optional<std::uint16_t> selected;
            for (const auto &[slot, entry] : directories_)
                if (entry.parent == parent && entry.name == path.substr(start, end - start)) {
                    if (selected) throw std::runtime_error("ambiguous Registry directory path");
                    selected = slot;
                }
            if (!selected) return std::nullopt;
            parent = *selected;
            start = end + 1;
            if (end != path.size() && start == path.size()) return std::nullopt;
        }
        return parent == 0xFFFF ? std::nullopt : std::optional<std::uint16_t>(parent);
    }
    [[nodiscard]] std::size_t directory_count() const noexcept { return directories_.size(); }
};
}
