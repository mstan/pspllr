#include "kirk_personalization.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using psprecomp::crypto::AesBlock;
using psprecomp::crypto::KirkCommand8Status;
using psprecomp::crypto::decrypt_kirk_command8_personalized;
using psprecomp::crypto::derive_kirk_command8_seed1_key;

std::vector<std::uint8_t> bytes(const std::string& hex) {
  std::vector<std::uint8_t> result;
  result.reserve(hex.size() / 2U);
  for (std::size_t i = 0; i < hex.size(); i += 2U) {
    result.push_back(static_cast<std::uint8_t>(std::stoul(hex.substr(i, 2U), nullptr, 16)));
  }
  return result;
}

AesBlock block(const std::string& hex) {
  const auto data = bytes(hex);
  if (data.size() != 16U) throw std::runtime_error("invalid block fixture");
  AesBlock value{};
  std::copy(data.begin(), data.end(), value.begin());
  return value;
}

std::vector<std::uint8_t> command8_input(const std::vector<std::uint8_t>& body) {
  std::vector<std::uint8_t> input(0x14U, 0U);
  const auto put_le32 = [&input](std::size_t offset, std::uint32_t value) {
    input[offset] = static_cast<std::uint8_t>(value & 0xffU);
    input[offset + 1U] = static_cast<std::uint8_t>((value >> 8U) & 0xffU);
    input[offset + 2U] = static_cast<std::uint8_t>((value >> 16U) & 0xffU);
    input[offset + 3U] = static_cast<std::uint8_t>((value >> 24U) & 0xffU);
  };
  put_le32(0x00U, 5U);
  put_le32(0x04U, 0U);
  put_le32(0x08U, 0U);
  put_le32(0x0cU, 0x100U);
  put_le32(0x10U, 0xd0U);
  input.insert(input.end(), body.begin(), body.end());
  return input;
}

void require(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

void require_rejected(const std::vector<std::uint8_t>& input,
                      KirkCommand8Status expected_status,
                      const AesBlock& mesh1,
                      const AesBlock& mesh2,
                      const char* message) {
  const auto result = decrypt_kirk_command8_personalized(input, mesh1, mesh2);
  require(result.status == expected_status, message);
  require(result.output.empty(), "rejection produced output bytes");
}

void run() {
  // Generated with local OpenSSL 3.5.0:
  //   seed1_key = openssl enc -aes-128-ecb -nopad -nosalt -K mesh2(mesh1)
  //   ciphertext = openssl enc -aes-128-cbc -nopad -nosalt -K seed1_key -iv 0(body)
  const auto mesh1 = block("00112233445566778899aabbccddeeff");
  const auto mesh2 = block("0f0e0d0c0b0a09080706050403020100");
  const auto seed1_key = block("f59d7cbf08fc47375511e6d9eecb6804");
  const auto plaintext = bytes(
      "030a11181f262d343b424950575e656c"
      "737a81888f969da4abb2b9c0c7ced5dc"
      "e3eaf1f8ff060d141b222930373e454c"
      "535a61686f767d848b9299a0a7aeb5bc"
      "c3cad1d8dfe6edf4fb020910171e252c"
      "333a41484f565d646b727980878e959c"
      "a3aab1b8bfc6cdd4dbe2e9f0f7fe050c"
      "131a21282f363d444b525960676e757c"
      "838a91989fa6adb4bbc2c9d0d7dee5ec"
      "f3fa01080f161d242b323940474e555c"
      "636a71787f868d949ba2a9b0b7bec5cc"
      "d3dae1e8eff6fd040b121920272e353c"
      "434a51585f666d747b828990979ea5ac");
  const auto ciphertext = bytes(
      "4babe2ddff74fc46e7eaee375e02a511"
      "75fd79104a3dc6c7443d6765f41467aa"
      "ed10e5e8083e6f7ffa9824b90ffc7a00"
      "23ac0bf0b277b16b897366af81978a35"
      "e0ef2a4e14e6b8e659df731b02514a03"
      "ba4000c6e4d35a3d817217ddb0f3afed"
      "046c41bf2f24a806ee4bfd7c5f682700"
      "613e90ce96f8e9594f7fbcfab949093f"
      "82a100d0b7ffa67c0220bf465d71ff0c"
      "1c995b1dcc6f9b391c3897a7bf9767e8"
      "a123fc72d5bc127c90d2bc5d99d6f1"
      "a6a866627225c87004fbae8a89a44eb2"
      "13dfe5e8a264cbb207a2b83a2bca4853d8");

  require(plaintext.size() == 0xd0U, "plaintext fixture size");
  require(ciphertext.size() == 0xd0U, "ciphertext fixture size");
  require(derive_kirk_command8_seed1_key(mesh1, mesh2) == seed1_key,
          "seed-1 mesh derivation");

  const auto input = command8_input(ciphertext);
  const auto result = decrypt_kirk_command8_personalized(input, mesh1, mesh2);
  require(result.status == KirkCommand8Status::Success, "command 8 status");
  require(result.output == plaintext, "command 8 body plaintext");
  require(result.output.size() == 0xd0U, "command 8 output size");
  require(result.output.front() == plaintext.front(), "output offset 0 is body plaintext");
  require(result.output.front() != input.front(), "output contains header byte");

  std::vector<std::uint8_t> short_input = input;
  short_input.pop_back();
  require_rejected(short_input, KirkCommand8Status::UnsupportedInputSize,
                   mesh1, mesh2, "short command 8 input accepted");

  std::vector<std::uint8_t> long_input = input;
  long_input.push_back(0U);
  require_rejected(long_input, KirkCommand8Status::UnsupportedInputSize,
                   mesh1, mesh2, "wide command 8 input accepted");

  for (const auto mutation : {0x00U, 0x04U, 0x08U, 0x0cU, 0x10U}) {
    auto malformed = input;
    malformed[mutation] ^= 1U;
    require_rejected(malformed, KirkCommand8Status::UnsupportedHeader,
                     mesh1, mesh2, "malformed header accepted");
  }

  const auto zero_mesh_result = decrypt_kirk_command8_personalized(
      input, AesBlock{}, AesBlock{});
  require(zero_mesh_result.status == KirkCommand8Status::Success,
          "explicit zero mesh status");
  require(zero_mesh_result.output != plaintext,
          "zero mesh shortcut matched personalized vector");
}
}  // namespace

int main() {
  try {
    run();
    std::cout << "KIRK command 8 personalization tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
