#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace psprecomp::crypto {

using Ec160Bytes = std::array<std::uint8_t, 20>;

struct Ec160EcdsaInput final {
  Ec160Bytes public_key_x{};
  Ec160Bytes public_key_y{};
  Ec160Bytes message_hash{};
  Ec160Bytes signature_r{};
  Ec160Bytes signature_s{};
};

enum class Ec160VerifyStatus : std::uint8_t {
  Verified,
  SignatureMismatch,
  UnsupportedPublicKey,
  UnsupportedSignatureScalar,
};

struct Ec160VerifyResult final {
  Ec160VerifyStatus status{Ec160VerifyStatus::UnsupportedPublicKey};
};

[[nodiscard]] std::string psp_public_curve_parameter_sha256();
[[nodiscard]] Ec160VerifyResult verify_psp_public_curve_ecdsa(
    const Ec160EcdsaInput& input) noexcept;

}  // namespace psprecomp::crypto
