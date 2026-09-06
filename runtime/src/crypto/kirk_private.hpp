#pragma once

#include "aes128.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace psprecomp::crypto {

constexpr std::size_t kKirkCommand1HeaderSize = 0x90U;
constexpr std::uint32_t kKirkCommand1OperationSuccess = 0U;
constexpr std::uint32_t kKirkCommand1InvalidMode = 2U;
constexpr std::uint32_t kKirkCommand1HeaderSigInvalid = 3U;
constexpr std::uint32_t kKirkCommand1DataSigInvalid = 4U;
constexpr std::uint32_t kKirkCommand1DataSizeZero = 0x10U;

enum class KirkCommand1FailureKind : std::uint8_t {
  None,
  UnsupportedModelInput,
  KirkResult,
};

enum class KirkCommand1Status : std::uint8_t {
  Success,
  NullInput,
  SourceHeaderTooSmall,
  SourceBodyOutOfBounds,
  UnsupportedFlags,
  UnsupportedDataOffset,
  InvalidMode,
  DataSizeZero,
  HeaderCmacMismatch,
  BodyCmacMismatch,
};

struct KirkCommand1Result final {
  KirkCommand1Status status{KirkCommand1Status::NullInput};
  KirkCommand1FailureKind failure_kind{
      KirkCommand1FailureKind::UnsupportedModelInput};
  std::uint32_t kirk_result{};
  std::uint32_t mode{};
  std::uint32_t sign_mode{};
  std::uint32_t wipe_flag{};
  std::uint32_t body_size{};
  std::uint32_t data_offset{};
  std::vector<std::uint8_t> output{};
};

// Pure command 1 CMAC-form private decrypt helper. The source buffer is the
// guest-visible KIRK command-1 source snapshot beginning at the command-1
// private header. The accepted 6.61 SysMem path supplies mode 1, sign mode 0,
// wipe flag 0, a 16-byte-aligned data offset, and an explicitly supplied AES
// keyslot-2 key. This helper has no KIRK enable state, MMIO, DMA, profile
// identity, implicit keys, or partial output writes on rejection.
[[nodiscard]] KirkCommand1Result kirk_command1_decrypt_private_cmac(
    const std::uint8_t* source,
    std::size_t source_size,
    const AesBlock& keyslot2_key);

[[nodiscard]] KirkCommand1Result kirk_command1_decrypt_private_cmac(
    const std::vector<std::uint8_t>& source,
    const AesBlock& keyslot2_key);

}  // namespace psprecomp::crypto
