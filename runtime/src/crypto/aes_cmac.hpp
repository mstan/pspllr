#pragma once

#include "aes128.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace psprecomp::crypto {

struct AesCmacSubkeys final {
  AesBlock k1{};
  AesBlock k2{};
};

[[nodiscard]] AesCmacSubkeys aes128_cmac_subkeys(const AesBlock& key) noexcept;
// The pointer overload treats data/size as a caller-owned byte span. It checks
// null/non-empty and host pointer-offset overflow, but cannot validate arbitrary
// non-null pointer ownership.
[[nodiscard]] AesBlock aes128_cmac(const AesBlock& key, const std::uint8_t* data,
                                   std::size_t size);
[[nodiscard]] AesBlock aes128_cmac(const AesBlock& key,
                                   const std::vector<std::uint8_t>& data);

}  // namespace psprecomp::crypto
