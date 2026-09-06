#include "kirk_sha1.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using psprecomp::crypto::KirkCommand11FailureKind;
using psprecomp::crypto::KirkCommand11Status;
using psprecomp::crypto::kKirkDataSizeZero;
using psprecomp::crypto::kKirkOperationSuccess;
using psprecomp::crypto::kirk_command11_sha1;
using psprecomp::crypto::kirk_command11_sha1_to_buffer;

std::vector<std::uint8_t> synthetic_body(const std::size_t size) {
  std::vector<std::uint8_t> result(size);
  for (std::size_t i = 0U; i < result.size(); ++i) {
    result[i] = static_cast<std::uint8_t>(((i * 29U + 0x41U) ^ (i >> 3U)) &
                                         0xffU);
  }
  return result;
}

std::vector<std::uint8_t> command11_input(const std::vector<std::uint8_t>& body) {
  std::vector<std::uint8_t> input(4U);
  const auto size = static_cast<std::uint32_t>(body.size());
  input[0] = static_cast<std::uint8_t>(size & 0xffU);
  input[1] = static_cast<std::uint8_t>((size >> 8U) & 0xffU);
  input[2] = static_cast<std::uint8_t>((size >> 16U) & 0xffU);
  input[3] = static_cast<std::uint8_t>((size >> 24U) & 0xffU);
  input.insert(input.end(), body.begin(), body.end());
  return input;
}

void require(bool value, const char* message) {
  if (!value) throw std::runtime_error(message);
}

void require_status(const std::vector<std::uint8_t>& input,
                    const KirkCommand11Status status,
                    const KirkCommand11FailureKind failure_kind,
                    const char* message) {
  const auto result = kirk_command11_sha1(input);
  require(result.status == status, message);
  require(result.failure_kind == failure_kind, "wrong failure kind");
}

void require_success(const std::size_t body_size,
                     const std::string& expected_digest,
                     const char* message) {
  const auto body = synthetic_body(body_size);
  const auto input = command11_input(body);
  const auto original = input;
  std::array<std::uint8_t, 20> output{};
  output.fill(0xccU);

  const auto result = kirk_command11_sha1_to_buffer(input.data(), input.size(),
                                                    output.data(), output.size());
  require(result.status == KirkCommand11Status::Success, message);
  require(result.failure_kind == KirkCommand11FailureKind::None,
          "success marked as failure");
  require(result.kirk_result == kKirkOperationSuccess, "wrong KIRK result");
  require(result.data_size == body_size, "wrong decoded body size");
  require(result.digest.lower_hex() == expected_digest, "wrong digest result");

  const auto vector_result = kirk_command11_sha1(input);
  require(vector_result.status == KirkCommand11Status::Success,
          "vector overload failed");
  require(vector_result.digest == result.digest, "overload digest mismatch");
  require(std::equal(output.begin(), output.end(), result.digest.bytes.begin()),
          "output buffer digest mismatch");
  require(input == original, "command 11 mutated input bytes");
}

void run() {
  require_success(0x14cU, "a6e561c018360acb6cb970d50227cb72fb72555d",
                  "0x14c command 11 synthetic body");
  require_success(42588U, "eca44a3d97e6fce62eef74f4b1da306deb399a06",
                  "wrapped sysmem-size command 11 synthetic body");

  require_status({}, KirkCommand11Status::SourceHeaderTooSmall,
                 KirkCommand11FailureKind::UnsupportedModelInput,
                 "empty source accepted");
  require_status({1U, 2U, 3U}, KirkCommand11Status::SourceHeaderTooSmall,
                 KirkCommand11FailureKind::UnsupportedModelInput,
                 "short source header accepted");
  require_status({0U, 0U, 0U, 0U}, KirkCommand11Status::DataSizeZero,
                 KirkCommand11FailureKind::KirkResult,
                 "zero data size did not report KIRK result");

  const auto zero_result = kirk_command11_sha1(
      std::vector<std::uint8_t>{0U, 0U, 0U, 0U});
  require(zero_result.kirk_result == kKirkDataSizeZero,
          "zero-size result code mismatch");
  require(zero_result.data_size == 0U, "zero-size decoded length mismatch");

  require_status({5U, 0U, 0U, 0U, 1U, 2U},
                 KirkCommand11Status::SourceBodyOutOfBounds,
                 KirkCommand11FailureKind::UnsupportedModelInput,
                 "truncated source body accepted");

  const auto body = synthetic_body(1U);
  const auto input = command11_input(body);
  std::array<std::uint8_t, 20> output{};
  output.fill(0xa5U);
  auto before = output;
  const auto undersized_result = kirk_command11_sha1_to_buffer(
      input.data(), input.size(), output.data(), output.size() - 1U);
  require(undersized_result.status == KirkCommand11Status::OutputBufferTooSmall,
          "undersized output buffer accepted");
  require(undersized_result.failure_kind ==
              KirkCommand11FailureKind::UnsupportedModelInput,
          "undersized output reported as KIRK result");
  require(output == before, "undersized output rejection wrote bytes");

  const auto null_source_result = kirk_command11_sha1(nullptr, 4U);
  require(null_source_result.status == KirkCommand11Status::NullInput,
          "null source accepted");
  const auto null_output_result = kirk_command11_sha1_to_buffer(
      input.data(), input.size(), nullptr, 20U);
  require(null_output_result.status == KirkCommand11Status::NullInput,
          "null output accepted");
}
}  // namespace

int main() {
  try {
    run();
    std::cout << "KIRK command 11 SHA-1 tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
