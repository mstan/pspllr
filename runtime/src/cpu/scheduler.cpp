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

void CooperativeScheduler::invalidate_quiescence_receipts() {
  if (quiescence_epoch_ == std::numeric_limits<std::uint64_t>::max()) {
    throw std::overflow_error("scheduler quiescence receipt epoch exhausted");
  }
  ++quiescence_epoch_;
}

void InstructionBoundary::record_observation(
    const CoreId core, const CpuState& state,
    const std::uint64_t scheduler_cycle) noexcept {
  static_cast<void>(core);
  static_cast<void>(state);
  static_cast<void>(scheduler_cycle);
}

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
  invalidate_quiescence_receipts();
  events_.push_back({deadline, next_sequence_++, target, kind, payload});
  std::stable_sort(events_.begin(), events_.end(),
                   [](const ScheduledEvent& left, const ScheduledEvent& right) {
                     return left.deadline < right.deadline ||
                            (left.deadline == right.deadline &&
                             left.sequence < right.sequence);
                   });
}

std::uint64_t CooperativeScheduler::cycle() const noexcept { return cycle_; }

std::optional<SchedulerQuiescenceReceipt>
CooperativeScheduler::certify_quiescent(
    const memory::MachineMemory& memory, const std::uint64_t memory_epoch,
    const CpuState& main,
    const CpuState& media_engine, const Interpreter& interpreter) const {
  if (!events_.empty() ||
      (main.runnable && interpreter.interrupt_eligible(main)) ||
      (media_engine.runnable && interpreter.interrupt_eligible(media_engine))) {
    return std::nullopt;
  }
  return SchedulerQuiescenceReceipt(this, &memory, quiescence_epoch_,
                                    memory_epoch, main,
                                    media_engine);
}

bool CooperativeScheduler::consume_quiescence_receipt(
    SchedulerQuiescenceReceipt& receipt,
    const memory::MachineMemory& memory, const CpuState& main,
    const CpuState& media_engine) noexcept {
  if (receipt.scheduler_ != this || receipt.memory_ != &memory ||
      receipt.consumed || receipt.epoch != quiescence_epoch_ ||
      !events_.empty() || !same_cpu_state(receipt.main_, main) ||
      !same_cpu_state(receipt.media_engine_, media_engine)) {
    return false;
  }
  receipt.consumed = true;
  if (quiescence_epoch_ == std::numeric_limits<std::uint64_t>::max()) {
    return false;
  }
  ++quiescence_epoch_;
  return true;
}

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
  invalidate_quiescence_receipts();
  RunSummary summary;
  const auto validate_cpu_privilege = [&]() {
    if (!main.effective_privilege().has_value() ||
        !media_engine.effective_privilege().has_value()) {
      throw std::invalid_argument(
          "CPU has an unsupported Status.KSU encoding");
    }
  };
  validate_cpu_privilege();
  if (!events_.empty() && hooks == nullptr) {
    throw std::invalid_argument(
        "scheduled events require a delivery hook; dropping is forbidden");
  }
  if (hooks == nullptr &&
      ((main.runnable && interpreter.interrupt_requested(main)) ||
       (media_engine.runnable &&
        interpreter.interrupt_requested(media_engine)))) {
    throw std::invalid_argument(
        "interrupt admission requires a semantic barrier hook");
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
      if (hooks == nullptr) {
        return false;
      }
      const auto event = events_.front();
      if (memory.dispatch_barrier(MemoryBarrierReason::ScheduledEvent) !=
          MemoryCapabilityStatus::Success) {
        return false;
      }
      if (!hooks->before_barrier(BarrierReason::ScheduledEvent, event.target,
                                 event.target, event.deadline)) {
        return false;
      }
      if (!hooks->before_event_delivery(event)) {
        return false;
      }
      auto& target = event.target == CoreId::Main ? main : media_engine;
      target.retired_cycles = std::max(target.retired_cycles, event.deadline);
      core_horizons_[core_index(event.target)] = target.retired_cycles;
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
    return true;
  };
  const auto admit_interrupts = [&]() {
    for (auto* state : std::array<CpuState*, 2>{&main, &media_engine}) {
      if (!state->runnable || !interpreter.interrupt_eligible(*state)) {
        continue;
      }
      if (memory.dispatch_barrier(MemoryBarrierReason::InterruptAdmission) !=
          MemoryCapabilityStatus::Success) {
        return false;
      }
      if (!hooks->before_barrier(BarrierReason::InterruptAdmission,
                                 state->core, state->core,
                                 state->retired_cycles)) {
        return false;
      }
      const auto result = interpreter.admit_interrupt(*state);
      if (result.status != StepStatus::InterruptEntered) {
        throw std::logic_error("eligible interrupt was not admitted");
      }
      ++summary.interrupts;
    }
    return true;
  };
  const auto service_boundary = [&]() {
    if (!deliver_due()) return false;
    validate_cpu_privilege();
    return admit_interrupts();
  };
  // A hook rejection is a pre-effect stop: do not publish a newly queued
  // deadline into architectural CPU state until every initial barrier is
  // admitted. This leaves a rejected due event observationally unchanged.
  if (!service_boundary()) {
    summary.reason = StopReason::BarrierRejected;
    summary.cycle = cycle_;
    return summary;
  }
  publish_deadline(main, media_engine);
  while (summary.instructions < instruction_budget) {
    if (!service_boundary()) {
      summary.reason = StopReason::BarrierRejected;
      summary.cycle = cycle_;
      return summary;
    }

    if (!main.runnable && !media_engine.runnable) {
      if (events_.empty()) {
        summary.reason = StopReason::NoRunnableCpu;
        summary.cycle = cycle_;
        return summary;
      }
      cycle_ = std::max(cycle_, events_.front().deadline);
      if (!service_boundary()) {
        summary.reason = StopReason::BarrierRejected;
        summary.cycle = cycle_;
        return summary;
      }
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
      boundary->record_observation(selected, state, cycle_);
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
    if (result.status != StepStatus::Retired &&
        result.status != StepStatus::ExceptionEntered) {
      throw std::logic_error("instruction step returned a non-retiring status");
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
    if (!service_boundary()) {
      summary.reason = StopReason::BarrierRejected;
      summary.cycle = cycle_;
      return summary;
    }
  }
  summary.reason = StopReason::InstructionBudget;
  summary.cycle = cycle_;
  return summary;
}

}  // namespace psprecomp::cpu
