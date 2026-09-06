#include "kirk_ecdsa.hpp"

#include "ec160.hpp"

#include <algorithm>

namespace psprecomp::crypto {
namespace {

KirkCommand17Result unsupported(const KirkCommand17Status status) noexcept {
  KirkCommand17Result result;
  result.status = status;
  result.failure_kind = KirkCommand17FailureKind::UnsupportedModelInput;
  return result;
}

Ec160Bytes field_at(const std::uint8_t* input, const std::size_t offset) noexcept {
  Ec160Bytes field{};
  std::copy_n(input + offset, field.size(), field.begin());
  return field;
}

}  // namespace

KirkCommand17Result kirk_command17_verify(const std::uint8_t* input,
                                          const std::size_t input_size) noexcept {
  if (input == nullptr || input_size != kKirkCommand17InputSize) {
    return unsupported(KirkCommand17Status::UnsupportedInputSize);
  }

  const Ec160EcdsaInput parsed{field_at(input, 0x00U), field_at(input, 0x14U),
                               field_at(input, 0x28U), field_at(input, 0x3cU),
                               field_at(input, 0x50U)};
  const auto result = verify_psp_public_curve_ecdsa(parsed);
  switch (result.status) {
    case Ec160VerifyStatus::Verified:
      return {KirkCommand17Status::Success, KirkCommand17FailureKind::None,
              kKirkCommand17OperationSuccess};
    case Ec160VerifyStatus::SignatureMismatch:
      return {KirkCommand17Status::SignatureMismatch,
              KirkCommand17FailureKind::KirkResult, kKirkEcdsaDataInvalid};
    case Ec160VerifyStatus::UnsupportedPublicKey:
      return unsupported(KirkCommand17Status::UnsupportedPublicKey);
    case Ec160VerifyStatus::UnsupportedSignatureScalar:
      return unsupported(KirkCommand17Status::UnsupportedSignatureScalar);
  }
  return unsupported(KirkCommand17Status::UnsupportedInputSize);
}

KirkCommand17Result kirk_command17_verify(
    const std::vector<std::uint8_t>& input) noexcept {
  return kirk_command17_verify(input.data(), input.size());
}

}  // namespace psprecomp::crypto
