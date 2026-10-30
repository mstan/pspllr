#pragma once

#include "mmio_device.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace psprecomp::memory {

enum class BootSystemTimeProfile : std::uint8_t {
  Unsupported,
  InterruptManInit01g,
  SeededFunctionalClock01g,
};

// Declared exploratory clock inputs, not a measured cold-boot state. One tick
// is one functional microsecond at nominal 222 MHz; the fractional phase is
// zero at epoch_cycle. The scheduler's Main retired timeline includes idle
// event advancement, unlike the separate active-only CP0 Count domain.
struct BootSystemTimeClockSeed final {
  std::uint32_t counter{};
  std::uint64_t epoch_cycle{};
  std::uint32_t cycles_per_microsecond{};
  std::string evidence;
};

// The strict initialization selection admits the reached 01g firmware's
// five literal startup values before any qualified clock read or alarm use.
// This preserves those guest writes for deterministic state only; it makes no
// reset, readback, progression, alarm, or interrupt-delivery claim. The separate
// seeded functional selection models declared clock inputs, not startup facts.
class BootSystemTime final : public MmioDevice {
 public:
  explicit BootSystemTime(const BootSystemTimeProfile profile =
                              BootSystemTimeProfile::Unsupported) noexcept
      : profile_(profile) {}

  explicit BootSystemTime(BootSystemTimeClockSeed seed)
      : profile_(BootSystemTimeProfile::SeededFunctionalClock01g),
        clock_seed_(validated_seed(std::move(seed))) {}

  bool read(const cpu::CpuState& state, const std::uint32_t physical_address,
            const std::uint32_t size, std::uint32_t& value,
            cpu::MemoryFault& fault) override {
    if (profile_ != BootSystemTimeProfile::SeededFunctionalClock01g) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "SystemTime reads are not yet qualified"};
      return false;
    }
    const auto reject = [&](const char* message) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address, message};
      return false;
    };
    if (physical_address != kBase || size != 4U) {
      return reject("unsupported functional SystemTime register or width");
    }
    if (!clock_seed_.has_value()) {
      return reject("functional SystemTime requires an explicit clock seed");
    }
    if (state.core != cpu::CoreId::Main ||
        state.effective_privilege() != cpu::PrivilegeMode::Kernel ||
        !state.cop0.config_valid || state.cop0.config != 0x480U ||
        state.ll_valid || state.pending_exception || state.in_delay_slot ||
        (state.cop0.status & ((1U << 1U) | (1U << 2U))) != 0U ||
        state.cop0.interrupt_latch_profile !=
            cpu::Cop0InterruptLatchProfile::StatusIeIsLatch ||
        !state.interrupt_control_valid ||
        state.interrupt_control_enabled != ((state.cop0.status & 1U) != 0U)) {
      return reject("functional SystemTime requires a supported Main kernel caller");
    }
    for (const bool initialized : valid_) {
      if (!initialized) {
        return reject("functional SystemTime requires all five startup writes");
      }
    }
    const auto& seed = *clock_seed_;
    if (state.retired_cycles < seed.epoch_cycle) {
      return reject("functional SystemTime read precedes its declared epoch");
    }
    const auto elapsed = state.retired_cycles - seed.epoch_cycle;
    const auto ticks = elapsed / seed.cycles_per_microsecond;
    value = seed.counter + static_cast<std::uint32_t>(ticks);
    fault = {};
    return true;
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
    if (profile_ != BootSystemTimeProfile::InterruptManInit01g &&
        profile_ != BootSystemTimeProfile::SeededFunctionalClock01g) {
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
               profile_ == BootSystemTimeProfile::SeededFunctionalClock01g
                   ? "functional SystemTime alarm/control writes remain unsupported"
                   : "SystemTime init admits only the reached startup value"};
      return false;
    }
    // The explicit functional profile uses a source-backed record-only startup
    // zero interpretation. It never silently resets/rebases the declared
    // counter. Hardware startup/write effects remain HW-SYSTEMTIME-EPOCH-001.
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
    bytes.push_back(profile_ == BootSystemTimeProfile::SeededFunctionalClock01g
                        ? 2U : 1U);
    bytes.push_back(static_cast<std::uint8_t>(profile_));
    if (profile_ == BootSystemTimeProfile::InterruptManInit01g ||
        profile_ == BootSystemTimeProfile::SeededFunctionalClock01g) {
      for (std::size_t index = 0U; index < kOffsets.size(); ++index) {
        bytes.push_back(valid_[index] ? 1U : 0U);
        append_u32(bytes, values_[index]);
      }
    }
    if (profile_ == BootSystemTimeProfile::SeededFunctionalClock01g) {
      bytes.push_back(clock_seed_.has_value() ? 1U : 0U);
      if (clock_seed_.has_value()) {
        append_u32(bytes, clock_seed_->counter);
        append_u32(bytes, static_cast<std::uint32_t>(clock_seed_->epoch_cycle));
        append_u32(bytes, static_cast<std::uint32_t>(clock_seed_->epoch_cycle >> 32U));
        append_u32(bytes, clock_seed_->cycles_per_microsecond);
        append_u32(bytes, static_cast<std::uint32_t>(clock_seed_->evidence.size()));
        bytes.insert(bytes.end(), clock_seed_->evidence.begin(), clock_seed_->evidence.end());
      }
    }
    return bytes;
  }

 private:
  static BootSystemTimeClockSeed validated_seed(BootSystemTimeClockSeed seed) {
    if (seed.cycles_per_microsecond != 222U ||
        seed.evidence.find_first_not_of(" \t\r\n") == std::string::npos ||
        seed.evidence.size() > 65536U) {
      throw std::invalid_argument("unsupported functional SystemTime rate or missing seed evidence");
    }
    return seed;
  }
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
  const std::optional<BootSystemTimeClockSeed> clock_seed_;
  std::array<std::uint32_t, kOffsets.size()> values_{};
  std::array<bool, kOffsets.size()> valid_{};
};

}  // namespace psprecomp::memory
