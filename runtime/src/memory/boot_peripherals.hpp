#pragma once

#include "mmio_device.hpp"

#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace psprecomp::memory {

// Narrow boot-time peripheral router used only when both the KIRK device and
// the explicit 01g RAM-configuration controller are configured. Endpoint
// semantics stay in the child devices; this class only owns lifetime,
// bind_memory forwarding, deterministic identity, and non-fallback routing.
class BootPeripherals final : public MmioDevice {
 public:
  BootPeripherals(std::unique_ptr<MmioDevice> kirk,
                  std::unique_ptr<MmioDevice> ram_controller,
                  const bool route_ram_protection_registers = false,
                  const bool route_ram_startup_registers = false,
                  std::unique_ptr<MmioDevice> system_control = nullptr,
                  std::unique_ptr<MmioDevice> interrupt_controller = nullptr,
                  std::unique_ptr<MmioDevice> system_time = nullptr,
                  std::unique_ptr<MmioDevice> systimer0 = nullptr,
                  std::unique_ptr<MmioDevice> systimer1 = nullptr,
                  std::unique_ptr<MmioDevice> systimer2 = nullptr,
                  std::unique_ptr<MmioDevice> systimer3 = nullptr,
                  const bool route_interrupt_pending_registers = false)
      : kirk_(std::move(kirk)),
        ram_controller_(std::move(ram_controller)),
        system_control_(std::move(system_control)),
        interrupt_controller_(std::move(interrupt_controller)),
        system_time_(std::move(system_time)),
        systimer0_(std::move(systimer0)),
        systimer1_(std::move(systimer1)),
        systimer2_(std::move(systimer2)),
        systimer3_(std::move(systimer3)),
        route_ram_protection_registers_(route_ram_protection_registers),
        route_ram_startup_registers_(route_ram_startup_registers),
        route_interrupt_pending_registers_(route_interrupt_pending_registers) {
    if (kirk_ == nullptr || ram_controller_ == nullptr) {
      throw std::invalid_argument("boot peripherals require KIRK and RAM controller endpoints");
    }
  }

  void bind_memory(MachineMemory& memory) override {
    kirk_->bind_memory(memory);
    ram_controller_->bind_memory(memory);
    if (system_control_ != nullptr) system_control_->bind_memory(memory);
    if (interrupt_controller_ != nullptr) {
      interrupt_controller_->bind_memory(memory);
    }
    if (system_time_ != nullptr) system_time_->bind_memory(memory);
    if (systimer0_ != nullptr) systimer0_->bind_memory(memory);
    if (systimer1_ != nullptr) systimer1_->bind_memory(memory);
    if (systimer2_ != nullptr) systimer2_->bind_memory(memory);
    if (systimer3_ != nullptr) systimer3_->bind_memory(memory);
  }

  bool read(const cpu::CpuState& state, const std::uint32_t physical_address,
            const std::uint32_t size, std::uint32_t& value,
            cpu::MemoryFault& fault) override {
    if (is_ram_controller_register(physical_address)) {
      return ram_controller_->read(state, physical_address, size, value, fault);
    }
    if (is_system_control_register(physical_address)) {
      return system_control_->read(state, physical_address, size, value, fault);
    }
    if (is_interrupt_controller_register(physical_address)) {
      return interrupt_controller_->read(state, physical_address, size, value,
                                         fault);
    }
    if (is_system_time_register(physical_address)) {
      return system_time_->read(state, physical_address, size, value, fault);
    }
    if (is_systimer0_register(physical_address)) {
      return systimer0_->read(state, physical_address, size, value, fault);
    }
    if (is_systimer1_register(physical_address)) {
      return systimer1_->read(state, physical_address, size, value, fault);
    }
    if (is_systimer2_register(physical_address)) {
      return systimer2_->read(state, physical_address, size, value, fault);
    }
    if (is_systimer3_register(physical_address)) {
      return systimer3_->read(state, physical_address, size, value, fault);
    }
    if (is_kirk_aperture(physical_address, size)) {
      return kirk_->read(state, physical_address, size, value, fault);
    }
    return reject(physical_address, "unsupported boot peripheral register", fault);
  }

  bool write(const cpu::CpuState& state, const std::uint32_t physical_address,
             const std::uint32_t size, const std::uint32_t value,
             cpu::MemoryFault& fault) override {
    if (is_ram_controller_register(physical_address)) {
      return ram_controller_->write(state, physical_address, size, value, fault);
    }
    if (is_system_control_register(physical_address)) {
      return system_control_->write(state, physical_address, size, value, fault);
    }
    if (is_interrupt_controller_register(physical_address)) {
      return interrupt_controller_->write(state, physical_address, size, value,
                                          fault);
    }
    if (is_system_time_register(physical_address)) {
      return system_time_->write(state, physical_address, size, value, fault);
    }
    if (is_systimer0_register(physical_address)) {
      return systimer0_->write(state, physical_address, size, value, fault);
    }
    if (is_systimer1_register(physical_address)) {
      return systimer1_->write(state, physical_address, size, value, fault);
    }
    if (is_systimer2_register(physical_address)) {
      return systimer2_->write(state, physical_address, size, value, fault);
    }
    if (is_systimer3_register(physical_address)) {
      return systimer3_->write(state, physical_address, size, value, fault);
    }
    if (is_kirk_aperture(physical_address, size)) {
      return kirk_->write(state, physical_address, size, value, fault);
    }
    return reject(physical_address, "unsupported boot peripheral register", fault);
  }

  [[nodiscard]] bool qualify_main_ram_cpu_access(
      const cpu::CpuState& state, const std::uint32_t physical_address,
      const std::uint32_t size, const MainRamAccessKind kind,
      cpu::MemoryFault& fault) const override {
    return ram_controller_->qualify_main_ram_cpu_access(
        state, physical_address, size, kind, fault);
  }

  [[nodiscard]] bool qualify_main_ram_device_access(
      const std::uint32_t physical_address, const std::uint32_t size,
      const DeviceBusMaster master, cpu::MemoryFault& fault) const override {
    return ram_controller_->qualify_main_ram_device_access(
        physical_address, size, master, fault);
  }

  [[nodiscard]] std::vector<std::uint8_t> checkpoint() const override {
    const auto kirk = kirk_->checkpoint();
    const auto ram = ram_controller_->checkpoint();
    const auto system_control = system_control_ == nullptr
                                    ? std::vector<std::uint8_t>{}
                                    : system_control_->checkpoint();
    const auto interrupt_controller = interrupt_controller_ == nullptr
                                          ? std::vector<std::uint8_t>{}
                                          : interrupt_controller_->checkpoint();
    const auto system_time = system_time_ == nullptr
                                 ? std::vector<std::uint8_t>{}
                                 : system_time_->checkpoint();
    const auto systimer0 = systimer0_ == nullptr
                               ? std::vector<std::uint8_t>{}
                               : systimer0_->checkpoint();
    const auto systimer1 = systimer1_ == nullptr
                               ? std::vector<std::uint8_t>{}
                               : systimer1_->checkpoint();
    const auto systimer2 = systimer2_ == nullptr
                               ? std::vector<std::uint8_t>{}
                               : systimer2_->checkpoint();
    const auto systimer3 = systimer3_ == nullptr
                               ? std::vector<std::uint8_t>{}
                               : systimer3_->checkpoint();
    if (kirk.empty() || ram.empty() ||
        (system_control_ != nullptr && system_control.empty()) ||
        (interrupt_controller_ != nullptr && interrupt_controller.empty()) ||
        (system_time_ != nullptr && system_time.empty()) ||
        (systimer0_ != nullptr && systimer0.empty()) ||
        (systimer1_ != nullptr && systimer1.empty()) ||
        (systimer2_ != nullptr && systimer2.empty()) ||
        (systimer3_ != nullptr && systimer3.empty())) {
      throw std::logic_error("boot peripheral child checkpoint is empty");
    }
    std::vector<std::uint8_t> output;
    output.reserve(64U + kirk.size() + ram.size() + system_control.size() +
                   interrupt_controller.size() + system_time.size() +
                   systimer0.size() + systimer1.size() + systimer2.size() + systimer3.size());
    output.insert(output.end(), {'B', 'O', 'O', 'T', 'P', 'E', 'R', 'I'});
    append_u32(output, 1U);
    append_child(output, 'K', kirk);
    append_child(output, 'R', ram);
    if (system_control_ != nullptr) append_child(output, 'S', system_control);
    if (interrupt_controller_ != nullptr) {
      append_child(output, 'I', interrupt_controller);
    }
    if (system_time_ != nullptr) append_child(output, 'T', system_time);
    if (systimer0_ != nullptr) append_child(output, 'Y', systimer0);
    if (systimer1_ != nullptr) append_child(output, 'Z', systimer1);
    if (systimer2_ != nullptr) append_child(output, '2', systimer2);
    if (systimer3_ != nullptr) append_child(output, '3', systimer3);
    if (route_ram_protection_registers_) {
      output.insert(output.end(), {'P', 'R', 'O', 'T', 'R', 'O', 'U', 'T'});
      output.push_back(1U);
    }
    if (route_ram_startup_registers_) {
      output.insert(output.end(), {'S', 'T', 'A', 'R', 'T', 'R', 'O', 'U', 'T'});
      output.push_back(1U);
    }
    if (system_control_ != nullptr) {
      output.insert(output.end(), {'N', 'M', 'I', 'A', 'C', 'K', 'R', 'T'});
      output.push_back(1U);
    }
    if (interrupt_controller_ != nullptr) {
      output.insert(output.end(), {'I', 'N', 'T', 'C', 'I', 'N', 'I', 'T'});
      output.push_back(1U);
    }
    if (system_time_ != nullptr) {
      output.insert(output.end(), {'S', 'Y', 'S', 'T', 'I', 'M', 'E', '0'});
      output.push_back(1U);
    }
    if (systimer0_ != nullptr) {
      output.insert(output.end(), {'S', 'Y', 'S', 'T', 'M', 'R', '0', '0'});
      output.push_back(1U);
    }
    if (systimer1_ != nullptr) {
      output.insert(output.end(), {'S', 'Y', 'S', 'T', 'M', 'R', '0', '1'});
      output.push_back(1U);
    }
    if (systimer2_ != nullptr) {
      output.insert(output.end(), {'S', 'Y', 'S', 'T', 'M', 'R', '0', '2'});
      output.push_back(1U);
    }
    if (systimer3_ != nullptr) {
      output.insert(output.end(), {'S', 'Y', 'S', 'T', 'M', 'R', '0', '3'});
      output.push_back(1U);
    }
    return output;
  }

 private:
  static constexpr std::uint32_t kRamConfigurationPhysicalAddress = 0x1c100040U;
  static constexpr std::uint32_t kRamProtectionPhysicalBase = 0x1c000000U;
  static constexpr std::uint32_t kRamStartupPhysicalBase = 0x1c000030U;
  static constexpr std::uint32_t kKirkPhysicalBase = 0x1de00000U;
  static constexpr std::uint32_t kKirkApertureSize = 0x40U;
  static constexpr std::uint32_t kSystemControlNmiAckPhysicalAddress =
      0x1c100004U;
  static constexpr std::uint32_t kSystemControlBusClockPhysicalAddress =
      0x1c100050U;
  static constexpr std::uint32_t kInterruptControllerPhysicalBase = 0x1c300000U;
  static constexpr std::uint32_t kSystemTimePhysicalBase = 0x1c600000U;
  static constexpr std::uint32_t kSystimer0PhysicalAddress = 0x1c500000U;
  static constexpr std::uint32_t kSystimer0PrescaleNumeratorPhysicalAddress =
      kSystimer0PhysicalAddress + 0x08U;
  static constexpr std::uint32_t kSystimer0PrescaleDenominatorPhysicalAddress =
      kSystimer0PhysicalAddress + 0x0cU;
  static constexpr std::uint32_t kSystimer1PhysicalAddress = 0x1c500010U;
  static constexpr std::uint32_t kSystimer1PrescaleNumeratorPhysicalAddress =
      kSystimer1PhysicalAddress + 0x08U;
  static constexpr std::uint32_t kSystimer1PrescaleDenominatorPhysicalAddress =
      kSystimer1PhysicalAddress + 0x0cU;
  static constexpr std::uint32_t kSystimer2PhysicalAddress = 0x1c500020U;
  static constexpr std::uint32_t kSystimer2PrescaleNumeratorPhysicalAddress =
      kSystimer2PhysicalAddress + 0x08U;
  static constexpr std::uint32_t kSystimer2PrescaleDenominatorPhysicalAddress =
      kSystimer2PhysicalAddress + 0x0cU;
  static constexpr std::uint32_t kSystimer3PhysicalAddress = 0x1c500030U;
  static constexpr std::uint32_t kSystimer3PrescaleNumeratorPhysicalAddress =
      kSystimer3PhysicalAddress + 0x08U;
  static constexpr std::uint32_t kSystimer3PrescaleDenominatorPhysicalAddress =
      kSystimer3PhysicalAddress + 0x0cU;

  bool is_ram_controller_register(
      const std::uint32_t physical_address) const noexcept {
    if (physical_address == kRamConfigurationPhysicalAddress) return true;
    if (route_ram_protection_registers_ &&
        physical_address >= kRamProtectionPhysicalBase &&
        physical_address < kRamProtectionPhysicalBase + 16U) {
      return true;
    }
    return route_ram_startup_registers_ &&
           physical_address >= kRamStartupPhysicalBase &&
           physical_address <= kRamStartupPhysicalBase + 0x18U;
  }

  bool is_system_control_register(
      const std::uint32_t physical_address) const noexcept {
    return system_control_ != nullptr &&
           (physical_address == kSystemControlNmiAckPhysicalAddress ||
            physical_address == kSystemControlBusClockPhysicalAddress);
  }

  bool is_interrupt_controller_register(
      const std::uint32_t physical_address) const noexcept {
    if (interrupt_controller_ == nullptr) return false;
    if (physical_address == kInterruptControllerPhysicalBase + 0x08U ||
        physical_address == kInterruptControllerPhysicalBase + 0x18U ||
        physical_address == kInterruptControllerPhysicalBase + 0x28U) {
      return true;
    }
    // Group B: the dispatcher's masked pending words and the bank-0 raw
    // pending word route to the endpoint only under the dispatch profile, so
    // a profile-off run keeps its original "unsupported boot peripheral
    // register" rejection byte for byte.
    return route_interrupt_pending_registers_ &&
           (physical_address == kInterruptControllerPhysicalBase + 0x00U ||
            physical_address == kInterruptControllerPhysicalBase + 0x04U ||
            physical_address == kInterruptControllerPhysicalBase + 0x10U ||
            physical_address == kInterruptControllerPhysicalBase + 0x20U);
  }

  bool is_system_time_register(const std::uint32_t physical_address) const noexcept {
    return system_time_ != nullptr && physical_address >= kSystemTimePhysicalBase &&
           physical_address <= kSystemTimePhysicalBase + 0x10U &&
           (physical_address & 3U) == 0U;
  }

  bool is_systimer0_register(const std::uint32_t physical_address) const noexcept {
    return systimer0_ != nullptr &&
           (physical_address == kSystimer0PhysicalAddress ||
            physical_address == kSystimer0PrescaleNumeratorPhysicalAddress ||
            physical_address == kSystimer0PrescaleDenominatorPhysicalAddress);
  }

  bool is_systimer1_register(const std::uint32_t physical_address) const noexcept {
    return systimer1_ != nullptr &&
           (physical_address == kSystimer1PhysicalAddress ||
            physical_address == kSystimer1PrescaleNumeratorPhysicalAddress ||
            physical_address == kSystimer1PrescaleDenominatorPhysicalAddress);
  }

  bool is_systimer2_register(const std::uint32_t physical_address) const noexcept {
    return systimer2_ != nullptr &&
           (physical_address == kSystimer2PhysicalAddress ||
            physical_address == kSystimer2PrescaleNumeratorPhysicalAddress ||
            physical_address == kSystimer2PrescaleDenominatorPhysicalAddress);
  }

  bool is_systimer3_register(const std::uint32_t physical_address) const noexcept {
    return systimer3_ != nullptr &&
           (physical_address == kSystimer3PhysicalAddress ||
            physical_address == kSystimer3PrescaleNumeratorPhysicalAddress ||
            physical_address == kSystimer3PrescaleDenominatorPhysicalAddress);
  }

  static bool is_kirk_aperture(const std::uint32_t physical_address,
                               const std::uint32_t size) noexcept {
    if (size == 0U || physical_address < kKirkPhysicalBase) return false;
    const auto offset = physical_address - kKirkPhysicalBase;
    return offset < kKirkApertureSize && size <= kKirkApertureSize - offset;
  }

  static bool reject(const std::uint32_t physical_address, const char* message,
                     cpu::MemoryFault& fault) noexcept {
    fault = {cpu::MemoryFaultKind::BusError, physical_address, message};
    return false;
  }

  static void append_u32(std::vector<std::uint8_t>& output,
                         std::uint32_t value) {
    for (unsigned int byte = 0U; byte < 4U; ++byte) {
      output.push_back(static_cast<std::uint8_t>(value));
      value >>= 8U;
    }
  }

  static void append_child(std::vector<std::uint8_t>& output,
                           const std::uint8_t tag,
                           const std::vector<std::uint8_t>& child) {
    if (child.size() > std::numeric_limits<std::uint32_t>::max()) {
      throw std::logic_error("boot peripheral child checkpoint is too large");
    }
    output.push_back(tag);
    append_u32(output, static_cast<std::uint32_t>(child.size()));
    output.insert(output.end(), child.begin(), child.end());
  }

  std::unique_ptr<MmioDevice> kirk_;
  std::unique_ptr<MmioDevice> ram_controller_;
  std::unique_ptr<MmioDevice> system_control_;
  std::unique_ptr<MmioDevice> interrupt_controller_;
  std::unique_ptr<MmioDevice> system_time_;
  std::unique_ptr<MmioDevice> systimer0_;
  std::unique_ptr<MmioDevice> systimer1_;
  std::unique_ptr<MmioDevice> systimer2_;
  std::unique_ptr<MmioDevice> systimer3_;
  bool route_ram_protection_registers_{};
  bool route_ram_startup_registers_{};
  bool route_interrupt_pending_registers_{};
};

}  // namespace psprecomp::memory
