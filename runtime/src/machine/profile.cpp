#include "profile.hpp"

#include "../../../profiles/01g-661.generated.hpp"

#include <array>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace psprecomp::machine {
namespace {

constexpr std::uint32_t kMaximumBootRomExtent = 4U * 1024U * 1024U;

std::uint8_t decode_lower_hex(const char character) {
    if (character >= '0' && character <= '9') {
        return static_cast<std::uint8_t>(character - '0');
    }
    if (character >= 'a' && character <= 'f') {
        return static_cast<std::uint8_t>(10 + character - 'a');
    }
    throw std::invalid_argument("SHA-256 identity must use lowercase hexadecimal");
}

void require_generated_label(
    const std::string_view actual,
    const std::string_view expected,
    const char* const field) {
    if (actual != expected) {
        throw std::logic_error(std::string("generated locked-profile ") + field + " is invalid");
    }
}

void require_generated_value(
    const std::uint32_t actual,
    const std::uint32_t expected,
    const char* const field) {
    if (actual != expected) {
        throw std::logic_error(std::string("generated locked-profile ") + field + " is invalid");
    }
}

void require_generated_nonzero(
    const std::uint32_t actual,
    const char* const field) {
    if (actual == 0U) {
        throw std::logic_error(std::string("generated locked-profile ") + field + " is empty");
    }
}

}  // namespace

Sha256Digest::Sha256Digest(std::array<std::uint8_t, 32> bytes) noexcept
    : bytes_(std::move(bytes)) {}

Sha256Digest Sha256Digest::from_lower_hex(const std::string_view text) {
    if (text.size() != 64U) {
        throw std::invalid_argument("SHA-256 identity must contain exactly 64 hex characters");
    }
    std::array<std::uint8_t, 32> bytes{};
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        const auto high = decode_lower_hex(text[index * 2U]);
        const auto low = decode_lower_hex(text[index * 2U + 1U]);
        bytes[index] = static_cast<std::uint8_t>(
            static_cast<std::uint8_t>(high << 4U) | low);
    }
    return Sha256Digest(bytes);
}

const std::array<std::uint8_t, 32>& Sha256Digest::bytes() const noexcept {
    return bytes_;
}

std::string Sha256Digest::lower_hex() const {
    constexpr char kHex[] = "0123456789abcdef";
    std::string result(64U, '0');
    for (std::size_t index = 0; index < bytes_.size(); ++index) {
        result[index * 2U] = kHex[bytes_[index] >> 4U];
        result[index * 2U + 1U] = kHex[bytes_[index] & 0x0FU];
    }
    return result;
}

bool operator==(const Sha256Digest& left, const Sha256Digest& right) noexcept {
    return left.bytes_ == right.bytes_;
}

bool operator!=(const Sha256Digest& left, const Sha256Digest& right) noexcept {
    return !(left == right);
}

MachineProfile::MachineProfile(
    MachineProfileIdentity identity,
    const std::uint32_t boot_rom_size_bytes)
    : identity_(std::move(identity)), boot_rom_size_bytes_(boot_rom_size_bytes) {
    if (boot_rom_size_bytes_ > kMaximumBootRomExtent) {
        throw std::invalid_argument("boot ROM extent crosses the 29-bit physical address limit");
    }
}

MachineProfile MachineProfile::locked_01g_661(const std::uint32_t boot_rom_size_bytes) {
    namespace locked = generated::profile_01g_661;
    require_generated_label(locked::kSchema, "psprecomp.machine-profile.v1", "schema");
    require_generated_label(locked::kModelGeneration, "01g", "model generation");
    require_generated_label(locked::kFirmwareVersion, "6.61", "firmware version");
    require_generated_label(
        locked::kIdstorageRecipe,
        "psprecomp.synthetic-idstorage.01g.v1",
        "idstorage recipe");
    require_generated_value(
        locked::kRamSizeBytes, 32U * 1024U * 1024U, "RAM extent");
    require_generated_nonzero(locked::kFlash0FileCount, "Flash0 inventory");

    MachineProfileIdentity identity{
        MachineProfileSchema::V1,
        ModelGeneration::Psp1000_01g,
        FirmwareVersion::V6_61,
        locked::kRamSizeBytes,
        {locked::kFlash0FileCount,
         Sha256Digest::from_lower_hex(locked::kFlash0ManifestSha256)},
        {IdstorageRecipe::Synthetic01gV1,
         Sha256Digest::from_lower_hex(locked::kIdstoragePresenceSha256)},
        Sha256Digest::from_lower_hex(locked::kMachineProfileSha256),
    };
    return MachineProfile(std::move(identity), boot_rom_size_bytes);
}

const MachineProfileIdentity& MachineProfile::identity() const noexcept {
    return identity_;
}

std::uint32_t MachineProfile::boot_rom_size_bytes() const noexcept {
    return boot_rom_size_bytes_;
}

}  // namespace psprecomp::machine
