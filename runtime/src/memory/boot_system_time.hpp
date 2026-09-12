#pragma once

#include "mmio_device.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace psprecomp::memory {

enum class BootSystemTimeProfile : std::uint8_t {
  Unsupported,
  InterruptManInit01g,
};

// Narrow SystemTime initialization endpoint. The reached 01g firmware writes
// five literal startup values before any qualified clock read or alarm use.
// This preserves those guest writes for deterministic state only; it makes no
// reset, readback, progression, alarm, or interrupt-delivery claim.
class BootSystemTime final : public MmioDevice {
 public:
  explicit BootSystemTime(const BootSystemTimeProfile profile =
                              BootSystemTimeProfile::Unsupported) noexcept
      : profile_(profile) {}

  bool read(const cpu::CpuState&, const std::uint32_t physical_address,
            const std::uint32_t, std::uint32_t&,
            cpu::MemoryFault& fault) override {
    fault = {cpu::MemoryFaultKind::BusError, physical_address,
             "SystemTime reads are not yet qualified"};
    return false;
  }

  bool write(const cpu::CpuState& state, const std::uint32_t physical_address,
             const std::uint32_t size, const std::uint32_t value,
             cpu::MemoryFault& fault) override {
    std::size_t index = 0U;
    if (!register_index(physical_address, size, index)) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "unimplemented SystemTime register or width"};
      return false;
    }
    if (profile_ != BootSystemTimeProfile::InterruptManInit01g) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "SystemTime init profile is not enabled"};
      return false;
    }
    if (state.core != cpu::CoreId::Main ||
        state.effective_privilege() != cpu::PrivilegeMode::Kernel ||
        state.ll_valid || state.pending_exception ||
        (state.cop0.status & ((1U << 1U) | (1U << 2U))) != 0U ||
        !state.interrupt_control_valid || state.interrupt_control_enabled) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "SystemTime init requires qualified Main kernel interrupt-disabled state"};
      return false;
    }
    if (value != kQualifiedValues[index]) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "SystemTime init admits only the reached startup value"};
      return false;
    }
    values_[index] = value;
    valid_[index] = true;
    fault = {};
    return true;
  }

  [[nodiscard]] bool valid(const std::size_t index) const noexcept {
    return index < valid_.size() && valid_[index];
  }
  [[nodiscard]] std::uint32_t value(const std::size_t index) const noexcept {
    return index < values_.size() ? values_[index] : 0U;
  }

  [[nodiscard]] std::vector<std::uint8_t> checkpoint() const override {
    std::vector<std::uint8_t> bytes{'S', 'Y', 'S', 'T', 'I', 'M', 'E'};
    bytes.push_back(1U);
    bytes.push_back(static_cast<std::uint8_t>(profile_));
    if (profile_ == BootSystemTimeProfile::InterruptManInit01g) {
      for (std::size_t index = 0U; index < kOffsets.size(); ++index) {
        bytes.push_back(valid_[index] ? 1U : 0U);
        append_u32(bytes, values_[index]);
      }
    }
    return bytes;
  }

 private:
  static constexpr std::uint32_t kBase = 0x1c600000U;
  static constexpr std::array<std::uint32_t, 5U> kOffsets{0x0cU, 0x08U,
                                                            0x10U, 0x04U,
                                                            0x00U};
  static constexpr std::array<std::uint32_t, 5U> kQualifiedValues{
      1U, 0x30U, 0U, 0xf0000000U, 0U};
  static bool register_index(const std::uint32_t address, const std::uint32_t size,
                             std::size_t& index) noexcept {
    if (size != 4U) return false;
    for (std::size_t candidate = 0U; candidate < kOffsets.size(); ++candidate) {
      if (address == kBase + kOffsets[candidate]) { index = candidate; return true; }
    }
    return false;
  }
  static void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (unsigned int byte = 0U; byte < 4U; ++byte) { out.push_back(static_cast<std::uint8_t>(value)); value >>= 8U; }
  }
  BootSystemTimeProfile profile_{};
  std::array<std::uint32_t, kOffsets.size()> values_{};
  std::array<bool, kOffsets.size()> valid_{};
};

}  // namespace psprecomp::memory
