#include "native_mpeg.hpp"

#include <algorithm>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdint>
#include <iostream>
#include <vector>

namespace {

struct PointerMemory final {
    std::uint32_t slot_value{0x2000U};
    bool slot_mapped{true};
    bool output_mapped{true};

    [[nodiscard]] bool contains(const std::uint32_t address, const std::size_t size) const noexcept {
        if (address == 0x1000U && size == 4U) return slot_mapped;
        return address == slot_value && size <= 0x1000U && output_mapped;
    }

    [[nodiscard]] std::uint32_t load(const std::uint32_t address) const noexcept {
        assert(address == 0x1000U);
        return slot_value;
    }
};

void put_pts(std::vector<std::uint8_t> &out, std::uint64_t value, std::uint8_t prefix) {
    out.push_back(static_cast<std::uint8_t>((prefix << 4u) | (((value >> 30u) & 7u) << 1u) | 1u));
    out.push_back(static_cast<std::uint8_t>(value >> 22u));
    out.push_back(static_cast<std::uint8_t>(((value >> 15u) & 0x7Fu) << 1u | 1u));
    out.push_back(static_cast<std::uint8_t>(value >> 7u));
    out.push_back(static_cast<std::uint8_t>((value & 0x7Fu) << 1u | 1u));
}

std::vector<std::uint8_t> pes(std::uint64_t pts, std::uint64_t dts,
                              std::vector<std::uint8_t> payload) {
    std::vector<std::uint8_t> out{0, 0, 1, 0xE0, 0, 0};
    const std::uint8_t flags = dts == pts ? 0x80u : 0xC0u;
    const std::uint8_t header_size = dts == pts ? 5u : 10u;
    out.push_back(0x80u); out.push_back(flags); out.push_back(header_size);
    put_pts(out, pts, dts == pts ? 2u : 3u);
    if (dts != pts) put_pts(out, dts, 1u);
    out.insert(out.end(), payload.begin(), payload.end());
    const auto length = static_cast<std::uint16_t>(out.size() - 6u);
    out[4] = static_cast<std::uint8_t>(length >> 8u);
    out[5] = static_cast<std::uint8_t>(length);
    return out;
}

} // namespace

int main() {
    using namespace psp_native_mpeg;
    PesVideoParser parser;
    const std::vector<std::uint8_t> pack{0,0,1,0xBA,0,0,0,0,0,0,0,0,0,0};
    // The first slice is completed by the next PES.  Two PES packets still
    // describe one AVC AU boundary followed by the next AUD, so the parser
    // must not expose one PES as one frame.
    const auto first = pes(90000u, 87000u,
                           {0,0,1,0x07,0x80,0,0,1,0x08,0x80,
                            0,0,1,0x09,0xF0,0,0,1,0x65,0x80});
    const auto second = pes(180000u, 180000u,
                            {0x00,0,0,1,0x09,0xF0,0,0,1,0x41,0x80});
    std::vector<std::uint8_t> input = pack;
    input.insert(input.end(), first.begin(), first.end());
    input.insert(input.end(), second.begin(), second.end());
    for (std::size_t offset = 0; offset < input.size(); offset += 3u) {
        const std::size_t count = std::min<std::size_t>(3u, input.size() - offset);
        parser.append(std::span<const std::uint8_t>(input.data() + offset, count));
    }
    assert(parser.queued_units() == 1u);
    const AccessUnit a = parser.pop();
    assert(a.stream_id == 0xE0u && a.pts_90khz == 90000 && a.dts_90khz == 87000);
    assert(a.elementary_stream == std::vector<std::uint8_t>({
        0,0,1,0x07,0x80,0,0,1,0x08,0x80,
        0,0,1,0x09,0xF0,0,0,1,0x65,0x80,0x00}));
    parser.flush_pending();
    assert(parser.queued_units() == 1u);
    const AccessUnit b = parser.pop();
    assert(b.sequence == a.sequence + 1u && b.pts_90khz == 180000 && b.dts_90khz == -1);
    assert(b.elementary_stream == std::vector<std::uint8_t>({
        0,0,1,0x09,0xF0,0,0,1,0x41,0x80}));
    assert(parser.empty());

    // A valid pair followed by a malformed PES in the same append must report
    // the malformed input even though the first AU was already queued.  This
    // prevents a caller from silently accepting a partially corrupt ring
    // chunk merely because it also contained usable media.
    const auto mixed_first = pes(270000u, 270000u,
                                 {0,0,1,0x09,0xF0,0,0,1,0x65,0x80});
    const auto mixed_second = pes(360000u, 360000u,
                                  {0,0,1,0x09,0xF0,0,0,1,0x41,0x80});
    const std::vector<std::uint8_t> malformed_pes{
        0,0,1,0xE0,0,3,0x80,0x80,5};
    std::vector<std::uint8_t> mixed = mixed_first;
    mixed.insert(mixed.end(), mixed_second.begin(), mixed_second.end());
    mixed.insert(mixed.end(), malformed_pes.begin(), malformed_pes.end());
    PesVideoParser mixed_parser;
    const auto mixed_result = mixed_parser.append(
        std::span<const std::uint8_t>(mixed.data(), mixed.size()));
    assert(mixed_result == ParseResult::malformed);
    assert(mixed_parser.queued_units() == 1u);
    mixed_parser.pop();

    PesVideoParser prefix_only;
    const auto prefix = pes(3u, 3u, {0,0,1,0x07,0x80,0,0,1,0x08,0x80});
    prefix_only.append(std::span<const std::uint8_t>(prefix.data(), prefix.size()));
    prefix_only.flush_pending();
    assert(prefix_only.empty());

    PesVideoParser incomplete;
    const auto one = pes(1u, 1u, {0,0,1,0x09,0xF0,0,0,1,0x65,0x80});
    incomplete.append(std::span<const std::uint8_t>(one.data(), 8u));
    assert(incomplete.empty());
    incomplete.append(std::span<const std::uint8_t>(one.data() + 8u, one.size() - 8u));
    incomplete.flush_pending();
    assert(incomplete.queued_units() == 1u);

    assert(pack_pixel(PixelFormat::default_8888, 0x12, 0x34, 0x56) == 0xFF563412u);
    assert(pack_pixel(PixelFormat::rgb5650, 0xFF, 0, 0) == 0x001Fu);
    assert(pack_pixel(PixelFormat::rgb5650, 0, 0, 0xFF) == 0xF800u);
    assert(pack_pixel(PixelFormat::rgb5551, 0xFF, 0, 0) == 0x801Fu);
    assert(pack_pixel(PixelFormat::rgb5551, 0, 0, 0xFF) == 0xFC00u);
    assert(pack_pixel(PixelFormat::rgba4444, 0xF0, 0xA0, 0x10) == 0xF1AFu);
    PointerMemory pointer_memory;
    const auto resolved = resolve_pointer_slot(
        0x1000U, 0x800U,
        [&pointer_memory](const std::uint32_t address, const std::size_t size) {
            return pointer_memory.contains(address, size);
        },
        [&pointer_memory](const std::uint32_t address) { return pointer_memory.load(address); });
    assert(resolved.has_value() && *resolved == pointer_memory.slot_value);
    pointer_memory.slot_mapped = false;
    assert(!resolve_pointer_slot(
                0x1000U, 0x800U,
                [&pointer_memory](const std::uint32_t address, const std::size_t size) {
                    return pointer_memory.contains(address, size);
                },
                [&pointer_memory](const std::uint32_t address) { return pointer_memory.load(address); })
                .has_value());
    pointer_memory.slot_mapped = true;
    pointer_memory.output_mapped = false;
    assert(!resolve_pointer_slot(
                0x1000U, 0x800U,
                [&pointer_memory](const std::uint32_t address, const std::size_t size) {
                    return pointer_memory.contains(address, size);
                },
                [&pointer_memory](const std::uint32_t address) { return pointer_memory.load(address); })
                .has_value());
    std::cout << "native_mpeg parser/packing checks passed\n";
}
