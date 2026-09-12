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
// the literal write value separately for deterministic identity. The reached
// firmware immediately reads those same three banks; this profile returns zero
// only after its corresponding qualified disable write. SYSTIMER0 is source-
// pinned to interrupt 15, so this endpoint can retain that one bank-0 pending
// source bit and clear it through an explicit acknowledgement scaffold. It does
// not claim reset values, reserved-bit readback, partial masks, interrupt
// delivery, or other INTC registers.
class BootInterruptController final : public MmioDevice {
 public:
  explicit BootInterruptController(
      const BootInterruptControllerProfile profile =
          BootInterruptControllerProfile::Unsupported) noexcept
      : profile_(profile) {}

  bool read(const cpu::CpuState& state, const std::uint32_t physical_address,
            const std::uint32_t size, std::uint32_t& value,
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
    if (!qualified_main_kernel_irq_disabled_state(state)) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "InterruptMan INTC readback requires qualified Main kernel interrupt-disabled state"};
      return false;
    }
    if (!enabled_valid_[index]) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "InterruptMan INTC read requires its prior qualified disable write"};
      return false;
    }
    value = enabled_masks_[index];
    fault = {};
    return true;
  }

  // Internal device-state operations for the source latch. They are independent
  // of the CPU state that eventually observes or services the interrupt.
  bool assert_systimer0_pending_source(cpu::MemoryFault& fault) noexcept {
    if (profile_ != BootInterruptControllerProfile::InterruptManInit01g) {
      fault = {cpu::MemoryFaultKind::BusError,
               kInterruptControllerPhysicalBase + kBank0PendingReadOffset,
               "InterruptMan INTC init profile is not enabled"};
      return false;
    }
    if (!bank_valid_[0] || !enabled_valid_[0]) {
      fault = {cpu::MemoryFaultKind::BusError,
               kInterruptControllerPhysicalBase + kBank0PendingReadOffset,
               "SYSTIMER0 source assertion requires known INTC bank0 initialization"};
      return false;
    }
    pending_masks_[0] |= kSystimer0PendingSourceBit;
    pending_valid_[0] = true;
    fault = {};
    return true;
  }

  bool acknowledge_systimer0_pending_source(
      cpu::MemoryFault& fault) noexcept {
    if (!systimer0_pending_source()) {
      fault = {cpu::MemoryFaultKind::BusError,
               kInterruptControllerPhysicalBase + kBank0PendingAckOffset,
               "SYSTIMER0 acknowledgement requires its pending source bit"};
      return false;
    }
    pending_masks_[0] &= ~kSystimer0PendingSourceBit;
    pending_valid_[0] = true;
    fault = {};
    return true;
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
    if (!qualified_main_kernel_irq_disabled_state(state)) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "InterruptMan INTC init requires qualified Main kernel interrupt-disabled state"};
      return false;
    }
    const auto initial = kQualifiedWriteValues[index];
    const bool bank0_encoded_enable =
        index == 0U && (value & ~kBank0EnableVariableMask) ==
                          kBank0EnableRequiredBits;
    if (value != initial && !bank0_encoded_enable) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "InterruptMan INTC init admits only the source-qualified bank encoding"};
      return false;
    }

    last_writes_[index] = value;
    bank_valid_[index] = true;
    enabled_masks_[index] =
        bank0_encoded_enable ? (value & kBank0EnableVariableMask) : 0U;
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

  [[nodiscard]] bool pending_mask_valid(const std::size_t index) const noexcept {
    return index < pending_valid_.size() && pending_valid_[index];
  }

  [[nodiscard]] std::uint32_t pending_mask(
      const std::size_t index) const noexcept {
    return index < pending_masks_.size() ? pending_masks_[index] : 0U;
  }

  [[nodiscard]] bool systimer0_pending_source() const noexcept {
    return pending_valid_[0] &&
           (pending_masks_[0] & kSystimer0PendingSourceBit) != 0U;
  }

  [[nodiscard]] bool systimer0_delivery_candidate() const noexcept {
    return systimer0_pending_source() && enabled_valid_[0] &&
           (enabled_masks_[0] & kSystimer0PendingSourceBit) != 0U;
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
        bytes.push_back(pending_valid_[index] ? 1U : 0U);
        append_u32(bytes, pending_masks_[index]);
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
  static constexpr std::uint32_t kBank0PendingAckOffset = 0x00U;
  static constexpr std::uint32_t kBank0PendingReadOffset = 0x04U;
  static constexpr std::uint32_t kSystimer0PendingSourceBit = 1U << 15U;
  // uOFW sub_10A8 restores bank 0 as its guest-held state OR 0x2000000f.
  // The canonical path has observed the guest-held bits in 4..24.
  static constexpr std::uint32_t kBank0EnableRequiredBits = 0x2000000fU;
  static constexpr std::uint32_t kBank0EnableVariableMask = 0x01fffff0U;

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

  static bool qualified_main_kernel_irq_disabled_state(
      const cpu::CpuState& state) noexcept {
    constexpr std::uint32_t kExceptionOrErrorLevel = (1U << 1U) | (1U << 2U);
    return state.core == cpu::CoreId::Main &&
           state.effective_privilege() == cpu::PrivilegeMode::Kernel &&
           !state.ll_valid && !state.pending_exception &&
           (state.cop0.status & kExceptionOrErrorLevel) == 0U &&
           state.interrupt_control_valid && !state.interrupt_control_enabled;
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
  std::array<std::uint32_t, kRegisterCount> pending_masks_{};
  std::array<bool, kRegisterCount> pending_valid_{};
};

}  // namespace psprecomp::memory
