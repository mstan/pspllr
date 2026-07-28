#pragma once

#include "interpreter.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace psprecomp::dispatch {
class SingleMainCompiledDispatcher;
}

namespace psprecomp::cpu {

enum class BarrierReason : std::uint8_t {
  ScheduledEvent,
  InterruptAdmission,
};

struct ScheduledEvent final {
  std::uint64_t deadline{};
  std::uint64_t sequence{};
  CoreId target{CoreId::Main};
  std::uint32_t kind{};
  std::uint64_t payload{};
};

class SchedulerHooks {
 public:
  // These are semantic runtime hooks, not optional tracing callbacks. Any
  // queued event requires an implementation so cache/native leases are
  // revoked before the event and the event itself cannot disappear. A hook
  // rejection stops the scheduler at the pre-effect frontier; the event or
  // interrupt remains pending and receives no partial delivery.
  virtual ~SchedulerHooks() = default;
  [[nodiscard]] virtual bool before_barrier(
      BarrierReason reason, CoreId from, CoreId to,
      std::uint64_t cycle) noexcept = 0;
  virtual void deliver_event(const ScheduledEvent& event, CpuState& main,
                             CpuState& media_engine) noexcept = 0;
};

class InstructionTiming final {
 public:
  [[nodiscard]] std::uint32_t cost(
      const allegrex::InstructionInfo* instruction) const noexcept;
};

class InstructionBoundary {
 public:
  virtual ~InstructionBoundary() = default;
  [[nodiscard]] virtual bool stop_before(CoreId core,
                                         const CpuState& state) noexcept = 0;

 private:
  virtual void record_observation(CoreId core,
                                  const CpuState& state,
                                  std::uint64_t scheduler_cycle) noexcept;

  friend class CooperativeScheduler;
  friend class psprecomp::dispatch::SingleMainCompiledDispatcher;
};

enum class StopReason : std::uint8_t {
  InstructionBudget,
  NoRunnableCpu,
  CpuFault,
  InstructionBoundary,
  BarrierRejected,
};

struct RunSummary final {
  StopReason reason{StopReason::InstructionBudget};
  std::size_t instructions{};
  std::size_t events{};
  std::size_t interrupts{};
  std::uint64_t cycle{};
  CoreId faulted_core{CoreId::Main};
  CoreId boundary_core{CoreId::Main};
};

class CooperativeScheduler final {
 public:
  void schedule(std::uint64_t deadline, CoreId target, std::uint32_t kind,
                std::uint64_t payload = 0U);
  [[nodiscard]] std::uint64_t cycle() const noexcept;
  [[nodiscard]] RunSummary run(CpuState& main, CpuState& media_engine,
                               Memory& memory, const Interpreter& interpreter,
                               std::size_t instruction_budget,
                               const InstructionTiming& timing,
                               SchedulerHooks* hooks = nullptr,
                               InstructionBoundary* boundary = nullptr);

 private:
  void publish_deadline(CpuState& main, CpuState& media_engine) const;
  std::vector<ScheduledEvent> events_;
  std::array<std::uint64_t, 2> core_horizons_{};
  std::uint64_t cycle_{};
  std::uint64_t next_sequence_{};
};

}  // namespace psprecomp::cpu
