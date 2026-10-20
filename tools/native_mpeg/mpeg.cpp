// Native sceMpeg AVC adapter for the donor profile.
//
// The adapter keeps the donor's real ring-buffer callback and guest-memory
// contract. Its host-owned state is the parsed PES queue, one decoder per
// sceMpeg context, decoded frames awaiting a guest output buffer, and the
// bounded qualified ATRAC access-unit path. YCbCr and other decode paths stop
// explicitly until their contracts are implemented; they never report a
// fabricated successful empty frame.

#include "kernel.hpp"
#include "audio_pes.hpp"
#include "native_mpeg.hpp"
#include "native_audio.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <limits>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <string>

namespace psp_native_mpeg {
namespace {

struct FrontendMetricsCounters final {
    std::atomic<std::uint64_t> ring_packets{};
    std::atomic<std::uint64_t> avc_access_units{};
    std::atomic<std::uint64_t> avc_submissions{};
    std::atomic<std::uint64_t> avc_output_frames{};
    std::atomic<std::uint64_t> audio_access_units{};
    std::atomic<std::uint64_t> audio_pcm_frames{};
    std::atomic<std::uint64_t> flush_count{};
    std::atomic<std::uint64_t> error_count{};
    std::atomic<std::int64_t> first_avc_pts_90khz{-1};
    std::atomic<std::int64_t> last_avc_pts_90khz{-1};
    std::atomic<std::int64_t> first_audio_pts_90khz{-1};
    std::atomic<std::int64_t> last_audio_pts_90khz{-1};
};

FrontendMetricsCounters g_frontend_metrics;
std::mutex g_frontend_output_mutex;
bool g_has_last_avc_output{};
FrontendOutputEvidence g_last_avc_output{};
std::array<FrontendOutputEvidence, kMaxAvcOutputSamples>
    g_avc_output_samples{};
std::size_t g_avc_output_sample_count{};
std::function<void(const FrontendOutputEvidence&)>
    g_output_write_observer;

constexpr std::array<std::uint64_t, kMaxAvcOutputSamples>
    kAvcOutputSampleTargets{0U, 30U, 90U, 172U, 300U, 600U, 1000U, 1500U};

void record_pts(std::int64_t pts, std::atomic<std::int64_t> &first,
                std::atomic<std::int64_t> &last) {
    if (pts < 0) return;
    auto expected = static_cast<std::int64_t>(-1);
    first.compare_exchange_strong(expected, pts, std::memory_order_relaxed,
                                  std::memory_order_relaxed);
    last.store(pts, std::memory_order_relaxed);
}

} // namespace

FrontendMetricsSnapshot native_mpeg_metrics_snapshot() {
    FrontendMetricsSnapshot snapshot;
    snapshot.ring_packets = g_frontend_metrics.ring_packets.load(std::memory_order_relaxed);
    snapshot.avc_access_units = g_frontend_metrics.avc_access_units.load(std::memory_order_relaxed);
    snapshot.avc_submissions = g_frontend_metrics.avc_submissions.load(std::memory_order_relaxed);
    snapshot.avc_output_frames = g_frontend_metrics.avc_output_frames.load(std::memory_order_relaxed);
    snapshot.audio_access_units = g_frontend_metrics.audio_access_units.load(std::memory_order_relaxed);
    snapshot.audio_pcm_frames = g_frontend_metrics.audio_pcm_frames.load(std::memory_order_relaxed);
    snapshot.flush_count = g_frontend_metrics.flush_count.load(std::memory_order_relaxed);
    snapshot.error_count = g_frontend_metrics.error_count.load(std::memory_order_relaxed);
    snapshot.first_avc_pts_90khz = g_frontend_metrics.first_avc_pts_90khz.load(std::memory_order_relaxed);
    snapshot.last_avc_pts_90khz = g_frontend_metrics.last_avc_pts_90khz.load(std::memory_order_relaxed);
    snapshot.first_audio_pts_90khz = g_frontend_metrics.first_audio_pts_90khz.load(std::memory_order_relaxed);
    snapshot.last_audio_pts_90khz = g_frontend_metrics.last_audio_pts_90khz.load(std::memory_order_relaxed);
    {
        const std::lock_guard lock(g_frontend_output_mutex);
        snapshot.has_last_avc_output = g_has_last_avc_output;
        snapshot.last_avc_output = g_last_avc_output;
        snapshot.avc_output_sample_count =
            static_cast<std::uint32_t>(g_avc_output_sample_count);
        for (std::size_t index = 0; index < g_avc_output_sample_count; ++index)
            snapshot.avc_output_samples[index] = g_avc_output_samples[index];
    }
    return snapshot;
}

void native_mpeg_metrics_reset() {
    g_frontend_metrics.ring_packets.store(0, std::memory_order_relaxed);
    g_frontend_metrics.avc_access_units.store(0, std::memory_order_relaxed);
    g_frontend_metrics.avc_submissions.store(0, std::memory_order_relaxed);
    g_frontend_metrics.avc_output_frames.store(0, std::memory_order_relaxed);
    g_frontend_metrics.audio_access_units.store(0, std::memory_order_relaxed);
    g_frontend_metrics.audio_pcm_frames.store(0, std::memory_order_relaxed);
    g_frontend_metrics.flush_count.store(0, std::memory_order_relaxed);
    g_frontend_metrics.error_count.store(0, std::memory_order_relaxed);
    g_frontend_metrics.first_avc_pts_90khz.store(-1, std::memory_order_relaxed);
    g_frontend_metrics.last_avc_pts_90khz.store(-1, std::memory_order_relaxed);
    g_frontend_metrics.first_audio_pts_90khz.store(-1, std::memory_order_relaxed);
    g_frontend_metrics.last_audio_pts_90khz.store(-1, std::memory_order_relaxed);
    {
        const std::lock_guard lock(g_frontend_output_mutex);
        g_has_last_avc_output = false;
        g_last_avc_output = {};
        g_avc_output_sample_count = 0U;
        g_avc_output_samples.fill(FrontendOutputEvidence{});
    }
}

void native_mpeg_set_output_write_observer(
    std::function<void(const FrontendOutputEvidence&)> observer) {
    const std::lock_guard lock(g_frontend_output_mutex);
    g_output_write_observer = std::move(observer);
}

void metrics_ring_packet() {
    g_frontend_metrics.ring_packets.fetch_add(1, std::memory_order_relaxed);
}

void metrics_avc_access_unit(std::int64_t pts) {
    g_frontend_metrics.avc_access_units.fetch_add(1, std::memory_order_relaxed);
    record_pts(pts, g_frontend_metrics.first_avc_pts_90khz,
               g_frontend_metrics.last_avc_pts_90khz);
}

void metrics_avc_submission() {
    g_frontend_metrics.avc_submissions.fetch_add(1, std::memory_order_relaxed);
}

void metrics_avc_output_frame(FrontendOutputEvidence evidence) {
    evidence.output_index = g_frontend_metrics.avc_output_frames.fetch_add(
        1U, std::memory_order_relaxed);
    std::function<void(const FrontendOutputEvidence&)> observer;
    {
        const std::lock_guard lock(g_frontend_output_mutex);
        g_has_last_avc_output = true;
        g_last_avc_output = evidence;
        if (g_avc_output_sample_count < kMaxAvcOutputSamples) {
            const auto target = std::find(kAvcOutputSampleTargets.begin(),
                                          kAvcOutputSampleTargets.end(),
                                          evidence.output_index);
            if (target != kAvcOutputSampleTargets.end())
                g_avc_output_samples[g_avc_output_sample_count++] = evidence;
        }
        observer = g_output_write_observer;
    }
    if (observer) observer(evidence);
}

void metrics_audio_access_unit(std::int64_t pts) {
    g_frontend_metrics.audio_access_units.fetch_add(1, std::memory_order_relaxed);
    record_pts(pts, g_frontend_metrics.first_audio_pts_90khz,
               g_frontend_metrics.last_audio_pts_90khz);
}

void metrics_audio_pcm_frames(std::size_t frames) {
    g_frontend_metrics.audio_pcm_frames.fetch_add(
        static_cast<std::uint64_t>(frames), std::memory_order_relaxed);
}

void metrics_flush() {
    g_frontend_metrics.flush_count.fetch_add(1, std::memory_order_relaxed);
}

void metrics_error() {
    g_frontend_metrics.error_count.fetch_add(1, std::memory_order_relaxed);
}

} // namespace psp_native_mpeg

namespace pspweb {
namespace {

using psp_native_mpeg::AccessUnit;
using psp_native_mpeg::AvcDecoder;
using psp_native_mpeg::DecodedFrame;
using psp_native_mpeg::PesVideoParser;
using psp_native_mpeg::PixelFormat;
using psp_native_mpeg::AtracAccessUnit;
using psp_native_mpeg::AtracPrivatePesParser;
using psp_native_audio::Atrac3PlusDecoder;

constexpr std::uint32_t kErrorMpegNoData = psp_native_mpeg::kErrorNoData;
constexpr std::uint32_t kErrorMpegInvalidValue = psp_native_mpeg::kErrorInvalidValue;
constexpr std::uint32_t kErrorMpegUnsupported = psp_native_mpeg::kErrorUnsupported;
constexpr std::uint32_t kMpegMemSize = 0x10000u;
constexpr std::uint32_t kPacketSize = 2048u;
constexpr std::uint32_t kAtracEsSize = 2112u;
constexpr std::uint32_t kAtracOutputSize = 8192u;
constexpr std::uint32_t kAvcEsSize = 2048u;

enum : std::uint32_t {
    kRbPackets = 0, kRbPacketsRead = 4, kRbPacketsWritten = 8, kRbPacketsAvail = 12,
    kRbPacketSize = 16, kRbData = 20, kRbCallback = 24, kRbCallbackArgs = 28,
    kRbDataUpperBound = 32, kRbSemaId = 36, kRbMpeg = 40,
};

struct MpegState final {
    std::uint32_t mpeg{};
    std::uint32_t ring{};
    PixelFormat pixel_format{PixelFormat::default_8888};
    std::int32_t output_mode{-1};
    PesVideoParser parser;
    AvcDecoder decoder;
    std::unique_ptr<AtracPrivatePesParser> audio_parser{
        std::make_unique<AtracPrivatePesParser>()};
    std::unique_ptr<Atrac3PlusDecoder> audio_decoder;
    std::unordered_map<std::uint32_t, std::uint32_t> streams;
    std::unordered_set<std::uint32_t> avc_es_buffers;
    std::unordered_map<std::uint32_t, AccessUnit> active_aus;
    std::unordered_map<std::uint32_t, AtracAccessUnit> active_audio_aus;
    std::string ingest_error;
    // A submitted AU is consumed by the decoder even when the codec buffers
    // it and produces no picture yet.  This set is retained only for the
    // short lifetime of the host call; it must never make GetAvcAu reject the
    // next AU while the decoder is waiting for more input.
    std::unordered_set<std::uint32_t> submitted_aus;
};
using StateMap = std::unordered_map<std::uint32_t, std::unique_ptr<MpegState>>;

std::uint32_t big_endian32(const psprecomp::GuestMemory &memory, std::uint32_t address) {
    return (static_cast<std::uint32_t>(memory.load8(address)) << 24u) |
           (static_cast<std::uint32_t>(memory.load8(address + 1u)) << 16u) |
           (static_cast<std::uint32_t>(memory.load8(address + 2u)) << 8u) |
           static_cast<std::uint32_t>(memory.load8(address + 3u));
}

void write_timestamp(psprecomp::GuestMemory &memory, std::uint32_t address,
                     std::int64_t timestamp) {
    const std::uint64_t value = timestamp < 0 ? std::numeric_limits<std::uint64_t>::max()
                                              : static_cast<std::uint64_t>(timestamp);
    memory.store32(address, static_cast<std::uint32_t>(value >> 32u));
    memory.store32(address + 4u, static_cast<std::uint32_t>(value));
}

std::size_t pixel_bytes(PixelFormat format) noexcept {
    return format == PixelFormat::default_8888 ? 4u : 2u;
}

constexpr std::uint64_t kFnvOffset = 14695981039346656037ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

void fnv_append(std::uint64_t &hash, const std::uint8_t byte) noexcept {
    hash ^= byte;
    hash *= kFnvPrime;
}

std::uint64_t fnv_bytes(const std::uint8_t *bytes, const std::size_t size) noexcept {
    std::uint64_t hash = kFnvOffset;
    for (std::size_t index = 0; index < size; ++index)
        fnv_append(hash, bytes[index]);
    return hash;
}

bool write_frame(psprecomp::GuestMemory &memory, std::uint32_t output,
                 std::uint32_t frame_width, PixelFormat format,
                 std::int32_t output_mode, const DecodedFrame &frame,
                 psp_native_mpeg::FrontendOutputEvidence *evidence_out) {
    if (output == 0u || frame_width < frame.width || frame.height == 0u || frame.width == 0u)
        return false;
    const std::size_t bpp = pixel_bytes(format);
    const std::uint64_t total = static_cast<std::uint64_t>(frame_width) * frame.height * bpp;
    const std::uint64_t source_bytes = static_cast<std::uint64_t>(frame.width) * frame.height * 4u;
    if (total > std::numeric_limits<std::size_t>::max() ||
        source_bytes > std::numeric_limits<std::size_t>::max() ||
        frame.rgba.size() < static_cast<std::size_t>(source_bytes) ||
        !memory.contains(output, static_cast<std::size_t>(total))) return false;
    psp_native_mpeg::FrontendOutputEvidence evidence;
    evidence.output_address = output;
    evidence.stride_pixels = frame_width;
    evidence.output_mode = output_mode;
    evidence.width = frame.width;
    evidence.height = frame.height;
    evidence.pts_90khz = frame.pts_90khz;
    evidence.rgba_source_hash = fnv_bytes(frame.rgba.data(),
                                          static_cast<std::size_t>(source_bytes));
    evidence.packed_rows_hash = kFnvOffset;
    for (std::uint32_t y = 0; y < frame.height; ++y) {
        const std::uint32_t row = output + static_cast<std::uint32_t>(y * frame_width * bpp);
        for (std::uint32_t x = 0; x < frame.width; ++x) {
            const std::size_t at = (static_cast<std::size_t>(y) * frame.width + x) * 4u;
            const std::uint8_t r = frame.rgba[at];
            const std::uint8_t g = frame.rgba[at + 1u];
            const std::uint8_t b = frame.rgba[at + 2u];
            const std::uint32_t packed = psp_native_mpeg::pack_pixel(
                format, r, g, b);
            if (bpp == 4u) memory.store32(row + x * 4u, packed);
            else memory.store16(row + x * 2u, static_cast<std::uint16_t>(packed));
            for (std::size_t byte = 0; byte < bpp; ++byte)
                fnv_append(evidence.packed_rows_hash,
                           static_cast<std::uint8_t>(packed >> (byte * 8u)));
            if ((r | g | b) != 0u) ++evidence.nonblack_pixels;
        }
    }
    if (evidence_out != nullptr) *evidence_out = evidence;
    return true;
}

} // namespace

void Kernel::install_mpeg() {
    psp_native_mpeg::native_mpeg_metrics_reset();
    auto &m = rt_.memory();
    auto states = std::make_shared<StateMap>();
    auto state_for = [states](std::uint32_t mpeg) -> MpegState * {
        const auto it = states->find(mpeg);
        return it == states->end() ? nullptr : it->second.get();
    };
    auto unsupported = [this](Ctx &ctx, const char *what) {
        rt_.stop(std::string("native MPEG unsupported: ") + what);
        (void)ctx;
    };
    auto simple = [this](std::uint32_t nid, const char *name,
                         std::function<std::uint32_t(Ctx &)> body) {
        rt_.register_hle("sceMpeg", nid, [body](psprecomp::Runtime &, Ctx &ctx) {
            const std::uint32_t result = body(ctx);
            finish(ctx, result);
        });
        (void)name;
        rt_.nids().add("sceMpeg", nid, name);
    };
    auto mark = [this](std::uint32_t nid) {
        char key[32];
        std::snprintf(key, sizeof key, "sceMpeg:0x%08X", nid);
        registered_.insert(key);
    };

    simple(0x682A619Bu, "sceMpegInit", [](Ctx &) { return 0u; });
    simple(0x874624D6u, "sceMpegFinish", [states](Ctx &) { states->clear(); return 0u; });
    simple(0xC132E22Fu, "sceMpegQueryMemSize", [](Ctx &) { return kMpegMemSize; });
    simple(0xD7A29F46u, "sceMpegRingbufferQueryMemSize",
           [](Ctx &ctx) { return ctx.gpr[4] * (kPacketSize + 104u); });
    simple(0x37295ED8u, "sceMpegRingbufferConstruct", [&m](Ctx &ctx) {
        const std::uint32_t rb = ctx.gpr[4], packets = ctx.gpr[5], data = ctx.gpr[6];
        if (!m.contains(rb, 44u) || packets == 0u ||
            !m.contains(data, static_cast<std::size_t>(packets) * kPacketSize))
            return kErrorMpegInvalidValue;
        m.store32(rb + kRbPackets, packets); m.store32(rb + kRbPacketsRead, 0u);
        m.store32(rb + kRbPacketsWritten, 0u); m.store32(rb + kRbPacketsAvail, 0u);
        m.store32(rb + kRbPacketSize, kPacketSize); m.store32(rb + kRbData, data);
        m.store32(rb + kRbCallback, ctx.gpr[8]); m.store32(rb + kRbCallbackArgs, ctx.gpr[9]);
        m.store32(rb + kRbDataUpperBound, data + packets * kPacketSize);
        m.store32(rb + kRbSemaId, 0xFFFFFFFFu); m.store32(rb + kRbMpeg, 0u);
        return 0u;
    });
    simple(0x13407F13u, "sceMpegRingbufferDestruct", [&m](Ctx &ctx) {
        if (ctx.gpr[4] != 0u && m.contains(ctx.gpr[4], 44u)) m.store32(ctx.gpr[4] + kRbMpeg, 0u);
        return 0u;
    });
    simple(0xB5F6DC87u, "sceMpegRingbufferAvailableSize", [&m](Ctx &ctx) {
        const std::uint32_t rb = ctx.gpr[4];
        if (!m.contains(rb, 16u)) return kErrorMpegInvalidValue;
        return m.load32(rb + kRbPackets) - m.load32(rb + kRbPacketsAvail);
    });
    simple(0xD8C5F121u, "sceMpegCreate", [&m, states](Ctx &ctx) {
        const std::uint32_t mpeg = ctx.gpr[4], data = ctx.gpr[5], size = ctx.gpr[6], rb = ctx.gpr[7];
        if (!m.contains(mpeg, 4u) || !m.contains(data, kMpegMemSize) || size < kMpegMemSize)
            return 0x80610022u;
        const std::uint32_t handle = data + 0x30u;
        m.store32(mpeg, handle);
        const char magic[12] = {'L','I','B','M','P','E','G','\0','0','0','1','\0'};
        for (std::uint32_t i = 0; i < 12u; ++i) m.store8(handle + i, static_cast<std::uint8_t>(magic[i]));
        m.store32(handle + 12u, 0xFFFFFFFFu);
        auto state = std::make_unique<MpegState>();
        state->mpeg = mpeg;
        if (rb != 0u) {
            if (!m.contains(rb, 44u)) return kErrorMpegInvalidValue;
            state->ring = rb; m.store32(handle + 16u, rb);
            m.store32(handle + 20u, m.load32(rb + kRbDataUpperBound)); m.store32(rb + kRbMpeg, mpeg);
        }
        (*states)[mpeg] = std::move(state);
        return 0u;
    });
    simple(0x606A4649u, "sceMpegDelete", [states, &m](Ctx &ctx) {
        if (ctx.gpr[4] == 0u || !m.contains(ctx.gpr[4], 4u)) return kErrorMpegInvalidValue;
        const auto it = states->find(ctx.gpr[4]);
        if (it != states->end()) {
            if (it->second->ring != 0u && m.contains(it->second->ring, 44u)) m.store32(it->second->ring + kRbMpeg, 0u);
            states->erase(it);
        }
        return 0u;
    });
    simple(0x42560F23u, "sceMpegRegistStream", [state_for, this](Ctx &ctx) {
        MpegState *state = state_for(ctx.gpr[4]);
        if (state == nullptr || (ctx.gpr[5] != 0u && ctx.gpr[5] != 1u))
            return 0u;
        // This bounded parser implements the primary audio selector only.
        // Refuse another selector instead of registering a token that could
        // later be mistaken for a supported stream.
        if (ctx.gpr[5] == 1u && ctx.gpr[6] != 0u) {
            rt_.stop("native MPEG audio stream selector unsupported");
            return 0u;
        }
        const std::uint32_t token = 0x34340000u | ((ctx.gpr[5] & 0xFFu) << 8u) | (ctx.gpr[6] & 0xFFu);
        state->streams[token] = ctx.gpr[5]; return token;
    });
    simple(0x591A4AA2u, "sceMpegUnRegistStream", [state_for](Ctx &ctx) {
        MpegState *state = state_for(ctx.gpr[4]);
        if (state == nullptr) return 0u;
        const auto it = state->streams.find(ctx.gpr[5]);
        if (it == state->streams.end()) return 0u;
        state->streams.erase(it);
        return 0u;
    });
    simple(0x707B7629u, "sceMpegFlushAllStream", [state_for](Ctx &ctx) {
        MpegState *state = state_for(ctx.gpr[4]); if (state == nullptr) return kErrorMpegInvalidValue;
        state->parser.clear(); state->decoder.reset(); state->active_aus.clear();
        state->submitted_aus.clear(); state->active_audio_aus.clear();
        state->audio_decoder.reset();
        state->audio_parser = std::make_unique<AtracPrivatePesParser>();
        state->ingest_error.clear(); psp_native_mpeg::metrics_flush(); return 0u;
    });
    simple(0xA780CF7Eu, "sceMpegMallocAvcEsBuf", [state_for](Ctx &ctx) {
        MpegState *state = state_for(ctx.gpr[4]);
        if (state == nullptr) return 0u;
        for (std::uint32_t handle = 1u; handle <= 4u; ++handle) {
            if (state->avc_es_buffers.insert(handle).second) return handle;
        }
        return 0u;
    });
    simple(0xCEB870B1u, "sceMpegFreeAvcEsBuf", [state_for](Ctx &ctx) {
        MpegState *state = state_for(ctx.gpr[4]);
        if (state == nullptr || ctx.gpr[5] < 1u || ctx.gpr[5] > 4u)
            return 0u;
        if (state->avc_es_buffers.erase(ctx.gpr[5]) == 0u)
            return 0u;
        return 0u;
    });
    simple(0x167AFD9Eu, "sceMpegInitAu", [state_for, &m](Ctx &ctx) {
        if (!m.contains(ctx.gpr[6], 24u)) return kErrorMpegInvalidValue;
        MpegState *state = state_for(ctx.gpr[4]);
        if (state == nullptr) return kErrorMpegInvalidValue;
        const std::uint32_t buffer = ctx.gpr[5], au = ctx.gpr[6];
        const bool avc = buffer >= 1u && buffer <= 4u;
        if (avc && state->avc_es_buffers.find(buffer) == state->avc_es_buffers.end())
            return kErrorMpegInvalidValue;
        if (!avc && (buffer == 0u || !m.contains(buffer, kAtracEsSize)))
            return kErrorMpegInvalidValue;
        for (std::uint32_t i = 0; i < 16u; i += 4u) m.store32(au + i, 0xFFFFFFFFu);
        m.store32(au + 16u, buffer); m.store32(au + 20u, avc ? kAvcEsSize : kAtracEsSize);
        return 0u;
    });
    simple(0xF8DCB679u, "sceMpegQueryAtracEsSize", [&m](Ctx &ctx) {
        if (ctx.gpr[5] != 0u && !m.contains(ctx.gpr[5], 4u)) return kErrorMpegInvalidValue;
        if (ctx.gpr[6] != 0u && !m.contains(ctx.gpr[6], 4u)) return kErrorMpegInvalidValue;
        if (ctx.gpr[5] != 0u) m.store32(ctx.gpr[5], kAtracEsSize);
        if (ctx.gpr[6] != 0u) m.store32(ctx.gpr[6], kAtracOutputSize);
        return 0u;
    });
    simple(0x21FF80E4u, "sceMpegQueryStreamOffset", [&m](Ctx &ctx) {
        if (!m.contains(ctx.gpr[5], 16u)) return kErrorMpegInvalidValue;
        if (ctx.gpr[6] != 0u && !m.contains(ctx.gpr[6], 4u)) return kErrorMpegInvalidValue;
        if (big_endian32(m, ctx.gpr[5]) != 0x50534D46u) {
            if (ctx.gpr[6] != 0u) m.store32(ctx.gpr[6], 0u);
            return kErrorMpegInvalidValue;
        }
        if (ctx.gpr[6] != 0u) m.store32(ctx.gpr[6], big_endian32(m, ctx.gpr[5] + 8u));
        return 0u;
    });
    simple(0x611E9E11u, "sceMpegQueryStreamSize", [&m](Ctx &ctx) {
        if (!m.contains(ctx.gpr[4], 16u) || ctx.gpr[5] == 0u || !m.contains(ctx.gpr[5], 4u)) return kErrorMpegInvalidValue;
        m.store32(ctx.gpr[5], big_endian32(m, ctx.gpr[4] + 12u)); return 0u;
    });

    auto ingest = [&m](MpegState &state, const std::uint32_t wanted_stream) -> bool {
        state.ingest_error.clear();
        const auto wanted_ready = [&state, wanted_stream]() {
            if (wanted_stream == 0u) return !state.parser.empty();
            return state.audio_parser != nullptr && state.audio_parser->queued_units() != 0u;
        };
        // A prior call may have consumed a packet containing both stream
        // classes.  Keep the guest ring untouched until its caller asks for
        // another packet; the queued host AU already satisfies this call.
        if (wanted_stream > 1u || wanted_ready()) return wanted_stream <= 1u;
        const std::uint32_t rb = state.ring;
        if (rb == 0u || !m.contains(rb, 44u)) return false;
        const std::uint32_t packets = m.load32(rb + kRbPackets);
        if (packets == 0u || packets > 0x100000u) return false;
        std::uint32_t avail = m.load32(rb + kRbPacketsAvail);
        std::uint32_t read = m.load32(rb + kRbPacketsRead);
        const std::uint32_t data = m.load32(rb + kRbData);
        if (data == 0u || !m.contains(data, static_cast<std::size_t>(packets) * kPacketSize)) return false;
        const auto commit_ring = [&]() {
            m.store32(rb + kRbPacketsRead, read);
            m.store32(rb + kRbPacketsAvail, avail);
        };
        std::vector<std::uint8_t> packet(kPacketSize);
        while (avail != 0u) {
            const std::uint32_t address = data + (read % packets) * kPacketSize;
            m.copy_out(address, std::span<std::uint8_t>(packet.data(), packet.size()));
            psp_native_mpeg::metrics_ring_packet();
            const auto video = state.parser.append(
                std::span<const std::uint8_t>(packet.data(), packet.size()));
            if (video == psp_native_mpeg::ParseResult::malformed) {
                psp_native_mpeg::metrics_error();
                state.ingest_error = "video PES parser rejected ring input";
                commit_ring();
                return false;
            }
            if (!state.audio_parser) {
                state.audio_parser = std::make_unique<AtracPrivatePesParser>();
            }
            const auto audio = state.audio_parser->append(
                packet.data(), packet.size());
            if (audio.status == psp_native_mpeg::AudioPesStatus::malformed ||
                audio.status == psp_native_mpeg::AudioPesStatus::limit_exceeded) {
                psp_native_mpeg::metrics_error();
                state.ingest_error = state.audio_parser->error();
                if (state.ingest_error.empty())
                    state.ingest_error = "audio PES parser rejected ring input";
                commit_ring();
                return false;
            }
            ++read; --avail;
            if (wanted_ready()) break;
        }
        commit_ring();
        return wanted_ready();
    };
    simple(0xFE246728u, "sceMpegGetAvcAu", [state_for, ingest, &m, this](Ctx &ctx) {
        MpegState *state = state_for(ctx.gpr[4]);
        if (state == nullptr || state->streams.find(ctx.gpr[5]) == state->streams.end() ||
            state->streams[ctx.gpr[5]] != 0u || !m.contains(ctx.gpr[6], 24u)) return kErrorMpegInvalidValue;
        if (ctx.gpr[7] != 0u && !m.contains(ctx.gpr[7], 4u)) return kErrorMpegInvalidValue;
        const std::uint32_t au = ctx.gpr[6];
        if (state->active_aus.find(au) != state->active_aus.end()) return kErrorMpegInvalidValue;
        if (!ingest(*state, 0u)) {
            if (!state->ingest_error.empty()) {
                rt_.stop("native MPEG ring input rejected: " + state->ingest_error);
                return kErrorMpegInvalidValue;
            }
            return kErrorMpegNoData;
        }
        if (state->parser.empty()) return kErrorMpegNoData;
        AccessUnit unit = state->parser.pop();
        psp_native_mpeg::metrics_avc_access_unit(unit.pts_90khz);
        write_timestamp(m, au, unit.pts_90khz); write_timestamp(m, au + 8u, unit.dts_90khz);
        if (ctx.gpr[7] != 0u) m.store32(ctx.gpr[7], 1u);
        const std::uint32_t buffer = m.load32(au + 16u);
        m.store32(au + 16u, buffer == 0u ? 1u : buffer);
        m.store32(au + 20u, static_cast<std::uint32_t>(std::min<std::size_t>(unit.elementary_stream.size(), 0xFFFFFFFFu)));
        state->active_aus[au] = std::move(unit);
        return 0u;
    });
    simple(0xE1CE83A7u, "sceMpegGetAtracAu", [state_for, ingest, &m, this](Ctx &ctx) {
        MpegState *state = state_for(ctx.gpr[4]);
        if (state == nullptr || state->streams.find(ctx.gpr[5]) == state->streams.end() ||
            state->streams[ctx.gpr[5]] != 1u || !m.contains(ctx.gpr[6], 24u))
            return kErrorMpegInvalidValue;
        if (ctx.gpr[7] != 0u && !m.contains(ctx.gpr[7], 4u)) return kErrorMpegInvalidValue;
        const std::uint32_t au = ctx.gpr[6];
        if (state->active_audio_aus.find(au) != state->active_audio_aus.end())
            return kErrorMpegInvalidValue;
        if (!ingest(*state, 1u)) {
            if (!state->ingest_error.empty()) {
                rt_.stop("native MPEG ring input rejected: " + state->ingest_error);
                return kErrorMpegInvalidValue;
            }
            return kErrorMpegNoData;
        }
        if (!state->audio_parser) return kErrorMpegNoData;
        auto unit = state->audio_parser->pop();
        if (!unit.has_value()) return kErrorMpegNoData;
        psp_native_mpeg::metrics_audio_access_unit(unit->pts_90khz.value_or(-1));
        write_timestamp(m, au, unit->pts_90khz.value_or(-1));
        write_timestamp(m, au + 8u, -1);
        const std::uint32_t buffer = m.load32(au + 16u);
        m.store32(au + 16u, buffer == 0u ? 1u : buffer);
        m.store32(au + 20u, static_cast<std::uint32_t>(
            psp_native_mpeg::kAtracAccessUnitBytes));
        if (ctx.gpr[7] != 0u) m.store32(ctx.gpr[7], 1u);
        state->active_audio_aus[au] = std::move(*unit);
        return 0u;
    });
    simple(0x0E3C2E9Du, "sceMpegAvcDecode", [state_for, &m, this](Ctx &ctx) {
        MpegState *state = state_for(ctx.gpr[4]);
        // The SDK exposes pBuffer as a void pointer, but the guest ABI passes
        // an address containing the selected framebuffer pointer.  Validate
        // both levels independently before any frame write: a bad slot must
        // not be mistaken for a bad framebuffer, and vice versa.
        if (state == nullptr || ctx.gpr[7] == 0u || ctx.gpr[8] == 0u ||
            !m.contains(ctx.gpr[7], 4u) || !m.contains(ctx.gpr[8], 4u))
            return kErrorMpegInvalidValue;
        const auto it = state->active_aus.find(ctx.gpr[5]);
        if (it == state->active_aus.end()) return kErrorMpegInvalidValue;
        if (state->submitted_aus.find(ctx.gpr[5]) == state->submitted_aus.end()) {
            const auto submit = state->decoder.submit(it->second);
            if (submit == psp_native_mpeg::DecodeResult::unavailable) {
                psp_native_mpeg::metrics_error();
                rt_.stop("native MPEG AVC decoder unavailable"); return kErrorMpegUnsupported;
            }
            if (submit == psp_native_mpeg::DecodeResult::malformed) {
                psp_native_mpeg::metrics_error();
                rt_.stop("native MPEG AVC elementary stream rejected"); return kErrorMpegInvalidValue;
            }
            psp_native_mpeg::metrics_avc_submission();
            state->submitted_aus.insert(ctx.gpr[5]);
            // submit() copies the AU into the decoder/parser.  Release the
            // guest-owned AU immediately, including need_more_input, so a
            // codec-delayed picture cannot deadlock the next GetAvcAu call.
            state->active_aus.erase(it);
        }
        DecodedFrame frame;
        if (state->decoder.pop_frame(frame) != psp_native_mpeg::DecodeResult::frame_ready) {
            state->submitted_aus.erase(ctx.gpr[5]);
            m.store32(ctx.gpr[8], 0u);
            // The AU was consumed successfully; codec buffering is reported
            // through iInit/gotPicture rather than as a failed syscall.
            return 0u;
        }
        std::uint32_t width = ctx.gpr[6] == 0u ? frame.width : ctx.gpr[6];
        const std::size_t bpp = pixel_bytes(state->pixel_format);
        const std::uint64_t total = static_cast<std::uint64_t>(width) * frame.height * bpp;
        if (total > std::numeric_limits<std::size_t>::max() ||
            total > std::numeric_limits<std::uint32_t>::max())
            return kErrorMpegInvalidValue;
        const auto output = psp_native_mpeg::resolve_pointer_slot(
            ctx.gpr[7], static_cast<std::size_t>(total),
            [&m](const std::uint32_t address, const std::size_t size) {
                return m.contains(address, size);
            },
            [&m](const std::uint32_t address) { return m.load32(address); });
        psp_native_mpeg::FrontendOutputEvidence evidence;
        if (!output.has_value() || !write_frame(m, *output, width,
                                                state->pixel_format,
                                                state->output_mode, frame,
                                                &evidence)) {
            psp_native_mpeg::metrics_error();
            return kErrorMpegInvalidValue;
        }
        const auto written_bytes = static_cast<std::uint32_t>(total);
        ge_worker().post([ge_ptr = &this->ge(), address = *output, written_bytes] {
            // GuestMemory has no automatic GE write observer.  Queue the
            // established CPU-write notification after the framebuffer bytes
            // are committed, preserving ordering with display-list/present
            // work on the GE thread.
            ge_ptr->cpu_wrote(address, written_bytes);
        });
        psp_native_mpeg::metrics_avc_output_frame(evidence);
        m.store32(ctx.gpr[8], 1u); state->submitted_aus.erase(ctx.gpr[5]); return 0u;
    });
    simple(0x740FCCD1u, "sceMpegAvcDecodeStop", [state_for, &m, this](Ctx &ctx) {
        MpegState *state = state_for(ctx.gpr[4]);
        if (state == nullptr || ctx.gpr[7] == 0u || !m.contains(ctx.gpr[7], 4u)) return kErrorMpegInvalidValue;
        const auto flushed = state->decoder.flush();
        if (flushed == psp_native_mpeg::DecodeResult::frame_ready) {
            // The SDK/reference contract supplies an output pointer array and
            // frame count for DecodeStop.  This bounded frontend has not yet
            // implemented that delayed-output boundary, so do not discard
            // frames or claim a successful drain.
            rt_.stop("native MPEG AVC decode stop with delayed frames unsupported");
            return kErrorMpegUnsupported;
        }
        if (flushed == psp_native_mpeg::DecodeResult::malformed ||
            flushed == psp_native_mpeg::DecodeResult::unavailable) {
            return kErrorMpegInvalidValue;
        }
        state->decoder.reset(); state->active_aus.clear(); state->submitted_aus.clear();
        m.store32(ctx.gpr[7], 0u);
        return 0u;
    });
    simple(0x4571CC64u, "sceMpegAvcDecodeFlush", [state_for, this](Ctx &ctx) {
        MpegState *state = state_for(ctx.gpr[4]); if (state == nullptr) return kErrorMpegInvalidValue;
        // Functional compatibility inference for this bounded frontend: the
        // PSP call has no output-buffer arguments, so this path resets and
        // discards codec-held delayed frames.  It preserves demux/parser
        // queues and guest AUs that have not yet been submitted.  DecodeStop
        // is the output-buffer drain operation; these reset semantics are not
        // a hardware measurement of the PSP implementation.
        state->decoder.reset(); state->submitted_aus.clear();
        psp_native_mpeg::metrics_flush();
        return 0u;
    });
    simple(0xA11C7026u, "sceMpegAvcDecodeMode", [state_for, &m](Ctx &ctx) {
        MpegState *state = state_for(ctx.gpr[4]);
        if (state == nullptr || ctx.gpr[5] == 0u || !m.contains(ctx.gpr[5], 8u)) return kErrorMpegInvalidValue;
        const std::int32_t mode = static_cast<std::int32_t>(m.load32(ctx.gpr[5] + 4u));
        if (mode < -1 || mode > 3) return kErrorMpegInvalidValue;
        state->output_mode = mode;
        state->pixel_format = mode == 0 ? PixelFormat::rgb5650 : mode == 1 ? PixelFormat::rgb5551 : mode == 2 ? PixelFormat::rgba4444 : PixelFormat::default_8888;
        return 0u;
    });
    simple(0x0F6C18D7u, "sceMpegAvcDecodeDetail", [unsupported](Ctx &ctx) { unsupported(ctx, "AVC decode detail"); return kErrorMpegUnsupported; });
    simple(0x211A057Cu, "sceMpegAvcQueryYCbCrSize", [unsupported](Ctx &ctx) { unsupported(ctx, "YCbCr output"); return kErrorMpegUnsupported; });
    simple(0x67179B1Bu, "sceMpegAvcInitYCbCr", [unsupported](Ctx &ctx) { unsupported(ctx, "YCbCr output"); return kErrorMpegUnsupported; });
    simple(0xF0EB1125u, "sceMpegAvcDecodeYCbCr", [unsupported](Ctx &ctx) { unsupported(ctx, "YCbCr output"); return kErrorMpegUnsupported; });
    simple(0xF2930C9Cu, "sceMpegAvcDecodeStopYCbCr", [unsupported](Ctx &ctx) { unsupported(ctx, "YCbCr output"); return kErrorMpegUnsupported; });
    simple(0x31BD0272u, "sceMpegAvcCsc", [unsupported](Ctx &ctx) { unsupported(ctx, "AVC color conversion"); return kErrorMpegUnsupported; });
    simple(0x800C44DFu, "sceMpegAtracDecode", [state_for, &m, this](Ctx &ctx) {
        MpegState *state = state_for(ctx.gpr[4]);
        if (state == nullptr || ctx.gpr[6] == 0u || !m.contains(ctx.gpr[6], 8192u) ||
            (ctx.gpr[7] != 0u && ctx.gpr[7] != 1u))
            return kErrorMpegInvalidValue;
        const auto it = state->active_audio_aus.find(ctx.gpr[5]);
        if (it == state->active_audio_aus.end()) return kErrorMpegInvalidValue;
        if (!state->audio_decoder) {
            psp_native_audio::CodecParameters parameters;
            psp_native_audio::Error validation_error;
            if (!psp_native_audio::validate_qualified_parameters(
                    it->second.codec_params,
                    psp_native_audio::kQualifiedSampleRateHz,
                    psp_native_audio::kQualifiedChannels,
                    parameters, validation_error)) {
                psp_native_mpeg::metrics_error();
                rt_.stop("native MPEG ATRAC parameters rejected: " + validation_error.message);
                return kErrorMpegUnsupported;
            }
            auto created = Atrac3PlusDecoder::create(parameters);
            if (!created.ok()) {
                psp_native_mpeg::metrics_error();
                rt_.stop("native MPEG ATRAC decoder unavailable: " + created.error.message);
                return kErrorMpegUnsupported;
            }
            state->audio_decoder = std::move(created.decoder);
        }
        const auto decoded = state->audio_decoder->submit(
            it->second.coded.data(), it->second.coded.size());
        if (!decoded.ok()) {
            psp_native_mpeg::metrics_error();
            rt_.stop("native MPEG ATRAC decoder rejected access unit: " + decoded.error.message);
            return kErrorMpegUnsupported;
        }
        const auto &pcm = decoded.frame->interleaved;
        if (pcm.size() != 4096u) {
            psp_native_mpeg::metrics_error();
            return kErrorMpegInvalidValue;
        }
        for (std::size_t i = 0; i < pcm.size(); ++i)
            m.store16(ctx.gpr[6] + static_cast<std::uint32_t>(i * 2u),
                      static_cast<std::uint16_t>(pcm[i]));
        psp_native_mpeg::metrics_audio_pcm_frames(decoded.frame->samples_per_channel);
        state->active_audio_aus.erase(it);
        return 0u;
    });

    rt_.register_hle("sceMpeg", 0xB240A59Eu, [this, &m](psprecomp::Runtime &, Ctx &ctx) {
        const std::uint32_t rb = ctx.gpr[4];
        if (!m.contains(rb, 44u)) { finish(ctx, kErrorMpegInvalidValue); return; }
        const auto requested = static_cast<std::int32_t>(std::min(ctx.gpr[5], ctx.gpr[6]));
        const std::uint32_t callback = m.load32(rb + kRbCallback);
        if (requested <= 0 || callback == 0u) { finish(ctx, 0u); return; }
        const std::uint32_t packets = std::max(m.load32(rb + kRbPackets), 1u);
        const std::uint32_t write_offset = m.load32(rb + kRbPacketsWritten) % packets;
        const std::uint32_t count = std::min(static_cast<std::uint32_t>(requested), packets - write_offset);
        call_guest(ctx, callback, {m.load32(rb + kRbData) + write_offset * kPacketSize, count, m.load32(rb + kRbCallbackArgs)},
                   [&m, rb](std::uint32_t result) {
                       const auto added = static_cast<std::int32_t>(result);
                       if (added > 0) {
                           m.store32(rb + kRbPacketsWritten, m.load32(rb + kRbPacketsWritten) + static_cast<std::uint32_t>(added));
                           m.store32(rb + kRbPacketsAvail, m.load32(rb + kRbPacketsAvail) + static_cast<std::uint32_t>(added));
                       }
                       return result;
                   });
    });
    rt_.nids().add("sceMpeg", 0xB240A59Eu, "sceMpegRingbufferPut");
    for (const std::uint32_t nid : {0x682A619Bu,0x874624D6u,0xC132E22Fu,0xD7A29F46u,0x37295ED8u,0x13407F13u,
        0xB5F6DC87u,0xD8C5F121u,0x606A4649u,0x42560F23u,0x591A4AA2u,0x707B7629u,0xA780CF7Eu,0xCEB870B1u,
        0x167AFD9Eu,0xF8DCB679u,0x21FF80E4u,0x611E9E11u,0xFE246728u,0xE1CE83A7u,0x0E3C2E9Du,0x740FCCD1u,
        0x4571CC64u,0x800C44DFu,0xB240A59Eu,0xA11C7026u,0x0F6C18D7u,0x211A057Cu,0x67179B1Bu,0xF0EB1125u,
        0xF2930C9Cu,0x31BD0272u}) mark(nid);
}

} // namespace pspweb
