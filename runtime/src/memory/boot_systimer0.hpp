#pragma once

#include "mmio_device.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace psprecomp::memory {

enum class BootSystimerProfile : std::uint8_t {
  Unsupported,
  CanonicalInitPrefix01g,
  CanonicalInitPrefixAndDataRead01g,
};

using BootSystimer0Profile = BootSystimerProfile;
using BootSystimer1Profile = BootSystimerProfile;
using BootSystimer2Profile = BootSystimerProfile;
using BootSystimer3Profile = BootSystimerProfile;

// Bounded SYSTIMER command endpoint for reached 01g firmware timer init
// sequences. It records only a Main kernel 32-bit `0x80000000` data-word write
// followed by `0xffffffff` prescale-numerator and prescale-denominator writes.
// The post-store profile also admits one observed data-word zero read. Other
// timer registers and timer instances remain unsupported unless explicitly
// routed; this does not model a counter, rate, prescale, source, or interrupt.
class BootSystimerEndpoint : public MmioDevice {
 public:
  BootSystimerEndpoint(const BootSystimerProfile profile,
                       const std::uint32_t data_word_physical_address,
                       const std::array<std::uint8_t, 7U> checkpoint_tag) noexcept
      : profile_(profile),
        data_word_physical_address_(data_word_physical_address),
        checkpoint_tag_(checkpoint_tag) {}

  bool read(const cpu::CpuState& state, const std::uint32_t physical_address,
            const std::uint32_t size, std::uint32_t& value,
            cpu::MemoryFault& fault) override {
    if (profile_ == BootSystimerProfile::CanonicalInitPrefixAndDataRead01g &&
        physical_address == data_word_physical_address_ && size == 4U &&
        qualified_main_kernel_irq_disabled_state(state) &&
        unknown_mode_store_valid_ && prescale_numerator_store_valid_ &&
        prescale_denominator_store_valid_ && !data_read_consumed_) {
      value = 0U;
      data_read_consumed_ = true;
      fault = {};
      return true;
    }
    fault = {cpu::MemoryFaultKind::BusError, physical_address,
             read_rejection()};
    return false;
  }

  bool write(const cpu::CpuState& state, const std::uint32_t physical_address,
             const std::uint32_t size, const std::uint32_t value,
             cpu::MemoryFault& fault) override {
    if ((physical_address != data_word_physical_address_ &&
         physical_address != prescale_numerator_physical_address() &&
         physical_address != prescale_denominator_physical_address()) ||
        size != 4U) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               register_rejection()};
      return false;
    }
    if (profile_ == BootSystimerProfile::Unsupported) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               profile_rejection()};
      return false;
    }
    if (!qualified_main_kernel_irq_disabled_state(state)) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               state_rejection()};
      return false;
    }
    if (physical_address == data_word_physical_address_ &&
        value == kExpectedDataWord && !unknown_mode_store_valid_ &&
        !prescale_numerator_store_valid_ && !prescale_denominator_store_valid_ &&
        !data_read_consumed_) {
      unknown_mode_store_valid_ = true;
      fault = {};
      return true;
    }
    if (physical_address == prescale_numerator_physical_address() &&
        unknown_mode_store_valid_ && !prescale_numerator_store_valid_ &&
        !prescale_denominator_store_valid_ && !data_read_consumed_ &&
        value == kExpectedPrescaleNumerator) {
      prescale_numerator_store_valid_ = true;
      fault = {};
      return true;
    }
    if (physical_address == prescale_denominator_physical_address() &&
        prescale_numerator_store_valid_ && !prescale_denominator_store_valid_ &&
        !data_read_consumed_ && value == kExpectedPrescaleDenominator) {
      prescale_denominator_store_valid_ = true;
      fault = {};
      return true;
    }
    {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               sequence_rejection()};
      return false;
    }
  }

  [[nodiscard]] bool unknown_mode_store_valid() const noexcept {
    return unknown_mode_store_valid_;
  }
  [[nodiscard]] bool prescale_numerator_store_valid() const noexcept {
    return prescale_numerator_store_valid_;
  }
  [[nodiscard]] bool prescale_denominator_store_valid() const noexcept {
    return prescale_denominator_store_valid_;
  }
  [[nodiscard]] bool data_read_consumed() const noexcept {
    return data_read_consumed_;
  }

  [[nodiscard]] std::vector<std::uint8_t> checkpoint() const override {
    std::vector<std::uint8_t> bytes(checkpoint_tag_.begin(), checkpoint_tag_.end());
    bytes.push_back(1U);
    bytes.push_back(static_cast<std::uint8_t>(profile_));
    if (profile_ != BootSystimerProfile::Unsupported) {
      bytes.push_back(unknown_mode_store_valid_ ? 1U : 0U);
      bytes.push_back(prescale_numerator_store_valid_ ? 1U : 0U);
      bytes.push_back(prescale_denominator_store_valid_ ? 1U : 0U);
      if (profile_ == BootSystimerProfile::CanonicalInitPrefixAndDataRead01g) {
        bytes.push_back(data_read_consumed_ ? 1U : 0U);
      }
    }
    return bytes;
  }

 protected:
  static bool qualified_main_kernel_irq_disabled_state(
      const cpu::CpuState& state) noexcept {
    constexpr std::uint32_t kExceptionOrErrorLevel = (1U << 1U) | (1U << 2U);
    return state.core == cpu::CoreId::Main &&
           state.effective_privilege() == cpu::PrivilegeMode::Kernel &&
           !state.ll_valid && !state.pending_exception &&
           (state.cop0.status & kExceptionOrErrorLevel) == 0U &&
           state.interrupt_control_valid && !state.interrupt_control_enabled;
  }

 private:
  [[nodiscard]] std::uint32_t prescale_numerator_physical_address() const noexcept {
    return data_word_physical_address_ + 0x08U;
  }

  [[nodiscard]] std::uint32_t prescale_denominator_physical_address() const noexcept {
    return data_word_physical_address_ + 0x0cU;
  }

  [[nodiscard]] const char* read_rejection() const noexcept {
    return "SYSTIMER reads are not yet qualified";
  }

  [[nodiscard]] const char* register_rejection() const noexcept {
    return "unimplemented SYSTIMER register or width";
  }

  [[nodiscard]] const char* profile_rejection() const noexcept {
    return "SYSTIMER initialization-prefix profile is not enabled";
  }

  [[nodiscard]] const char* state_rejection() const noexcept {
    return "SYSTIMER store requires qualified Main kernel interrupt-disabled state";
  }

  [[nodiscard]] const char* sequence_rejection() const noexcept {
    return "SYSTIMER access is outside the canonical initialization prefix";
  }

  static constexpr std::uint32_t kExpectedDataWord = 0x80000000U;
  static constexpr std::uint32_t kExpectedPrescaleNumerator = 0xffffffffU;
  static constexpr std::uint32_t kExpectedPrescaleDenominator = 0xffffffffU;

  BootSystimerProfile profile_{};
  std::uint32_t data_word_physical_address_{};
  std::array<std::uint8_t, 7U> checkpoint_tag_{};
  bool unknown_mode_store_valid_{};
  bool prescale_numerator_store_valid_{};
  bool prescale_denominator_store_valid_{};
  bool data_read_consumed_{};
};

class BootSystimer0 final : public BootSystimerEndpoint {
 public:
  explicit BootSystimer0(const BootSystimer0Profile profile =
                             BootSystimer0Profile::Unsupported) noexcept
      : BootSystimerEndpoint(
            profile, 0x1c500000U,
            {'S', 'Y', 'S', 'T', 'M', 'R', '0'}) {}
};

class BootSystimer1 final : public BootSystimerEndpoint {
 public:
  explicit BootSystimer1(const BootSystimer1Profile profile =
                             BootSystimer1Profile::Unsupported) noexcept
      : BootSystimerEndpoint(
            profile, 0x1c500010U,
            {'S', 'Y', 'S', 'T', 'M', 'R', '1'}) {}
};

class BootSystimer2 final : public BootSystimerEndpoint {
 public:
  explicit BootSystimer2(const BootSystimer2Profile profile =
                             BootSystimer2Profile::Unsupported) noexcept
      : BootSystimerEndpoint(
            profile, 0x1c500020U,
            {'S', 'Y', 'S', 'T', 'M', 'R', '2'}) {}
};

class BootSystimer3 final : public BootSystimerEndpoint {
 public:
  explicit BootSystimer3(const BootSystimer3Profile profile =
                             BootSystimer3Profile::Unsupported) noexcept
      : BootSystimerEndpoint(
            profile, 0x1c500030U,
            {'S', 'Y', 'S', 'T', 'M', 'R', '3'}) {}
};

}  // namespace psprecomp::memory
