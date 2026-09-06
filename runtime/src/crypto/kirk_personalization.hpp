#pragma once

#include "aes128.hpp"

#include <cstdint>
#include <vector>

namespace psprecomp::crypto {

enum class KirkCommand8Status : std::uint8_t {
  Success,
  UnsupportedInputSize,
  UnsupportedHeader,
};

struct KirkCommand8Result final {
  KirkCommand8Status status{KirkCommand8Status::UnsupportedHeader};
  std::vector<std::uint8_t> output{};
};

// Clean-room model of the reached KIRK command 8 pure crypto transform only.
// uOFW kirk-rom.c command 8 sees guest little-endian word 5 as internal
// 0x05000000, masks guest little-endian 0x100 to internal 0x00010000, reads
// body size at offset 0x10 with byteswap, derives the seed-1 key from internal
// mesh state, then decrypts input+0x14 to output offset 0 using zero-IV
// AES-CBC. This helper has no implicit mesh, no console key storage, no
// MMIO/DMA, and no partial writes.
[[nodiscard]] AesBlock derive_kirk_command8_seed1_key(
    const AesBlock& mesh1, const AesBlock& mesh2) noexcept;

[[nodiscard]] KirkCommand8Result decrypt_kirk_command8_personalized(
    const std::vector<std::uint8_t>& input,
    const AesBlock& mesh1,
    const AesBlock& mesh2);

}  // namespace psprecomp::crypto
