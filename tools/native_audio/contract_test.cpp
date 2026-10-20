#include "native_audio.hpp"

#include <array>
#include <cstdint>
#include <iostream>

namespace {

bool require(const bool condition, const char* message) {
  if (!condition) std::cerr << "contract test failure: " << message << "\n";
  return condition;
}

}  // namespace

int main() {
  using namespace psp_native_audio;
  CodecParameters parameters;
  Error error;
  if (!require(!validate_qualified_parameters(kQualifiedCodecParams,
                                               kQualifiedSampleRateHz, 1U,
                                               parameters, error),
               "mono parameters accepted")) return 1;
  if (!require(error.code == ErrorCode::invalid_parameters,
               "mono error code changed")) return 1;
  if (!require(!validate_qualified_parameters(kQualifiedCodecParams, 48000U,
                                               kQualifiedChannels, parameters,
                                               error),
               "48000 Hz parameters accepted")) return 1;
  if (!require(error.code == ErrorCode::invalid_parameters,
               "sample-rate error code changed")) return 1;
  if (!require(validate_qualified_parameters(kQualifiedCodecParams,
                                              kQualifiedSampleRateHz,
                                              kQualifiedChannels, parameters,
                                              error),
               "qualified parameters rejected")) return 1;
  if (!require(parameters.coded_bytes == kQualifiedCodedBytes,
               "codec parameter length was not derived")) return 1;

  CodecParameters invalid = parameters;
  invalid.channels = 1U;
  auto invalid_init = Atrac3PlusDecoder::create(invalid);
  if (!require(!invalid_init.ok(), "invalid create parameters accepted")) return 1;
  if (!require(invalid_init.error.code == ErrorCode::invalid_parameters,
               "invalid create error code changed")) return 1;

  auto initialized = Atrac3PlusDecoder::create(parameters);
  if (!require(initialized.ok(), "qualified decoder creation failed")) return 1;
  const std::array<std::uint8_t, kQualifiedCodedBytes> coded{};
  const auto wrong_size = initialized.decoder->submit(
      coded.data(), coded.size() - 1U);
  if (!require(!wrong_size.ok(), "short access unit accepted")) return 1;
  if (!require(wrong_size.error.code == ErrorCode::invalid_access_unit,
               "short access-unit error code changed")) return 1;
  const auto null_input = initialized.decoder->submit(
      nullptr, coded.size());
  if (!require(!null_input.ok(), "null access unit accepted")) return 1;
  if (!require(null_input.error.code == ErrorCode::invalid_access_unit,
               "null access-unit error code changed")) return 1;
  return 0;
}
