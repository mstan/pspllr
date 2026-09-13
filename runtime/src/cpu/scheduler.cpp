#include "scheduler.hpp"

#include "guest_clock.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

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

InstructionTiming::InstructionTiming() noexcept = default;

InstructionTiming::InstructionTiming(
    const InstructionTimingProfile profile) noexcept
    : profile_(profile) {}

InstructionTiming InstructionTiming::fixed_one() noexcept {
  return InstructionTiming(InstructionTimingProfile::FixedOne);
}

InstructionTiming InstructionTiming::main_active_count_leaf_loop() noexcept {
  return InstructionTiming(InstructionTimingProfile::MainActiveCountLeafLoop);
}

InstructionTimingProfile InstructionTiming::profile() const noexcept {
  return profile_;
}

std::uint32_t InstructionTiming::cost(
    const allegrex::InstructionInfo*) const noexcept {
  return 1U;
}

std::uint32_t InstructionTiming::cost(
    const allegrex::InstructionInfo* instruction, const std::uint32_t raw_word,
    const CpuState& post_state) const noexcept {
  if (profile_ != InstructionTimingProfile::MainActiveCountLeafLoop ||
      instruction == nullptr ||
      instruction->id != allegrex::InstructionId::kBne ||
      post_state.core != CoreId::Main) {
    return cost(instruction);
  }

  // Opt-in functional profile for the captured CP0 Count busy-loop leaf:
  // mfc0; sw; move; loop(addiu; bnez backward; nop); mfc0. It keeps every
  // uncalibrated instruction at 1 and gives only a taken backward BNE/BNEZ
  // row cost 3, matching that leaf's observed 5*N+1 Count delta. This is not
  // a complete PSP timing model.
  const auto rs = static_cast<std::uint8_t>((raw_word >> 21U) & 0x1fU);
  const auto rt = static_cast<std::uint8_t>((raw_word >> 16U) & 0x1fU);
  const auto offset = static_cast<std::int16_t>(raw_word & 0xffffU);
  const bool backward = offset < 0;
  const bool taken = post_state.read_gpr(rs) != post_state.read_gpr(rt);
  return backward && taken ? 3U : 1U;
}

std::uint32_t InstructionTiming::maximum_cost() const noexcept {
  return profile_ == InstructionTimingProfile::MainActiveCountLeafLoop ? 3U
                                                                       : 1U;
}

void CooperativeScheduler::schedule(const std::uint64_t deadline,
                                    const CoreId target,
                                    const std::uint32_t kind,
                                    const std::uint64_t payload) {
  const auto causal_horizon =
      std::max(core_horizons_[0], core_horizons_[1]);
  if (deadline < causal_horizon) {
    throw std::invalid_argument(
        "cannot schedule an event before an already-retired CPU timeline: "
        "deadline=" +
        std::to_string(deadline) + " causal_horizon=" +
        std::to_string(causal_horizon) + " main_horizon=" +
        std::to_string(core_horizons_[0]) + " me_horizon=" +
        std::to_string(core_horizons_[1]));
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
      (main.runnable &&
       interpreter.interrupt_eligible_known(main).value_or(true)) ||
      (media_engine.runnable &&
       interpreter.interrupt_eligible_known(media_engine).value_or(true))) {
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
                                     InstructionBoundary* boundary,
                                     const CountClock* count_clock) {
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
  const bool count_clock_bound =
      count_clock != nullptr && count_clock->available();
  const CountClockProfile* bound_count_profile = nullptr;
  if (cop0_count_compare_profile_enabled(media_engine.cop0)) {
    throw std::invalid_argument(
        "Media Engine CP0 Count/Compare profile state is not supported");
  }
  if (cop0_count_compare_profile_enabled(main.cop0) && !count_clock_bound) {
    throw std::invalid_argument(
        "CP0 Count/Compare profile requires an explicit Count clock");
  }
  if (count_clock_profile_.has_value() && !count_clock_bound) {
    throw std::invalid_argument(
        "Count-bound scheduler requires the original Count clock");
  }
  if (main.count_active_cycles_valid && !count_clock_bound) {
    throw std::invalid_argument(
        "bound Main active-cycle state requires an explicit Count clock");
  }
  if (media_engine.count_active_cycles_valid) {
    throw std::invalid_argument(
        "Media Engine active Count state is not supported");
  }
  if (count_clock_bound) {
    const auto& profile = count_clock->profile();
    if (!profile.has_value() || profile->ticks_per_cycle_numerator == 0U ||
        profile->ticks_per_cycle_denominator == 0U) {
      throw std::invalid_argument("bound Count clock has an invalid profile");
    }
    bound_count_profile = &*profile;
    if (main.core != CoreId::Main || media_engine.core != CoreId::MediaEngine) {
      throw std::invalid_argument(
          "bound Count clock requires exact Main/Media Engine CPU states");
    }
    if (!main.count_active_cycles_valid) {
      throw std::invalid_argument(
          "bound Count clock requires valid Main active-cycle state");
    }
    if (main.count_active_cycles < bound_count_profile->seed_cycle) {
      throw std::invalid_argument(
          "bound Main active-cycle state is before the Count clock seed epoch");
    }
    if (count_clock_profile_.has_value()) {
      if (*count_clock_profile_ != *bound_count_profile) {
        throw std::invalid_argument(
            "Count clock profile changed after scheduler binding");
      }
      if (!count_timing_profile_.has_value() ||
          *count_timing_profile_ != timing.profile()) {
        throw std::invalid_argument(
            "Count timing profile changed after scheduler binding");
      }
      if (main.count_active_cycles < count_active_cycle_horizon_) {
        throw std::invalid_argument(
            "Main active-cycle state moved behind the scheduler's Count horizon");
      }
    }
  }
  if (!events_.empty() && hooks == nullptr) {
    throw std::invalid_argument(
        "scheduled events require a delivery hook; dropping is forbidden");
  }
  if (hooks == nullptr &&
      ((main.runnable &&
        interpreter.interrupt_requested_known(main).value_or(true)) ||
       (media_engine.runnable &&
        interpreter.interrupt_requested_known(media_engine).value_or(true)))) {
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
  if (count_clock_bound && !count_clock_profile_.has_value()) {
    count_clock_profile_ = *bound_count_profile;
    count_timing_profile_ = timing.profile();
    count_active_cycle_horizon_ = main.count_active_cycles;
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
  const auto materialize_count_timer = [&]() {
    if (!cop0_count_compare_profile_enabled(main.cop0) ||
        !main.cop0.timer_pending_valid || main.cop0.timer_pending ||
        !main.cop0.timer_deadline_valid) {
      return true;
    }
    if (!main.count_active_cycles_valid) {
      summary.reason = StopReason::CpuFault;
      summary.faulted_core = CoreId::Main;
      main.fault = {FaultKind::InvalidCpuState, main.pc, main.pc, 0U, {},
                    "CP0 Count timer deadline requires valid Main active-cycle state"};
      main.runnable = false;
      return false;
    }
    if (main.count_active_cycles < main.cop0.timer_deadline_active_cycle) {
      return true;
    }
    if (hooks == nullptr) {
      return false;
    }
    if (memory.dispatch_barrier(MemoryBarrierReason::CountTimer) !=
        MemoryCapabilityStatus::Success) {
      return false;
    }
    if (!hooks->before_barrier(BarrierReason::CountTimer, CoreId::Main,
                               CoreId::Main,
                               main.cop0.timer_deadline_active_cycle)) {
      return false;
    }
    main.cop0.timer_pending = true;
    main.cop0.timer_deadline_valid = false;
    ++summary.events;
    return true;
  };
  const auto admit_interrupts = [&]() {
    for (auto* state : std::array<CpuState*, 2>{&main, &media_engine}) {
      const auto eligible = interpreter.interrupt_eligible_known(*state);
      if (!state->runnable || (eligible.has_value() && !*eligible)) {
        continue;
      }
      if (!eligible.has_value()) {
        summary.reason = StopReason::CpuFault;
        summary.faulted_core = state->core;
        state->fault = {
            FaultKind::InvalidCpuState, state->pc, state->pc, 0U, {},
            "interrupt admission depends on unknown CP0 timer pending state"};
        state->runnable = false;
        return false;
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
      if (result.status == StepStatus::Faulted) {
        summary.reason = StopReason::CpuFault;
        summary.faulted_core = state->core;
        summary.cycle = cycle_;
        return false;
      }
      if (result.status != StepStatus::InterruptEntered) {
        throw std::logic_error("eligible interrupt was not admitted");
      }
      ++summary.interrupts;
    }
    return true;
  };
  const auto service_boundary = [&]() {
    if (!deliver_due()) return false;
    if (!materialize_count_timer()) return false;
    if (hooks != nullptr) hooks->observe_boundary(main, media_engine);
    validate_cpu_privilege();
    return admit_interrupts();
  };
  // A hook rejection is a pre-effect stop: do not publish a newly queued
  // deadline into architectural CPU state until every initial barrier is
  // admitted. This leaves a rejected due event observationally unchanged.
  if (!service_boundary()) {
    if (summary.reason == StopReason::InstructionBudget) {
      summary.reason = StopReason::BarrierRejected;
    }
    summary.cycle = cycle_;
    return summary;
  }
  publish_deadline(main, media_engine);
  while (summary.instructions < instruction_budget) {
    if (!service_boundary()) {
      if (summary.reason == StopReason::InstructionBudget) {
        summary.reason = StopReason::BarrierRejected;
      }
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
        if (summary.reason == StopReason::InstructionBudget) {
          summary.reason = StopReason::BarrierRejected;
        }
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
    if (state.retired_cycles >
        std::numeric_limits<std::uint64_t>::max() - timing.maximum_cost()) {
      throw std::overflow_error("CPU guest-cycle counter exhausted");
    }
    if (count_clock_bound && selected == CoreId::Main &&
        main.count_active_cycles >
            std::numeric_limits<std::uint64_t>::max() - timing.maximum_cost()) {
      throw std::overflow_error("Main active-cycle counter exhausted");
    }
    CountClockReadContext count_context;
    const CountClockReadContext* count_context_ptr = nullptr;
    if (count_clock_bound) {
      count_context.clock = count_clock;
      count_context.active_cycle = main.count_active_cycles;
      count_context_ptr = &count_context;
    }
    const auto result = interpreter.step(state, memory, count_context_ptr);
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
    const auto instruction_cost =
        result.status == StepStatus::Retired
            ? timing.cost(result.instruction, result.raw_word, state)
            : timing.cost(result.instruction);
    if (state.retired_cycles >
        std::numeric_limits<std::uint64_t>::max() - instruction_cost) {
      throw std::overflow_error("CPU guest-cycle counter exhausted");
    }
    ++summary.instructions;
    state.retired_cycles += instruction_cost;
    if (count_clock_bound && selected == CoreId::Main) {
      main.count_active_cycles += instruction_cost;
      count_active_cycle_horizon_ = main.count_active_cycles;
    }
    core_horizons_[core_index(selected)] = state.retired_cycles;
    update_frontier();
    if (!service_boundary()) {
      if (summary.reason == StopReason::InstructionBudget) {
        summary.reason = StopReason::BarrierRejected;
      }
      summary.cycle = cycle_;
      return summary;
    }
  }
  summary.reason = StopReason::InstructionBudget;
  summary.cycle = cycle_;
  return summary;
}

}  // namespace psprecomp::cpu
