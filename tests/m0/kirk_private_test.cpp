#include "kirk_private.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using psprecomp::crypto::AesBlock;
using psprecomp::crypto::KirkCommand1FailureKind;
using psprecomp::crypto::KirkCommand1Status;
using psprecomp::crypto::kKirkCommand1DataSigInvalid;
using psprecomp::crypto::kKirkCommand1DataSizeZero;
using psprecomp::crypto::kKirkCommand1HeaderSigInvalid;
using psprecomp::crypto::kKirkCommand1InvalidMode;
using psprecomp::crypto::kKirkCommand1OperationSuccess;
using psprecomp::crypto::kirk_command1_decrypt_private_cmac;

std::vector<std::uint8_t> bytes(const std::string& hex) {
  std::vector<std::uint8_t> result;
  if ((hex.size() % 2U) != 0U) throw std::runtime_error("odd hex length");
  for (std::size_t i = 0; i < hex.size(); i += 2U) {
    result.push_back(static_cast<std::uint8_t>(
        std::stoul(hex.substr(i, 2U), nullptr, 16)));
  }
  return result;
}

AesBlock block(const std::string& hex) {
  const auto data = bytes(hex);
  if (data.size() != 16U) throw std::runtime_error("bad AES block fixture");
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

void require(const bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

void require_status(const std::vector<std::uint8_t>& source,
                    const AesBlock& key,
                    const KirkCommand1Status status,
                    const KirkCommand1FailureKind failure_kind,
                    const std::uint32_t kirk_result,
                    const char* message) {
  const auto result = kirk_command1_decrypt_private_cmac(source, key);
  require(result.status == status, message);
  require(result.failure_kind == failure_kind, "wrong failure kind");
  require(result.kirk_result == kirk_result, "wrong KIRK result code");
  require(result.output.empty(), "failure produced output bytes");
}

std::vector<std::uint8_t> source17() {
  return bytes(
      "7e0e2ac3b2da92a206e9b8bd917e4cc3e9801405514c796a21e1c53b4c75cc6c"
      "add7d6c0b05d70a1c455ae3e87fdd1286214cd339e3ce91beadefea0e63fe70e"
      "7196bbe0052a4f7499bee3082d52779cc1e60b30557a9fc4e90e33587da2c7ec"
      "010000000000000000000000cdf2173c110000008000000089aed3f81d42678c"
      "b1d6fb20456a8fb4d9fe23486d92b7dc01264b7095badf04294e7398bde2072c"
      "51769bc0e50a2f54799ec3e80d32577ca1c6eb10355a7fa4c9ee13385d82a7cc"
      "f1163b6085aacff4193e6388add2f71c41668bb0d5fa1f44698eb3d8fd22476c"
      "91b6db00254a6f94b9de03284d7297bce1062b50759abfe4092e53789dc2e70c"
      "31567ba0c5ea0f34597ea3c8ed12375c7bbbf54a38c6bf07830ddde48f9f0a54"
      "0632cba094813aed59516a813af186eb");
}

std::vector<std::uint8_t> output17() {
  return bytes(
      "94b9de03284d7297bce1062b50759abfe4");
}

std::vector<std::uint8_t> source31() {
  return bytes(
      "7e0e2ac3b2da92a206e9b8bd917e4cc3e9801405514c796a21e1c53b4c75cc6c"
      "017d9c6a6a15a16b02337376ff965388c9b6682889df1476db73b40cef6e5517"
      "93b8dd02274c7196bbe0052a4f7499bee3082d52779cc1e60b30557a9fc4e90e"
      "010000000000000000000000ef14395e1f00000080000000abd0f51a3f6489ae"
      "d3f81d42678cb1d6fb20456a8fb4d9fe23486d92b7dc01264b7095badf04294e"
      "7398bde2072c51769bc0e50a2f54799ec3e80d32577ca1c6eb10355a7fa4c9ee"
      "13385d82a7ccf1163b6085aacff4193e6388add2f71c41668bb0d5fa1f44698e"
      "b3d8fd22476c91b6db00254a6f94b9de03284d7297bce1062b50759abfe4092e"
      "53789dc2e70c31567ba0c5ea0f34597e31e9e61052593e646ca47e0f4c06ba73"
      "701ccadd192aa6ef0086fbe835427464");
}

std::vector<std::uint8_t> output31() {
  return bytes(
      "f61b40658aafd4f91e43688db2d7fc21466b90b5daff24496e93b8dd02274c");
}

void require_success(const std::vector<std::uint8_t>& source,
                     const std::vector<std::uint8_t>& expected,
                     const std::uint32_t expected_size,
                     const char* message) {
  const auto key = block("00112233445566778899aabbccddeeff");
  const auto key_before = key;
  const auto source_before = source;
  const auto result = kirk_command1_decrypt_private_cmac(source, key);
  require(result.status == KirkCommand1Status::Success, message);
  require(result.failure_kind == KirkCommand1FailureKind::None,
          "success marked as failure");
  require(result.kirk_result == kKirkCommand1OperationSuccess,
          "wrong success KIRK result");
  require(result.mode == 1U, "wrong decoded mode");
  require(result.sign_mode == 0U, "wrong decoded sign mode");
  require(result.wipe_flag == 0U, "wrong decoded wipe flag");
  require(result.body_size == expected_size, "wrong decoded body size");
  require(result.data_offset == 0x80U, "wrong decoded data offset");
  require(result.output == expected, "wrong decrypted body output");
  require(source == source_before, "CMD1 helper mutated source input");
  require(key == key_before, "CMD1 helper mutated AES key input");
}

void run() {
  // Fixture provenance: generated with OpenSSL 3.5.0 using AES-128-CBC with a
  // zero IV and CMAC over synthetic buffers. The fixture embeds no firmware
  // bytes, firmware keys, or GPL-derived oracle output.
  const auto key = block("00112233445566778899aabbccddeeff");
  const auto valid17 = source17();
  const auto valid31 = source31();

  require_success(valid17, output17(), 17U, "17-byte partial body decrypt failed");
  require_success(valid31, output31(), 31U, "31-byte partial body decrypt failed");

  auto bad_mode = valid17;
  write_le32(bad_mode, 0x60U, 2U);
  require_status(bad_mode, key, KirkCommand1Status::InvalidMode,
                 KirkCommand1FailureKind::KirkResult,
                 kKirkCommand1InvalidMode, "bad mode accepted");

  auto zero_body = valid17;
  write_le32(zero_body, 0x70U, 0U);
  require_status(zero_body, key, KirkCommand1Status::DataSizeZero,
                 KirkCommand1FailureKind::KirkResult,
                 kKirkCommand1DataSizeZero, "zero body accepted");

  auto sign_mode = valid17;
  write_le32(sign_mode, 0x64U, 1U);
  require_status(sign_mode, key, KirkCommand1Status::UnsupportedFlags,
                 KirkCommand1FailureKind::UnsupportedModelInput, 0U,
                 "nonzero sign mode accepted");

  auto wipe_flag = valid17;
  write_le32(wipe_flag, 0x68U, 1U);
  require_status(wipe_flag, key, KirkCommand1Status::UnsupportedFlags,
                 KirkCommand1FailureKind::UnsupportedModelInput, 0U,
                 "nonzero wipe flag accepted");

  auto unaligned_offset = valid17;
  write_le32(unaligned_offset, 0x74U, 0x81U);
  require_status(unaligned_offset, key, KirkCommand1Status::UnsupportedDataOffset,
                 KirkCommand1FailureKind::UnsupportedModelInput, 0U,
                 "unaligned data offset accepted");

  auto header_tamper = valid17;
  header_tamper[0x6cU] ^= 0x40U;
  require_status(header_tamper, key, KirkCommand1Status::HeaderCmacMismatch,
                 KirkCommand1FailureKind::KirkResult,
                 kKirkCommand1HeaderSigInvalid,
                 "header CMAC tamper accepted");

  auto body_tamper = valid17;
  body_tamper[0x90U] ^= 0x80U;
  require_status(body_tamper, key, KirkCommand1Status::BodyCmacMismatch,
                 KirkCommand1FailureKind::KirkResult,
                 kKirkCommand1DataSigInvalid, "body CMAC tamper accepted");

  require_status(
      std::vector<std::uint8_t>(valid17.begin(), valid17.begin() + 0x8fU),
      key, KirkCommand1Status::SourceHeaderTooSmall,
      KirkCommand1FailureKind::UnsupportedModelInput, 0U,
      "short private header accepted");
  require_status(std::vector<std::uint8_t>(valid17.begin(), valid17.end() - 1),
                 key, KirkCommand1Status::SourceBodyOutOfBounds,
                 KirkCommand1FailureKind::UnsupportedModelInput, 0U,
                 "truncated cipher/CMAC span accepted");

  auto huge_span = valid17;
  write_le32(huge_span, 0x70U, 0xfffffff0U);
  write_le32(huge_span, 0x74U, 0xfffffff0U);
  require_status(huge_span, key, KirkCommand1Status::SourceBodyOutOfBounds,
                 KirkCommand1FailureKind::UnsupportedModelInput, 0U,
                 "overflow-sized source span accepted");

  const auto null_source_result = kirk_command1_decrypt_private_cmac(
      nullptr, 0x90U, key);
  require(null_source_result.status == KirkCommand1Status::NullInput,
          "null source accepted");
}
}  // namespace

int main() {
  try {
    run();
    std::cout << "KIRK command 1 private CMAC tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
