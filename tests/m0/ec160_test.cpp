#include "ec160.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using psprecomp::crypto::Ec160Bytes;
using psprecomp::crypto::Ec160EcdsaInput;
using psprecomp::crypto::Ec160VerifyStatus;
using psprecomp::crypto::psp_public_curve_parameter_sha256;
using psprecomp::crypto::verify_psp_public_curve_ecdsa;

std::vector<std::uint8_t> bytes(const std::string& hex) {
  std::vector<std::uint8_t> result;
  result.reserve(hex.size() / 2U);
  for (std::size_t i = 0; i < hex.size(); i += 2U) {
    result.push_back(static_cast<std::uint8_t>(
        std::stoul(hex.substr(i, 2U), nullptr, 16)));
  }
  return result;
}

Ec160Bytes field(const std::string& hex) {
  const auto data = bytes(hex);
  if (data.size() != 20U) throw std::runtime_error("invalid EC field size");
  Ec160Bytes result{};
  std::copy(data.begin(), data.end(), result.begin());
  return result;
}

Ec160EcdsaInput valid_input() {
  return {field("36d9782848ff248ecf6f9ca648e49cb182e8ab10"),
          field("e16199d6444ad1dfc951ce17528008c254488c7b"),
          field("0651e2e1570aa9dcbca5339e13e2fb20f9cd000c"),
          field("e841928e355cb0df28e1e2c60f1ff614d36adc76"),
          field("af509252268850804b948f00bc823cac4f7ce926")};
}

void require(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

void require_status(const Ec160EcdsaInput& input,
                    const Ec160VerifyStatus status,
                    const char* message) {
  require(verify_psp_public_curve_ecdsa(input).status == status, message);
}

void run() {
  // Curve identity is SHA-256 over p,a,b,n,Gx,Gy from uOFW
  // ecc_set_public_curve assignments, each as a 20-byte big-endian integer.
  require(std::string(psp_public_curve_parameter_sha256()) ==
              "91b7c05b39032e8592d9fc0ff4bc2fc2dbba1ceeec22961ea0465f240c599d63",
          "unexpected PSP public curve parameter identity");

  require_status(valid_input(), Ec160VerifyStatus::Verified,
                 "synthetic ECDSA signature rejected");

  auto mutated_digest = valid_input();
  mutated_digest.message_hash[0] ^= 1U;
  require_status(mutated_digest, Ec160VerifyStatus::SignatureMismatch,
                 "mutated digest did not produce signature mismatch");

  auto mutated_signature = valid_input();
  mutated_signature.signature_s[19] ^= 1U;
  require_status(mutated_signature, Ec160VerifyStatus::SignatureMismatch,
                 "mutated canonical signature did not produce mismatch");

  auto zero_public_key = valid_input();
  zero_public_key.public_key_x.fill(0U);
  zero_public_key.public_key_y.fill(0U);
  require_status(zero_public_key, Ec160VerifyStatus::UnsupportedPublicKey,
                 "zero public key accepted");

  auto off_curve_public_key = valid_input();
  off_curve_public_key.public_key_y[19] ^= 1U;
  require_status(off_curve_public_key, Ec160VerifyStatus::UnsupportedPublicKey,
                 "off-curve public key accepted");

  auto out_of_range_x = valid_input();
  out_of_range_x.public_key_x = field("ffffffffffffffff00000001ffffffffffffffff");
  require_status(out_of_range_x, Ec160VerifyStatus::UnsupportedPublicKey,
                 "public key X >= p accepted");

  auto zero_r = valid_input();
  zero_r.signature_r.fill(0U);
  require_status(zero_r, Ec160VerifyStatus::UnsupportedSignatureScalar,
                 "zero R accepted");

  auto zero_s = valid_input();
  zero_s.signature_s.fill(0U);
  require_status(zero_s, Ec160VerifyStatus::UnsupportedSignatureScalar,
                 "zero S accepted");

  auto r_equals_n = valid_input();
  r_equals_n.signature_r = field("fffffffffffffffeffffb5ae3c523e63944f2127");
  require_status(r_equals_n, Ec160VerifyStatus::UnsupportedSignatureScalar,
                 "R == n accepted");

  auto s_equals_n = valid_input();
  s_equals_n.signature_s = field("fffffffffffffffeffffb5ae3c523e63944f2127");
  require_status(s_equals_n, Ec160VerifyStatus::UnsupportedSignatureScalar,
                 "S == n accepted");
}
}  // namespace

int main() {
  try {
    run();
    std::cout << "EC160 ECDSA tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
