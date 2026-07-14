#include "address_map.hpp"
#include "profile.hpp"

#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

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
    test_profile_extent_validation();
    std::cout << "address-map tests passed\n";
    return EXIT_SUCCESS;
}
