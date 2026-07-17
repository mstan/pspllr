#include "address_map.hpp"

#include <cstdint>
#include <limits>
#include <sstream>
#include <string>

namespace psprecomp::machine {
namespace {

constexpr std::uint32_t kPhysicalMask = 0x1FFFFFFFU;
constexpr std::uint32_t kKu0GapBase = 0x20000000U;
constexpr std::uint32_t kKu1Base = 0x40000000U;
constexpr std::uint32_t kKu1GapBase = 0x60000000U;
constexpr std::uint32_t kK0Base = 0x80000000U;
constexpr std::uint32_t kK1Base = 0xA0000000U;
constexpr std::uint32_t kK2Base = 0xC0000000U;

constexpr std::uint32_t kScratchpadBase = 0x00010000U;
constexpr std::uint32_t kScratchpadEnd = kScratchpadBase + 16U * 1024U;
constexpr std::uint32_t kVramBase = 0x04000000U;
constexpr std::uint32_t kVramMirrorEnd = 0x04800000U;
constexpr std::uint32_t kMainRamBase = 0x08000000U;
constexpr std::uint32_t kMmioBase = 0x1C000000U;
constexpr std::uint32_t kBootRomBase = 0x1FC00000U;

std::string error_message(const char* message, const std::uint32_t address) {
    std::ostringstream output;
    output << message << " (address=0x" << std::hex << address << ')';
    return output.str();
}

bool in_half_open_range(
    const std::uint32_t value,
    const std::uint32_t begin,
    const std::uint64_t end) noexcept {
    return value >= begin && static_cast<std::uint64_t>(value) < end;
}

VramView vram_view(const std::uint32_t physical_address) noexcept {
    if (!in_half_open_range(physical_address, kVramBase, kVramMirrorEnd)) {
        return VramView::None;
    }
    switch ((physical_address - kVramBase) / (2U * 1024U * 1024U)) {
    case 0U:
        return VramView::LinearPrimary;
    case 1U:
        return VramView::SwizzledMirror1;
    case 2U:
        return VramView::LinearMirror2;
    case 3U:
        return VramView::SwizzledMirror3;
    default:
        return VramView::None;
    }
}

}  // namespace

AddressError::AddressError(
    const AddressFault fault,
    const std::uint32_t address,
    const char* const message)
    : std::runtime_error(error_message(message, address)), fault_(fault), address_(address) {}

AddressFault AddressError::fault() const noexcept {
    return fault_;
}

std::uint32_t AddressError::address() const noexcept {
    return address_;
}

AddressMap::AddressMap(const MachineProfile profile) : profile_(profile) {
    const auto& identity = profile_.identity();
    if (identity.schema != MachineProfileSchema::V1 ||
        identity.model_generation != ModelGeneration::Psp1000_01g ||
        identity.firmware_version != FirmwareVersion::V6_61) {
        throw std::invalid_argument("address map accepts only the locked 01g machine profile");
    }
    if (identity.ram_size_bytes != 32U * 1024U * 1024U) {
        throw std::invalid_argument("01g main RAM extent must be exactly 32 MiB");
    }
    constexpr std::uint32_t kMaximumBootRomExtent = 4U * 1024U * 1024U;
    if (profile_.boot_rom_size_bytes() > kMaximumBootRomExtent) {
        throw std::invalid_argument("boot ROM extent crosses the 29-bit physical address limit");
    }
}

AddressTranslation AddressMap::translate(
    const std::uint32_t virtual_address,
    const PrivilegeMode current_privilege) const {
    VirtualSegment segment;
    CachePolicy cache_policy;
    PrivilegeMode minimum_privilege;

    if (virtual_address < kKu0GapBase) {
        segment = VirtualSegment::Ku0;
        cache_policy = CachePolicy::Cached;
        minimum_privilege = PrivilegeMode::User;
    } else if (virtual_address < kKu1Base) {
        throw AddressError(
            AddressFault::UnsupportedSegment,
            virtual_address,
            "unmapped KU0 repeated window is unsupported on Allegrex");
    } else if (virtual_address < kKu1GapBase) {
        segment = VirtualSegment::Ku1;
        cache_policy = CachePolicy::Uncached;
        minimum_privilege = PrivilegeMode::User;
    } else if (virtual_address < kK0Base) {
        throw AddressError(
            AddressFault::UnsupportedSegment,
            virtual_address,
            "unmapped KU1 repeated window is unsupported on Allegrex");
    } else if (virtual_address < kK1Base) {
        segment = VirtualSegment::K0;
        cache_policy = CachePolicy::Cached;
        minimum_privilege = PrivilegeMode::Kernel;
    } else if (virtual_address < kK2Base) {
        segment = VirtualSegment::K1;
        cache_policy = CachePolicy::Uncached;
        minimum_privilege = PrivilegeMode::Kernel;
    } else {
        throw AddressError(
            AddressFault::UnsupportedSegment,
            virtual_address,
            "K2/K3 translation is unsupported without a defined mapping");
    }

    if (minimum_privilege == PrivilegeMode::Kernel && current_privilege != PrivilegeMode::Kernel) {
        throw AddressError(
            AddressFault::PrivilegeViolation,
            virtual_address,
            "user mode cannot access a kernel segment");
    }

    const std::uint32_t physical_address = virtual_address & kPhysicalMask;
    const auto region = classify(physical_address);
    return {
        virtual_address,
        physical_address,
        segment,
        cache_policy,
        minimum_privilege,
        region,
        region == PhysicalRegion::Vram ? vram_view(physical_address) : VramView::None,
    };
}

PhysicalRegion AddressMap::classify(const std::uint32_t physical_address) const {
    if (physical_address > kPhysicalMask) {
        throw AddressError(
            AddressFault::UnmappedPhysicalAddress,
            physical_address,
            "physical address exceeds the 29-bit PSP bus");
    }
    if (in_half_open_range(physical_address, kScratchpadBase, kScratchpadEnd)) {
        return PhysicalRegion::Scratchpad;
    }
    if (in_half_open_range(physical_address, kVramBase, kVramMirrorEnd)) {
        return PhysicalRegion::Vram;
    }
    const std::uint64_t ram_end =
        static_cast<std::uint64_t>(kMainRamBase) + profile_.identity().ram_size_bytes;
    if (in_half_open_range(physical_address, kMainRamBase, ram_end)) {
        return PhysicalRegion::MainRam;
    }
    if (in_half_open_range(physical_address, kMmioBase, kBootRomBase)) {
        return PhysicalRegion::Mmio;
    }
    const std::uint64_t boot_rom_end =
        static_cast<std::uint64_t>(kBootRomBase) + profile_.boot_rom_size_bytes();
    if (in_half_open_range(physical_address, kBootRomBase, boot_rom_end)) {
        return PhysicalRegion::BootRom;
    }
    throw AddressError(
        AddressFault::UnmappedPhysicalAddress,
        physical_address,
        "physical address is not in a region defined by the locked profile");
}

std::optional<std::uint32_t> AddressMap::cached_main_ram_span_offset(
    const std::uint32_t virtual_address,
    const std::uint32_t size,
    const PrivilegeMode current_privilege) const noexcept {
    if (size == 0U) {
        return std::nullopt;
    }
    const auto end_wide = static_cast<std::uint64_t>(virtual_address) +
                          static_cast<std::uint64_t>(size) - 1U;
    if (end_wide > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }

    try {
        const auto start = translate(virtual_address, current_privilege);
        const auto end = translate(static_cast<std::uint32_t>(end_wide),
                                   current_privilege);
        if (start.cache_policy != CachePolicy::Cached ||
            end.cache_policy != CachePolicy::Cached ||
            start.region != PhysicalRegion::MainRam ||
            end.region != PhysicalRegion::MainRam ||
            start.segment != end.segment ||
            end.physical_address < start.physical_address ||
            end.physical_address - start.physical_address != size - 1U) {
            return std::nullopt;
        }
        return start.physical_address - kMainRamBase;
    } catch (...) {
        return std::nullopt;
    }
}

}  // namespace psprecomp::machine
