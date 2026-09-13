#pragma once

#include "interpreter.hpp"

#include <cstddef>
#include <cstdint>

namespace psprecomp::memory {

// Device-side interrupt output. A peripheral that owns an interrupt line
// drives it through this sink; the sink owns the pending latch and decides
// whether the requested source is one it models. It is deliberately not a
// guest-visible register interface: raising a line is a device-internal
// operation, and reading the pending banks back is a separate, separately
// evidenced MMIO admission.
//
// The sink fails closed. An unmodelled bank or source bit, or an
// uninitialized controller, must reject and leave the latch unchanged.
class DeviceInterruptSink {
 public:
  virtual ~DeviceInterruptSink() = default;

  // Raise the given source bit in the given bank's raw pending latch.
  [[nodiscard]] virtual bool assert_interrupt_source(
      std::size_t bank, std::uint32_t source_bit,
      cpu::MemoryFault& fault) noexcept = 0;

  // Clear the given source bit from the given bank's raw pending latch.
  [[nodiscard]] virtual bool acknowledge_interrupt_source(
      std::size_t bank, std::uint32_t source_bit,
      cpu::MemoryFault& fault) noexcept = 0;

  // Raw pending AND enable for the bank, or zero when either side is unknown.
  [[nodiscard]] virtual std::uint32_t masked_pending(
      std::size_t bank) const noexcept = 0;
};

}  // namespace psprecomp::memory
