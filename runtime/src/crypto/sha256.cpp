#include "sha256.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace psprecomp::crypto {
namespace {

constexpr std::array<std::uint32_t, 64> kRound{{
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U,
    0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
    0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
    0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U,
    0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
    0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U,
    0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U,
    0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
    0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
}};

constexpr std::uint32_t rotate_right(const std::uint32_t value,
                                     const unsigned int count) noexcept {
  return (value >> count) | (value << (32U - count));
}

}  // namespace

std::string Sha256Digest::lower_hex() const {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string result(bytes.size() * 2U, '0');
  for (std::size_t index = 0U; index < bytes.size(); ++index) {
    result[index * 2U] = kHex[bytes[index] >> 4U];
    result[index * 2U + 1U] = kHex[bytes[index] & 0x0fU];
  }
  return result;
}

bool operator==(const Sha256Digest& left,
                const Sha256Digest& right) noexcept {
  return left.bytes == right.bytes;
}

bool operator!=(const Sha256Digest& left,
                const Sha256Digest& right) noexcept {
  return !(left == right);
}

Sha256::Sha256() noexcept
    : state_{{0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
              0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U}} {}

void Sha256::transform(const std::uint8_t* block) noexcept {
  std::array<std::uint32_t, 64> words{};
  for (std::size_t index = 0U; index < 16U; ++index) {
    const auto at = index * 4U;
    words[index] = (static_cast<std::uint32_t>(block[at]) << 24U) |
                   (static_cast<std::uint32_t>(block[at + 1U]) << 16U) |
                   (static_cast<std::uint32_t>(block[at + 2U]) << 8U) |
                   static_cast<std::uint32_t>(block[at + 3U]);
  }
  for (std::size_t index = 16U; index < words.size(); ++index) {
    const auto s0 = rotate_right(words[index - 15U], 7U) ^
                    rotate_right(words[index - 15U], 18U) ^
                    (words[index - 15U] >> 3U);
    const auto s1 = rotate_right(words[index - 2U], 17U) ^
                    rotate_right(words[index - 2U], 19U) ^
                    (words[index - 2U] >> 10U);
    words[index] = words[index - 16U] + s0 + words[index - 7U] + s1;
  }

  std::uint32_t a = state_[0];
  std::uint32_t b = state_[1];
  std::uint32_t c = state_[2];
  std::uint32_t d = state_[3];
  std::uint32_t e = state_[4];
  std::uint32_t f = state_[5];
  std::uint32_t g = state_[6];
  std::uint32_t h = state_[7];
  for (std::size_t index = 0U; index < words.size(); ++index) {
    const auto sum1 = rotate_right(e, 6U) ^ rotate_right(e, 11U) ^
                      rotate_right(e, 25U);
    const auto choose = (e & f) ^ (~e & g);
    const auto temp1 = h + sum1 + choose + kRound[index] + words[index];
    const auto sum0 = rotate_right(a, 2U) ^ rotate_right(a, 13U) ^
                      rotate_right(a, 22U);
    const auto majority = (a & b) ^ (a & c) ^ (b & c);
    const auto temp2 = sum0 + majority;
    h = g;
    g = f;
    f = e;
    e = d + temp1;
    d = c;
    c = b;
    b = a;
    a = temp1 + temp2;
  }
  state_[0] += a;
  state_[1] += b;
  state_[2] += c;
  state_[3] += d;
  state_[4] += e;
  state_[5] += f;
  state_[6] += g;
  state_[7] += h;
}

void Sha256::update(const std::uint8_t* bytes, const std::size_t size) {
  if (bytes == nullptr && size != 0U) {
    throw std::invalid_argument("SHA-256 input has a null data pointer");
  }
  constexpr auto kMaximumBytes =
      std::numeric_limits<std::uint64_t>::max() / 8U;
  if (byte_count_ > kMaximumBytes || size > kMaximumBytes - byte_count_) {
    throw std::length_error("SHA-256 input exceeds its 64-bit length field");
  }
  byte_count_ += static_cast<std::uint64_t>(size);
  std::size_t consumed = 0U;
  if (pending_size_ != 0U) {
    const auto count = std::min(size, pending_.size() - pending_size_);
    std::copy_n(bytes, count, pending_.begin() + pending_size_);
    pending_size_ += count;
    consumed += count;
    if (pending_size_ == pending_.size()) {
      transform(pending_.data());
      pending_size_ = 0U;
    }
  }
  while (size - consumed >= pending_.size()) {
    transform(bytes + consumed);
    consumed += pending_.size();
  }
  const auto remaining = size - consumed;
  if (remaining != 0U) {
    std::copy_n(bytes + consumed, remaining, pending_.begin());
    pending_size_ = remaining;
  }
}

void Sha256::update(const std::vector<std::uint8_t>& bytes) {
  update(bytes.data(), bytes.size());
}

Sha256Digest Sha256::finish() const {
  auto finalized = *this;
  const auto bit_count = finalized.byte_count_ * 8U;
  finalized.pending_[finalized.pending_size_++] = 0x80U;
  if (finalized.pending_size_ > 56U) {
    std::fill(finalized.pending_.begin() + finalized.pending_size_,
              finalized.pending_.end(), std::uint8_t{});
    finalized.transform(finalized.pending_.data());
    finalized.pending_size_ = 0U;
  }
  std::fill(finalized.pending_.begin() + finalized.pending_size_,
            finalized.pending_.begin() + 56U, std::uint8_t{});
  for (unsigned int byte = 0U; byte < 8U; ++byte) {
    finalized.pending_[56U + byte] = static_cast<std::uint8_t>(
        bit_count >> ((7U - byte) * 8U));
  }
  finalized.transform(finalized.pending_.data());

  Sha256Digest result;
  for (std::size_t index = 0U; index < finalized.state_.size(); ++index) {
    for (unsigned int byte = 0U; byte < 4U; ++byte) {
      result.bytes[index * 4U + byte] = static_cast<std::uint8_t>(
          finalized.state_[index] >> ((3U - byte) * 8U));
    }
  }
  return result;
}

Sha256Digest sha256(const std::uint8_t* bytes, const std::size_t size) {
  Sha256 digest;
  digest.update(bytes, size);
  return digest.finish();
}

Sha256Digest sha256(const std::vector<std::uint8_t>& bytes) {
  return sha256(bytes.data(), bytes.size());
}

}  // namespace psprecomp::crypto
