#include "sha1.hpp"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using psprecomp::crypto::Sha1;
using psprecomp::crypto::sha1;

std::vector<std::uint8_t> bytes(const std::string& hex) {
  std::vector<std::uint8_t> result;
  result.reserve(hex.size() / 2U);
  for (std::size_t i = 0; i < hex.size(); i += 2U) {
    result.push_back(static_cast<std::uint8_t>(
        std::stoul(hex.substr(i, 2U), nullptr, 16)));
  }
  return result;
}

std::vector<std::uint8_t> affine_bytes(const std::size_t size) {
  std::vector<std::uint8_t> result(size);
  for (std::size_t i = 0U; i < result.size(); ++i) {
    result[i] = static_cast<std::uint8_t>((i * 17U + 3U) & 0xffU);
  }
  return result;
}

std::vector<std::uint8_t> xorshift_bytes(std::uint32_t seed,
                                         const std::size_t size) {
  std::vector<std::uint8_t> result(size);
  auto value = seed;
  for (auto& byte : result) {
    value ^= value << 13U;
    value ^= value >> 17U;
    value ^= value << 5U;
    byte = static_cast<std::uint8_t>(value & 0xffU);
  }
  return result;
}

void require(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

void require_sha1(const std::vector<std::uint8_t>& input,
                  const std::string& expected,
                  const char* message) {
  require(sha1(input).lower_hex() == expected, message);
}

void run() {
  // NIST FIPS 180-4 examples and independent Python hashlib vectors.
  require(sha1(nullptr, 0U).lower_hex() ==
              "da39a3ee5e6b4b0d3255bfef95601890afd80709",
          "empty SHA-1 known answer");
  require_sha1(bytes("616263"),
               "a9993e364706816aba3e25717850c26c9cd0d89d",
               "abc SHA-1 known answer");
  require_sha1(bytes("616263646263646563646566646566676566676866676869"
                     "6768696a68696a6b696a6b6c6a6b6c6d6b6c6d6e6c6d"
                     "6e6f6d6e6f706e6f7071"),
               "84983e441c3bd26ebaae4aa1f95129e5e54670f1",
               "multi-block SHA-1 known answer");

  require_sha1(affine_bytes(55U),
               "f73c8d6106f507727dfabeca4a33e7be30b1665a",
               "55-byte padding boundary");
  require_sha1(affine_bytes(56U),
               "bdf6a95c468c8db7a2df1894a903509d6a9b5a76",
               "56-byte padding boundary");
  require_sha1(affine_bytes(63U),
               "d1b77ad85ad073ecd8e42a56e591bef12e52e9d1",
               "63-byte padding boundary");
  require_sha1(affine_bytes(64U),
               "a7fa1da9f3be3ffb96bbf6c65f23b5287ebb469b",
               "64-byte padding boundary");
  require_sha1(affine_bytes(65U),
               "0ef22902614c4f3a5a7b66fe00f7c8184a2bc334",
               "65-byte padding boundary");

  require_sha1(xorshift_bytes(0x6d5a56b1U, 1U),
               "fa138ae356d35c8d77083c406a5be73745643aae",
               "seeded random 1-byte vector");
  require_sha1(xorshift_bytes(0x0b91d06aU, 31U),
               "c50eb4da3a480d9cc26fd06ea70e92c4b07aca54",
               "seeded random 31-byte vector");
  require_sha1(xorshift_bytes(0xa9c94a23U, 257U),
               "754c7e66bd3fab230f55ec761aa862a1dfc528bf",
               "seeded random 257-byte vector");
  require_sha1(xorshift_bytes(0x4800c3dcU, 4097U),
               "dc01ea789aeaf3a3be5db9aa296e9e20190d9b56",
               "seeded random 4097-byte vector");

  Sha1 incremental;
  const auto prefix = bytes("61626364");
  const auto suffix = bytes("6263646563646566646566676566676866676869"
                            "6768696a68696a6b696a6b6c6a6b6c6d6b6c6d"
                            "6e6c6d6e6f6d6e6f706e6f7071");
  incremental.update(prefix);
  incremental.update(suffix.data(), suffix.size());
  require(incremental.finish().lower_hex() ==
              "84983e441c3bd26ebaae4aa1f95129e5e54670f1",
          "incremental SHA-1 update");

  bool null_rejected = false;
  try {
    (void)sha1(nullptr, 1U);
  } catch (const std::invalid_argument&) {
    null_rejected = true;
  }
  require(null_rejected, "nonzero null SHA-1 input accepted");
}
}  // namespace

int main() {
  try {
    run();
    std::cout << "SHA-1 known-answer tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
