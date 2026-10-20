#pragma once

// Small host boundary for the qualified ATRAC3+ access-unit class.  The
// decoder implementation remains an external LGPL library selected by the
// private CMake configuration; this header owns validation, lifetime, and
// conversion to the native audio contract.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace psp_native_audio {

inline constexpr std::uint16_t kQualifiedCodecParams = 0x285cu;
inline constexpr std::uint32_t kQualifiedSampleRateHz = 44100u;
inline constexpr std::uint8_t kQualifiedChannels = 2u;
inline constexpr std::size_t kQualifiedCodedBytes = 744u;
inline constexpr std::size_t kSamplesPerChannel = 2048u;

enum class ErrorCode {
  invalid_parameters,
  decoder_unavailable,
  invalid_access_unit,
  decoder_rejected,
  non_finite_pcm,
};

struct Error final {
  ErrorCode code{};
  std::string message;
};

struct CodecParameters final {
  std::uint16_t codec_params{};
  std::uint32_t sample_rate_hz{};
  std::uint8_t channels{};
  std::size_t coded_bytes{};
};

// Derives the coded block length from the OMA/ATRAC codec parameter field and
// validates the measured fixture class.  Sample rate and channel count are
// explicit inputs from the primary OMA header interpretation; this function
// never invents them from a PES size or timestamp.
[[nodiscard]] bool validate_qualified_parameters(
    std::uint16_t codec_params, std::uint32_t sample_rate_hz,
    std::uint8_t channels, CodecParameters& output, Error& error);

struct AudioFrame final {
  // Interleaved signed 16-bit PCM, channels * samples_per_channel entries.
  std::vector<std::int16_t> interleaved;
  std::size_t samples_per_channel{};
  std::size_t nonzero_samples{};
  std::size_t saturated_samples{};
  float min_float{};
  float max_float{};
};

struct DecodeResult final {
  std::unique_ptr<AudioFrame> frame;
  Error error{};

  [[nodiscard]] bool ok() const noexcept { return frame != nullptr; }
};

class Atrac3PlusDecoder final {
 public:
  struct InitResult final {
    std::unique_ptr<Atrac3PlusDecoder> decoder;
    Error error{};

    [[nodiscard]] bool ok() const noexcept { return decoder != nullptr; }
  };

  Atrac3PlusDecoder(const Atrac3PlusDecoder&) = delete;
  Atrac3PlusDecoder& operator=(const Atrac3PlusDecoder&) = delete;
  Atrac3PlusDecoder(Atrac3PlusDecoder&&) = delete;
  Atrac3PlusDecoder& operator=(Atrac3PlusDecoder&&) = delete;
  ~Atrac3PlusDecoder();

  [[nodiscard]] static InitResult create(const CodecParameters& parameters);

  // `coded_access_unit` must be exactly the 744 coded bytes following the
  // eight-byte PMF/OMA access-unit header.  Header stripping belongs to the
  // PES frontend and is intentionally not guessed here.
  [[nodiscard]] DecodeResult submit(const std::uint8_t* coded_access_unit,
                                    std::size_t size);

  [[nodiscard]] const CodecParameters& parameters() const noexcept {
    return parameters_;
  }

 private:
  struct Impl;

  explicit Atrac3PlusDecoder(const CodecParameters& parameters,
                             std::unique_ptr<Impl> impl);

  CodecParameters parameters_{};
  std::unique_ptr<Impl> impl_;
};

}  // namespace psp_native_audio
