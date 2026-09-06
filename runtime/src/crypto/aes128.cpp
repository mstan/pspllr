#include "aes128.hpp"

#include <algorithm>
#include <cstddef>
#include <stdexcept>

namespace psprecomp::crypto {
namespace {
// FIPS 197 sections 4/5: GF(2^8) with modulus x^8+x^4+x^3+x+1.
constexpr std::uint8_t multiply(std::uint8_t a, std::uint8_t b) noexcept {
  std::uint8_t product{};
  for (unsigned bit = 0; bit < 8U; ++bit) {
    if ((b & 1U) != 0U) product ^= a;
    const bool high = (a & 0x80U) != 0U;
    a = static_cast<std::uint8_t>(a << 1U);
    if (high) a ^= 0x1bU;
    b = static_cast<std::uint8_t>(b >> 1U);
  }
  return product;
}

constexpr std::uint8_t rotate_byte(std::uint8_t byte, unsigned amount) noexcept {
  return static_cast<std::uint8_t>((byte << amount) | (byte >> (8U - amount)));
}

constexpr std::uint8_t substitute(std::uint8_t byte) noexcept {
  // Multiplicative inverse a^254, with zero mapped to zero, then affine map.
  std::uint8_t inverse = 1U;
  auto power = byte;
  for (unsigned exponent = 254U; exponent != 0U; exponent >>= 1U) {
    if ((exponent & 1U) != 0U) inverse = multiply(inverse, power);
    power = multiply(power, power);
  }
  return static_cast<std::uint8_t>(inverse ^ rotate_byte(inverse, 1U) ^
      rotate_byte(inverse, 2U) ^ rotate_byte(inverse, 3U) ^
      rotate_byte(inverse, 4U) ^ 0x63U);
}

struct Substitutions final {
  std::array<std::uint8_t, 256> forward{};
  std::array<std::uint8_t, 256> inverse{};
  constexpr Substitutions() noexcept {
    for (unsigned i = 0; i < 256U; ++i) {
      const auto value = substitute(static_cast<std::uint8_t>(i));
      forward[i] = value;
      inverse[value] = static_cast<std::uint8_t>(i);
    }
  }
};
constexpr Substitutions kSubstitutions{};

void shift_rows(AesBlock& state, bool inverse) noexcept {
  const auto original = state;
  for (unsigned column = 0; column < 4U; ++column) {
    for (unsigned row = 0; row < 4U; ++row) {
      const auto source = (column + (inverse ? 4U - row : row)) % 4U;
      state[4U * column + row] = original[4U * source + row];
    }
  }
}

void mix_columns(AesBlock& state, bool inverse) noexcept {
  constexpr std::array<std::uint8_t, 4> forward{2U, 3U, 1U, 1U};
  constexpr std::array<std::uint8_t, 4> backward{14U, 11U, 13U, 9U};
  const auto& coefficients = inverse ? backward : forward;
  const auto original = state;
  for (unsigned column = 0; column < 4U; ++column) {
    for (unsigned row = 0; row < 4U; ++row) {
      std::uint8_t value{};
      for (unsigned term = 0; term < 4U; ++term) {
        value ^= multiply(original[4U * column + term],
                          coefficients[(term + 4U - row) % 4U]);
      }
      state[4U * column + row] = value;
    }
  }
}

void validate_blocks(const std::vector<std::uint8_t>& input) {
  if (input.size() % 16U != 0U) {
    throw std::invalid_argument("AES-CBC without padding requires complete blocks");
  }
}
}  // namespace

Aes128::Aes128(const AesBlock& key) noexcept {
  std::copy(key.begin(), key.end(), round_keys_.begin());
  std::uint8_t rcon = 1U;
  for (unsigned offset = 16U; offset < round_keys_.size(); offset += 4U) {
    std::array<std::uint8_t, 4> previous{};
    std::copy_n(round_keys_.begin() + offset - 4U, 4U, previous.begin());
    if (offset % 16U == 0U) {
      const auto first = previous[0];
      for (unsigned i = 0; i < 3U; ++i) {
        previous[i] = kSubstitutions.forward[previous[i + 1U]];
      }
      previous[3] = kSubstitutions.forward[first];
      previous[0] ^= rcon;
      rcon = multiply(rcon, 2U);
    }
    for (unsigned i = 0; i < 4U; ++i) {
      round_keys_[offset + i] = round_keys_[offset + i - 16U] ^ previous[i];
    }
  }
}

void Aes128::add_round_key(AesBlock& state, unsigned round) const noexcept {
  for (unsigned i = 0; i < 16U; ++i) state[i] ^= round_keys_[round * 16U + i];
}

AesBlock Aes128::encrypt(AesBlock state) const noexcept {
  add_round_key(state, 0U);
  for (unsigned round = 1U; round <= 10U; ++round) {
    for (auto& byte : state) byte = kSubstitutions.forward[byte];
    shift_rows(state, false);
    if (round != 10U) mix_columns(state, false);
    add_round_key(state, round);
  }
  return state;
}

AesBlock Aes128::decrypt(AesBlock state) const noexcept {
  add_round_key(state, 10U);
  for (unsigned round = 10U; round != 0U; --round) {
    shift_rows(state, true);
    for (auto& byte : state) byte = kSubstitutions.inverse[byte];
    add_round_key(state, round - 1U);
    if (round != 1U) mix_columns(state, true);
  }
  return state;
}

std::vector<std::uint8_t> Aes128::encrypt_cbc(
    const std::vector<std::uint8_t>& input, AesBlock iv) const {
  validate_blocks(input);
  std::vector<std::uint8_t> output(input.size());
  for (std::size_t offset = 0; offset < input.size(); offset += 16U) {
    for (std::size_t i = 0; i < 16U; ++i) iv[i] ^= input[offset + i];
    iv = encrypt(iv);
    std::copy(iv.begin(), iv.end(), output.data() + offset);
  }
  return output;
}

std::vector<std::uint8_t> Aes128::decrypt_cbc(
    const std::vector<std::uint8_t>& input, AesBlock iv) const {
  validate_blocks(input);
  std::vector<std::uint8_t> output(input.size());
  for (std::size_t offset = 0; offset < input.size(); offset += 16U) {
    AesBlock ciphertext{};
    std::copy_n(input.data() + offset, 16U, ciphertext.begin());
    const auto plaintext = decrypt(ciphertext);
    for (std::size_t i = 0; i < 16U; ++i) output[offset + i] = plaintext[i] ^ iv[i];
    iv = ciphertext;
  }
  return output;
}

}  // namespace psprecomp::crypto
