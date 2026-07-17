#include "address_map.hpp"
#include "profile.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

using psprecomp::machine::AddressError;
using psprecomp::machine::AddressFault;
using psprecomp::machine::AddressMap;
using psprecomp::machine::CachePolicy;
using psprecomp::machine::FirmwareVersion;
using psprecomp::machine::IdstorageRecipe;
using psprecomp::machine::MachineProfile;
using psprecomp::machine::MachineProfileSchema;
using psprecomp::machine::PhysicalRegion;
using psprecomp::machine::PrivilegeMode;
using psprecomp::machine::Sha256Digest;
using psprecomp::machine::VirtualSegment;
using psprecomp::machine::VramView;

static_assert(noexcept(std::declval<const AddressMap&>()
                           .cached_main_ram_span_offset(
                               0U, 1U, PrivilegeMode::User)),
              "cached Main RAM span classifier must remain noexcept");

[[noreturn]] void fail(const char* const message) {
    std::cerr << "address-map test failure: " << message << '\n';
    std::exit(EXIT_FAILURE);
}

void require(const bool condition, const char* const message) {
    if (!condition) {
        fail(message);
    }
}

template <typename Action>
void require_fault(Action action, const AddressFault expected, const char* const message) {
    try {
        action();
    } catch (const AddressError& error) {
        require(error.fault() == expected, message);
        return;
    }
    fail(message);
}

template <typename Action>
void require_invalid_argument(Action action, const char* const message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    fail(message);
}

void test_profile_identity() {
    const auto profile = MachineProfile::locked_01g_661(0x1000U);
    const auto& identity = profile.identity();
    require(identity.schema == MachineProfileSchema::V1, "profile schema identity");
    require(identity.model_generation == psprecomp::machine::ModelGeneration::Psp1000_01g,
            "profile model identity");
    require(identity.firmware_version == FirmwareVersion::V6_61,
            "profile firmware identity");
    require(identity.ram_size_bytes == 32U * 1024U * 1024U, "profile RAM identity");
    require(identity.flash0.file_count == 407U, "profile Flash0 file count identity");
    require(identity.flash0.manifest_digest.lower_hex() ==
                "70d457e0f2ea43bbb4f7b5a565ababf746ee50ba45b83f30cc05eb1a0a42cb5c",
            "profile Flash0 digest identity");
    require(identity.idstorage.recipe == IdstorageRecipe::Synthetic01gV1,
            "profile idstorage recipe identity");
    require(identity.idstorage.presence_digest.lower_hex() ==
                "3384025dfe10bcd94f739534707a21729e136b42b2c52d674d16a1582bee2700",
            "profile idstorage presence identity");
    require(identity.machine_profile_digest.lower_hex() ==
                "6455c6dac80a433559beb42b43ca85fddbcf243f12acbb9213980e62d6bd787d",
            "canonical machine-profile digest identity");
    require(profile.boot_rom_size_bytes() == 0x1000U, "boot ROM extent metadata");

    const auto all_zero = Sha256Digest::from_lower_hex(std::string(64U, '0'));
    require(all_zero.bytes()[0] == 0U && all_zero.lower_hex() == std::string(64U, '0'),
            "SHA-256 value round trip");
    require_invalid_argument(
        [] { static_cast<void>(Sha256Digest::from_lower_hex(std::string(63U, '0'))); },
        "short SHA-256 rejection");
    require_invalid_argument(
        [] { static_cast<void>(Sha256Digest::from_lower_hex(std::string(65U, '0'))); },
        "long SHA-256 rejection");
    require_invalid_argument(
        [] { static_cast<void>(Sha256Digest::from_lower_hex(std::string(63U, '0') + "g")); },
        "non-hex SHA-256 rejection");
    require_invalid_argument(
        [] { static_cast<void>(Sha256Digest::from_lower_hex(std::string(63U, '0') + "A")); },
        "uppercase SHA-256 rejection");
}

void test_alias_equivalence_and_metadata(const AddressMap& map) {
    const auto ku0 = map.translate(0x08001234U, PrivilegeMode::User);
    const auto ku1 = map.translate(0x48001234U, PrivilegeMode::User);
    const auto k0 = map.translate(0x88001234U, PrivilegeMode::Kernel);
    const auto k1 = map.translate(0xA8001234U, PrivilegeMode::Kernel);
    require(ku0.physical_address == 0x08001234U, "KU0 physical translation");
    require(ku0.physical_address == ku1.physical_address, "KU0/KU1 alias");
    require(ku0.physical_address == k0.physical_address, "KU0/K0 alias");
    require(ku0.physical_address == k1.physical_address, "KU0/K1 alias");
    require(ku0.segment == VirtualSegment::Ku0, "KU0 segment metadata");
    require(ku1.segment == VirtualSegment::Ku1, "KU1 segment metadata");
    require(k0.segment == VirtualSegment::K0, "K0 segment metadata");
    require(k1.segment == VirtualSegment::K1, "K1 segment metadata");
    require(ku0.cache_policy == CachePolicy::Cached, "KU0 cache metadata");
    require(ku1.cache_policy == CachePolicy::Uncached, "KU1 cache metadata");
    require(k0.cache_policy == CachePolicy::Cached, "K0 cache metadata");
    require(k1.cache_policy == CachePolicy::Uncached, "K1 cache metadata");
    require(ku0.minimum_privilege == PrivilegeMode::User, "KU0 privilege metadata");
    require(k0.minimum_privilege == PrivilegeMode::Kernel, "K0 privilege metadata");
    require(ku0.region == PhysicalRegion::MainRam, "RAM region metadata");
    require(ku0.vram_view == VramView::None, "non-VRAM view metadata");
}

void test_regions_and_boundaries(const AddressMap& map) {
    require(map.classify(0x00010000U) == PhysicalRegion::Scratchpad, "scratchpad start");
    require(map.classify(0x00013FFFU) == PhysicalRegion::Scratchpad, "scratchpad end");
    require_fault([&] { static_cast<void>(map.classify(0x00014000U)); },
                  AddressFault::UnmappedPhysicalAddress, "scratchpad exclusive end");

    require(map.classify(0x04000000U) == PhysicalRegion::Vram, "VRAM start");
    require(map.classify(0x041FFFFFU) == PhysicalRegion::Vram, "VRAM primary end");
    require(map.classify(0x04200000U) == PhysicalRegion::Vram, "VRAM mirror 1 start");
    require(map.classify(0x047FFFFFU) == PhysicalRegion::Vram, "VRAM mirror 3 end");
    require_fault([&] { static_cast<void>(map.classify(0x04800000U)); },
                  AddressFault::UnmappedPhysicalAddress, "VRAM mirror exclusive end");

    require(map.translate(0x04000000U, PrivilegeMode::User).vram_view ==
                VramView::LinearPrimary,
            "VRAM primary view metadata");
    require(map.translate(0x04200000U, PrivilegeMode::User).vram_view ==
                VramView::SwizzledMirror1,
            "VRAM first swizzled mirror metadata");
    require(map.translate(0x04400000U, PrivilegeMode::User).vram_view ==
                VramView::LinearMirror2,
            "VRAM second linear mirror metadata");
    require(map.translate(0x04600000U, PrivilegeMode::User).vram_view ==
                VramView::SwizzledMirror3,
            "VRAM third swizzled mirror metadata");
    require(map.translate(0x44200000U, PrivilegeMode::User).vram_view ==
                VramView::SwizzledMirror1,
            "uncached VRAM mirror metadata");

    require(map.classify(0x08000000U) == PhysicalRegion::MainRam, "RAM start");
    require(map.classify(0x09FFFFFFU) == PhysicalRegion::MainRam, "RAM end");
    require_fault([&] { static_cast<void>(map.classify(0x0A000000U)); },
                  AddressFault::UnmappedPhysicalAddress, "RAM exclusive end");

    require(map.classify(0x1C000000U) == PhysicalRegion::Mmio, "MMIO start");
    require(map.classify(0x1FBFFFFFU) == PhysicalRegion::Mmio, "MMIO end");
    require(map.classify(0x1FC00000U) == PhysicalRegion::BootRom, "boot ROM start");
    require(map.classify(0x1FC00FFFU) == PhysicalRegion::BootRom, "boot ROM loaded end");
    require_fault([&] { static_cast<void>(map.classify(0x1FC01000U)); },
                  AddressFault::UnmappedPhysicalAddress, "boot ROM extent is explicit");
    require_fault([&] { static_cast<void>(map.classify(0x20000000U)); },
                  AddressFault::UnmappedPhysicalAddress, "physical bus overflow");
}

void test_rejection_paths(const AddressMap& map) {
    require_fault([&] { static_cast<void>(map.translate(0x88000000U, PrivilegeMode::User)); },
                  AddressFault::PrivilegeViolation, "user K0 rejection");
    require_fault([&] { static_cast<void>(map.translate(0xA8000000U, PrivilegeMode::User)); },
                  AddressFault::PrivilegeViolation, "user K1 rejection");
    require_fault([&] { static_cast<void>(map.translate(0xC8000000U, PrivilegeMode::Kernel)); },
                  AddressFault::UnsupportedSegment, "K2 rejection");
    require_fault([&] { static_cast<void>(map.translate(0xE8000000U, PrivilegeMode::Kernel)); },
                  AddressFault::UnsupportedSegment, "K3 rejection");
    require_fault([&] { static_cast<void>(map.translate(0x28001234U, PrivilegeMode::User)); },
                  AddressFault::UnsupportedSegment, "invalid KU0 repeated window rejection");
    require_fault([&] { static_cast<void>(map.translate(0x68001234U, PrivilegeMode::User)); },
                  AddressFault::UnsupportedSegment, "invalid KU1 repeated window rejection");
}

std::optional<std::uint32_t> reference_cached_main_ram_span(
    const std::uint32_t address,
    const std::uint32_t size,
    const PrivilegeMode privilege) noexcept {
    if (size == 0U) {
        return std::nullopt;
    }
    const auto end_wide = static_cast<std::uint64_t>(address) + size - 1U;
    if (end_wide > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }
    const auto end = static_cast<std::uint32_t>(end_wide);
    const auto eligible = [privilege](const std::uint32_t value) noexcept {
        if (value < 0x20000000U) {
            return true;
        }
        return value >= 0x80000000U && value < 0xA0000000U &&
               privilege == PrivilegeMode::Kernel;
    };
    if (!eligible(address) || !eligible(end)) {
        return std::nullopt;
    }
    const auto physical_start = address & 0x1FFFFFFFU;
    const auto physical_end = end & 0x1FFFFFFFU;
    if (physical_start < 0x08000000U || physical_start >= 0x0A000000U ||
        physical_end < 0x08000000U || physical_end >= 0x0A000000U ||
        physical_end < physical_start ||
        physical_end - physical_start != size - 1U) {
        return std::nullopt;
    }
    return physical_start - 0x08000000U;
}

void require_span(const AddressMap& map,
                  const std::uint32_t address,
                  const std::uint32_t size,
                  const PrivilegeMode privilege,
                  const std::optional<std::uint32_t> expected,
                  const char* const message) {
    const auto actual =
        map.cached_main_ram_span_offset(address, size, privilege);
    require(actual == expected, message);
}

void test_cached_main_ram_span_directed(const AddressMap& map) {
    constexpr std::array<std::uint32_t, 6> sizes{{0U, 1U, 2U, 4U, 32U, 64U}};
    for (const auto size : sizes) {
        const auto expected = size == 0U
                                  ? std::optional<std::uint32_t>{}
                                  : std::optional<std::uint32_t>{0x1234U};
        require_span(map, 0x08001234U, size, PrivilegeMode::User, expected,
                     "KU0 user cached RAM span");
        require_span(map, 0x08001234U, size, PrivilegeMode::Kernel, expected,
                     "KU0 kernel cached RAM span");
        require_span(map, 0x88001234U, size, PrivilegeMode::Kernel, expected,
                     "K0 kernel cached RAM alias span");
        require_span(map, 0x88001234U, size, PrivilegeMode::User, std::nullopt,
                     "K0 user span rejection");
        require_span(map, 0x48001234U, size, PrivilegeMode::User, std::nullopt,
                     "KU1 uncached span rejection");
        require_span(map, 0xA8001234U, size, PrivilegeMode::Kernel,
                     std::nullopt, "K1 uncached span rejection");
    }

    require_span(map, 0x08000000U, 1U, PrivilegeMode::User, 0U,
                 "RAM first byte span");
    require_span(map, 0x09FFFFFFU, 1U, PrivilegeMode::User, 0x01FFFFFFU,
                 "RAM last byte span");
    require_span(map, 0x09FFFFFCU, 4U, PrivilegeMode::User, 0x01FFFFFCU,
                 "RAM last word span");
    require_span(map, 0x09FFFFE0U, 32U, PrivilegeMode::User, 0x01FFFFE0U,
                 "RAM last cache-line span");
    require_span(map, 0x09FFFFFFU, 2U, PrivilegeMode::User, std::nullopt,
                 "RAM exclusive-end crossing");
    require_span(map, 0x09FFFFFCU, 5U, PrivilegeMode::User, std::nullopt,
                 "RAM word-plus-one crossing");
    require_span(map, 0x09FFFFE0U, 33U, PrivilegeMode::User, std::nullopt,
                 "RAM cache-line-plus-one crossing");
    require_span(map, 0x07FFFFFFU, 2U, PrivilegeMode::User, std::nullopt,
                 "unmapped-to-RAM crossing");

    for (const auto address :
         std::array<std::uint32_t, 8>{{0x00010000U, 0x04000000U,
                                      0x1C000000U, 0x1FC00000U,
                                      0x80010000U, 0x84000000U,
                                      0x9C000000U, 0x9FC00000U}}) {
        require_span(map, address, 1U, PrivilegeMode::Kernel, std::nullopt,
                     "cached non-RAM region rejection");
    }
    for (const auto address :
         std::array<std::uint32_t, 4>{{0x28000000U, 0x68000000U,
                                      0xC8000000U, 0xE8000000U}}) {
        require_span(map, address, 4U, PrivilegeMode::Kernel, std::nullopt,
                     "unsupported segment span rejection");
    }
    require_span(map, 0xFFFFFFFFU, 2U, PrivilegeMode::Kernel, std::nullopt,
                 "uint32 two-byte wrap rejection");
    require_span(map, 0xFFFFFFFCU, 4U, PrivilegeMode::Kernel, std::nullopt,
                 "unsupported terminal word rejection");
    require_span(map, 0xFFFFFFFCU, 5U, PrivilegeMode::Kernel, std::nullopt,
                 "uint32 word-plus-one wrap rejection");
    require_span(map, 0x88000000U, 0x20000000U, PrivilegeMode::Kernel,
                 std::nullopt, "K0 cross-region span rejection");
}

std::uint32_t next_random(std::uint32_t& state) noexcept {
    state ^= state << 13U;
    state ^= state >> 17U;
    state ^= state << 5U;
    return state;
}

void test_cached_main_ram_span_differential(const AddressMap& map) {
    constexpr std::array<std::uint32_t, 18> boundary_addresses{{
        0U,          0x07FFFFFFU, 0x08000000U, 0x08000001U,
        0x09FFFFDFU, 0x09FFFFE0U, 0x09FFFFFFU, 0x0A000000U,
        0x1FFFFFFFU, 0x20000000U, 0x48000000U, 0x7FFFFFFFU,
        0x87FFFFFFU, 0x88000000U, 0x89FFFFFFU, 0x8A000000U,
        0x9FFFFFFFU, 0xFFFFFFFFU,
    }};
    constexpr std::array<std::uint32_t, 10> sizes{{
        0U, 1U, 2U, 4U, 31U, 32U, 33U, 64U, 0x02000000U,
        std::numeric_limits<std::uint32_t>::max(),
    }};
    for (const auto address : boundary_addresses) {
        for (const auto size : sizes) {
            for (const auto privilege :
                 {PrivilegeMode::User, PrivilegeMode::Kernel}) {
                require(map.cached_main_ram_span_offset(address, size,
                                                        privilege) ==
                            reference_cached_main_ram_span(address, size,
                                                           privilege),
                        "directed cached-RAM differential");
            }
        }
    }

    std::uint32_t random = 0x6D2B79F5U;
    for (std::uint32_t iteration = 0U; iteration < 50000U; ++iteration) {
        std::uint32_t address = next_random(random);
        std::uint32_t size = next_random(random);
        if ((iteration & 1U) != 0U) {
            const auto alias = (iteration & 2U) == 0U ? 0x08000000U
                                                       : 0x88000000U;
            address = alias + (next_random(random) & 0x01FFFFFFU);
            constexpr std::array<std::uint32_t, 8> focused_sizes{{
                0U, 1U, 2U, 4U, 31U, 32U, 33U, 64U,
            }};
            size = focused_sizes[next_random(random) % focused_sizes.size()];
        }
        const auto privilege = (next_random(random) & 1U) == 0U
                                   ? PrivilegeMode::User
                                   : PrivilegeMode::Kernel;
        require(map.cached_main_ram_span_offset(address, size, privilege) ==
                    reference_cached_main_ram_span(address, size, privilege),
                "deterministic cached-RAM differential");
    }
}

void test_profile_extent_validation() {
    bool threw = false;
    try {
        static_cast<void>(MachineProfile::locked_01g_661(0x00400001U));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "boot ROM extent overflow rejection");

    const AddressMap empty_boot(MachineProfile::locked_01g_661(0));
    require_fault([&] { static_cast<void>(empty_boot.classify(0x1FC00000U)); },
                  AddressFault::UnmappedPhysicalAddress, "zero boot ROM extent");
}

}  // namespace

int main() {
    test_profile_identity();
    const AddressMap map(MachineProfile::locked_01g_661(0x1000U));
    test_alias_equivalence_and_metadata(map);
    test_regions_and_boundaries(map);
    test_rejection_paths(map);
    test_cached_main_ram_span_directed(map);
    test_cached_main_ram_span_differential(map);
    test_profile_extent_validation();
    std::cout << "address-map tests passed\n";
    return EXIT_SUCCESS;
}
