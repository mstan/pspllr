#include "kirk_private.hpp"

#include "aes_cmac.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace psprecomp::crypto {
namespace {
constexpr std::uint32_t kAcceptedMode = 1U;
constexpr std::size_t kEncryptedKeySize = 0x20U;
constexpr std::size_t kBodyKeyOffset = 0U;
constexpr std::size_t kCmacKeyOffset = 0x10U;
constexpr std::size_t kExpectedHeaderCmacOffset = 0x20U;
constexpr std::size_t kExpectedBodyCmacOffset = 0x30U;
constexpr std::size_t kModeOffset = 0x60U;
constexpr std::size_t kSignModeOffset = 0x64U;
constexpr std::size_t kWipeFlagOffset = 0x68U;
constexpr std::size_t kBodySizeOffset = 0x70U;
constexpr std::size_t kDataOffsetOffset = 0x74U;
constexpr std::size_t kHeaderCmacInputSize = 0x30U;
constexpr std::size_t kBodyCmacBaseSize = 0x30U;
constexpr std::size_t kBlockSize = 16U;

std::uint32_t read_le32(const std::uint8_t* bytes) noexcept {
  return static_cast<std::uint32_t>(bytes[0]) |
         (static_cast<std::uint32_t>(bytes[1]) << 8U) |
         (static_cast<std::uint32_t>(bytes[2]) << 16U) |
         (static_cast<std::uint32_t>(bytes[3]) << 24U);
}

bool checked_add(const std::size_t left,
                 const std::size_t right,
                 std::size_t& result) noexcept {
  if (left > std::numeric_limits<std::size_t>::max() - right) return false;
  result = left + right;
  return true;
}

bool align16(const std::size_t value, std::size_t& result) noexcept {
  std::size_t biased{};
  if (!checked_add(value, kBlockSize - 1U, biased)) return false;
  result = biased & ~(kBlockSize - 1U);
  return true;
}

AesBlock block_from(const std::uint8_t* source) noexcept {
  AesBlock block{};
  std::copy_n(source, block.size(), block.begin());
  return block;
}

AesBlock zero_iv() noexcept {
  return {};
}

KirkCommand1Result unsupported(const KirkCommand1Status status) noexcept {
  KirkCommand1Result result;
  result.status = status;
  result.failure_kind = KirkCommand1FailureKind::UnsupportedModelInput;
  return result;
}

KirkCommand1Result kirk_result_status(const KirkCommand1Status status,
                                      const std::uint32_t kirk_result) noexcept {
  KirkCommand1Result result;
  result.status = status;
  result.failure_kind = KirkCommand1FailureKind::KirkResult;
  result.kirk_result = kirk_result;
  return result;
}

void fill_fields(KirkCommand1Result& result,
                 const std::uint32_t mode,
                 const std::uint32_t sign_mode,
                 const std::uint32_t wipe_flag,
                 const std::uint32_t body_size,
                 const std::uint32_t data_offset) noexcept {
  result.mode = mode;
  result.sign_mode = sign_mode;
  result.wipe_flag = wipe_flag;
  result.body_size = body_size;
  result.data_offset = data_offset;
}
}  // namespace

KirkCommand1Result kirk_command1_decrypt_private_cmac(
    const std::uint8_t* source,
    const std::size_t source_size,
    const AesBlock& keyslot2_key) {
  if (source == nullptr && source_size != 0U) {
    return unsupported(KirkCommand1Status::NullInput);
  }
  if (source_size < kKirkCommand1HeaderSize) {
    return unsupported(KirkCommand1Status::SourceHeaderTooSmall);
  }

  // The guest writes little-endian words. uOFW's ROM transcription reads those
  // bytes as big-endian engine words and byte-swaps body size/data offset; the
  // accepted host-side contract is therefore the producer's little-endian field
  // values: mode 1, sign mode 0, wipe flag 0, body size, and data offset.
  const auto mode = read_le32(source + kModeOffset);
  const auto sign_mode = read_le32(source + kSignModeOffset);
  const auto wipe_flag = read_le32(source + kWipeFlagOffset);
  const auto body_size = read_le32(source + kBodySizeOffset);
  const auto data_offset = read_le32(source + kDataOffsetOffset);

  if (mode != kAcceptedMode) {
    auto result = kirk_result_status(KirkCommand1Status::InvalidMode,
                                     kKirkCommand1InvalidMode);
    fill_fields(result, mode, sign_mode, wipe_flag, body_size, data_offset);
    return result;
  }

  if (body_size == 0U) {
    auto result = kirk_result_status(KirkCommand1Status::DataSizeZero,
                                     kKirkCommand1DataSizeZero);
    fill_fields(result, mode, sign_mode, wipe_flag, body_size, data_offset);
    return result;
  }

  if (sign_mode != 0U || wipe_flag != 0U) {
    auto result = unsupported(KirkCommand1Status::UnsupportedFlags);
    fill_fields(result, mode, sign_mode, wipe_flag, body_size, data_offset);
    return result;
  }
  if ((data_offset % kBlockSize) != 0U) {
    auto result = unsupported(KirkCommand1Status::UnsupportedDataOffset);
    fill_fields(result, mode, sign_mode, wipe_flag, body_size, data_offset);
    return result;
  }

  const auto body_size_value = static_cast<std::size_t>(body_size);
  const auto data_offset_value = static_cast<std::size_t>(data_offset);
  std::size_t rounded_body_size{};
  std::size_t body_cmac_unrounded{};
  std::size_t body_cmac_size{};
  std::size_t ciphertext_offset{};
  std::size_t source_read_size{};
  const bool spans_valid =
      align16(body_size_value, rounded_body_size) &&
      checked_add(kBodyCmacBaseSize, data_offset_value, body_cmac_unrounded) &&
      checked_add(body_cmac_unrounded, body_size_value, body_cmac_unrounded) &&
      align16(body_cmac_unrounded, body_cmac_size) &&
      checked_add(kKirkCommand1HeaderSize, data_offset_value,
                  ciphertext_offset) &&
      checked_add(ciphertext_offset, rounded_body_size, source_read_size) &&
      body_cmac_size <=
          static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max());
  if (!spans_valid || source_size < source_read_size) {
    auto result = unsupported(KirkCommand1Status::SourceBodyOutOfBounds);
    fill_fields(result, mode, sign_mode, wipe_flag, body_size, data_offset);
    return result;
  }

  const auto key_material = Aes128(keyslot2_key).decrypt_cbc(
      std::vector<std::uint8_t>(source, source + kEncryptedKeySize), zero_iv());
  const auto body_key = block_from(key_material.data() + kBodyKeyOffset);
  const auto cmac_key = block_from(key_material.data() + kCmacKeyOffset);

  const auto header_cmac = aes128_cmac(
      cmac_key, source + kModeOffset, kHeaderCmacInputSize);
  if (!std::equal(header_cmac.begin(), header_cmac.end(),
                  source + kExpectedHeaderCmacOffset)) {
    auto result = kirk_result_status(KirkCommand1Status::HeaderCmacMismatch,
                                     kKirkCommand1HeaderSigInvalid);
    fill_fields(result, mode, sign_mode, wipe_flag, body_size, data_offset);
    return result;
  }

  const auto body_cmac = aes128_cmac(cmac_key, source + kModeOffset,
                                     body_cmac_size);
  if (!std::equal(body_cmac.begin(), body_cmac.end(),
                  source + kExpectedBodyCmacOffset)) {
    auto result = kirk_result_status(KirkCommand1Status::BodyCmacMismatch,
                                     kKirkCommand1DataSigInvalid);
    fill_fields(result, mode, sign_mode, wipe_flag, body_size, data_offset);
    return result;
  }

  const auto decrypted = Aes128(body_key).decrypt_cbc(
      std::vector<std::uint8_t>(source + ciphertext_offset,
                                source + source_read_size),
      zero_iv());

  KirkCommand1Result result;
  result.status = KirkCommand1Status::Success;
  result.failure_kind = KirkCommand1FailureKind::None;
  result.kirk_result = kKirkCommand1OperationSuccess;
  fill_fields(result, mode, sign_mode, wipe_flag, body_size, data_offset);
  result.output.assign(decrypted.begin(),
                       decrypted.begin() + static_cast<std::ptrdiff_t>(body_size_value));
  return result;
}

KirkCommand1Result kirk_command1_decrypt_private_cmac(
    const std::vector<std::uint8_t>& source,
    const AesBlock& keyslot2_key) {
  return kirk_command1_decrypt_private_cmac(source.data(), source.size(),
                                            keyslot2_key);
}

}  // namespace psprecomp::crypto
