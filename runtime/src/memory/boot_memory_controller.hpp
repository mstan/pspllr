#pragma once

#include "mmio_device.hpp"

#include <stdexcept>

namespace psprecomp::memory {

// Bounded initial 01g RAM configuration. SysMem MemoryProtectInit reads this
// register and preserves its upper bits while selecting mode 1 for model 0.
// Changing modes requires a corresponding bus-map implementation; it must not
// silently resize or alias the locked 32 MiB physical backing.
class BootMemoryController final : public MmioDevice {
 public:
  explicit BootMemoryController(std::uint32_t initial_configuration)
      : configuration_(initial_configuration) {
    if ((configuration_ & 3U) != 1U) {
      throw std::invalid_argument("boot RAM controller requires explicit 01g mode 1");
    }
  }

  bool read(const cpu::CpuState&, std::uint32_t address, std::uint32_t size,
            std::uint32_t& value, cpu::MemoryFault& fault) override {
    if (!register_access(address, size, fault)) return false;
    value = configuration_;
    return true;
  }

  bool write(const cpu::CpuState&, std::uint32_t address, std::uint32_t size,
             std::uint32_t value, cpu::MemoryFault& fault) override {
    if (!register_access(address, size, fault)) return false;
    if (value != configuration_) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "RAM configuration transition has no qualified bus mapping"};
      return false;
    }
    // Reasserting the configured mode leaves the backing and caches intact.
    return true;
  }

  [[nodiscard]] std::vector<std::uint8_t> checkpoint() const override {
    std::vector<std::uint8_t> bytes{'P', 'S', 'P', 'R', 'A', 'M', 1U};
    for (unsigned shift = 0; shift < 32U; shift += 8U) {
      bytes.push_back(static_cast<std::uint8_t>(configuration_ >> shift));
    }
    return bytes;
  }

 private:
  static bool register_access(std::uint32_t address, std::uint32_t size,
                              cpu::MemoryFault& fault) {
    if (address != 0x1c100040U || size != 4U) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "unimplemented boot peripheral register or width"};
      return false;
    }
    fault = {};
    return true;
  }
  std::uint32_t configuration_;
};

}  // namespace psprecomp::memory
