#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace psprecomp::machine {

enum class MachineProfileSchema : std::uint8_t {
    V1,
};

enum class ModelGeneration : std::uint8_t {
    Psp1000_01g,
};

enum class FirmwareVersion : std::uint8_t {
    V6_61,
};

enum class IdstorageRecipe : std::uint8_t {
    Synthetic01gV1,
};

class Sha256Digest final {
public:
    static Sha256Digest from_lower_hex(std::string_view text);

    [[nodiscard]] const std::array<std::uint8_t, 32>& bytes() const noexcept;
    [[nodiscard]] std::string lower_hex() const;

    friend bool operator==(const Sha256Digest& left, const Sha256Digest& right) noexcept;
    friend bool operator!=(const Sha256Digest& left, const Sha256Digest& right) noexcept;

private:
    explicit Sha256Digest(std::array<std::uint8_t, 32> bytes) noexcept;

    std::array<std::uint8_t, 32> bytes_;
};

struct Flash0Identity final {
    std::uint32_t file_count;
    Sha256Digest manifest_digest;
};

struct IdstorageIdentity final {
    IdstorageRecipe recipe;
    Sha256Digest presence_digest;
};

struct MachineProfileIdentity final {
    MachineProfileSchema schema;
    ModelGeneration model_generation;
    FirmwareVersion firmware_version;
    std::uint32_t ram_size_bytes;
    Flash0Identity flash0;
    IdstorageIdentity idstorage;
    Sha256Digest machine_profile_digest;
};

class MachineProfile final {
public:
    static MachineProfile locked_01g_661(std::uint32_t boot_rom_size_bytes);

    [[nodiscard]] const MachineProfileIdentity& identity() const noexcept;
    [[nodiscard]] std::uint32_t boot_rom_size_bytes() const noexcept;

private:
    MachineProfile(MachineProfileIdentity identity, std::uint32_t boot_rom_size_bytes);

    MachineProfileIdentity identity_;
    std::uint32_t boot_rom_size_bytes_;
};

}  // namespace psprecomp::machine
