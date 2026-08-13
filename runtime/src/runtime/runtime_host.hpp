#pragma once

#include "cpu_state.hpp"
#include "machine_memory.hpp"
#include "profile.hpp"
#include "scheduler.hpp"
#include "sha256.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace psprecomp::runtime {

// A sealed generated input is intentionally tiny: this host owns no loader,
// import policy, or firmware substitution. It exists only to establish an
// executable runtime topology around the authoritative interpreter.
struct GeneratedInput final {
  std::string id;
  std::uint32_t entry_pc{};
  std::uint32_t return_sentinel{};
  std::array<std::uint32_t, 3> words{};
  crypto::Sha256Digest identity;
};

enum class LoadStatus : std::uint8_t {
  Ready,
  AlreadyLoaded,
  Rejected,
};

struct LoadResult final {
  LoadStatus status{LoadStatus::Rejected};
  std::string detail;

  [[nodiscard]] bool ready() const noexcept { return status == LoadStatus::Ready; }
};

enum class RunStatus : std::uint8_t {
  Completed,
  WatchdogExpired,
  WatchdogRejected,
  NoInput,
  AlreadyShutdown,
  CpuFault,
  NoRunnableCpu,
  SchedulerRejected,
};

struct RunReport final {
  RunStatus status{RunStatus::NoInput};
  std::size_t retired_instructions{};
  std::uint64_t cycle{};
  std::uint32_t pc{};
  std::uint32_t v0{};
  std::string profile_digest;
  std::string memory_digest;
  std::string detail;
};

// Owns one locked 01g/6.61 machine profile, machine memory, Main/ME contexts,
// scheduler, interpreter, watchdog, and shutdown state. It is an opt-in
// pre-M0 topology test, not a firmware boot loop or a display runtime.
class InterpreterRuntime final {
 public:
  InterpreterRuntime();

  InterpreterRuntime(const InterpreterRuntime&) = delete;
  InterpreterRuntime& operator=(const InterpreterRuntime&) = delete;

  [[nodiscard]] LoadResult load_generated(const GeneratedInput& input);
  [[nodiscard]] RunReport run(std::size_t instruction_watchdog);

  [[nodiscard]] const machine::MachineProfile& profile() const noexcept;
  [[nodiscard]] const cpu::CpuState& main_state() const noexcept;
  [[nodiscard]] const cpu::CpuState& media_engine_state() const noexcept;

 private:
  [[nodiscard]] RunReport report(RunStatus status, std::string detail);
  [[nodiscard]] bool completed_frontier() const noexcept;

  machine::MachineProfile profile_;
  memory::MachineMemory memory_;
  cpu::CpuState main_;
  cpu::CpuState media_engine_;
  cpu::CooperativeScheduler scheduler_;
  cpu::Interpreter interpreter_;
  cpu::InstructionTiming timing_;
  std::size_t retired_instructions_{};
  std::uint32_t return_sentinel_{};
  bool input_loaded_{};
  bool shutdown_{};
};

// The only built-in input is generated source data with a fixed byte identity.
// It proves runtime ownership and lifecycle mechanics without introducing a
// firmware, PRX, import, or display policy.
[[nodiscard]] GeneratedInput generated_smoke_input();

}  // namespace psprecomp::runtime
