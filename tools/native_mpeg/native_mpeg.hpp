#pragma once

// Bounded native sceMpeg AVC frontend.  The parser deliberately owns the
// elementary stream and access units; guest ring-buffer memory is copied only
// at the adapter boundary.  The API has no file or wall-clock dependency so it
// can be exercised without a donor runtime.

#include <cstddef>
#include <cstdint>
#include <array>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace psp_native_mpeg {

inline constexpr std::uint32_t kErrorNoData = 0x80618001u;
inline constexpr std::uint32_t kErrorInvalidValue = 0x806101FEu;
inline constexpr std::uint32_t kErrorUnsupported = 0x80618002u;

// One successful guest-visible AVC output.  output_mode is the raw
// sceMpegAvcDecodeMode value: -1 is the default 8888 path, while 0/1/2 are
// the bounded 5650/5551/4444 paths.  The two hashes are FNV-1a over the
// converted RGBA source pixels and over active packed row bytes respectively;
// row padding is deliberately excluded because this adapter does not write
// it.  This is evidence about the adapter boundary, not a PSP hardware
// equivalence claim.
struct FrontendOutputEvidence final {
    std::uint64_t output_index{};
    std::int64_t pts_90khz{-1};
    std::uint32_t output_address{};
    std::uint32_t stride_pixels{};
    std::int32_t output_mode{-1};
    std::uint32_t width{};
    std::uint32_t height{};
    std::uint64_t packed_rows_hash{};
    std::uint64_t rgba_source_hash{};
    std::uint64_t nonblack_pixels{};
};

inline constexpr std::size_t kMaxAvcOutputSamples = 8U;

// Process-level counters exposed for a structured frontend receipt.  The
// counters describe the bounded adapter calls made by the guest; they do not
// claim PSP hardware timing or decoder equivalence.  A negative timestamp is
// the explicit value for a stream where no PTS was supplied by the source.
struct FrontendMetricsSnapshot final {
    std::uint64_t ring_packets{};
    std::uint64_t avc_access_units{};
    std::uint64_t avc_submissions{};
    std::uint64_t avc_output_frames{};
    std::uint64_t audio_access_units{};
    std::uint64_t audio_pcm_frames{};
    std::uint64_t flush_count{};
    std::uint64_t error_count{};
    std::int64_t first_avc_pts_90khz{-1};
    std::int64_t last_avc_pts_90khz{-1};
    std::int64_t first_audio_pts_90khz{-1};
    std::int64_t last_audio_pts_90khz{-1};
    bool has_last_avc_output{};
    FrontendOutputEvidence last_avc_output{};
    std::uint32_t avc_output_sample_count{};
    std::array<FrontendOutputEvidence, kMaxAvcOutputSamples>
        avc_output_samples{};
};

// The active web-profile frontend is single-runtime, but the snapshot uses a
// copy boundary so a launcher can query it without reaching into MpegState.
[[nodiscard]] FrontendMetricsSnapshot native_mpeg_metrics_snapshot();
void native_mpeg_metrics_reset();
void native_mpeg_set_output_write_observer(
    std::function<void(const FrontendOutputEvidence&)> observer);

struct AccessUnit final {
    std::vector<std::uint8_t> elementary_stream;
    std::int64_t pts_90khz{-1};
    std::int64_t dts_90khz{-1};
    std::uint8_t stream_id{};
    std::uint64_t sequence{};
};

enum class ParseResult { no_complete_unit, appended_unit, malformed };

// MPEG-PS/PES video extractor.  It accepts arbitrary ring-buffer chunk sizes,
// retains an incomplete PES between calls, skips the PSMF header and non-video
// PES packets, and never manufactures timestamps for packets without PTS/DTS.
class PesVideoParser final {
public:
    ParseResult append(std::span<const std::uint8_t> bytes);
    [[nodiscard]] bool empty() const noexcept { return units_.empty(); }
    [[nodiscard]] std::size_t pending_bytes() const noexcept {
        return input_.size() + video_input_.size();
    }
    [[nodiscard]] std::size_t queued_units() const noexcept { return units_.size(); }
    // Make the final complete NAL/AU visible when the source has reached EOF.
    // The adapter uses this only at stream teardown; it does not guess an AU
    // boundary while more ring-buffer bytes may still arrive.
    void flush_pending();
    AccessUnit pop();
    void clear() noexcept;

private:
    std::vector<std::uint8_t> input_;
    std::vector<std::uint8_t> video_input_;
    std::deque<AccessUnit> units_;
    std::optional<AccessUnit> pending_;
    std::int64_t video_input_pts_{-1};
    std::int64_t video_input_dts_{-1};
    std::uint8_t video_input_stream_{};
    bool pending_has_vcl_{};
    std::uint64_t next_sequence_{};

    void append_video_payload(const AccessUnit& packet);
    void append_nal(const std::uint8_t* nal, std::size_t size,
                    std::int64_t pts, std::int64_t dts,
                    std::uint8_t stream_id);
};

enum class PixelFormat { default_8888, rgb5650, rgb5551, rgba4444 };

struct DecodedFrame final {
    std::uint32_t width{};
    std::uint32_t height{};
    std::int64_t pts_90khz{-1};
    std::int64_t dts_90khz{-1};
    // Packed RGBA bytes, four bytes per source pixel.  The adapter's bounded
    // movie class uses limited-range BT.601 YUV420P before PSP packing; this
    // is not a generic color-conversion contract.
    std::vector<std::uint8_t> rgba;
};

enum class DecodeResult { frame_ready, need_more_input, malformed, unavailable };

// H.264 decoder around the qualified LGPL-only FFmpeg prefix.  It performs no
// allocation in guest memory and queues decoded frames until the adapter asks
// for one.  Construction can fail when the private build is made without the
// qualified FFmpeg prefix; callers must surface that as an explicit stop.
class AvcDecoder final {
public:
    AvcDecoder();
    ~AvcDecoder();
    AvcDecoder(const AvcDecoder &) = delete;
    AvcDecoder &operator=(const AvcDecoder &) = delete;

    [[nodiscard]] bool available() const noexcept;
    DecodeResult submit(const AccessUnit &unit);
    DecodeResult pop_frame(DecodedFrame &frame);
    [[nodiscard]] DecodeResult flush();
    void reset();

private:
    struct Impl;
    Impl *impl_{};
};

[[nodiscard]] std::uint32_t pack_pixel(PixelFormat format, std::uint8_t r,
                                        std::uint8_t g, std::uint8_t b);

// sceMpegAvcDecode receives an address containing the selected framebuffer
// pointer.  Keep slot and pointed-span checks as one reusable boundary rule;
// the adapter supplies its guest-memory contains/load operations.
template <typename Contains, typename Load>
[[nodiscard]] std::optional<std::uint32_t> resolve_pointer_slot(
    const std::uint32_t pointer_slot, const std::size_t output_bytes,
    Contains&& contains, Load&& load) {
    if (pointer_slot == 0U || !contains(pointer_slot, 4U))
        return std::nullopt;
    const auto output = load(pointer_slot);
    if (output == 0U || !contains(output, output_bytes))
        return std::nullopt;
    return output;
}

} // namespace psp_native_mpeg
