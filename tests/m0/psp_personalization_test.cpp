#include "psp_personalization.hpp"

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
using psprecomp::crypto::PspWrapperPersonalizationParams;
using psprecomp::crypto::PspWrapperPersonalizationStatus;
using psprecomp::crypto::decrypt_kirk_command8_personalized;
using psprecomp::crypto::personalize_psp_wrapper_for_kirk_command8;

std::vector<std::uint8_t> bytes(const std::string& hex) {
  std::vector<std::uint8_t> result;
  result.reserve(hex.size() / 2U);
  for (std::size_t i = 0; i < hex.size(); i += 2U) {
    result.push_back(static_cast<std::uint8_t>(
        std::stoul(hex.substr(i, 2U), nullptr, 16)));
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

void xor_repeating(std::vector<std::uint8_t>& data, const AesBlock& key) {
  for (std::size_t i = 0; i < data.size(); ++i) {
    data[i] = static_cast<std::uint8_t>(data[i] ^ key[i & 0x0fU]);
  }
}

std::vector<std::uint8_t> synthetic_raw_wrapper(const char* magic = "~PSP") {
  std::vector<std::uint8_t> raw(0x180U);
  for (std::size_t i = 0; i < raw.size(); ++i) {
    raw[i] = static_cast<std::uint8_t>((i * 17U + 3U) & 0xffU);
  }
  raw[0] = static_cast<std::uint8_t>(magic[0]);
  raw[1] = static_cast<std::uint8_t>(magic[1]);
  raw[2] = static_cast<std::uint8_t>(magic[2]);
  raw[3] = static_cast<std::uint8_t>(magic[3]);
  return raw;
}

PspWrapperPersonalizationParams synthetic_params() {
  PspWrapperPersonalizationParams params{};
  params.mesh1 = block("00112233445566778899aabbccddeeff");
  params.mesh2 = block("0f0e0d0c0b0a09080706050403020100");
  params.xor0 = block("000102030405060708090a0b0c0d0e0f");
  params.xor1 = block("f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff");
  return params;
}

std::vector<std::uint8_t> inverse_firmware_permutation(
    const std::vector<std::uint8_t>& personalized,
    const PspWrapperPersonalizationParams& params) {
  std::vector<std::uint8_t> body(personalized.begin() + 0x80,
                                 personalized.begin() + 0x150);
  xor_repeating(body, params.xor1);
  const auto kirk = decrypt_kirk_command8_personalized(
      command8_input(body), params.mesh1, params.mesh2);
  if (kirk.status != KirkCommand8Status::Success) {
    throw std::runtime_error("command 8 inverse rejected personalized body");
  }
  body = kirk.output;
  xor_repeating(body, params.xor0);

  std::vector<std::uint8_t> restored = personalized;
  std::copy(body.begin() + 0x40, body.end(), restored.begin() + 0x80);
  std::copy(body.begin(), body.begin() + 0x40, restored.begin() + 0x110);
  return restored;
}

void require(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

void run() {
  const auto params = synthetic_params();
  const auto raw = synthetic_raw_wrapper();
  const auto raw_before = raw;

  const auto result = personalize_psp_wrapper_for_kirk_command8(raw, params);
  require(result.status == PspWrapperPersonalizationStatus::Success,
          "personalization status");
  require(raw == raw_before, "raw input was mutated");
  require(result.output.size() == raw.size(), "output size changed");

  const auto expected_region = bytes(
      "25563874d25646eff22ff1af149ff160"
      "1599853a33582e8fd20009d8e24498ab"
      "3a618b9476602d55957f6e51b8695d644"
      "440409441536abf6ef2ba915ced015e7dc"
      "e175ee298c748097c7c0ec6480e8cd7f"
      "893dcbeb8cc161a28c7a3445c2164a05"
      "ae2694ba36e997c9f6cdfbcad5e9c454"
      "ebd520c91f4c08d5f38b60e37c817caf"
      "f884e026a538bfd235f939b9dbd8eec02"
      "1cad3788a06f1d897a1ae9449efb0b62"
      "3203b2519ab3d7c981f23de81f728150"
      "c0ecc8926250ad7c52aef2e14821213b"
      "2d5773394a60b8364cb0cad8378d");
  require(expected_region.size() == 0xd0U, "expected region size");
  require(std::equal(expected_region.begin(), expected_region.end(),
                     result.output.begin() + 0x80),
          "OpenSSL forward-personalization vector");

  require(std::equal(raw.begin(), raw.begin() + 0x80, result.output.begin()),
          "prefix outside personalized range changed");
  require(std::equal(raw.begin() + 0x150, raw.end(),
                     result.output.begin() + 0x150),
          "suffix outside personalized range changed");
  require(!std::equal(raw.begin() + 0x80, raw.begin() + 0x150,
                      result.output.begin() + 0x80),
          "personalized header range did not change");

  const auto restored = inverse_firmware_permutation(result.output, params);
  require(restored == raw, "command 8 inverse did not restore raw wrapper");

  const auto direct_unsign = inverse_firmware_permutation(raw, params);
  require(direct_unsign != raw,
          "direct command 8 inverse on raw wrapper should change bytes");

  const auto sce = personalize_psp_wrapper_for_kirk_command8(
      synthetic_raw_wrapper("~SCE"), params);
  require(sce.status == PspWrapperPersonalizationStatus::UnsupportedWrapperClass,
          "~SCE wrapper accepted");
  require(sce.output.empty(), "~SCE wrapper produced output");

  std::vector<std::uint8_t> short_input(0x14fU, 0U);
  short_input[0] = '~';
  short_input[1] = 'P';
  short_input[2] = 'S';
  short_input[3] = 'P';
  const auto short_result = personalize_psp_wrapper_for_kirk_command8(
      short_input, params);
  require(short_result.status == PspWrapperPersonalizationStatus::UnsupportedInputSize,
          "short wrapper accepted");
  require(short_result.output.empty(), "short wrapper produced output");

  auto bad_magic = raw;
  bad_magic[0] = 'E';
  bad_magic[1] = 'L';
  bad_magic[2] = 'F';
  bad_magic[3] = 0x7fU;
  const auto bad_magic_result = personalize_psp_wrapper_for_kirk_command8(
      bad_magic, params);
  require(bad_magic_result.status ==
              PspWrapperPersonalizationStatus::UnsupportedWrapperClass,
          "unsupported wrapper magic accepted");
  require(bad_magic_result.output.empty(), "bad magic produced output");
}
}  // namespace

int main() {
  try {
    run();
    std::cout << "PSP wrapper personalization tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
