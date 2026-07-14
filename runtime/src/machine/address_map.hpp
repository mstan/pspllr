#pragma once

#include "profile.hpp"

#include <cstdint>
#include <stdexcept>

namespace psprecomp::machine {

enum class PrivilegeMode : std::uint8_t {
    User,
    Kernel,
};

enum class VirtualSegment : std::uint8_t {
    Ku0,
    Ku1,
    K0,
    K1,
};

enum class CachePolicy : std::uint8_t {
    Cached,
    Uncached,
};

enum class PhysicalRegion : std::uint8_t {
    Scratchpad,
    Vram,
    MainRam,
    Mmio,
    BootRom,
};

enum class VramView : std::uint8_t {
    // Identifies the four bus-visible 2 MiB windows. The memory subsystem must
    // still implement the byte-lane transform for the swizzled views.
    None,
    LinearPrimary,
    SwizzledMirror1,
    LinearMirror2,
    SwizzledMirror3,
};

enum class AddressFault : std::uint8_t {
    UnsupportedSegment,
    PrivilegeViolation,
    UnmappedPhysicalAddress,
};

class AddressError final : public std::runtime_error {
public:
    AddressError(AddressFault fault, std::uint32_t address, const char* message);

    [[nodiscard]] AddressFault fault() const noexcept;
    [[nodiscard]] std::uint32_t address() const noexcept;

private:
    AddressFault fault_;
    std::uint32_t address_;
};

struct AddressTranslation final {
    std::uint32_t virtual_address;
    std::uint32_t physical_address;
    VirtualSegment segment;
    CachePolicy cache_policy;
    PrivilegeMode minimum_privilege;
    PhysicalRegion region;
    VramView vram_view;
};

class AddressMap final {
public:
    explicit AddressMap(MachineProfile profile);

    [[nodiscard]] AddressTranslation translate(
        std::uint32_t virtual_address,
        PrivilegeMode current_privilege) const;

    [[nodiscard]] PhysicalRegion classify(std::uint32_t physical_address) const;

private:
    MachineProfile profile_;
};

}  // namespace psprecomp::machine
