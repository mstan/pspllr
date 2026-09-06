#pragma once

#include "aes128.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace psprecomp::crypto {

constexpr std::size_t kKirkCommand7HeaderSize = 0x14U;
constexpr std::uint32_t kKirkCommand7OperationSuccess = 0U;
constexpr std::uint32_t kKirkCommand7InvalidMode = 2U;
constexpr std::uint32_t kKirkCommand7DataSizeZero = 0x10U;

// Result domain separates deterministic host-side model limits from status
// values the KIRK command itself is known to produce for accepted inputs.
enum class KirkCommand7FailureKind : std::uint8_t {
  None,
  UnsupportedModelInput,
  KirkResult,
};

enum class KirkCommand7Status : std::uint8_t {
  Success,
  NullInput,
  SourceHeaderTooSmall,
  SourceBodyOutOfBounds,
  OutputBufferTooSmall,
  UnsupportedHeader,
  UnsupportedSeed,
  UnsupportedBodySize,
  InvalidMode,
  DataSizeZero,
};

struct KirkCommand7Result final {
  KirkCommand7Status status{KirkCommand7Status::NullInput};
  KirkCommand7FailureKind failure_kind{
      KirkCommand7FailureKind::UnsupportedModelInput};
  std::uint32_t kirk_result{};
  std::uint32_t mode{};
  std::uint32_t seed{};
  std::uint32_t key_class{};
  std::uint32_t data_size{};
  std::vector<std::uint8_t> output{};
};

// Pure command 7 static decrypt helper. The source buffer is the guest-visible
// command-7 header followed by encrypted body bytes. The accepted pre-kernel
// SysMem path observed so far supplies little-endian header words
// [5, 0, 0, 0x43, size] and body sizes 0x40, 0x60, or 0x90. This helper takes
// the AES-128 key explicitly, uses a zero IV, has no KIRK enable state or DMA
// side effects, and performs no partial output writes on rejection.
[[nodiscard]] KirkCommand7Result kirk_command7_decrypt_static(
    const std::uint8_t* source,
    std::size_t source_size,
    const AesBlock& key);

[[nodiscard]] KirkCommand7Result kirk_command7_decrypt_static(
    const std::vector<std::uint8_t>& source,
    const AesBlock& key);

[[nodiscard]] KirkCommand7Result kirk_command7_decrypt_static_to_buffer(
    const std::uint8_t* source,
    std::size_t source_size,
    const AesBlock& key,
    std::uint8_t* output,
    std::size_t output_size);

}  // namespace psprecomp::crypto