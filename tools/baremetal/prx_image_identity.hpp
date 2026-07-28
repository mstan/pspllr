#pragma once

#include "prx_loader.hpp"

#include <cstdint>
#include <string>

namespace psprecomp::baremetal {

enum class PrxImageIdentityStatus : std::uint8_t {
  Success,
  InvalidImage,
};

struct PrxImageIdentityResult final {
  PrxImageIdentityStatus status{PrxImageIdentityStatus::InvalidImage};
  std::string digest;
  std::string diagnostic;

  [[nodiscard]] bool succeeded() const noexcept {
    return status == PrxImageIdentityStatus::Success;
  }
};

// Produces the canonical relocated-image-v1 identity from one or more
// non-overlapping offline segment byte vectors, including zero-filled BSS.
// Zero-length segments are encoded; duplicate runtime bases remain invalid so
// sorting is unambiguous. This never reads an attached memory owner.
[[nodiscard]] PrxImageIdentityResult relocated_prx_image_identity(
    const LoadedPrx& image);

}  // namespace psprecomp::baremetal
