#include "prx_image_identity.hpp"

#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>
#include <vector>

namespace psprecomp::baremetal {
namespace {

PrxImageIdentityResult reject(std::string diagnostic) {
  PrxImageIdentityResult result;
  result.diagnostic = std::move(diagnostic);
  return result;
}

void update_u32_le(crypto::Sha256& digest, const std::uint32_t value) {
  const std::array<std::uint8_t, 4U> bytes{{
      static_cast<std::uint8_t>(value),
      static_cast<std::uint8_t>(value >> 8U),
      static_cast<std::uint8_t>(value >> 16U),
      static_cast<std::uint8_t>(value >> 24U),
  }};
  digest.update(bytes.data(), bytes.size());
}

}  // namespace

PrxImageIdentityResult relocated_prx_image_identity(const LoadedPrx& image) {
  if (image.memory != nullptr) {
    return reject("relocated image identity requires offline byte ownership");
  }
  if (image.segments.empty()) {
    return reject("relocated image identity requires at least one segment");
  }
  std::vector<const LoadedSegment*> ordered;
  ordered.reserve(image.segments.size());
  for (const auto& segment : image.segments) {
    if (segment.attached_size != 0U) {
      return reject(
          "relocated image segment has attached extent without offline bytes");
    }
    if (segment.bytes.size() >
        static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max())) {
      return reject("relocated image segment exceeds the v1 size field");
    }
    const auto end = static_cast<std::uint64_t>(segment.runtime_address) +
                     static_cast<std::uint64_t>(segment.bytes.size());
    if (end > (std::uint64_t{1} << 32U)) {
      return reject("relocated image segment wraps the guest address space");
    }
    ordered.push_back(&segment);
  }
  std::sort(ordered.begin(), ordered.end(),
            [](const LoadedSegment* left, const LoadedSegment* right) {
              return left->runtime_address < right->runtime_address;
            });
  for (std::size_t index = 1U; index < ordered.size(); ++index) {
    if (ordered[index - 1U]->runtime_address ==
        ordered[index]->runtime_address) {
      return reject("relocated image segments have duplicate runtime bases");
    }
    const auto previous_end =
        static_cast<std::uint64_t>(ordered[index - 1U]->runtime_address) +
        static_cast<std::uint64_t>(ordered[index - 1U]->bytes.size());
    if (previous_end > ordered[index]->runtime_address) {
      return reject("relocated image segments overlap");
    }
  }

  static constexpr char kDomain[] = "psprecomp.relocated-image.v1";
  crypto::Sha256 digest;
  digest.update(reinterpret_cast<const std::uint8_t*>(kDomain),
                sizeof(kDomain));
  for (const auto* segment : ordered) {
    update_u32_le(digest, segment->runtime_address);
    update_u32_le(digest,
                  static_cast<std::uint32_t>(segment->bytes.size()));
    digest.update(segment->bytes);
  }

  PrxImageIdentityResult result;
  result.status = PrxImageIdentityStatus::Success;
  result.digest =
      "sha256:relocated-image-v1:" + digest.finish().lower_hex();
  result.diagnostic = "canonical relocated image identity computed";
  return result;
}

}  // namespace psprecomp::baremetal
