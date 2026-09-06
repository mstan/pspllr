#include "aes_cmac.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace psprecomp::crypto {
namespace {
constexpr std::uint8_t kRb = 0x87U;

[[nodiscard]] AesBlock shift_left_one(const AesBlock& input) noexcept {
  AesBlock output{};
  std::uint8_t carry = 0U;
  for (std::size_t index = input.size(); index != 0U; --index) {
    const auto value = input[index - 1U];
    output[index - 1U] = static_cast<std::uint8_t>((value << 1U) | carry);
    carry = static_cast<std::uint8_t>((value & 0x80U) != 0U ? 1U : 0U);
  }
  return output;
}

[[nodiscard]] AesBlock generate_subkey(const AesBlock& input) noexcept {
  auto output = shift_left_one(input);
  if ((input[0] & 0x80U) != 0U) {
    output.back() = static_cast<std::uint8_t>(output.back() ^ kRb);
  }
  return output;
}

[[nodiscard]] AesBlock padded_last_block(const std::uint8_t* data,
                                         std::size_t remaining) noexcept {
  AesBlock block{};
  if (remaining != 0U) {
    std::copy_n(data, remaining, block.begin());
  }
  block[remaining] = 0x80U;
  return block;
}

void xor_into(AesBlock& left, const AesBlock& right) noexcept {
  for (std::size_t index = 0; index < left.size(); ++index) {
    left[index] = static_cast<std::uint8_t>(left[index] ^ right[index]);
  }
}
}  // namespace

AesCmacSubkeys aes128_cmac_subkeys(const AesBlock& key) noexcept {
  const Aes128 cipher(key);
  const auto l = cipher.encrypt(AesBlock{});
  AesCmacSubkeys subkeys{};
  subkeys.k1 = generate_subkey(l);
  subkeys.k2 = generate_subkey(subkeys.k1);
  return subkeys;
}

AesBlock aes128_cmac(const AesBlock& key, const std::uint8_t* data,
                     std::size_t size) {
  if (data == nullptr && size != 0U) {
    throw std::invalid_argument(
        "AES-CMAC requires a non-null input pointer for non-empty input");
  }
  if (size > static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max())) {
    throw std::length_error(
        "AES-CMAC input length exceeds pointer offset range");
  }

  const Aes128 cipher(key);
  const auto subkeys = aes128_cmac_subkeys(key);
  const std::size_t block_count =
      (size == 0U) ? 1U : ((size / 16U) + ((size % 16U) != 0U ? 1U : 0U));
  const bool complete_last_block = size != 0U && (size % 16U) == 0U;
  AesBlock state{};
  for (std::size_t block = 0; block + 1U < block_count; ++block) {
    AesBlock current{};
    std::copy_n(data + block * 16U, 16U, current.begin());
    xor_into(state, current);
    state = cipher.encrypt(state);
  }

  AesBlock last{};
  if (complete_last_block) {
    std::copy_n(data + (block_count - 1U) * 16U, 16U, last.begin());
    xor_into(last, subkeys.k1);
  } else {
    const std::size_t remaining = size % 16U;
    const auto* source = (data == nullptr) ? static_cast<const std::uint8_t*>(nullptr) :
                                            data + (block_count - 1U) * 16U;
    last = padded_last_block(source, remaining);
    xor_into(last, subkeys.k2);
  }
  xor_into(state, last);
  return cipher.encrypt(state);
}

AesBlock aes128_cmac(const AesBlock& key,
                     const std::vector<std::uint8_t>& data) {
  return aes128_cmac(key, data.data(), data.size());
}

}  // namespace psprecomp::crypto
