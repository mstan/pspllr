#include "aes_cmac.hpp"

#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

namespace {
using psprecomp::crypto::AesBlock;
using psprecomp::crypto::aes128_cmac;
using psprecomp::crypto::aes128_cmac_subkeys;

std::vector<std::uint8_t> bytes(const std::string& hex) {
  std::vector<std::uint8_t> result;
  if ((hex.size() % 2U) != 0U) throw std::runtime_error("odd test hex length");
  for (std::size_t i = 0; i < hex.size(); i += 2U) {
    result.push_back(static_cast<std::uint8_t>(std::stoul(hex.substr(i, 2U), nullptr, 16)));
  }
  return result;
}

AesBlock block(const std::string& hex) {
  const auto data = bytes(hex);
  if (data.size() != 16U) throw std::runtime_error("invalid test block");
  AesBlock value{};
  std::copy(data.begin(), data.end(), value.begin());
  return value;
}

void require(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

void run() {
  const auto key = block("2b7e151628aed2a6abf7158809cf4f3c");
  const auto subkeys = aes128_cmac_subkeys(key);
  require(subkeys.k1 == block("fbeed618357133667c85e08f7236a8de"),
          "NIST CMAC subkey K1");
  require(subkeys.k2 == block("f7ddac306ae266ccf90bc11ee46d513b"),
          "NIST CMAC subkey K2 reduction/carry");

  // NIST SP 800-38B Appendix D, AES-128 examples.
  const auto block1 = bytes("6bc1bee22e409f96e93d7e117393172a");
  const auto block2 = bytes("ae2d8a571e03ac9c9eb76fac45af8e51");
  const auto block3 = bytes("30c81c46a35ce411");
  const auto block4 = bytes("30c81c46a35ce411e5fbc1191a0a52ef"
                            "f69f2445df4f9b17ad2b417be66c3710");

  const std::vector<std::uint8_t> empty;
  require(aes128_cmac(key, empty) == block("bb1d6929e95937287fa37d129b756746"),
          "NIST CMAC example 1 empty input");
  require(aes128_cmac(key, block1) == block("070a16b46b4d4144f79bdd9dd04a287c"),
          "NIST CMAC example 2 one complete block");

  auto forty = block1;
  forty.insert(forty.end(), block2.begin(), block2.end());
  forty.insert(forty.end(), block3.begin(), block3.end());
  const auto forty_before = forty;
  require(aes128_cmac(key, forty) == block("dfa66747de9ae63030ca32611497c827"),
          "NIST CMAC example 3 partial final block");
  require(forty == forty_before, "AES-CMAC mutated vector input");

  auto sixty_four = block1;
  sixty_four.insert(sixty_four.end(), block2.begin(), block2.end());
  sixty_four.insert(sixty_four.end(), block4.begin(), block4.end());
  require(aes128_cmac(key, sixty_four) == block("51f0bebf7e3b9d92fc49741779363cfe"),
          "NIST CMAC example 4 complete final block");

  require(aes128_cmac(key, nullptr, 0U) == block("bb1d6929e95937287fa37d129b756746"),
          "AES-CMAC null pointer allowed only for empty input");
  bool rejected_null = false;
  try {
    (void)aes128_cmac(key, nullptr, 1U);
  } catch (const std::invalid_argument&) {
    rejected_null = true;
  }
  require(rejected_null, "AES-CMAC admitted non-empty null input");

  bool rejected_oversized = false;
  std::uint8_t one_byte = 0U;
  try {
    (void)aes128_cmac(key, &one_byte, std::numeric_limits<std::size_t>::max());
  } catch (const std::length_error&) {
    rejected_oversized = true;
  }
  require(rejected_oversized, "AES-CMAC admitted pointer-overflow-sized input");
}
}  // namespace

int main() {
  try {
    run();
    std::cout << "AES-CMAC NIST tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
