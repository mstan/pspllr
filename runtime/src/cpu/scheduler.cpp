#include "scheduler.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace psprecomp::cpu {
namespace {

std::size_t core_index(const CoreId core) noexcept {
  return core == CoreId::Main ? 0U : 1U;
}

}  // namespace

std::uint32_t InstructionTiming::cost(
    const allegrex::InstructionInfo*) const noexcept {
  return 1U;
}

void CooperativeScheduler::schedule(const std::uint64_t deadline,
                                    const CoreId target,
                                    const std::uint32_t kind,
                                    const std::uint64_t payload) {
  const auto causal_horizon =
      std::max(core_horizons_[0], core_horizons_[1]);
  if (deadline < causal_horizon) {
    throw std::invalid_argument(
        "cannot schedule an event before an already-retired CPU timeline");
  }
  if (next_sequence_ == std::numeric_limits<std::uint64_t>::max()) {
    throw std::overflow_error("scheduler event sequence exhausted");
  }
  events_.push_back({deadline, next_sequence_++, target, kind, payload});
  std::stable_sort(events_.begin(), events_.end(),
                   [](const ScheduledEvent& left, const ScheduledEvent& right) {
                     return left.deadline < right.deadline ||
                            (left.deadline == right.deadline &&
                             left.sequence < right.sequence);
                   });
}

std::uint64_t CooperativeScheduler::cycle() const noexcept { return cycle_; }

void CooperativeScheduler::publish_deadline(CpuState& main,
                                             CpuState& media_engine) const {
  const auto deadline = events_.empty()
                            ? std::numeric_limits<std::uint64_t>::max()
                            : events_.front().deadline;
  main.next_event_deadline = deadline;
  media_engine.next_event_deadline = deadline;
}

RunSummary CooperativeScheduler::run(CpuState& main, CpuState& media_engine,
                                     Memory& memory,
                                     const Interpreter& interpreter,
                                     const std::size_t instruction_budget,
                                     const InstructionTiming& timing,
                                     SchedulerHooks* hooks,
                                     InstructionBoundary* boundary) {
  RunSummary summary;
  if (!events_.empty() && hooks == nullptr) {
    throw std::invalid_argument(
        "scheduled events require a delivery hook; dropping is forbidden");
  }
  if (main.retired_cycles < core_horizons_[0] ||
      media_engine.retired_cycles < core_horizons_[1]) {
    throw std::invalid_argument(
        "CPU state moved behind the scheduler's retired timeline");
  }
  core_horizons_[0] = main.retired_cycles;
  core_horizons_[1] = media_engine.retired_cycles;
  const auto causal_horizon =
      std::max(core_horizons_[0], core_horizons_[1]);
  if (!events_.empty() && events_.front().deadline < causal_horizon) {
    throw std::invalid_argument(
        "queued event precedes a supplied CPU state's retired timeline");
  }
  const auto update_frontier = [&]() {
    if (main.runnable && media_engine.runnable) {
      cycle_ = std::min(main.retired_cycles, media_engine.retired_cycles);
    } else if (main.runnable) {
      cycle_ = main.retired_cycles;
    } else if (media_engine.runnable) {
      cycle_ = media_engine.retired_cycles;
    }
  };
  const auto deliver_due = [&]() {
    update_frontier();
    while (!events_.empty() && events_.front().deadline <= cycle_) {
      const auto event = events_.front();
      auto& target = event.target == CoreId::Main ? main : media_engine;
      target.retired_cycles = std::max(target.retired_cycles, event.deadline);
      core_horizons_[core_index(event.target)] = target.retired_cycles;
      hooks->before_barrier(BarrierReason::ScheduledEvent, event.target,
                            event.target, event.deadline);
      hooks->deliver_event(event, main, media_engine);
      events_.erase(events_.begin());
      if (main.runnable) {
        main.retired_cycles =
            std::max(main.retired_cycles, event.deadline);
        core_horizons_[0] = main.retired_cycles;
      }
      if (media_engine.runnable) {
        media_engine.retired_cycles =
            std::max(media_engine.retired_cycles, event.deadline);
        core_horizons_[1] = media_engine.retired_cycles;
      }
      ++summary.events;
      publish_deadline(main, media_engine);
      update_frontier();
    }
  };
  publish_deadline(main, media_engine);
  deliver_due();
  while (summary.instructions < instruction_budget) {
    deliver_due();

    if (!main.runnable && !media_engine.runnable) {
      if (events_.empty()) {
        summary.reason = StopReason::NoRunnableCpu;
        summary.cycle = cycle_;
        return summary;
      }
      cycle_ = std::max(cycle_, events_.front().deadline);
      deliver_due();
      continue;
    }
    CoreId selected = CoreId::Main;
    if (main.runnable && media_engine.runnable) {
      selected = main.retired_cycles <= media_engine.retired_cycles
                     ? CoreId::Main
                     : CoreId::MediaEngine;
    } else if (media_engine.runnable) {
      selected = CoreId::MediaEngine;
    }
    auto& state = selected == CoreId::Main ? main : media_engine;
    if (boundary != nullptr && boundary->stop_before(selected, state)) {
      summary.reason = StopReason::InstructionBoundary;
      summary.boundary_core = selected;
      summary.cycle = cycle_;
      return summary;
    }
    if (state.retired_cycles == std::numeric_limits<std::uint64_t>::max()) {
      throw std::overflow_error("CPU guest-cycle counter exhausted");
    }
    const auto result = interpreter.step(state, memory);
    if (result.status == StepStatus::Faulted) {
      summary.reason = StopReason::CpuFault;
      summary.faulted_core = selected;
      summary.cycle = cycle_;
      return summary;
    }
    const auto instruction_cost = timing.cost(result.instruction);
    if (state.retired_cycles >
        std::numeric_limits<std::uint64_t>::max() - instruction_cost) {
      throw std::overflow_error("CPU guest-cycle counter exhausted");
    }
    ++summary.instructions;
    state.retired_cycles += instruction_cost;
    core_horizons_[core_index(selected)] = state.retired_cycles;
    update_frontier();
    deliver_due();
  }
  summary.reason = StopReason::InstructionBudget;
  summary.cycle = cycle_;
  return summary;
}

}  // namespace psprecomp::cpu
