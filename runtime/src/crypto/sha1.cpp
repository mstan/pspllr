#include "sha1.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace psprecomp::crypto {
namespace {

constexpr std::uint32_t rotate_left(const std::uint32_t value,
                                    const unsigned int count) noexcept {
  return (value << count) | (value >> (32U - count));
}

}  // namespace

std::string Sha1Digest::lower_hex() const {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string result(bytes.size() * 2U, '0');
  for (std::size_t index = 0U; index < bytes.size(); ++index) {
    result[index * 2U] = kHex[bytes[index] >> 4U];
    result[index * 2U + 1U] = kHex[bytes[index] & 0x0fU];
  }
  return result;
}

bool operator==(const Sha1Digest& left, const Sha1Digest& right) noexcept {
  return left.bytes == right.bytes;
}

bool operator!=(const Sha1Digest& left, const Sha1Digest& right) noexcept {
  return !(left == right);
}

Sha1::Sha1() noexcept
    : state_{{0x67452301U, 0xefcdab89U, 0x98badcfeU, 0x10325476U,
              0xc3d2e1f0U}} {}

void Sha1::transform(const std::uint8_t* block) noexcept {
  std::array<std::uint32_t, 80> words{};
  for (std::size_t index = 0U; index < 16U; ++index) {
    const auto at = index * 4U;
    words[index] = (static_cast<std::uint32_t>(block[at]) << 24U) |
                   (static_cast<std::uint32_t>(block[at + 1U]) << 16U) |
                   (static_cast<std::uint32_t>(block[at + 2U]) << 8U) |
                   static_cast<std::uint32_t>(block[at + 3U]);
  }
  for (std::size_t index = 16U; index < words.size(); ++index) {
    words[index] = rotate_left(words[index - 3U] ^ words[index - 8U] ^
                                   words[index - 14U] ^ words[index - 16U],
                               1U);
  }

  std::uint32_t a = state_[0];
  std::uint32_t b = state_[1];
  std::uint32_t c = state_[2];
  std::uint32_t d = state_[3];
  std::uint32_t e = state_[4];

  for (std::size_t index = 0U; index < words.size(); ++index) {
    std::uint32_t f = 0U;
    std::uint32_t k = 0U;
    if (index < 20U) {
      f = (b & c) | (~b & d);
      k = 0x5a827999U;
    } else if (index < 40U) {
      f = b ^ c ^ d;
      k = 0x6ed9eba1U;
    } else if (index < 60U) {
      f = (b & c) | (b & d) | (c & d);
      k = 0x8f1bbcdcU;
    } else {
      f = b ^ c ^ d;
      k = 0xca62c1d6U;
    }
    const auto temp = rotate_left(a, 5U) + f + e + k + words[index];
    e = d;
    d = c;
    c = rotate_left(b, 30U);
    b = a;
    a = temp;
  }

  state_[0] += a;
  state_[1] += b;
  state_[2] += c;
  state_[3] += d;
  state_[4] += e;
}

void Sha1::update(const std::uint8_t* bytes, const std::size_t size) {
  if (bytes == nullptr && size != 0U) {
    throw std::invalid_argument("SHA-1 input has a null data pointer");
  }
  constexpr auto kMaximumBytes =
      std::numeric_limits<std::uint64_t>::max() / 8U;
  if (byte_count_ > kMaximumBytes || size > kMaximumBytes - byte_count_) {
    throw std::length_error("SHA-1 input exceeds its 64-bit length field");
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

void Sha1::update(const std::vector<std::uint8_t>& bytes) {
  update(bytes.data(), bytes.size());
}

Sha1Digest Sha1::finish() const {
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

  Sha1Digest result;
  for (std::size_t index = 0U; index < finalized.state_.size(); ++index) {
    for (unsigned int byte = 0U; byte < 4U; ++byte) {
      result.bytes[index * 4U + byte] = static_cast<std::uint8_t>(
          finalized.state_[index] >> ((3U - byte) * 8U));
    }
  }
  return result;
}

Sha1Digest sha1(const std::uint8_t* bytes, const std::size_t size) {
  Sha1 digest;
  digest.update(bytes, size);
  return digest.finish();
}

Sha1Digest sha1(const std::vector<std::uint8_t>& bytes) {
  return sha1(bytes.data(), bytes.size());
}

}  // namespace psprecomp::crypto
