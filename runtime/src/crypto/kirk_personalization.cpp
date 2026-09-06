#include "kirk_personalization.hpp"

#include <algorithm>
#include <cstddef>

namespace psprecomp::crypto {
namespace {
constexpr std::size_t kCommand8HeaderSize = 0x14U;
constexpr std::size_t kCommand8BodySize = 0xd0U;
constexpr std::size_t kCommand8TotalSize = kCommand8HeaderSize + kCommand8BodySize;
constexpr std::uint32_t kModeCommand5Decrypt = 5U;
constexpr std::uint32_t kPerConsoleKeyClass = 0x100U;

// Header words 4/8 equal zero and body size 0xd0 are reached-input scope
// restrictions for this model helper. The ROM path reserves broader command 8
// forms; rejection here is not a hardware KIRK result code.

std::uint32_t read_le32(const std::vector<std::uint8_t>& input,
                        std::size_t offset) noexcept {
  return static_cast<std::uint32_t>(input[offset]) |
      (static_cast<std::uint32_t>(input[offset + 1U]) << 8U) |
      (static_cast<std::uint32_t>(input[offset + 2U]) << 16U) |
      (static_cast<std::uint32_t>(input[offset + 3U]) << 24U);
}

bool has_reached_command8_header(const std::vector<std::uint8_t>& input) noexcept {
  return read_le32(input, 0x00U) == kModeCommand5Decrypt &&
      read_le32(input, 0x04U) == 0U &&
      read_le32(input, 0x08U) == 0U &&
      read_le32(input, 0x0cU) == kPerConsoleKeyClass &&
      read_le32(input, 0x10U) == kCommand8BodySize;
}
}  // namespace

AesBlock derive_kirk_command8_seed1_key(const AesBlock& mesh1,
                                        const AesBlock& mesh2) noexcept {
  return Aes128(mesh2).encrypt(mesh1);
}

KirkCommand8Result decrypt_kirk_command8_personalized(
    const std::vector<std::uint8_t>& input,
    const AesBlock& mesh1,
    const AesBlock& mesh2) {
  if (input.size() != kCommand8TotalSize) {
    return {KirkCommand8Status::UnsupportedInputSize, {}};
  }
  if (!has_reached_command8_header(input)) {
    return {KirkCommand8Status::UnsupportedHeader, {}};
  }

  std::vector<std::uint8_t> body(kCommand8BodySize);
  std::copy(input.begin() + static_cast<std::ptrdiff_t>(kCommand8HeaderSize),
            input.end(), body.begin());
  AesBlock zero_iv{};
  return {KirkCommand8Status::Success,
          Aes128(derive_kirk_command8_seed1_key(mesh1, mesh2))
              .decrypt_cbc(body, zero_iv)};
}

}  // namespace psprecomp::crypto
