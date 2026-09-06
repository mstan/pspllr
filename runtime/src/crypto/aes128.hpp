#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace psprecomp::crypto {

using AesBlock = std::array<std::uint8_t, 16>;

// Portable functional AES-128 for the emulated crypto device. No firmware
// keys, implicit IV, padding, host randomness, or hardware timing are supplied.
class Aes128 final {
 public:
  explicit Aes128(const AesBlock& key) noexcept;
  [[nodiscard]] AesBlock encrypt(AesBlock block) const noexcept;
  [[nodiscard]] AesBlock decrypt(AesBlock block) const noexcept;
  [[nodiscard]] std::vector<std::uint8_t> encrypt_cbc(
      const std::vector<std::uint8_t>& input, AesBlock iv) const;
  [[nodiscard]] std::vector<std::uint8_t> decrypt_cbc(
      const std::vector<std::uint8_t>& input, AesBlock iv) const;

 private:
  std::array<std::uint8_t, 176> round_keys_{};
  void add_round_key(AesBlock& state, unsigned round) const noexcept;
};

}  // namespace psprecomp::crypto
