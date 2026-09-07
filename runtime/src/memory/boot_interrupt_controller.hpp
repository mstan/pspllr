#pragma once

#include "mmio_device.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace psprecomp::memory {

enum class BootInterruptControllerProfile : std::uint8_t {
  Unsupported,
  InterruptManInit01g,
};

// Bounded 01g InterruptMan endpoint for the source-pinned startup INTC writes.
// The actual firmware sequence writes BC300008=0x2000000f and BC300018/028=0
// while Main kernel execution has explicitly disabled interrupts. This profile
// records only a source-compatible disable initialization: each qualified write
// establishes a known-zero logical enabled mask for that bank, while preserving
// the literal write value separately for deterministic identity. It does not
// claim reset values, readback, partial masks, interrupt delivery, or other
// INTC registers.
class BootInterruptController final : public MmioDevice {
 public:
  explicit BootInterruptController(
      const BootInterruptControllerProfile profile =
          BootInterruptControllerProfile::Unsupported) noexcept
      : profile_(profile) {}

  bool read(const cpu::CpuState& state, const std::uint32_t physical_address,
            const std::uint32_t size, std::uint32_t& value,
            cpu::MemoryFault& fault) override {
    static_cast<void>(state);
    static_cast<void>(value);
    if (!is_reached_register(physical_address) || size != 4U) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "unimplemented interrupt-controller register or width"};
      return false;
    }
    fault = {cpu::MemoryFaultKind::BusError, physical_address,
             "InterruptMan init registers have no qualified readback"};
    return false;
  }

  bool write(const cpu::CpuState& state, const std::uint32_t physical_address,
             const std::uint32_t size, const std::uint32_t value,
             cpu::MemoryFault& fault) override {
    std::size_t index = 0U;
    if (!register_index(physical_address, size, index)) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "unimplemented interrupt-controller register or width"};
      return false;
    }
    if (profile_ != BootInterruptControllerProfile::InterruptManInit01g) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "InterruptMan INTC init profile is not enabled"};
      return false;
    }
    if (state.core != cpu::CoreId::Main ||
        state.effective_privilege() != cpu::PrivilegeMode::Kernel) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "InterruptMan INTC init is qualified only for Main kernel code"};
      return false;
    }
    if (state.ll_valid) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "InterruptMan INTC init with a live LL reservation is unqualified"};
      return false;
    }
    constexpr std::uint32_t kExceptionOrErrorLevel = (1U << 1U) | (1U << 2U);
    if (state.pending_exception ||
        (state.cop0.status & kExceptionOrErrorLevel) != 0U) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "InterruptMan INTC init is unqualified while an exception is pending or EXL/ERL is set"};
      return false;
    }
    if (!state.interrupt_control_valid || state.interrupt_control_enabled) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "InterruptMan INTC init requires an explicit disabled interrupt latch"};
      return false;
    }
    const auto expected = kQualifiedWriteValues[index];
    if (value != expected) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "InterruptMan INTC init admits only the qualified startup value"};
      return false;
    }

    last_writes_[index] = value;
    bank_valid_[index] = true;
    enabled_masks_[index] = 0U;
    enabled_valid_[index] = true;
    fault = {};
    return true;
  }

  [[nodiscard]] BootInterruptControllerProfile profile() const noexcept {
    return profile_;
  }

  [[nodiscard]] bool bank_valid(const std::size_t index) const noexcept {
    return index < bank_valid_.size() && bank_valid_[index];
  }

  [[nodiscard]] std::uint32_t last_write(
      const std::size_t index) const noexcept {
    return index < last_writes_.size() ? last_writes_[index] : 0U;
  }

  [[nodiscard]] bool enabled_mask_valid(const std::size_t index) const noexcept {
    return index < enabled_valid_.size() && enabled_valid_[index];
  }

  [[nodiscard]] std::uint32_t enabled_mask(
      const std::size_t index) const noexcept {
    return index < enabled_masks_.size() ? enabled_masks_[index] : 0U;
  }

  [[nodiscard]] std::vector<std::uint8_t> checkpoint() const override {
    std::vector<std::uint8_t> bytes;
    bytes.insert(bytes.end(), {'I', 'N', 'T', 'C', 'T', 'R', 'L'});
    bytes.push_back(1U);
    bytes.push_back(static_cast<std::uint8_t>(profile_));
    if (profile_ == BootInterruptControllerProfile::InterruptManInit01g) {
      for (std::size_t index = 0U; index < kRegisterCount; ++index) {
        bytes.push_back(bank_valid_[index] ? 1U : 0U);
        append_u32(bytes, last_writes_[index]);
        bytes.push_back(enabled_valid_[index] ? 1U : 0U);
        append_u32(bytes, enabled_masks_[index]);
      }
    }
    return bytes;
  }

 private:
  static constexpr std::uint32_t kInterruptControllerPhysicalBase = 0x1c300000U;
  static constexpr std::size_t kRegisterCount = 3U;
  static constexpr std::array<std::uint32_t, kRegisterCount> kRegisterOffsets{
      0x08U, 0x18U, 0x28U};
  static constexpr std::array<std::uint32_t, kRegisterCount>
      kQualifiedWriteValues{0x2000000fU, 0U, 0U};

  static bool is_reached_register(const std::uint32_t physical_address) noexcept {
    for (const auto offset : kRegisterOffsets) {
      if (physical_address == kInterruptControllerPhysicalBase + offset) {
        return true;
      }
    }
    return false;
  }

  static bool register_index(const std::uint32_t physical_address,
                             const std::uint32_t size,
                             std::size_t& index) noexcept {
    if (size != 4U) return false;
    for (std::size_t candidate = 0U; candidate < kRegisterCount; ++candidate) {
      if (physical_address ==
          kInterruptControllerPhysicalBase + kRegisterOffsets[candidate]) {
        index = candidate;
        return true;
      }
    }
    return false;
  }

  static void append_u32(std::vector<std::uint8_t>& output,
                         std::uint32_t value) {
    for (unsigned int byte = 0U; byte < 4U; ++byte) {
      output.push_back(static_cast<std::uint8_t>(value));
      value >>= 8U;
    }
  }

  BootInterruptControllerProfile profile_{};
  std::array<std::uint32_t, kRegisterCount> last_writes_{};
  std::array<bool, kRegisterCount> bank_valid_{};
  std::array<std::uint32_t, kRegisterCount> enabled_masks_{};
  std::array<bool, kRegisterCount> enabled_valid_{};
};

}  // namespace psprecomp::memory
