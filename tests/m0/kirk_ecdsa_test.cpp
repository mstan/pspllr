#include "kirk_ecdsa.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using psprecomp::crypto::KirkCommand17FailureKind;
using psprecomp::crypto::KirkCommand17Status;
using psprecomp::crypto::kKirkCommand17OperationSuccess;
using psprecomp::crypto::kKirkCommand17InputSize;
using psprecomp::crypto::kKirkEcdsaDataInvalid;
using psprecomp::crypto::kirk_command17_verify;

std::vector<std::uint8_t> bytes(const std::string& hex) {
  std::vector<std::uint8_t> result;
  result.reserve(hex.size() / 2U);
  for (std::size_t i = 0; i < hex.size(); i += 2U) {
    result.push_back(static_cast<std::uint8_t>(
        std::stoul(hex.substr(i, 2U), nullptr, 16)));
  }
  return result;
}

std::vector<std::uint8_t> valid_command17_input() {
  return bytes(
      "36d9782848ff248ecf6f9ca648e49cb182e8ab10"
      "e16199d6444ad1dfc951ce17528008c254488c7b"
      "0651e2e1570aa9dcbca5339e13e2fb20f9cd000c"
      "e841928e355cb0df28e1e2c60f1ff614d36adc76"
      "af509252268850804b948f00bc823cac4f7ce926");
}

void require(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

void require_status(const std::vector<std::uint8_t>& input,
                    const KirkCommand17Status status,
                    const KirkCommand17FailureKind failure_kind,
                    const std::uint32_t kirk_result,
                    const char* message) {
  const auto original = input;
  const auto result = kirk_command17_verify(input);
  require(result.status == status, message);
  require(result.failure_kind == failure_kind, "wrong failure kind");
  require(result.kirk_result == kirk_result, "wrong KIRK result code");
  require(input == original, "command 17 verifier mutated input");
}

void run() {
  const auto valid = valid_command17_input();
  require(valid.size() == kKirkCommand17InputSize, "command 17 fixture size");
  require_status(valid, KirkCommand17Status::Success,
                 KirkCommand17FailureKind::None,
                 kKirkCommand17OperationSuccess,
                 "valid command 17 signature rejected");

  auto mutated_digest = valid;
  mutated_digest[0x28U] ^= 1U;
  require_status(mutated_digest, KirkCommand17Status::SignatureMismatch,
                 KirkCommand17FailureKind::KirkResult, kKirkEcdsaDataInvalid,
                 "mutated digest did not map to KIRK signature mismatch");

  auto mutated_signature = valid;
  mutated_signature[0x63U] ^= 1U;
  require_status(mutated_signature, KirkCommand17Status::SignatureMismatch,
                 KirkCommand17FailureKind::KirkResult, kKirkEcdsaDataInvalid,
                 "mutated canonical signature did not map to KIRK mismatch");

  auto off_curve_public_key = valid;
  off_curve_public_key[0x27U] ^= 1U;
  require_status(off_curve_public_key, KirkCommand17Status::UnsupportedPublicKey,
                 KirkCommand17FailureKind::UnsupportedModelInput, 0U,
                 "off-curve public key was treated as KIRK result");

  auto zero_r = valid;
  std::fill(zero_r.begin() + 0x3cU, zero_r.begin() + 0x50U, 0U);
  require_status(zero_r, KirkCommand17Status::UnsupportedSignatureScalar,
                 KirkCommand17FailureKind::UnsupportedModelInput, 0U,
                 "zero R was treated as KIRK result");

  require_status({}, KirkCommand17Status::UnsupportedInputSize,
                 KirkCommand17FailureKind::UnsupportedModelInput, 0U,
                 "empty command 17 input accepted");
  auto short_input = valid;
  short_input.pop_back();
  require_status(short_input, KirkCommand17Status::UnsupportedInputSize,
                 KirkCommand17FailureKind::UnsupportedModelInput, 0U,
                 "short command 17 input accepted");
  auto long_input = valid;
  long_input.push_back(0U);
  require_status(long_input, KirkCommand17Status::UnsupportedInputSize,
                 KirkCommand17FailureKind::UnsupportedModelInput, 0U,
                 "long command 17 input accepted");
  const auto null_result = kirk_command17_verify(nullptr, kKirkCommand17InputSize);
  require(null_result.status == KirkCommand17Status::UnsupportedInputSize &&
              null_result.failure_kind ==
                  KirkCommand17FailureKind::UnsupportedModelInput,
          "null command 17 input accepted");
}
}  // namespace

int main() {
  try {
    run();
    std::cout << "KIRK command 17 ECDSA tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
