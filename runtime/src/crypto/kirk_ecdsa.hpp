#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace psprecomp::crypto {

constexpr std::uint32_t kKirkCommand17InputSize = 0x64U;
constexpr std::uint32_t kKirkCommand17OperationSuccess = 0U;
constexpr std::uint32_t kKirkEcdsaDataInvalid = 5U;

enum class KirkCommand17FailureKind : std::uint8_t {
  None,
  UnsupportedModelInput,
  KirkResult,
};

enum class KirkCommand17Status : std::uint8_t {
  Success,
  SignatureMismatch,
  UnsupportedInputSize,
  UnsupportedPublicKey,
  UnsupportedSignatureScalar,
};

struct KirkCommand17Result final {
  KirkCommand17Status status{KirkCommand17Status::UnsupportedInputSize};
  KirkCommand17FailureKind failure_kind{
      KirkCommand17FailureKind::UnsupportedModelInput};
  std::uint32_t kirk_result{};
};

// Pure KIRK command 17 public-curve ECDSA verifier. Input is exactly 100
// bytes: public key X/Y, SHA-1 digest, signature R/S, each as a big-endian
// 160-bit field. Noncanonical public keys and out-of-range or zero R/S are
// host-model rejections until corresponding ECC hardware quirks are qualified.
[[nodiscard]] KirkCommand17Result kirk_command17_verify(
    const std::uint8_t* input,
    std::size_t input_size) noexcept;

[[nodiscard]] KirkCommand17Result kirk_command17_verify(
    const std::vector<std::uint8_t>& input) noexcept;

}  // namespace psprecomp::crypto
