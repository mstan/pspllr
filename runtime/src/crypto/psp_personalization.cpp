#include "psp_personalization.hpp"

#include "kirk_personalization.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace psprecomp::crypto {
namespace {
constexpr std::size_t kMinimumWrapperSize = 0x150U;
constexpr std::size_t kHeaderFirstRangeOffset = 0x110U;
constexpr std::size_t kHeaderFirstRangeSize = 0x40U;
constexpr std::size_t kHeaderSecondRangeOffset = 0x80U;
constexpr std::size_t kHeaderSecondRangeSize = 0x90U;
constexpr std::size_t kPersonalizedRangeOffset = 0x80U;
constexpr std::size_t kPersonalizedRangeSize = 0xd0U;
constexpr std::size_t kWrapperMagicSize = 4U;

bool has_supported_wrapper_magic(const std::vector<std::uint8_t>& raw) noexcept {
  if (raw.size() < kWrapperMagicSize) {
    return false;
  }
  return raw[0] == '~' && raw[1] == 'P' && raw[2] == 'S' && raw[3] == 'P';
}

void xor_repeating(std::vector<std::uint8_t>& data, const AesBlock& key) noexcept {
  for (std::size_t i = 0; i < data.size(); ++i) {
    data[i] = static_cast<std::uint8_t>(data[i] ^ key[i & 0x0fU]);
  }
}
}  // namespace

PspWrapperPersonalizationResult personalize_psp_wrapper_for_kirk_command8(
    const std::vector<std::uint8_t>& raw,
    const PspWrapperPersonalizationParams& params) {
  if (raw.size() < kMinimumWrapperSize) {
    return {PspWrapperPersonalizationStatus::UnsupportedInputSize, {}};
  }
  if (!has_supported_wrapper_magic(raw)) {
    return {PspWrapperPersonalizationStatus::UnsupportedWrapperClass, {}};
  }

  std::vector<std::uint8_t> body;
  body.reserve(kPersonalizedRangeSize);
  body.insert(body.end(),
              raw.begin() + static_cast<std::ptrdiff_t>(kHeaderFirstRangeOffset),
              raw.begin() + static_cast<std::ptrdiff_t>(kHeaderFirstRangeOffset +
                                                       kHeaderFirstRangeSize));
  body.insert(body.end(),
              raw.begin() + static_cast<std::ptrdiff_t>(kHeaderSecondRangeOffset),
              raw.begin() + static_cast<std::ptrdiff_t>(kHeaderSecondRangeOffset +
                                                       kHeaderSecondRangeSize));

  xor_repeating(body, params.xor0);
  AesBlock zero_iv{};
  body = Aes128(derive_kirk_command8_seed1_key(params.mesh1, params.mesh2))
             .encrypt_cbc(body, zero_iv);
  xor_repeating(body, params.xor1);

  std::vector<std::uint8_t> output = raw;
  std::copy(body.begin(), body.end(),
            output.begin() + static_cast<std::ptrdiff_t>(kPersonalizedRangeOffset));
  return {PspWrapperPersonalizationStatus::Success, std::move(output)};
}

}  // namespace psprecomp::crypto
