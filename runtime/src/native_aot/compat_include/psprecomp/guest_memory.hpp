#pragma once

#include "../../native_aot_memory.hpp"

#include <cstdint>
#include <stdexcept>

namespace psprecomp {

// Compatibility surface consumed by donor-generated AOT.  The object is a
// view over the bridge's one NativeAotMemory instance, not an owning RAM copy.
class GuestMemory final {
 public:
  class AotFastView final {
   public:
    [[nodiscard]] std::uint8_t aot_load8(std::uint32_t address) const {
      return owner_->load8(address);
    }
    [[nodiscard]] std::uint16_t aot_load16(std::uint32_t address) const {
      return owner_->load16(address);
    }
    [[nodiscard]] std::uint32_t aot_load32(std::uint32_t address) const {
      return owner_->load32(address);
    }
    void aot_store8(std::uint32_t address, std::uint8_t value) const {
      owner_->store8(address, value);
    }
    void aot_store16(std::uint32_t address, std::uint16_t value) const {
      owner_->store16(address, value);
    }
    void aot_store32(std::uint32_t address, std::uint32_t value) const {
      owner_->store32(address, value);
    }

   private:
    friend class GuestMemory;
    explicit AotFastView(GuestMemory* owner) noexcept : owner_(owner) {}
    GuestMemory* owner_{};
  };

  explicit GuestMemory(native_aot::NativeAotMemory& memory,
                       cpu::CpuState& state) noexcept
      : memory_(&memory), state_(&state) {}

  [[nodiscard]] AotFastView aot_fast_view() noexcept {
    return AotFastView(this);
  }

  [[nodiscard]] std::uint8_t load8(std::uint32_t address) const {
    std::uint32_t value{};
    cpu::MemoryFault fault;
    if (!memory_->load(*state_, address, 1U, value, fault)) reject(fault);
    return static_cast<std::uint8_t>(value);
  }
  [[nodiscard]] std::uint16_t load16(std::uint32_t address) const {
    std::uint32_t value{};
    cpu::MemoryFault fault;
    if (!memory_->load(*state_, address, 2U, value, fault)) reject(fault);
    return static_cast<std::uint16_t>(value);
  }
  [[nodiscard]] std::uint32_t load32(std::uint32_t address) const {
    return load<4U>(address);
  }
  void store8(std::uint32_t address, std::uint8_t value) const {
    store(address, value, 1U);
  }
  void store16(std::uint32_t address, std::uint16_t value) const {
    store(address, value, 2U);
  }
  void store32(std::uint32_t address, std::uint32_t value) const {
    store(address, value, 4U);
  }

 private:
  template <std::uint32_t Size>
  [[nodiscard]] std::uint32_t load(const std::uint32_t address) const {
    std::uint32_t value{};
    cpu::MemoryFault fault;
    if (!memory_->load(*state_, address, Size, value, fault)) reject(fault);
    return value;
  }
  void store(const std::uint32_t address, const std::uint32_t value,
             const std::uint32_t size) const {
    cpu::MemoryFault fault;
    if (!memory_->store(*state_, address, value, size, fault)) reject(fault);
  }

  [[noreturn]] static void reject(const cpu::MemoryFault& fault) {
    throw std::runtime_error(fault.message.empty()
                                 ? "AOT guest memory access rejected"
                                 : "AOT guest memory access rejected: " +
                                       fault.message);
  }

  native_aot::NativeAotMemory* memory_{};
  cpu::CpuState* state_{};
};

}  // namespace psprecomp
