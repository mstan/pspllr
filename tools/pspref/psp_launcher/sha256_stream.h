// PSP file admission adapter; the portable hash primitive is shared.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <recomp_mod/sha256.h>
#include <recomp_image/compressed_iso.hpp>
#include <algorithm>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

static void psp_admitted_path(const std::filesystem::path &path) {
    for(auto part=std::filesystem::absolute(path);!part.empty();){
        if(std::filesystem::is_symlink(std::filesystem::symlink_status(part)))
            throw std::runtime_error("Linked PSP input path");
#ifdef _WIN32
        const auto attributes=GetFileAttributesW(part.c_str());
        if(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_REPARSE_POINT))
            throw std::runtime_error("Reparse PSP input path");
#endif
        auto parent=part.parent_path();if(parent==part)break;part=parent;
    }
    if(!std::filesystem::is_regular_file(path))throw std::runtime_error("PSP input is not a regular file");
}

static std::string psp_hex(const std::uint8_t (&digest)[32]) {
    const char *digits = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (const auto byte : digest) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

// Raw file identity (VSH modules).
static std::string psp_file_sha256(const std::filesystem::path &path) {
    psp_admitted_path(path);
    const auto length = std::filesystem::file_size(path);
    const auto stamp = std::filesystem::last_write_time(path);
    if (length > 2147483648ull)
        throw std::runtime_error("PSP input exceeds the admitted file bound");
    std::ifstream file(path, std::ios::binary);
    if (!file)
        throw std::runtime_error("Cannot read selected PSP input");
    rmod_sha256_state state;
    rmod_sha256_init(&state);
    std::array<std::uint8_t, 65536> block;
    std::uint64_t count = 0;
    while (file.read(reinterpret_cast<char *>(block.data()), block.size()) || file.gcount()) {
        const auto bytes = static_cast<std::size_t>(file.gcount());
        rmod_sha256_update(&state, block.data(), bytes);
        count += bytes;
    }
    if (file.bad() || count != length ||
        std::filesystem::file_size(path) != length ||
        std::filesystem::last_write_time(path) != stamp)
        throw std::runtime_error("PSP input changed while reading");
    std::uint8_t digest[32];
    rmod_sha256_final(&state, digest);
    return psp_hex(digest);
}

// UMD identity: the logical ISO bytes read through the shared image core, so a
// plain ISO and its CISO/ZISO container are the same admitted disc.
static std::string psp_image_sha256(const std::filesystem::path &path, std::uint64_t &logical) {
    psp_admitted_path(path);
    const auto length = std::filesystem::file_size(path);
    const auto stamp = std::filesystem::last_write_time(path);
    recomp_image::IsoImage image(path);
    logical = image.size();
    if (logical > 2147483648ull)
        throw std::runtime_error("PSP image exceeds the admitted disc bound");
    rmod_sha256_state state;
    rmod_sha256_init(&state);
    std::vector<std::uint8_t> block(1u << 20);
    for (std::uint64_t at = 0; at < logical;) {
        const auto bytes = static_cast<std::size_t>(std::min<std::uint64_t>(block.size(), logical - at));
        image.read_into(at, block.data(), bytes);
        rmod_sha256_update(&state, block.data(), bytes);
        at += bytes;
    }
    if (std::filesystem::file_size(path) != length || std::filesystem::last_write_time(path) != stamp)
        throw std::runtime_error("PSP input changed while reading");
    std::uint8_t digest[32];
    rmod_sha256_final(&state, digest);
    return psp_hex(digest);
}
