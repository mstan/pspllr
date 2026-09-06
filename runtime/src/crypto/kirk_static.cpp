#include "kirk_static.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace psprecomp::crypto {
namespace {

constexpr std::uint32_t kAcceptedMode = 5U;
constexpr std::uint32_t kReachedSeed = 0x43U;
constexpr std::uint32_t kSeedMask = 0xffU;
constexpr std::uint32_t kClassMask = 0x300U;
constexpr std::uint32_t kHeaderControlMask = kSeedMask | kClassMask;
constexpr std::array<std::uint32_t, 3> kReachedBodySizes{0x40U, 0x60U, 0x90U};

std::uint32_t read_le32(const std::uint8_t* bytes) noexcept {
  return static_cast<std::uint32_t>(bytes[0]) |
         (static_cast<std::uint32_t>(bytes[1]) << 8U) |
         (static_cast<std::uint32_t>(bytes[2]) << 16U) |
         (static_cast<std::uint32_t>(bytes[3]) << 24U);
}

KirkCommand7Result unsupported(const KirkCommand7Status status) noexcept {
  KirkCommand7Result result;
  result.status = status;
  result.failure_kind = KirkCommand7FailureKind::UnsupportedModelInput;
  return result;
}

bool is_reached_body_size(const std::uint32_t data_size) noexcept {
  return std::find(kReachedBodySizes.begin(), kReachedBodySizes.end(),
                   data_size) != kReachedBodySizes.end();
}

AesBlock zero_iv() noexcept {
  return {};
}

}  // namespace

KirkCommand7Result kirk_command7_decrypt_static(
    const std::uint8_t* source,
    const std::size_t source_size,
    const AesBlock& key) {
  if (source == nullptr && source_size != 0U) {
    return unsupported(KirkCommand7Status::NullInput);
  }
  if (source_size < kKirkCommand7HeaderSize) {
    return unsupported(KirkCommand7Status::SourceHeaderTooSmall);
  }

  const auto mode = read_le32(source);
  const auto unused_word1 = read_le32(source + 4U);
  const auto unused_word2 = read_le32(source + 8U);
  const auto control = read_le32(source + 12U);
  const auto data_size = read_le32(source + 16U);
  const auto seed = control & kSeedMask;
  const auto key_class = (control & kClassMask) >> 8U;

  if (mode != kAcceptedMode || key_class != 0U) {
    KirkCommand7Result result;
    result.status = KirkCommand7Status::InvalidMode;
    result.failure_kind = KirkCommand7FailureKind::KirkResult;
    result.kirk_result = kKirkCommand7InvalidMode;
    result.mode = mode;
    result.seed = seed;
    result.key_class = key_class;
    result.data_size = data_size;
    return result;
  }

  if (unused_word1 != 0U || unused_word2 != 0U ||
      (control & ~kHeaderControlMask) != 0U) {
    auto result = unsupported(KirkCommand7Status::UnsupportedHeader);
    result.mode = mode;
    result.seed = seed;
    result.key_class = key_class;
    result.data_size = data_size;
    return result;
  }

  if (data_size == 0U) {
    KirkCommand7Result result;
    result.status = KirkCommand7Status::DataSizeZero;
    result.failure_kind = KirkCommand7FailureKind::KirkResult;
    result.kirk_result = kKirkCommand7DataSizeZero;
    result.mode = mode;
    result.seed = seed;
    result.key_class = key_class;
    result.data_size = data_size;
    return result;
  }

  if (seed != kReachedSeed) {
    auto result = unsupported(KirkCommand7Status::UnsupportedSeed);
    result.mode = mode;
    result.seed = seed;
    result.key_class = key_class;
    result.data_size = data_size;
    return result;
  }

  if (!is_reached_body_size(data_size)) {
    auto result = unsupported(KirkCommand7Status::UnsupportedBodySize);
    result.mode = mode;
    result.seed = seed;
    result.key_class = key_class;
    result.data_size = data_size;
    return result;
  }

  if (data_size > std::numeric_limits<std::size_t>::max() -
                      kKirkCommand7HeaderSize ||
      source_size - kKirkCommand7HeaderSize < data_size) {
    auto result = unsupported(KirkCommand7Status::SourceBodyOutOfBounds);
    result.mode = mode;
    result.seed = seed;
    result.key_class = key_class;
    result.data_size = data_size;
    return result;
  }

  std::vector<std::uint8_t> encrypted(data_size);
  std::copy_n(source + kKirkCommand7HeaderSize, data_size, encrypted.begin());

  KirkCommand7Result result;
  result.status = KirkCommand7Status::Success;
  result.failure_kind = KirkCommand7FailureKind::None;
  result.kirk_result = kKirkCommand7OperationSuccess;
  result.mode = mode;
  result.seed = seed;
  result.key_class = key_class;
  result.data_size = data_size;
  result.output = Aes128(key).decrypt_cbc(encrypted, zero_iv());
  return result;
}

KirkCommand7Result kirk_command7_decrypt_static(
    const std::vector<std::uint8_t>& source,
    const AesBlock& key) {
  return kirk_command7_decrypt_static(source.data(), source.size(), key);
}

KirkCommand7Result kirk_command7_decrypt_static_to_buffer(
    const std::uint8_t* source,
    const std::size_t source_size,
    const AesBlock& key,
    std::uint8_t* output,
    const std::size_t output_size) {
  if (output == nullptr && output_size != 0U) {
    return unsupported(KirkCommand7Status::NullInput);
  }

  auto result = kirk_command7_decrypt_static(source, source_size, key);
  if (result.status != KirkCommand7Status::Success) {
    return result;
  }
  if (output_size < result.output.size()) {
    auto too_small = unsupported(KirkCommand7Status::OutputBufferTooSmall);
    too_small.mode = result.mode;
    too_small.seed = result.seed;
    too_small.key_class = result.key_class;
    too_small.data_size = result.data_size;
    return too_small;
  }

  std::copy(result.output.begin(), result.output.end(), output);
  return result;
}

}  // namespace psprecomp::crypto