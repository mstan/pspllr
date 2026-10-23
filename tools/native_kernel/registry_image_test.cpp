// SPDX-License-Identifier: GPL-3.0-or-later
// Bounded malformed-image checks. Supply private IREG/DREG paths; no data ships.
#include "registry_image.hpp"
#include <fstream>
#include <iostream>
#include <iterator>

using Bytes = std::vector<std::uint8_t>;
static Bytes load(const char *path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("cannot read Registry test input");
    return Bytes(std::istreambuf_iterator<char>(stream), {});
}
static unsigned read16(const Bytes &bytes, std::size_t offset) {
    return bytes.at(offset) | unsigned(bytes.at(offset + 1)) << 8;
}
static void require(bool condition) {
    if (!condition) throw std::runtime_error("Registry image test failed");
}

int main(int argc, char **argv) try {
    if (argc != 3) throw std::runtime_error("expected private IREG and DREG inputs");
    const auto index = load(argv[1]), data = load(argv[2]);
    const pspweb::RegistryImage image(index, data);
    const auto directory = image.find_directory("/CONFIG/SYSTEM");
    require(directory.has_value());
    const auto key = image.find_key(*directory, "exh_mode", data);
    require(key.has_value() && key->type == 2);
    require(!image.find_key(*directory, "__psprecomp_missing_key__", data));
    const auto row = std::size_t(92) + std::size_t(*directory) * 58;
    Bytes blocks;
    std::vector<std::size_t> offsets;
    for (unsigned i = 0; i < read16(index, row + 12); ++i) {
        const auto offset = std::size_t(read16(index, row + 44 + i * 2)) * 512;
        offsets.push_back(offset);
        blocks.insert(blocks.end(), data.begin() + offset, data.begin() + offset + 512);
    }
    require(read16(blocks, 8) >= 3);
    unsigned rejected = 0;
    auto reject = [&](const Bytes &candidate) {
        bool failed = false;
        try { (void)image.find_key(*directory, "exh_mode", candidate); }
        catch (const std::runtime_error &) { failed = true; }
        require(failed);
        ++rejected;
    };
    auto repack = [&](Bytes candidate) {
        std::fill(candidate.begin() + 14, candidate.begin() + 18, 0);
        const auto digest = psprecomp::crypto::sha1(candidate);
        for (unsigned byte = 0; byte < 4; ++byte) {
            std::uint8_t folded = 0;
            for (unsigned i = 0; i < 5; ++i) folded ^= digest.bytes[byte * 5 + i];
            candidate[14 + byte] = folded;
        }
        Bytes result = data;
        for (std::size_t i = 0; i < offsets.size(); ++i)
            std::copy_n(candidate.begin() + i * 512, 512, result.begin() + offsets[i]);
        return result;
    };
    auto corrupt = data;
    corrupt[offsets.back() + 511] ^= 1;
    reject(corrupt); // checksum before lookup
    auto variant = blocks;
    variant[8] = variant[9] = 0;
    reject(repack(variant)); // invalid record count, with a valid checksum
    variant = blocks;
    variant[8] = variant[9] = 0xff;
    reject(repack(variant));
    variant = blocks;
    variant[32] = 0;
    reject(repack(variant)); // invalid record type
    variant = blocks;
    std::copy_n(variant.begin() + 33, 27, variant.begin() + 65);
    reject(repack(variant)); // duplicate key name
    reject(Bytes(data.begin(), data.begin() + offsets.front())); // truncated backing
    bool invalid_directory = false;
    try { (void)image.find_key(0xffff, "exh_mode", data); }
    catch (const std::runtime_error &) { invalid_directory = true; }
    require(invalid_directory);
    ++rejected;
    std::cout << "{\"status\":\"passed\",\"positive_lookups\":2,\"malformed_rejections\":"
              << rejected << "}\n";
    return 0;
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 2;
}
