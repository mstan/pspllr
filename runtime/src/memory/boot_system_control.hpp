#pragma once

#include "mmio_device.hpp"

#include <cstdint>
#include <limits>
#include <vector>

namespace psprecomp::memory {

enum class BootSystemControlProfile : std::uint8_t {
  Unsupported,
  ExceptionManNmiInitAck01g,
  ExceptionManNmiInitAckAndMemlmdBusClock01g,
};

// Bounded 01g system-control NMI acknowledgement endpoint. The reached 6.61
// ExceptionMan path writes 0xffffffff to BC100004 from nmiInit after clearing
// the NMI-table CP0 control and before installing the handler table. Primary
// firmware source uses BC100004 as an all-ones init acknowledgement; external
// hardware notes and a reference LLE model describe this offset as an IRQ/NMI
// acknowledge or clear mask. This profile therefore records only
// the source-compatible clear-all effect needed by the reached init path: after
// the qualified write, pending NMI latch state is known zero. It does not claim
// reset state, readable echo semantics, NMI delivery, or other masks.
class BootSystemControl final : public MmioDevice {
 public:
  explicit BootSystemControl(
      const BootSystemControlProfile profile =
          BootSystemControlProfile::Unsupported,
      const std::uint32_t bus_clock_seed = 0U) noexcept
      : profile_(profile), bus_clock_mask_(bus_clock_seed) {}

  bool read(const cpu::CpuState& state, const std::uint32_t physical_address,
            const std::uint32_t size, std::uint32_t& value,
            cpu::MemoryFault& fault) override {
    if (physical_address == kBusClockPhysicalAddress && size == 4U &&
        profile_ == BootSystemControlProfile::ExceptionManNmiInitAckAndMemlmdBusClock01g &&
        qualified_main_kernel(state)) {
      value = bus_clock_mask_;
      fault = {};
      return true;
    }
    if (physical_address != kNmiAckPhysicalAddress || size != 4U) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "unimplemented system-control register or width"};
      return false;
    }
    fault = {cpu::MemoryFaultKind::BusError, physical_address,
             "NMI acknowledgement command has no qualified readback"};
    return false;
  }

  bool write(const cpu::CpuState& state, const std::uint32_t physical_address,
             const std::uint32_t size, const std::uint32_t value,
             cpu::MemoryFault& fault) override {
    if (size != 4U) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "unimplemented system-control register or width"};
      return false;
    }
    if (physical_address == kBusClockPhysicalAddress && size == 4U &&
        profile_ == BootSystemControlProfile::ExceptionManNmiInitAckAndMemlmdBusClock01g &&
        qualified_main_kernel(state)) {
      bus_clock_mask_ = value;
      fault = {};
      return true;
    }
    if (physical_address != kNmiAckPhysicalAddress) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "unimplemented system-control register or width"};
      return false;
    }
    if (profile_ != BootSystemControlProfile::ExceptionManNmiInitAck01g &&
        profile_ != BootSystemControlProfile::ExceptionManNmiInitAckAndMemlmdBusClock01g) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "NMI acknowledgement profile is not enabled"};
      return false;
    }
    if (state.core != cpu::CoreId::Main ||
        state.effective_privilege() != cpu::PrivilegeMode::Kernel) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "NMI acknowledgement is qualified only for Main kernel code"};
      return false;
    }
    if (state.ll_valid) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "NMI acknowledgement with a live LL reservation is unqualified"};
      return false;
    }
    if (value != kQualifiedNmiInitAckMask) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "NMI acknowledgement profile admits only the qualified init mask"};
      return false;
    }

    last_ack_mask_ = value;
    ack_valid_ = true;
    if (ack_count_ != std::numeric_limits<std::uint32_t>::max()) {
      ++ack_count_;
    }
    pending_mask_ = 0U;
    pending_valid_ = true;
    fault = {};
    return true;
  }

  [[nodiscard]] BootSystemControlProfile profile() const noexcept {
    return profile_;
  }

  [[nodiscard]] bool pending_valid() const noexcept { return pending_valid_; }

  [[nodiscard]] std::uint32_t pending_mask() const noexcept {
    return pending_mask_;
  }

  [[nodiscard]] bool ack_valid() const noexcept { return ack_valid_; }

  [[nodiscard]] std::uint32_t last_ack_mask() const noexcept {
    return last_ack_mask_;
  }

  [[nodiscard]] std::uint32_t nmi_ack_count() const noexcept {
    return ack_count_;
  }

  [[nodiscard]] std::uint32_t bus_clock_mask() const noexcept { return bus_clock_mask_; }

  [[nodiscard]] std::vector<std::uint8_t> checkpoint() const override {
    std::vector<std::uint8_t> bytes;
    bytes.insert(bytes.end(), {'S', 'Y', 'S', 'C', 'T', 'R', 'L'});
    bytes.push_back(1U);
    bytes.push_back(static_cast<std::uint8_t>(profile_));
    if (profile_ == BootSystemControlProfile::ExceptionManNmiInitAck01g ||
        profile_ == BootSystemControlProfile::ExceptionManNmiInitAckAndMemlmdBusClock01g) {
      bytes.push_back(pending_valid_ ? 1U : 0U);
      append_u32(bytes, pending_mask_);
      bytes.push_back(ack_valid_ ? 1U : 0U);
      append_u32(bytes, ack_count_);
      append_u32(bytes, last_ack_mask_);
      if (profile_ == BootSystemControlProfile::ExceptionManNmiInitAckAndMemlmdBusClock01g) {
        append_u32(bytes, bus_clock_mask_);
      }
    }
    return bytes;
  }

 private:
  static constexpr std::uint32_t kNmiAckPhysicalAddress = 0x1c100004U;
  static constexpr std::uint32_t kBusClockPhysicalAddress = 0x1c100050U;
  static constexpr std::uint32_t kQualifiedNmiInitAckMask = 0xffffffffU;

  static bool qualified_main_kernel(const cpu::CpuState& state) noexcept {
    return state.core == cpu::CoreId::Main &&
           state.effective_privilege() == cpu::PrivilegeMode::Kernel && !state.ll_valid;
  }

  static void append_u32(std::vector<std::uint8_t>& output,
                         std::uint32_t value) {
    for (unsigned int byte = 0U; byte < 4U; ++byte) {
      output.push_back(static_cast<std::uint8_t>(value));
      value >>= 8U;
    }
  }

  BootSystemControlProfile profile_{};
  bool pending_valid_{};
  std::uint32_t pending_mask_{};
  bool ack_valid_{};
  std::uint32_t ack_count_{};
  std::uint32_t last_ack_mask_{};
  std::uint32_t bus_clock_mask_{};
};

}  // namespace psprecomp::memory
