#include "aes128.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using psprecomp::crypto::Aes128;
using psprecomp::crypto::AesBlock;

std::vector<std::uint8_t> bytes(const std::string& hex) {
  std::vector<std::uint8_t> result;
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
  // FIPS 197 AES-128 example; decryption is checked against an independent
  // ciphertext, not merely against this implementation's encryption output.
  const Aes128 cipher(block("000102030405060708090a0b0c0d0e0f"));
  const auto plaintext = block("00112233445566778899aabbccddeeff");
  const auto ciphertext = block("69c4e0d86a7b0430d8cdb78070b4c55a");
  require(cipher.encrypt(plaintext) == ciphertext, "FIPS AES encryption");
  require(cipher.decrypt(ciphertext) == plaintext, "FIPS AES decryption");
  const Aes128 zero(AesBlock{});
  require(zero.encrypt(AesBlock{}) == block("66e94bd4ef8a2c3b884cfa59ca342b2e"),
          "AES zero key/plaintext known answer");

  // NIST SP 800-38A F.2.1/F.2.2: four blocks, nonzero IV, CBC chaining.
  const Aes128 cbc(block("2b7e151628aed2a6abf7158809cf4f3c"));
  const auto iv = block("000102030405060708090a0b0c0d0e0f");
  const auto input = bytes("6bc1bee22e409f96e93d7e117393172a"
                           "ae2d8a571e03ac9c9eb76fac45af8e51"
                           "30c81c46a35ce411e5fbc1191a0a52ef"
                           "f69f2445df4f9b17ad2b417be66c3710");
  const auto expected = bytes("7649abac8119b246cee98e9b12e9197d"
                              "5086cb9b507219ee95db113a917678b2"
                              "73bed6b8e3c1743b7116e69e22229516"
                              "3ff1caa1681fac09120eca307586e1a7");
  require(cbc.encrypt_cbc(input, iv) == expected, "NIST CBC encryption");
  require(cbc.decrypt_cbc(expected, iv) == input, "NIST CBC decryption");
  require(cbc.encrypt_cbc({}, iv).empty() && cbc.decrypt_cbc({}, iv).empty(),
          "empty CBC primitive input");
  for (const auto size : {1U, 15U, 17U, 31U}) {
    const std::vector<std::uint8_t> partial(size, 0U);
    bool encrypt_rejected = false;
    bool decrypt_rejected = false;
    try { (void)cbc.encrypt_cbc(partial, iv); }
    catch (const std::invalid_argument&) { encrypt_rejected = true; }
    try { (void)cbc.decrypt_cbc(partial, iv); }
    catch (const std::invalid_argument&) { decrypt_rejected = true; }
    require(encrypt_rejected && decrypt_rejected, "partial block silently padded");
  }
}
}  // namespace

int main() {
  try {
    run();
    std::cout << "AES-128 known-answer tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
