#pragma once

#include "sha1.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace psprecomp::crypto {

constexpr std::uint32_t kKirkOperationSuccess = 0U;
constexpr std::uint32_t kKirkDataSizeZero = 0x10U;

// Result domain separates deterministic host-side model limits from status
// values the KIRK command itself is known to produce for accepted inputs.
enum class KirkCommand11FailureKind : std::uint8_t {
  None,
  UnsupportedModelInput,
  KirkResult,
};

enum class KirkCommand11Status : std::uint8_t {
  Success,
  NullInput,
  SourceHeaderTooSmall,
  SourceBodyOutOfBounds,
  OutputBufferTooSmall,
  DataSizeZero,
};

struct KirkCommand11Result final {
  KirkCommand11Status status{KirkCommand11Status::NullInput};
  KirkCommand11FailureKind failure_kind{
      KirkCommand11FailureKind::UnsupportedModelInput};
  std::uint32_t kirk_result{};
  std::uint32_t data_size{};
  Sha1Digest digest{};
};

// Pure command 11 helper. The first four source bytes are the guest-visible
// little-endian size header. On success, command 11 hashes source[4:size+4]
// and writes exactly 20 bytes to the destination. This helper has no KIRK
// enable state, no DMA side effects, and no partial writes on rejection.
[[nodiscard]] KirkCommand11Result kirk_command11_sha1(
    const std::uint8_t* source,
    std::size_t source_size);

[[nodiscard]] KirkCommand11Result kirk_command11_sha1(
    const std::vector<std::uint8_t>& source);

[[nodiscard]] KirkCommand11Result kirk_command11_sha1_to_buffer(
    const std::uint8_t* source,
    std::size_t source_size,
    std::uint8_t* output,
    std::size_t output_size);

}  // namespace psprecomp::crypto
