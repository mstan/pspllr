// SPDX-License-Identifier: GPL-3.0-only
// The session's disc image: always the plain ISO. The launcher has hashed it once and passes what the
// file looked like then, so an unchanged image is not read whole again at every start.
#pragma once
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace PspllrImage {

struct Record {
    std::string path, size, modified;  // decimal text: a JSON number cannot hold nanoseconds exactly
};
inline Record admitted;

// Size and time of change, in nanoseconds since 1970 as Python's st_mtime_ns.
inline bool Look(const std::string &path, std::string &size, std::string &modified) {
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(std::filesystem::u8path(path).c_str(), GetFileExInfoStandard, &info)) return false;
    const auto join = [](DWORD high, DWORD low) { return (uint64_t(high) << 32) | low; };
    size = std::to_string(join(info.nFileSizeHigh, info.nFileSizeLow));
    modified = std::to_string((int64_t(join(info.ftLastWriteTime.dwHighDateTime, info.ftLastWriteTime.dwLowDateTime)) - 116444736000000000LL) * 100);
#else
    struct stat info;
    if (stat(path.c_str(), &info)) return false;
#ifdef __APPLE__
    const auto &time = info.st_mtimespec;
#else
    const auto &time = info.st_mtim;
#endif
    size = std::to_string(uint64_t(info.st_size));
    modified = std::to_string(int64_t(time.tv_sec) * 1000000000LL + int64_t(time.tv_nsec));
#endif
    return true;
}

// Is this still the file that matched this title's SHA-256? Without a record the caller hashes it.
inline bool Unchanged(const std::string &path) {
    std::string size, modified;
    return !admitted.path.empty() && path == admitted.path && Look(path, size, modified) &&
        size == admitted.size && modified == admitted.modified;
}

inline bool Compressed(const std::filesystem::path &path) {
    char start[8]{};
    std::ifstream file(path, std::ios::binary);
    if (!file.read(start, sizeof start)) return false;
    for (const char *magic : {"CISO", "ZISO", "PK\3\4", "MComprHD"})
        if (!std::memcmp(start, magic, std::strlen(magic))) return true;
    return false;
}

}  // namespace PspllrImage
