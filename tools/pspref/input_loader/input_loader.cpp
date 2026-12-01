// SPDX-License-Identifier: GPL-3.0-only
// Offline input decoding: upstream PSP decryption/decompression and our PRX
// relocator. No guest execution or captured/recompiled source is used.
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iomanip>
#include <stdexcept>
#include <sstream>
#include <vector>
#include <zlib.h>
#include "Common/Log.h"
#include "Core/ELF/PrxDecrypter.h"
#include "Core/Util/KL4E.h"
#include "ext/libkirk/kirk_engine.h"
#include "prx_loader.hpp"

static bool logEnabled = true;
bool *g_bLogEnabledSetting = &logEnabled;
LogChannel g_log[(size_t)Log::NUMBER_OF_LOGS];
void GenericLog(Log type, LogLevel level, const char *, int, const char *fmt, ...) {
    std::fprintf(stderr, "input-loader[%d:%d]: ", (int)type, (int)level);
    va_list args; va_start(args, fmt); std::vfprintf(stderr, fmt, args); va_end(args);
    std::fputc('\n', stderr);
}

static void save(const std::filesystem::path &input, const std::filesystem::path &path,
                 const std::vector<u8> &bytes) {
    if (std::filesystem::weakly_canonical(input) == std::filesystem::weakly_canonical(path) ||
        (std::filesystem::exists(path) && std::filesystem::equivalent(input, path)))
        throw std::runtime_error("Output would replace original input");
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.write((const char *)bytes.data(), bytes.size()))
        throw std::runtime_error("Could not write derived module");
}

int main(int argc, char **argv) {
    try {
        if (argc != 4) throw std::runtime_error("Usage: pspllr-input-loader input output-directory load-address");
        const auto input = std::filesystem::u8path(argv[1]);
        const auto output = std::filesystem::u8path(argv[2]);
        const auto length = std::filesystem::file_size(input);
        if (length < 52 || length > 64 * 1024 * 1024)
            throw std::runtime_error("Invalid input module size");
        std::ifstream stream(input, std::ios::binary);
        std::vector<u8> data((std::istreambuf_iterator<char>(stream)), {});
        if (data.size() != length) throw std::runtime_error("Could not read complete input module");
        if (!std::memcmp(data.data(), "~SCE", 4)) {
            u32_le skip; std::memcpy(&skip, data.data() + 4, sizeof(skip));
            if ((u32)skip < 8 || (u32)skip > data.size() - 52)
                throw std::runtime_error("Invalid SCE container header");
            data.erase(data.begin(), data.begin() + (u32)skip);
        }
        if (data.size() >= sizeof(PSP_Header) && !std::memcmp(data.data(), "~PSP", 4)) {
            const auto header = *(const PSP_Header *)data.data();
            const u32 packed = header.psp_size, unpacked = header.elf_size;
            if (packed > data.size() || packed < sizeof(PSP_Header) ||
                !unpacked || unpacked > 64 * 1024 * 1024)
                throw std::runtime_error("Invalid encrypted module bounds");
            std::vector<u8> decrypted(data.size());
            const int size = pspDecryptPRX(data.data(), decrypted.data(), packed);
            if (size <= 0 || (size_t)size > decrypted.size())
                throw std::runtime_error("PSP module decryption failed");
            decrypted.resize(size);
            if ((u16)header.comp_attribute & 1) {
                std::vector<u8> expanded(unpacked);
                bool kl3 = false; int result;
                if (IsKL4EMagic(decrypted.data(), decrypted.size(), &kl3)) {
                    result = DecompressKL4E(expanded.data(), (int)expanded.size(),
                        decrypted.data() + 4, decrypted.size() - 4, nullptr, kl3);
                } else {
                    z_stream z{}; z.next_in = decrypted.data(); z.avail_in = (uInt)decrypted.size();
                    z.next_out = expanded.data(); z.avail_out = (uInt)expanded.size();
                    if (inflateInit2(&z, 15 + 16) != Z_OK)
                        throw std::runtime_error("Could not initialize gzip decompression");
                    const int status = inflate(&z, Z_FINISH); result = (int)z.total_out;
                    inflateEnd(&z);
                    if (status != Z_STREAM_END) throw std::runtime_error("Invalid compressed PSP module");
                }
                if (result <= 0 || (size_t)result > expanded.size())
                    throw std::runtime_error("PSP module decompression failed");
                expanded.resize(result); data = std::move(expanded);
            } else data = std::move(decrypted);
        }
        const auto base64 = std::stoull(argv[3], nullptr, 0);
        if (base64 > 0xffffffffu || (base64 & 3)) throw std::runtime_error("Invalid load address");
        using namespace psprecomp::baremetal;
        auto image = PrxImage::parse(data, RelocationDialect::loadcore);
        auto loaded = image.load((u32)base64);
        std::string name = loaded.module_info ? loaded.module_info->name : "";
        // Section-backed game ELFs expose imports through .lib.stub, while
        // the offline loader's optional module_info is for sectionless PRXs.
        // The module name is plain data in this original section in either case.
        for (const auto &section : image.sections()) {
            if (name.empty() && section.name == ".rodata.sceModuleInfo" &&
                    section.file_offset + 32u <= data.size()) {
                const char *start = (const char *)data.data() + section.file_offset + 4;
                name.assign(start, std::find(start, start + 28, '\0'));
            }
        }
        u32 first = 0xffffffffu; u64 end = 0;
        for (const auto &segment : loaded.segments) {
            first = std::min(first, segment.runtime_address);
            end = std::max(end, (u64)segment.runtime_address + segment.bytes.size());
        }
        if (end <= first || end - first > 64 * 1024 * 1024)
            throw std::runtime_error("Invalid relocated module bounds");
        std::vector<u8> mapped((size_t)(end - first));
        for (const auto &segment : loaded.segments)
            std::copy(segment.bytes.begin(), segment.bytes.end(), mapped.begin() + segment.runtime_address - first);
        std::filesystem::create_directories(output);
        save(input, output / "module.elf", data);
        save(input, output / "module.bin", mapped);
        std::ostringstream metadata;
        metadata << "{\"name\":" << std::quoted(name)
                 << ",\"address\":" << first << ",\"size\":" << mapped.size()
                 << ",\"entry\":" << loaded.entry << ",\"segments\":[";
        bool comma = false;
        for (const auto &segment : loaded.segments) {
            if (comma) metadata << ','; comma = true;
            metadata << "{\"address\":" << segment.runtime_address << ",\"bytes\":" << segment.bytes.size()
                     << ",\"file_bytes\":" << segment.file_size << ",\"flags\":" << segment.flags << '}';
        }
        metadata << "],\"imports\":["; comma = false;
        for (const auto &library : loaded.imports) {
            if (comma) metadata << ','; comma = true;
            metadata << "{\"name\":" << std::quoted(library.name)
                     << ",\"stub\":" << library.function_stubs << ",\"nids\":[";
            for (size_t i = 0; i < library.function_nids.size(); ++i) {
                if (i) metadata << ','; metadata << library.function_nids[i];
            }
            metadata << "],\"variables\":[";
            for (size_t i = 0; i < library.variable_nids.size(); ++i) {
                if (i) metadata << ',';
                metadata << '[' << library.variable_nids[i] << ',' << library.variable_relocation_addresses[i] << ']';
            }
            metadata << "]}";
        }
        metadata << "],\"exports\":["; comma = false;
        for (const auto &library : loaded.exports) {
            if (!library.name) continue;
            if (comma) metadata << ','; comma = true;
            metadata << "{\"name\":" << std::quoted(*library.name) << ",\"functions\":[";
            for (size_t i = 0; i < library.function_nids.size(); ++i) {
                if (i) metadata << ',';
                metadata << '[' << library.function_nids[i] << ',' << library.function_addresses[i] << ']';
            }
            metadata << "],\"variables\":[";
            for (size_t i = 0; i < library.variable_nids.size(); ++i) {
                if (i) metadata << ',';
                metadata << '[' << library.variable_nids[i] << ',' << library.variable_addresses[i] << ']';
            }
            metadata << "]}";
        }
        metadata << "]}\n";
        const auto text = metadata.str();
        save(input, output / "module.json", std::vector<u8>(text.begin(), text.end()));
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "Input generation failed: %s\n", error.what()); return 1;
    }
}
