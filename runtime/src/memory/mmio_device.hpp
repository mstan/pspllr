#pragma once

#include "cpu_state.hpp"
#include "interpreter.hpp"

#include <cstdint>
#include <vector>

namespace psprecomp::memory {

class MachineMemory;

// A machine-owned peripheral bus. Register semantics belong to its concrete
// devices, never to the CPU or an import service. A rejected transaction must
// leave device state and the read output unchanged. Addresses are physical;
// MachineMemory checks privilege, segment, span and access class first.
class MmioDevice {
 public:
  virtual ~MmioDevice() = default;
  virtual void bind_memory(MachineMemory& memory) {
    static_cast<void>(memory);
  }
  virtual bool read(const cpu::CpuState& state, std::uint32_t physical_address,
                    std::uint32_t size, std::uint32_t& value,
                    cpu::MemoryFault& fault) = 0;
  virtual bool write(const cpu::CpuState& state, std::uint32_t physical_address,
                     std::uint32_t size, std::uint32_t value,
                     cpu::MemoryFault& fault) = 0;

  // Non-destructive canonical state, including device/schema identities,
  // explicit initial seeds, pending events and register validity. It must
  // exclude host pointers and wall time. Empty state is not an identity.
  [[nodiscard]] virtual std::vector<std::uint8_t> checkpoint() const = 0;
};

}  // namespace psprecomp::memory
