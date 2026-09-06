#include "kirk_sha1.hpp"

#include <algorithm>
#include <limits>

namespace psprecomp::crypto {
namespace {

constexpr std::size_t kHeaderSize = 4U;
constexpr std::size_t kDigestSize = 20U;

std::uint32_t read_le32(const std::uint8_t* bytes) noexcept {
  return static_cast<std::uint32_t>(bytes[0]) |
         (static_cast<std::uint32_t>(bytes[1]) << 8U) |
         (static_cast<std::uint32_t>(bytes[2]) << 16U) |
         (static_cast<std::uint32_t>(bytes[3]) << 24U);
}

KirkCommand11Result unsupported(const KirkCommand11Status status) noexcept {
  KirkCommand11Result result;
  result.status = status;
  result.failure_kind = KirkCommand11FailureKind::UnsupportedModelInput;
  return result;
}

}  // namespace

KirkCommand11Result kirk_command11_sha1(const std::uint8_t* source,
                                        const std::size_t source_size) {
  if (source == nullptr && source_size != 0U) {
    return unsupported(KirkCommand11Status::NullInput);
  }
  if (source_size < kHeaderSize) {
    return unsupported(KirkCommand11Status::SourceHeaderTooSmall);
  }

  const auto data_size = read_le32(source);
  if (data_size == 0U) {
    KirkCommand11Result result;
    result.status = KirkCommand11Status::DataSizeZero;
    result.failure_kind = KirkCommand11FailureKind::KirkResult;
    result.kirk_result = kKirkDataSizeZero;
    result.data_size = data_size;
    return result;
  }
  if (data_size > std::numeric_limits<std::size_t>::max() - kHeaderSize ||
      source_size - kHeaderSize < data_size) {
    auto result = unsupported(KirkCommand11Status::SourceBodyOutOfBounds);
    result.data_size = data_size;
    return result;
  }

  KirkCommand11Result result;
  result.status = KirkCommand11Status::Success;
  result.failure_kind = KirkCommand11FailureKind::None;
  result.kirk_result = kKirkOperationSuccess;
  result.data_size = data_size;
  result.digest = sha1(source + kHeaderSize, data_size);
  return result;
}

KirkCommand11Result kirk_command11_sha1(
    const std::vector<std::uint8_t>& source) {
  return kirk_command11_sha1(source.data(), source.size());
}

KirkCommand11Result kirk_command11_sha1_to_buffer(
    const std::uint8_t* source,
    const std::size_t source_size,
    std::uint8_t* output,
    const std::size_t output_size) {
  if (output == nullptr && output_size != 0U) {
    return unsupported(KirkCommand11Status::NullInput);
  }
  if (output_size < kDigestSize) {
    return unsupported(KirkCommand11Status::OutputBufferTooSmall);
  }

  auto result = kirk_command11_sha1(source, source_size);
  if (result.status != KirkCommand11Status::Success) {
    return result;
  }
  std::copy(result.digest.bytes.begin(), result.digest.bytes.end(), output);
  return result;
}

}  // namespace psprecomp::crypto
