#include "ec160.hpp"

#include "sha256.hpp"

#include <array>
#include <vector>
#include <optional>

namespace psprecomp::crypto {
namespace {

using LimbArray = std::array<std::uint32_t, 5>;

struct UInt160 final {
  LimbArray limbs{};
};

struct Point final {
  UInt160 x{};
  UInt160 y{};
  bool infinity{true};
};

constexpr UInt160 kZero{};
constexpr UInt160 kOne{{1U, 0U, 0U, 0U, 0U}};

// Public KIRK command 17 curve, from uOFW src/kirk/kirk-rom.c
// ecc_set_public_curve assignments at lines 1562-1591. The comments in that
// source swap p/n names; the hardware assignment order below is corroborated
// by the generator being on-curve and n*G being infinity.
constexpr UInt160 kP{{0xffffffffU, 0xffffffffU, 0x00000001U, 0xffffffffU,
                      0xffffffffU}};
constexpr UInt160 kA{{0xfffffffcU, 0xffffffffU, 0x00000001U, 0xffffffffU,
                      0xffffffffU}};
constexpr UInt160 kB{{0xbb9e0f0bU, 0x9a321fccU, 0x1d3ce33bU, 0x3418029cU,
                      0xa68bedc3U}};
constexpr UInt160 kN{{0x944f2127U, 0x3c523e63U, 0xffffb5aeU, 0xfffffffeU,
                      0xffffffffU}};
constexpr Point kGenerator{{{0xd5afde2cU, 0x7bc0a1f6U, 0xdf64e243U,
                             0x6487fd8fU, 0x128ec425U}},
                           {{0xac5f4adfU, 0xdbc379d5U, 0x60425524U,
                             0xb1db0012U, 0x5958557eU}},
                           false};

int compare(const UInt160& left, const UInt160& right) noexcept {
  for (std::size_t index = left.limbs.size(); index > 0U; --index) {
    const auto limb = index - 1U;
    if (left.limbs[limb] < right.limbs[limb]) return -1;
    if (left.limbs[limb] > right.limbs[limb]) return 1;
  }
  return 0;
}

bool equal(const UInt160& left, const UInt160& right) noexcept {
  return left.limbs == right.limbs;
}

bool is_zero(const UInt160& value) noexcept { return equal(value, kZero); }

UInt160 from_be_bytes(const Ec160Bytes& bytes) noexcept {
  UInt160 value;
  for (std::size_t limb = 0U; limb < value.limbs.size(); ++limb) {
    const auto offset = (value.limbs.size() - 1U - limb) * 4U;
    value.limbs[limb] =
        (static_cast<std::uint32_t>(bytes[offset]) << 24U) |
        (static_cast<std::uint32_t>(bytes[offset + 1U]) << 16U) |
        (static_cast<std::uint32_t>(bytes[offset + 2U]) << 8U) |
        static_cast<std::uint32_t>(bytes[offset + 3U]);
  }
  return value;
}

UInt160 add_raw(const UInt160& left, const UInt160& right,
                bool& carry) noexcept {
  UInt160 result;
  std::uint64_t next = 0U;
  for (std::size_t limb = 0U; limb < result.limbs.size(); ++limb) {
    next += static_cast<std::uint64_t>(left.limbs[limb]) + right.limbs[limb];
    result.limbs[limb] = static_cast<std::uint32_t>(next);
    next >>= 32U;
  }
  carry = next != 0U;
  return result;
}

UInt160 sub_raw(const UInt160& left, const UInt160& right) noexcept {
  UInt160 result;
  std::uint64_t borrow = 0U;
  for (std::size_t limb = 0U; limb < result.limbs.size(); ++limb) {
    const auto minuend = static_cast<std::uint64_t>(left.limbs[limb]);
    const auto subtrahend = static_cast<std::uint64_t>(right.limbs[limb]) + borrow;
    if (minuend >= subtrahend) {
      result.limbs[limb] = static_cast<std::uint32_t>(minuend - subtrahend);
      borrow = 0U;
    } else {
      result.limbs[limb] = static_cast<std::uint32_t>(
          (std::uint64_t{1U} << 32U) + minuend - subtrahend);
      borrow = 1U;
    }
  }
  return result;
}

UInt160 reduce_once(UInt160 value, const UInt160& modulus) noexcept {
  if (compare(value, modulus) >= 0) value = sub_raw(value, modulus);
  return value;
}

UInt160 add_mod(const UInt160& left, const UInt160& right,
                const UInt160& modulus) noexcept {
  bool carry = false;
  auto result = add_raw(left, right, carry);
  if (carry || compare(result, modulus) >= 0) {
    result = sub_raw(result, modulus);
  }
  return result;
}

UInt160 sub_mod(const UInt160& left, const UInt160& right,
                const UInt160& modulus) noexcept {
  if (compare(left, right) >= 0) return sub_raw(left, right);
  const auto delta = sub_raw(right, left);
  if (is_zero(delta)) return kZero;
  return sub_raw(modulus, delta);
}

bool bit_at(const UInt160& value, const unsigned int bit) noexcept {
  return ((value.limbs[bit / 32U] >> (bit % 32U)) & 1U) != 0U;
}

UInt160 mul_mod(UInt160 left, UInt160 right, const UInt160& modulus) noexcept {
  left = reduce_once(left, modulus);
  right = reduce_once(right, modulus);
  UInt160 result;
  auto addend = left;
  for (unsigned int bit = 0U; bit < 160U; ++bit) {
    if (bit_at(right, bit)) result = add_mod(result, addend, modulus);
    addend = add_mod(addend, addend, modulus);
  }
  return result;
}

UInt160 pow_mod(UInt160 base, const UInt160& exponent,
                const UInt160& modulus) noexcept {
  UInt160 result = kOne;
  base = reduce_once(base, modulus);
  for (unsigned int bit = 0U; bit < 160U; ++bit) {
    if (bit_at(exponent, bit)) result = mul_mod(result, base, modulus);
    base = mul_mod(base, base, modulus);
  }
  return result;
}

std::optional<UInt160> inverse_mod(const UInt160& value,
                                   const UInt160& modulus) noexcept {
  if (is_zero(value)) return std::nullopt;
  const auto exponent = sub_raw(modulus, UInt160{{2U, 0U, 0U, 0U, 0U}});
  return pow_mod(value, exponent, modulus);
}

UInt160 square_mod(const UInt160& value, const UInt160& modulus) noexcept {
  return mul_mod(value, value, modulus);
}

bool is_on_curve(const Point& point) noexcept {
  if (point.infinity) return false;
  const auto left = square_mod(point.y, kP);
  const auto x2 = square_mod(point.x, kP);
  const auto x3 = mul_mod(x2, point.x, kP);
  const auto ax = mul_mod(kA, point.x, kP);
  const auto right = add_mod(add_mod(x3, ax, kP), kB, kP);
  return equal(left, right);
}

Point add_points(const Point& left, const Point& right) noexcept {
  if (left.infinity) return right;
  if (right.infinity) return left;
  if (equal(left.x, right.x)) {
    if (is_zero(add_mod(left.y, right.y, kP))) return Point{};
    const auto denominator = add_mod(left.y, left.y, kP);
    const auto inverse = inverse_mod(denominator, kP);
    if (!inverse.has_value()) return Point{};
    const auto x2 = square_mod(left.x, kP);
    const auto numerator = add_mod(add_mod(x2, x2, kP), x2, kP);
    const auto slope = mul_mod(add_mod(numerator, kA, kP), *inverse, kP);
    const auto slope2 = square_mod(slope, kP);
    const auto x3 = sub_mod(sub_mod(slope2, left.x, kP), right.x, kP);
    const auto y3 = sub_mod(mul_mod(slope, sub_mod(left.x, x3, kP), kP),
                            left.y, kP);
    return Point{x3, y3, false};
  }

  const auto denominator = sub_mod(right.x, left.x, kP);
  const auto inverse = inverse_mod(denominator, kP);
  if (!inverse.has_value()) return Point{};
  const auto numerator = sub_mod(right.y, left.y, kP);
  const auto slope = mul_mod(numerator, *inverse, kP);
  const auto slope2 = square_mod(slope, kP);
  const auto x3 = sub_mod(sub_mod(slope2, left.x, kP), right.x, kP);
  const auto y3 = sub_mod(mul_mod(slope, sub_mod(left.x, x3, kP), kP), left.y,
                          kP);
  return Point{x3, y3, false};
}

Point mul_point(UInt160 scalar, Point point) noexcept {
  Point result;
  for (unsigned int bit = 0U; bit < 160U; ++bit) {
    if (bit_at(scalar, bit)) result = add_points(result, point);
    point = add_points(point, point);
  }
  return result;
}

void append_be32(std::vector<std::uint8_t>& output, const std::uint32_t value) {
  output.push_back(static_cast<std::uint8_t>(value >> 24U));
  output.push_back(static_cast<std::uint8_t>(value >> 16U));
  output.push_back(static_cast<std::uint8_t>(value >> 8U));
  output.push_back(static_cast<std::uint8_t>(value));
}

void append_be160(std::vector<std::uint8_t>& output, const UInt160& value) {
  for (std::size_t index = value.limbs.size(); index > 0U; --index) {
    append_be32(output, value.limbs[index - 1U]);
  }
}

UInt160 normalize_mod(UInt160 value, const UInt160& modulus) noexcept {
  while (compare(value, modulus) >= 0) value = sub_raw(value, modulus);
  return value;
}

}  // namespace

std::string psp_public_curve_parameter_sha256() {
  std::vector<std::uint8_t> parameters;
  parameters.reserve(120U);
  append_be160(parameters, kP);
  append_be160(parameters, kA);
  append_be160(parameters, kB);
  append_be160(parameters, kN);
  append_be160(parameters, kGenerator.x);
  append_be160(parameters, kGenerator.y);
  return sha256(parameters).lower_hex();
}

Ec160VerifyResult verify_psp_public_curve_ecdsa(
    const Ec160EcdsaInput& input) noexcept {
  const Point public_key{from_be_bytes(input.public_key_x),
                         from_be_bytes(input.public_key_y), false};
  if (is_zero(public_key.x) && is_zero(public_key.y)) {
    return {Ec160VerifyStatus::UnsupportedPublicKey};
  }
  if (compare(public_key.x, kP) >= 0 || compare(public_key.y, kP) >= 0 ||
      !is_on_curve(public_key) || !mul_point(kN, public_key).infinity) {
    return {Ec160VerifyStatus::UnsupportedPublicKey};
  }

  const auto r = from_be_bytes(input.signature_r);
  const auto s = from_be_bytes(input.signature_s);
  if (is_zero(r) || is_zero(s) || compare(r, kN) >= 0 || compare(s, kN) >= 0) {
    return {Ec160VerifyStatus::UnsupportedSignatureScalar};
  }

  const auto inverse_s = inverse_mod(s, kN);
  if (!inverse_s.has_value()) {
    return {Ec160VerifyStatus::UnsupportedSignatureScalar};
  }

  const auto z = normalize_mod(from_be_bytes(input.message_hash), kN);
  const auto u1 = mul_mod(z, *inverse_s, kN);
  const auto u2 = mul_mod(r, *inverse_s, kN);
  const auto point = add_points(mul_point(u1, kGenerator),
                                mul_point(u2, public_key));
  if (point.infinity) return {Ec160VerifyStatus::SignatureMismatch};
  const auto v = normalize_mod(point.x, kN);
  return {equal(v, r) ? Ec160VerifyStatus::Verified
                      : Ec160VerifyStatus::SignatureMismatch};
}

}  // namespace psprecomp::crypto
