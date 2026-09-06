#include "kirk_static.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using psprecomp::crypto::AesBlock;
using psprecomp::crypto::KirkCommand7FailureKind;
using psprecomp::crypto::KirkCommand7Status;
using psprecomp::crypto::kKirkCommand7DataSizeZero;
using psprecomp::crypto::kKirkCommand7InvalidMode;
using psprecomp::crypto::kKirkCommand7OperationSuccess;
using psprecomp::crypto::kirk_command7_decrypt_static;
using psprecomp::crypto::kirk_command7_decrypt_static_to_buffer;

std::vector<std::uint8_t> bytes(const std::string& hex) {
  std::vector<std::uint8_t> result;
  for (std::size_t i = 0; i < hex.size(); i += 2U) {
    result.push_back(static_cast<std::uint8_t>(
        std::stoul(hex.substr(i, 2U), nullptr, 16)));
  }
  return result;
}

AesBlock block(const std::string& hex) {
  const auto data = bytes(hex);
  if (data.size() != 16U) throw std::runtime_error("invalid AES key fixture");
  AesBlock value{};
  std::copy(data.begin(), data.end(), value.begin());
  return value;
}

void write_le32(std::vector<std::uint8_t>& data,
                const std::size_t offset,
                const std::uint32_t value) {
  data[offset] = static_cast<std::uint8_t>(value & 0xffU);
  data[offset + 1U] = static_cast<std::uint8_t>((value >> 8U) & 0xffU);
  data[offset + 2U] = static_cast<std::uint8_t>((value >> 16U) & 0xffU);
  data[offset + 3U] = static_cast<std::uint8_t>((value >> 24U) & 0xffU);
}

std::vector<std::uint8_t> command7_input(const std::vector<std::uint8_t>& body,
                                         const std::uint32_t body_size,
                                         const std::uint32_t mode = 5U,
                                         const std::uint32_t word1 = 0U,
                                         const std::uint32_t word2 = 0U,
                                         const std::uint32_t control = 0x43U) {
  std::vector<std::uint8_t> input(0x14U);
  write_le32(input, 0U, mode);
  write_le32(input, 4U, word1);
  write_le32(input, 8U, word2);
  write_le32(input, 12U, control);
  write_le32(input, 16U, body_size);
  input.insert(input.end(), body.begin(), body.end());
  return input;
}

void require(const bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

void require_status(const std::vector<std::uint8_t>& input,
                    const KirkCommand7Status status,
                    const KirkCommand7FailureKind failure_kind,
                    const char* message) {
  const auto result = kirk_command7_decrypt_static(
      input, block("00112233445566778899aabbccddeeff"));
  require(result.status == status, message);
  require(result.failure_kind == failure_kind, "wrong failure kind");
}

void require_success(const std::vector<std::uint8_t>& plaintext,
                     const std::vector<std::uint8_t>& ciphertext,
                     const std::size_t body_size,
                     const char* message) {
  const auto key = block("00112233445566778899aabbccddeeff");
  const auto input = command7_input(
      std::vector<std::uint8_t>(ciphertext.begin(), ciphertext.begin() +
                                                   static_cast<std::ptrdiff_t>(body_size)),
      static_cast<std::uint32_t>(body_size));
  const auto original = input;
  std::vector<std::uint8_t> output(body_size, 0xccU);

  const auto result = kirk_command7_decrypt_static_to_buffer(
      input.data(), input.size(), key, output.data(), output.size());
  require(result.status == KirkCommand7Status::Success, message);
  require(result.failure_kind == KirkCommand7FailureKind::None,
          "success marked as failure");
  require(result.kirk_result == kKirkCommand7OperationSuccess,
          "wrong success KIRK result");
  require(result.mode == 5U, "wrong decoded mode");
  require(result.seed == 0x43U, "wrong decoded seed");
  require(result.key_class == 0U, "wrong decoded key class");
  require(result.data_size == body_size, "wrong decoded body size");
  require(std::equal(output.begin(), output.end(), plaintext.begin()),
          "wrong output buffer plaintext");

  const auto vector_result = kirk_command7_decrypt_static(input, key);
  require(vector_result.status == KirkCommand7Status::Success,
          "vector overload failed");
  require(vector_result.output == output, "vector overload output mismatch");
  require(input == original, "command 7 mutated source input");
}

void run() {
  // Fixture provenance: generated with OpenSSL 3.5.0 using
  // `openssl enc -aes-128-cbc -nopad -nosalt -K 00112233445566778899aabbccddeeff
  //  -iv 00000000000000000000000000000000` over the deterministic plaintext
  //  byte pattern below. No firmware keys or firmware bytes are embedded here.
  const auto plaintext = bytes(
      "5a7fa4c9ee13385d82a7ccf1163b6085aacff4193e6388add2f71c41668bb0d5"
      "fa1f44698eb3d8fd22476c91b6db00254a6f94b9de03284d7297bce1062b5075"
      "9abfe4092e53789dc2e70c31567ba0c5ea0f34597ea3c8ed12375c81a6cbf"
      "0153a5f84a9cef3183d6287acd1f61b40658aafd4f91e43688db2d7fc2146"
      "6b90b5daff24496e93b8dd02274c7196bbe005");
  const auto ciphertext = bytes(
      "0f584afc4fc2b6d828fb4567d9260bde29949fac767734f3654ef875988b14b1"
      "e69b75fe71f2cc6ff6f964a2dfc31a4d3b7596de48ab84e88d6f0ca1d57d"
      "45a93df19081dfc21e19bcaedd9232f021aaa01c35a1e96e8c7ffc3e485ff"
      "43e1b3b28ac0235acd03f142459b0c460445eee002e332769c0aaccd328276"
      "d35886eaa3a7a60484b52d2b596dfea70b80b0dd4");
  require(plaintext.size() == 0x90U, "bad plaintext fixture length");
  require(ciphertext.size() == 0x90U, "bad ciphertext fixture length");

  require_success(plaintext, ciphertext, 0x40U, "0x40 static decrypt failed");
  require_success(plaintext, ciphertext, 0x60U, "0x60 static decrypt failed");
  require_success(plaintext, ciphertext, 0x90U, "0x90 static decrypt failed");

  auto inplace = command7_input(ciphertext, 0x90U);
  const auto inplace_result = kirk_command7_decrypt_static_to_buffer(
      inplace.data(), inplace.size(), block("00112233445566778899aabbccddeeff"),
      inplace.data(), 0x90U);
  require(inplace_result.status == KirkCommand7Status::Success,
          "in-place output rejected");
  require(std::equal(inplace.begin(), inplace.begin() + 0x90U, plaintext.begin()),
          "in-place output did not use exact source snapshot");

  require_status({}, KirkCommand7Status::SourceHeaderTooSmall,
                 KirkCommand7FailureKind::UnsupportedModelInput,
                 "empty source accepted");
  require_status({1U, 2U, 3U}, KirkCommand7Status::SourceHeaderTooSmall,
                 KirkCommand7FailureKind::UnsupportedModelInput,
                 "short header accepted");

  const auto invalid_mode = command7_input({}, 0U, 4U);
  const auto invalid_mode_result = kirk_command7_decrypt_static(
      invalid_mode, block("00112233445566778899aabbccddeeff"));
  require(invalid_mode_result.status == KirkCommand7Status::InvalidMode,
          "invalid mode did not take precedence over zero body");
  require(invalid_mode_result.failure_kind == KirkCommand7FailureKind::KirkResult,
          "invalid mode not reported as KIRK result");
  require(invalid_mode_result.kirk_result == kKirkCommand7InvalidMode,
          "invalid mode result code mismatch");

  const auto class_one = command7_input(ciphertext, 0x40U, 5U, 0U, 0U, 0x143U);
  const auto class_result = kirk_command7_decrypt_static(
      class_one, block("00112233445566778899aabbccddeeff"));
  require(class_result.status == KirkCommand7Status::InvalidMode,
          "nonzero command class did not report invalid mode");
  require(class_result.key_class == 1U, "wrong decoded class bits");
  require(class_result.seed == 0x43U, "class mutation changed seed decode");

  const auto zero_body = command7_input({}, 0U);
  const auto zero_result = kirk_command7_decrypt_static(
      zero_body, block("00112233445566778899aabbccddeeff"));
  require(zero_result.status == KirkCommand7Status::DataSizeZero,
          "zero body did not report data-size KIRK result");
  require(zero_result.failure_kind == KirkCommand7FailureKind::KirkResult,
          "zero body not reported as KIRK result");
  require(zero_result.kirk_result == kKirkCommand7DataSizeZero,
          "zero body result code mismatch");
  require(zero_result.output.empty(), "zero body produced output bytes");

  require_status(command7_input(ciphertext, 0x40U, 5U, 1U),
                 KirkCommand7Status::UnsupportedHeader,
                 KirkCommand7FailureKind::UnsupportedModelInput,
                 "unused word1 accepted");
  require_status(command7_input(ciphertext, 0x40U, 5U, 0U, 1U),
                 KirkCommand7Status::UnsupportedHeader,
                 KirkCommand7FailureKind::UnsupportedModelInput,
                 "unused word2 accepted");
  require_status(command7_input(ciphertext, 0x40U, 5U, 0U, 0U, 0x100043U),
                 KirkCommand7Status::UnsupportedHeader,
                 KirkCommand7FailureKind::UnsupportedModelInput,
                 "ignored control high bits accepted");
  require_status(command7_input(ciphertext, 0x40U, 5U, 0U, 0U, 0x44U),
                 KirkCommand7Status::UnsupportedSeed,
                 KirkCommand7FailureKind::UnsupportedModelInput,
                 "unreached seed accepted");
  require_status(command7_input(ciphertext, 0x50U),
                 KirkCommand7Status::UnsupportedBodySize,
                 KirkCommand7FailureKind::UnsupportedModelInput,
                 "unreached body size accepted");
  require_status(command7_input(
                     std::vector<std::uint8_t>(ciphertext.begin(),
                                               ciphertext.begin() + 0x8fU),
                     0x90U),
                 KirkCommand7Status::SourceBodyOutOfBounds,
                 KirkCommand7FailureKind::UnsupportedModelInput,
                 "truncated reached body accepted");

  auto small_output = command7_input(ciphertext, 0x40U);
  std::vector<std::uint8_t> output(0x3fU, 0xa5U);
  const auto before = output;
  const auto small_output_result = kirk_command7_decrypt_static_to_buffer(
      small_output.data(), small_output.size(),
      block("00112233445566778899aabbccddeeff"), output.data(), output.size());
  require(small_output_result.status == KirkCommand7Status::OutputBufferTooSmall,
          "undersized output accepted");
  require(small_output_result.failure_kind ==
              KirkCommand7FailureKind::UnsupportedModelInput,
          "undersized output reported as KIRK result");
  require(output == before, "undersized output rejection wrote bytes");

  const auto null_source_result = kirk_command7_decrypt_static(
      nullptr, 0x14U, block("00112233445566778899aabbccddeeff"));
  require(null_source_result.status == KirkCommand7Status::NullInput,
          "null source accepted");
  const auto null_output_result = kirk_command7_decrypt_static_to_buffer(
      small_output.data(), small_output.size(),
      block("00112233445566778899aabbccddeeff"), nullptr, 0x40U);
  require(null_output_result.status == KirkCommand7Status::NullInput,
          "null output accepted");
}
}  // namespace

int main() {
  try {
    run();
    std::cout << "KIRK command 7 static decrypt tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}