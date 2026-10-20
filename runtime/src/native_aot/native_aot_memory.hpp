#pragma once

#include "../cpu/interpreter.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace psprecomp::native_aot {

// One authoritative guest-memory image for the standalone AOT bridge.  The
// donor-facing GuestMemory view (guest_memory.hpp) only forwards to this
// object; it never owns or copies guest RAM.
class NativeAotMemory final : public cpu::Memory {
 public:
  static constexpr std::uint32_t kPhysicalBase = 0x08000000U;

  explicit NativeAotMemory(std::uint32_t size_bytes = 32U * 1024U * 1024U);

  [[nodiscard]] bool fetch_u32(const cpu::CpuState& state,
                               std::uint32_t address, std::uint32_t& value,
                               cpu::MemoryFault& fault) override;
  [[nodiscard]] bool load(const cpu::CpuState& state, std::uint32_t address,
                          std::uint32_t size, std::uint32_t& value,
                          cpu::MemoryFault& fault) override;
  [[nodiscard]] bool store(const cpu::CpuState& state, std::uint32_t address,
                           std::uint32_t value, std::uint32_t size,
                           cpu::MemoryFault& fault) override;
  [[nodiscard]] bool load_u32x4(
      const cpu::CpuState& state, std::uint32_t address,
      std::array<std::uint32_t, 4>& values,
      cpu::MemoryFault& fault) override;
  [[nodiscard]] bool store_u32x4(
      const cpu::CpuState& state, std::uint32_t address,
      const std::array<std::uint32_t, 4>& values,
      cpu::MemoryFault& fault) override;

  [[nodiscard]] std::uint32_t size() const noexcept { return size_bytes_; }

  // Seed bytes from the bounded self-authored ELF loader.  This is an image
  // initialization operation, not a second memory store or an implicit
  // fallback for rejected guest accesses.
  [[nodiscard]] bool initialize(std::uint32_t address, const std::uint8_t* data,
                                std::uint32_t size,
                                cpu::MemoryFault& fault) noexcept;

 private:
  [[nodiscard]] bool resolve(std::uint32_t address, std::uint32_t size,
                             std::uint32_t& offset,
                             cpu::MemoryFault& fault) const noexcept;
  [[nodiscard]] static std::uint32_t canonical(std::uint32_t address) noexcept {
    return address & 0x1fffffffU;
  }
  [[nodiscard]] static std::uint32_t read32(const std::uint8_t* bytes) noexcept;
  static void write16(std::uint8_t* bytes, std::uint16_t value) noexcept;
  static void write32(std::uint8_t* bytes, std::uint32_t value) noexcept;

  std::uint32_t size_bytes_{};
  std::vector<std::uint8_t> bytes_;
};

}  // namespace psprecomp::native_aot
