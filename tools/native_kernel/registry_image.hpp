// SPDX-License-Identifier: GPL-3.0-or-later
// Read-only PSP Registry directory/key adapter. Format adapted from the GPL-3.0-or-
// later RegistryHeader/RegistryDirectoryHeader/RegistryKeyEntry in Jpcsp sceReg.java at
// cd20cf312b358b4260f26f6754f9c62926c70ba6. No HLE defaults or Registry API
// semantics are imported. See the final integration's provenance notice.
#pragma once
#include "sha1.hpp"
#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace pspweb {
class RegistryImage {
#ifdef PSP_REGISTRY_KEY_FAMILY
public:
    struct Key { std::uint8_t type; std::uint32_t integer_value; };
#endif
private:
    struct Directory {
        std::uint16_t parent;
        std::string name;
#ifdef PSP_REGISTRY_KEY_FAMILY
        std::uint16_t child_count;
        std::vector<std::uint16_t> blocks;
#endif
    };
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
            const auto block_count = read(index, offset + 12, 2);
            if (!block_count) continue;
            if (block_count > 5) throw std::runtime_error("unsupported Registry directory block count");
#ifdef PSP_REGISTRY_KEY_FAMILY
            std::vector<std::uint16_t> blocks;
            blocks.reserve(block_count);
#endif
            for (unsigned i = 0; i < block_count; ++i) {
                const auto block = read(index, offset + 44 + 2 * i, 2);
                if ((std::size_t(block) + 1) * block_size > data.size())
                    throw std::runtime_error("Registry directory block outside backing data");
#ifdef PSP_REGISTRY_KEY_FAMILY
                blocks.push_back(static_cast<std::uint16_t>(block));
#endif
            }
            std::string name;
            for (unsigned i = 0; i < 28 && index[offset + 14 + i]; ++i)
                name.push_back(static_cast<char>(index[offset + 14 + i]));
            if (name.empty() || name.find('/') != std::string::npos)
                throw std::runtime_error("invalid Registry directory name");
#ifdef PSP_REGISTRY_KEY_FAMILY
            directories_.emplace(static_cast<std::uint16_t>(slot),
                Directory{static_cast<std::uint16_t>(read(index, offset + 4, 2)), std::move(name),
                          static_cast<std::uint16_t>(read(index, offset + 10, 2)), std::move(blocks)});
#else
            directories_.emplace(static_cast<std::uint16_t>(slot),
                Directory{static_cast<std::uint16_t>(read(index, offset + 4, 2)), std::move(name)});
#endif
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

#ifdef PSP_REGISTRY_KEY_FAMILY
    // Read a key record only from the addressed directory's owned data blocks.
    // The caller supplies the backing DREG bytes whose lifetime it controls.
    [[nodiscard]] std::optional<Key> find_key(std::uint16_t directory_id, std::string_view name,
                                              std::span<const std::uint8_t> data) const {
        if (name.empty() || name.size() > 27)
            throw std::runtime_error("Registry key name length outside compared inputs");
        const auto found = directories_.find(directory_id);
        if (found == directories_.end()) throw std::runtime_error("Registry category index outside parsed table");
        constexpr std::size_t block_size = 512, key_entry_size = 32;
        if (found->second.blocks.empty() || found->second.blocks.size() > 5)
            throw std::runtime_error("unsupported Registry key block table");
        std::vector<std::uint8_t> blocks;
        blocks.reserve(found->second.blocks.size() * block_size);
        for (const auto block : found->second.blocks) {
            const auto offset = std::size_t(block) * block_size;
            if (offset > data.size() || block_size > data.size() - offset)
                throw std::runtime_error("Registry key block outside backing data");
            blocks.insert(blocks.end(), data.begin() + offset, data.begin() + offset + block_size);
        }
        if (blocks.size() < key_entry_size || blocks.size() % key_entry_size != 0)
            throw std::runtime_error("invalid Registry key block size");
        const auto header_key_entries = read(blocks, 8, 2);
        const auto block_entry_capacity = blocks.size() / key_entry_size;
        if (!header_key_entries || header_key_entries > block_entry_capacity ||
            found->second.child_count >= block_entry_capacity)
            throw std::runtime_error("invalid Registry key entry count");
        // The pinned format reader uses max(numberChildren, numberKeyEntries - 1)
        // for data rows because the independently stored counters can differ.
        const auto occupied_rows = std::max<std::uint32_t>(found->second.child_count,
                                                           header_key_entries - 1);
        if (occupied_rows + 1 > block_entry_capacity)
            throw std::runtime_error("Registry occupied key rows exceed backing blocks");

        // RegistryHeaderKeyEntry stores a folded SHA-1 over concatenated blocks,
        // with its four-byte checksum field at byte 14 zeroed.
        const auto recorded_checksum = read(blocks, 14, 4);
        std::fill(blocks.begin() + 14, blocks.begin() + 18, std::uint8_t{});
        const auto digest = psprecomp::crypto::sha1(blocks);
        std::uint32_t computed_checksum = 0;
        unsigned digest_index = 0;
        for (unsigned shift = 0; shift < 32; shift += 8)
            for (unsigned i = 0; i < 5; ++i, ++digest_index)
                computed_checksum ^= std::uint32_t(digest.bytes[digest_index]) << shift;
        if (computed_checksum != recorded_checksum)
            throw std::runtime_error("Registry key block checksum mismatch");

        std::optional<Key> result;
        std::set<std::string> key_names;
        for (std::uint32_t entry = 1; entry <= occupied_rows; ++entry) {
            const auto offset = std::size_t(entry) * key_entry_size;
            const auto type = static_cast<std::uint8_t>(read(blocks, offset, 1));
            if (type < 1 || type > 4) throw std::runtime_error("unsupported Registry key entry type");
            std::string key_name;
            for (unsigned byte = 0; byte < 27 && blocks[offset + 1 + byte]; ++byte)
                key_name.push_back(static_cast<char>(blocks[offset + 1 + byte]));
            if (key_name.empty()) throw std::runtime_error("empty Registry key name");
            if (!key_names.emplace(key_name).second)
                throw std::runtime_error("duplicate Registry key name");
            if (key_name != name) continue;
            result = Key{type, type == 2 ? read(blocks, offset + 28, 4) : 0u};
        }
        return result;
    }
#endif
};
}
