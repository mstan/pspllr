#pragma once

// Streaming private-stream PES frontend for the measured ATRAC3+ PMF class.
// This module owns PES framing and access-unit lifetime only.  ATRAC decoding
// is provided by the separate native audio wrapper.

#include "Core/HW/PspllrMpegSource.h"
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace psp_native_mpeg {

inline constexpr std::uint16_t kAtracCodecParams = 0x285cu;
inline constexpr std::size_t kAtracHeaderBytes = 8u;
inline constexpr std::size_t kAtracCodedBytes = 744u;
inline constexpr std::size_t kAtracAccessUnitBytes =
    kAtracHeaderBytes + kAtracCodedBytes;

struct AtracAccessUnit final {
  SourceSpan source;
  std::vector<std::uint8_t> header;
  std::vector<std::uint8_t> coded;
  std::uint16_t codec_params{};
  std::uint64_t sequence{};
  std::optional<std::int64_t> pts_90khz;
};

enum class AudioPesStatus {
  no_complete_unit,
  appended_unit,
  malformed,
  limit_exceeded,
  finished,
};

struct AudioPesResult final {
  AudioPesStatus status{AudioPesStatus::no_complete_unit};
  std::string error;
};

struct AudioPesLimits final {
  // The actual fixture uses packets of roughly 2 KiB and a 752-byte AU.
  // These limits bound both hostile input and queued guest-facing work.
  std::size_t max_input_bytes{65536u};
  std::size_t max_partial_bytes{65536u};
  std::size_t max_queued_units{4096u};
};

class AtracPrivatePesParser final {
 public:
  explicit AtracPrivatePesParser(AudioPesLimits limits = {});

  AtracPrivatePesParser(const AtracPrivatePesParser&) = delete;
  AtracPrivatePesParser& operator=(const AtracPrivatePesParser&) = delete;

  [[nodiscard]] AudioPesResult append(const std::uint8_t* bytes,
                                      std::size_t size);
  [[nodiscard]] AudioPesResult finish();
  // At a declared source end: drop the bytes of a unit that cannot complete.
  std::size_t discard_partial();

  [[nodiscard]] bool failed() const noexcept { return failed_; }
  [[nodiscard]] bool finished() const noexcept { return finished_; }
  [[nodiscard]] std::size_t queued_units() const noexcept {
    return units_.size();
  }
  [[nodiscard]] std::size_t pending_bytes() const noexcept {
    return input_.size() + audio_buffer_.size();
  }
  [[nodiscard]] const std::string& error() const noexcept { return error_; }

  [[nodiscard]] std::optional<AtracAccessUnit> pop();
  [[nodiscard]] bool oldest_source(std::uint64_t &position) const;

 private:
  AudioPesLimits limits_;
  std::uint64_t input_origin_{};
  bool source_valid_=true;
  SourceBytes audio_sources_;
  void drop_input(std::size_t size) {
    if(size>input_.size() || size>UINT64_MAX-input_origin_) {source_valid_=false;return;}
    input_.erase(input_.begin(),input_.begin()+size);input_origin_+=size;
  }
  std::vector<std::uint8_t> input_;
  std::vector<std::uint8_t> audio_buffer_;
  std::deque<AtracAccessUnit> units_;
  std::unordered_map<std::uint64_t, std::int64_t> pts_by_offset_;
  std::uint64_t audio_buffer_offset_{};
  std::uint64_t stream_bytes_seen_{};
  std::uint64_t next_sequence_{};
  std::string error_;
  bool failed_{};
  bool finished_{};
  bool initial_source_decided_{};

  [[nodiscard]] AudioPesResult fail(AudioPesStatus status,
                                    std::string message);
  [[nodiscard]] AudioPesResult process_input();
  [[nodiscard]] AudioPesResult process_private_pes(std::size_t packet_size);
  [[nodiscard]] AudioPesResult process_audio_bytes(
      const std::uint8_t* bytes, std::size_t size,
      std::uint32_t first_au_offset, std::optional<std::int64_t> pts,
      std::uint64_t source_begin);
  [[nodiscard]] AudioPesResult result(AudioPesStatus status) const;
};

}  // namespace psp_native_mpeg
