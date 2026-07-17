#pragma once

#include "cpu_state.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

namespace psprecomp::cpu {

class CooperativeScheduler;

enum class MemoryFaultKind : std::uint8_t { AddressError, BusError };

struct MemoryFault final {
  MemoryFaultKind kind{MemoryFaultKind::AddressError};
  std::uint32_t address{};
  std::string message;
};

class Memory {
 public:
  virtual ~Memory() = default;
  // Optional optimization capability. The default is deliberately
  // unavailable: only an authoritative memory implementation may prove that
  // a complete guest span is contiguous cached Main RAM for this exact CPU
  // state. Callers must treat nullopt as an advisory slow-path result.
  [[nodiscard]] virtual std::optional<std::uint32_t>
  cached_main_ram_span_offset(const CpuState&, std::uint32_t,
                              std::uint32_t) const {
    return std::nullopt;
  }
  virtual bool fetch_u32(const CpuState& state, std::uint32_t address,
                         std::uint32_t& value, MemoryFault& fault) = 0;
  virtual bool load(const CpuState& state, std::uint32_t address,
                    std::uint32_t size, std::uint32_t& value,
                    MemoryFault& fault) = 0;
  virtual bool store(const CpuState& state, std::uint32_t address,
                     std::uint32_t value, std::uint32_t size,
                     MemoryFault& fault) = 0;
  // A quad transfer is one guest instruction. Implementations preflight the
  // complete 16-byte range so rejection cannot expose partial register or
  // memory effects.
  virtual bool load_u32x4(const CpuState& state, std::uint32_t address,
                          std::array<std::uint32_t, 4>& values,
                          MemoryFault& fault) = 0;
  virtual bool store_u32x4(const CpuState& state, std::uint32_t address,
                           const std::array<std::uint32_t, 4>& values,
                           MemoryFault& fault) = 0;

  bool load_u32(const CpuState& state, const std::uint32_t address,
                std::uint32_t& value, MemoryFault& fault) {
    return load(state, address, 4U, value, fault);
  }
  bool store_u32(const CpuState& state, const std::uint32_t address,
                 const std::uint32_t value, MemoryFault& fault) {
    return store(state, address, value, 4U, fault);
  }
};

enum class StepStatus : std::uint8_t {
  NoAction,
  Retired,
  ExceptionEntered,
  InterruptEntered,
  Faulted,
};

struct StepResult final {
  StepStatus status{StepStatus::Faulted};
  std::uint32_t raw_word{};
  const allegrex::InstructionInfo* instruction{};
};

class Interpreter final {
 public:
  [[nodiscard]] bool supports(allegrex::InstructionId id) const noexcept;
  [[nodiscard]] bool interrupt_requested(
      const CpuState& state) const noexcept;
  [[nodiscard]] bool interrupt_eligible(
      const CpuState& state) const noexcept;
  [[nodiscard]] StepResult step(CpuState& state, Memory& memory) const;

 private:
  friend class CooperativeScheduler;
  [[nodiscard]] StepResult admit_interrupt(CpuState& state) const;
};

}  // namespace psprecomp::cpu
