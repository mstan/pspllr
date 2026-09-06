#pragma once

#include "aes128.hpp"

#include <cstdint>
#include <vector>

namespace psprecomp::crypto {

enum class PspWrapperPersonalizationStatus : std::uint8_t {
  Success,
  UnsupportedInputSize,
  UnsupportedWrapperClass,
};

struct PspWrapperPersonalizationParams final {
  AesBlock mesh1{};
  AesBlock mesh2{};
  AesBlock xor0{};
  AesBlock xor1{};
};

struct PspWrapperPersonalizationResult final {
  PspWrapperPersonalizationStatus status{
      PspWrapperPersonalizationStatus::UnsupportedWrapperClass};
  std::vector<std::uint8_t> output{};
};

// Builds the pre-kernel in-memory ~PSP wrapper state expected by the reached reboot
// callback. The raw input remains immutable: on success the returned vector is
// a copy of raw with only wrapper bytes 0x80..0x14f replaced by the forward
// signcheck transform. Mesh and XOR material are explicit caller-supplied
// inputs; this helper owns no firmware constants, console keys, files, MMIO or
// kernel state. ~SCE is a recognized wrapper class, but reboot's raw validator
// rejects it before this offset contract, so it is unsupported here.
[[nodiscard]] PspWrapperPersonalizationResult personalize_psp_wrapper_for_kirk_command8(
    const std::vector<std::uint8_t>& raw,
    const PspWrapperPersonalizationParams& params);

}  // namespace psprecomp::crypto
