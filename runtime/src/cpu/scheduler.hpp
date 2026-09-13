#pragma once

#include "interpreter.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace psprecomp::dispatch {
class SingleMainCompiledDispatcher;
}

namespace psprecomp::memory {
class MachineMemory;
}

namespace psprecomp::cpu {

class CooperativeScheduler;
class CountClock;

// An opaque, move-only proof that this exact scheduler had no queued work at
// a particular admission frontier for one exact MachineMemory instance.  It
// is intentionally not a general capability: only MachineMemory can consume
// it, exactly once, through its admission transaction.
class SchedulerQuiescenceReceipt final {
 public:
  SchedulerQuiescenceReceipt(const SchedulerQuiescenceReceipt&) = delete;
  SchedulerQuiescenceReceipt& operator=(const SchedulerQuiescenceReceipt&) =
      delete;
  SchedulerQuiescenceReceipt(SchedulerQuiescenceReceipt&&) noexcept = default;
  SchedulerQuiescenceReceipt& operator=(SchedulerQuiescenceReceipt&&) noexcept =
      default;

 private:
  SchedulerQuiescenceReceipt(const CooperativeScheduler* scheduler,
                             const memory::MachineMemory* memory,
                             std::uint64_t epoch, std::uint64_t memory_epoch,
                             const CpuState& main,
                             const CpuState& media_engine)
      : scheduler_(scheduler), memory_(memory), epoch(epoch),
        memory_epoch_(memory_epoch), main_(main),
        media_engine_(media_engine) {}

  const CooperativeScheduler* scheduler_{};
  const memory::MachineMemory* memory_{};
  std::uint64_t epoch{};
  std::uint64_t memory_epoch_{};
  bool consumed{};
  CpuState main_;
  CpuState media_engine_;

  friend class CooperativeScheduler;
  friend class memory::MachineMemory;
};

enum class BarrierReason : std::uint8_t {
  ScheduledEvent,
  InterruptAdmission,
  CountTimer,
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
  [[nodiscard]] virtual bool before_event_delivery(
      const ScheduledEvent& event) noexcept {
    static_cast<void>(event);
    return true;
  }
  virtual void deliver_event(const ScheduledEvent& event, CpuState& main,
                             CpuState& media_engine) noexcept = 0;
  // Called at every service boundary after due events have been delivered and
  // before interrupt eligibility is evaluated. Device models that drive an
  // external interrupt request line mirror it into CP0 Cause.IP here, so
  // admission sees the line as it stands at this boundary and never a stale
  // sample. The default observes nothing.
  virtual void observe_boundary(CpuState& main,
                                CpuState& media_engine) noexcept {
    static_cast<void>(main);
    static_cast<void>(media_engine);
  }
};

enum class InstructionTimingProfile : std::uint8_t {
  FixedOne,
  MainActiveCountLeafLoop,
};

class InstructionTiming final {
 public:
  InstructionTiming() noexcept;
  explicit InstructionTiming(InstructionTimingProfile profile) noexcept;

  [[nodiscard]] static InstructionTiming fixed_one() noexcept;
  [[nodiscard]] static InstructionTiming main_active_count_leaf_loop() noexcept;
  [[nodiscard]] InstructionTimingProfile profile() const noexcept;
  [[nodiscard]] std::uint32_t cost(
      const allegrex::InstructionInfo* instruction) const noexcept;
  [[nodiscard]] std::uint32_t cost(
      const allegrex::InstructionInfo* instruction, std::uint32_t raw_word,
      const CpuState& post_state) const noexcept;
  [[nodiscard]] std::uint32_t maximum_cost() const noexcept;

 private:
  InstructionTimingProfile profile_{InstructionTimingProfile::FixedOne};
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
  [[nodiscard]] std::optional<SchedulerQuiescenceReceipt> certify_quiescent(
      const memory::MachineMemory& memory, std::uint64_t memory_epoch,
      const CpuState& main,
      const CpuState& media_engine, const Interpreter& interpreter) const;
  [[nodiscard]] RunSummary run(CpuState& main, CpuState& media_engine,
                               Memory& memory, const Interpreter& interpreter,
                               std::size_t instruction_budget,
                               const InstructionTiming& timing,
                               SchedulerHooks* hooks = nullptr,
                               InstructionBoundary* boundary = nullptr,
                               const CountClock* count_clock = nullptr);

 private:
  [[nodiscard]] bool consume_quiescence_receipt(
      SchedulerQuiescenceReceipt& receipt,
      const memory::MachineMemory& memory, const CpuState& main,
      const CpuState& media_engine) noexcept;
  void invalidate_quiescence_receipts();
  void publish_deadline(CpuState& main, CpuState& media_engine) const;
  std::vector<ScheduledEvent> events_;
  std::array<std::uint64_t, 2> core_horizons_{};
  std::uint64_t cycle_{};
  std::uint64_t next_sequence_{};
  std::uint64_t quiescence_epoch_{1U};
  std::optional<CountClockProfile> count_clock_profile_;
  std::optional<InstructionTimingProfile> count_timing_profile_;
  std::uint64_t count_active_cycle_horizon_{};

  friend class memory::MachineMemory;
};

}  // namespace psprecomp::cpu
