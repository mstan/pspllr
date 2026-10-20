#include "native_audio.hpp"

#include "at3_decoders.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace psp_native_audio {
namespace {

Error make_error(const ErrorCode code, std::string message) {
  return Error{code, std::move(message)};
}

}  // namespace

bool validate_qualified_parameters(const std::uint16_t codec_params,
                                   const std::uint32_t sample_rate_hz,
                                   const std::uint8_t channels,
                                   CodecParameters& output, Error& error) {
  // libavformat/omadec.c derives the ATRAC coded block length as
  // ((codec_params & 0x3ff) * 8) + 8.  The measured 0x285c class therefore
  // has a 744-byte coded block.  The eight-byte PMF access-unit header is
  // stripped by the PES frontend before this API is called.
  const auto coded_bytes =
      (static_cast<std::size_t>(codec_params & 0x03ffu) * 8u) + 8u;
  if (codec_params != kQualifiedCodecParams ||
      coded_bytes != kQualifiedCodedBytes ||
      sample_rate_hz != kQualifiedSampleRateHz ||
      channels != kQualifiedChannels) {
    error = make_error(
        ErrorCode::invalid_parameters,
        "unsupported ATRAC3+ parameters: only codec_params=0x285c, "
        "44100 Hz, stereo, 744 coded bytes are qualified");
    return false;
  }
  output = CodecParameters{codec_params, sample_rate_hz, channels,
                           coded_bytes};
  return true;
}

struct Atrac3PlusDecoder::Impl final {
  explicit Impl(ATRAC3PContext* decoder_context)
      : decoder(decoder_context) {}

  ~Impl() {
    if (decoder != nullptr) atrac3p_free(decoder);
  }

  ATRAC3PContext* decoder{};
};

Atrac3PlusDecoder::Atrac3PlusDecoder(
    const CodecParameters& parameters, std::unique_ptr<Impl> impl)
    : parameters_(parameters), impl_(std::move(impl)) {}

Atrac3PlusDecoder::~Atrac3PlusDecoder() = default;

Atrac3PlusDecoder::InitResult Atrac3PlusDecoder::create(
    const CodecParameters& parameters) {
  InitResult result;
  if (parameters.codec_params != kQualifiedCodecParams ||
      parameters.sample_rate_hz != kQualifiedSampleRateHz ||
      parameters.channels != kQualifiedChannels ||
      parameters.coded_bytes != kQualifiedCodedBytes) {
    result.error = make_error(
        ErrorCode::invalid_parameters,
        "decoder creation received parameters outside the qualified class");
    return result;
  }
  int block_align = static_cast<int>(parameters.coded_bytes);
  ATRAC3PContext* decoder = atrac3p_alloc(
      static_cast<int>(parameters.channels), &block_align);
  if (decoder == nullptr) {
    result.error = make_error(ErrorCode::decoder_unavailable,
                              "ATRAC3+ library rejected initialization");
    return result;
  }
  if (block_align != static_cast<int>(parameters.coded_bytes)) {
    atrac3p_free(decoder);
    result.error = make_error(
        ErrorCode::decoder_rejected,
        "ATRAC3+ library changed the validated coded block alignment");
    return result;
  }
  result.decoder = std::unique_ptr<Atrac3PlusDecoder>(new Atrac3PlusDecoder(
      parameters, std::make_unique<Impl>(decoder)));
  return result;
}

DecodeResult Atrac3PlusDecoder::submit(const std::uint8_t* coded_access_unit,
                                       const std::size_t size) {
  DecodeResult result;
  if (impl_ == nullptr || impl_->decoder == nullptr) {
    result.error = make_error(ErrorCode::decoder_unavailable,
                              "ATRAC3+ decoder context is not initialized");
    return result;
  }
  if (coded_access_unit == nullptr || size != parameters_.coded_bytes) {
    result.error = make_error(
        ErrorCode::invalid_access_unit,
        "ATRAC3+ submit requires exactly the validated coded byte count");
    return result;
  }

  std::array<std::vector<float>, 2> planes{
      std::vector<float>(kSamplesPerChannel),
      std::vector<float>(kSamplesPerChannel)};
  float* output_planes[2] = {planes[0].data(), planes[1].data()};
  int sample_count = 0;
  const int consumed = atrac3p_decode_frame(
      impl_->decoder, output_planes, &sample_count, coded_access_unit,
      static_cast<int>(size));
  if (consumed != static_cast<int>(parameters_.coded_bytes) ||
      sample_count != static_cast<int>(kSamplesPerChannel)) {
    result.error = make_error(
        ErrorCode::decoder_rejected,
        "ATRAC3+ rejected a validated access unit: consumed=" +
            std::to_string(consumed) +
            " samples=" + std::to_string(sample_count));
    return result;
  }

  auto frame = std::make_unique<AudioFrame>();
  frame->samples_per_channel = static_cast<std::size_t>(sample_count);
  frame->interleaved.reserve(frame->samples_per_channel * parameters_.channels);
  frame->min_float = std::numeric_limits<float>::infinity();
  frame->max_float = -std::numeric_limits<float>::infinity();
  for (int sample = 0; sample < sample_count; ++sample) {
    for (std::size_t channel = 0; channel < parameters_.channels; ++channel) {
      const float value = planes[channel][static_cast<std::size_t>(sample)];
      if (!std::isfinite(value)) {
        result.error = make_error(ErrorCode::non_finite_pcm,
                                  "ATRAC3+ produced non-finite PCM");
        return result;
      }
      frame->min_float = std::min(frame->min_float, value);
      frame->max_float = std::max(frame->max_float, value);
      const double scaled = static_cast<double>(value) * 32768.0;
      // Clamp before lround: a finite float can still scale beyond the range
      // representable by long on a narrow host.  This keeps conversion
      // defined while preserving the existing in-range PCM exactly.
      const double clamped_scaled =
          std::clamp(scaled, -32768.0, 32767.0);
      if (scaled != clamped_scaled) ++frame->saturated_samples;
      const long rounded = std::lround(clamped_scaled);
      const auto quantized = static_cast<std::int16_t>(rounded);
      if (quantized != 0) ++frame->nonzero_samples;
      frame->interleaved.push_back(quantized);
    }
  }
  result.frame = std::move(frame);
  return result;
}

}  // namespace psp_native_audio
