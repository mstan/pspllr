#pragma once

#include "cpu_state.hpp"
#include "guest_clock.hpp"
#include "machine_memory.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace psprecomp::cosim {

enum class Engine : std::uint8_t { Interpreter, Compiled };

struct Checkpoint final {
  std::uint64_t sequence{};
  std::uint64_t cycle{};
  cpu::CpuState main{cpu::CoreId::Main};
  cpu::CpuState media_engine{cpu::CoreId::MediaEngine};
  std::optional<cpu::CountClockProfile> count_clock_profile;
  memory::CosimMemoryCheckpoint memory;
};

enum class DifferenceKind : std::uint8_t {
  None,
  Protocol,
  CpuField,
  MemoryRegion,
  MemoryByte,
};

struct Comparison final {
  DifferenceKind kind{DifferenceKind::None};
  std::uint64_t sequence{};
  std::uint64_t cycle{};
  std::string field;
  std::optional<std::uint32_t> physical_address;
  std::optional<std::size_t> serialized_offset;
  std::size_t interpreter_size{};
  std::size_t compiled_size{};
  std::uint8_t interpreter_byte{};
  std::uint8_t compiled_byte{};
  bool pending{};

  [[nodiscard]] bool equal() const noexcept {
    return kind == DifferenceKind::None && !pending;
  }
  [[nodiscard]] bool waiting() const noexcept { return pending; }
};

[[nodiscard]] Checkpoint make_checkpoint(
    std::uint64_t sequence, std::uint64_t cycle,
    const cpu::CpuState& main, const cpu::CpuState& media_engine,
    const memory::MachineMemory& memory,
    const cpu::CountClock* count_clock = nullptr);

// Pairs one interpreter checkpoint with one compiled checkpoint. Checkpoints
// are admitted in that order, start at sequence zero, and advance by exactly
// one sequence with a strictly increasing cycle. Any mismatch latches failure;
// later submissions cannot launder an earlier divergence.
class Protocol final {
 public:
  [[nodiscard]] Comparison submit(Engine engine, Checkpoint checkpoint);
  [[nodiscard]] bool failed() const noexcept;
  [[nodiscard]] std::uint64_t next_sequence() const noexcept;

 private:
  [[nodiscard]] Comparison reject(const Checkpoint& checkpoint,
                                  std::string detail);

  std::optional<Checkpoint> pending_interpreter_;
  std::uint64_t next_sequence_{};
  std::uint64_t last_cycle_{};
  bool have_cycle_{};
  bool failed_{};
  std::optional<Comparison> first_failure_;
};

}  // namespace psprecomp::cosim
