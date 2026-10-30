#include "compiled_dispatcher.hpp"

#include "compiled_program.hpp"

#include <limits>

namespace psprecomp::dispatch {
namespace {

bool single_main_topology(const cpu::CpuState& main,
                          const cpu::CpuState& media_engine) noexcept {
  return main.core == cpu::CoreId::Main && main.runnable &&
         media_engine.core == cpu::CoreId::MediaEngine &&
         !media_engine.runnable;
}

bool same_provenance(const cpu::ExecutionProvenance& left,
                     const cpu::ExecutionProvenance& right) noexcept {
  return left.module == right.module && left.segment == right.segment &&
         left.edge == right.edge &&
         left.post_relocation_digest == right.post_relocation_digest &&
         left.last_executable_writer == right.last_executable_writer &&
         left.instruction_visibility_epoch ==
             right.instruction_visibility_epoch;
}

bool same_span(const GuestCodeSpan& left,
               const GuestCodeSpan& right) noexcept {
  return left.begin == right.begin && left.end == right.end;
}

bool same_entry(const CompiledEntrySpec& left,
                const CompiledEntrySpec& right) noexcept {
  return left.implementation_id == right.implementation_id &&
         left.pc == right.pc && left.next_pc == right.next_pc &&
         left.delay_slot_owner_pc == right.delay_slot_owner_pc &&
         left.in_delay_slot == right.in_delay_slot;
}

bool same_artifact(const CompiledArtifactSpec& left,
                   const CompiledArtifactSpec& right) noexcept {
  if (left.artifact_id != right.artifact_id || left.core != right.core ||
      !same_provenance(left.provenance, right.provenance) ||
      left.code_spans.size() != right.code_spans.size() ||
      left.entries.size() != right.entries.size()) {
    return false;
  }
  for (std::size_t index = 0U; index < left.code_spans.size(); ++index) {
    if (!same_span(left.code_spans[index], right.code_spans[index])) {
      return false;
    }
  }
  for (std::size_t index = 0U; index < left.entries.size(); ++index) {
    if (!same_entry(left.entries[index], right.entries[index])) return false;
  }
  return true;
}

bool safe_registry_miss(const CompiledSelectionStatus status) noexcept {
  switch (status) {
    case CompiledSelectionStatus::NoEntry:
    case CompiledSelectionStatus::ProfileMismatch:
    case CompiledSelectionStatus::ProvenanceMismatch:
    case CompiledSelectionStatus::DelayFrontierMismatch:
      return true;
    case CompiledSelectionStatus::Found:
    case CompiledSelectionStatus::InvalidCpuState:
    case CompiledSelectionStatus::Ambiguous:
      return false;
  }
  return false;
}

bool known_exit_reason(const std::uint32_t reason) noexcept {
  return reason >= PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
         reason <= PSPRECOMP_COMPILED_EXIT_ARITHMETIC_OVERFLOW;
}

bool add_count(std::size_t& destination, const std::size_t value) noexcept {
  if (destination > std::numeric_limits<std::size_t>::max() - value) {
    return false;
  }
  destination += value;
  return true;
}

bool absorb_scheduler(CompiledDispatchSummary& output,
                      const cpu::RunSummary& input) noexcept {
  output.scheduler_reason = input.reason;
  output.cycle = input.cycle;
  return add_count(output.instructions, input.instructions) &&
         add_count(output.events, input.events) &&
         add_count(output.interrupts, input.interrupts);
}

}  // namespace

SingleMainCompiledDispatcher::SingleMainCompiledDispatcher(
    const CompiledBlockRegistry& registry,
    CompiledProgramAdapter& program,
    const CompiledSuccessorBindings* successors) noexcept
    : registry_(registry), program_(program), successors_(successors) {}

bool SingleMainCompiledDispatcher::exact_bindings() const noexcept {
  try {
    const auto* manifest = program_.manifest();
    if (manifest == nullptr) return false;
    CompiledBlockRegistry bound_registry(
        import_compiled_program_manifest(*manifest));
    if (bound_registry.artifact_count() != registry_.artifact_count() ||
        bound_registry.entry_count() != registry_.entry_count()) {
      return false;
    }
    for (std::size_t index = 0U; index < registry_.artifact_count(); ++index) {
      const auto* expected = registry_.artifact_at(index);
      const auto* bound = bound_registry.artifact_at(index);
      if (expected == nullptr || bound == nullptr ||
          !same_artifact(*expected, *bound)) {
        return false;
      }
    }
    return true;
  } catch (...) {
    return false;
  }
}

CompiledDispatchSummary SingleMainCompiledDispatcher::run(
    cpu::CpuState& main, cpu::CpuState& media_engine, cpu::Memory& memory,
    const cpu::Interpreter& interpreter,
    cpu::CooperativeScheduler& scheduler,
    const std::size_t instruction_budget,
    const cpu::InstructionTiming& timing,
    cpu::SchedulerHooks* hooks,
    cpu::InstructionBoundary* instruction_boundary) const noexcept {
  CompiledDispatchSummary output;
  output.cycle = scheduler.cycle();
  if (!exact_bindings()) {
    output.reason = CompiledDispatchStopReason::ProgramBindingMismatch;
    return output;
  }
  if (!main.runnable && !media_engine.runnable) {
    output.reason = CompiledDispatchStopReason::NoRunnableCpu;
    return output;
  }
  if (!single_main_topology(main, media_engine)) {
    output.reason = CompiledDispatchStopReason::InvalidTopology;
    return output;
  }
  // Generated runtimes currently bind the legacy scalar corpus profile.
  // Refuse a distinct reference contract before events, fetch or invocation;
  // otherwise a generated helper could bypass its computation rejection.
  if (interpreter.scalar_cop1_profile() != cpu::ScalarCop1Profile::CorpusPartial ||
      main.count_active_cycles_valid ||
      media_engine.count_active_cycles_valid ||
      main.cop0.exception_control_profile !=
          cpu::Cop0ExceptionControlProfile::Unsupported ||
      media_engine.cop0.exception_control_profile !=
          cpu::Cop0ExceptionControlProfile::Unsupported ||
      main.cop0.interrupt_control_profile !=
          cpu::Cop0InterruptControlProfile::Unsupported ||
      media_engine.cop0.interrupt_control_profile !=
          cpu::Cop0InterruptControlProfile::Unsupported ||
      main.cop0.status_profile != cpu::Cop0StatusProfile::Unsupported ||
      media_engine.cop0.status_profile !=
          cpu::Cop0StatusProfile::Unsupported ||
      main.cop0.count_compare_profile !=
          cpu::Cop0CountCompareProfile::Unsupported ||
      media_engine.cop0.count_compare_profile !=
          cpu::Cop0CountCompareProfile::Unsupported) {
    output.reason = CompiledDispatchStopReason::InvalidTopology;
    return output;
  }

  try {
    while (true) {
      const auto boundary = scheduler.run(main, media_engine, memory,
                                          interpreter, 0U, timing, hooks);
      if (!absorb_scheduler(output, boundary)) {
        output.reason = CompiledDispatchStopReason::CompiledProtocolViolation;
        return output;
      }
      if (boundary.reason == cpu::StopReason::BarrierRejected) {
        output.reason =
            CompiledDispatchStopReason::SchedulerBarrierRejected;
        return output;
      }
      if (boundary.reason != cpu::StopReason::InstructionBudget) {
        output.reason = CompiledDispatchStopReason::SchedulerStop;
        return output;
      }
      if (!single_main_topology(main, media_engine)) {
        if (!main.runnable && !media_engine.runnable) {
          output.reason = CompiledDispatchStopReason::NoRunnableCpu;
          return output;
        }
        output.reason = CompiledDispatchStopReason::InvalidTopology;
        return output;
      }
      if (output.instructions == instruction_budget) {
        output.reason = CompiledDispatchStopReason::InstructionBudget;
        return output;
      }
      if (output.instructions > instruction_budget) {
        output.reason = CompiledDispatchStopReason::CompiledProtocolViolation;
        return output;
      }
      if (instruction_boundary != nullptr &&
          instruction_boundary->stop_before(cpu::CoreId::Main, main)) {
        instruction_boundary->record_observation(
            cpu::CoreId::Main, main, scheduler.cycle());
        output.reason = CompiledDispatchStopReason::InstructionBoundary;
        output.scheduler_reason = cpu::StopReason::InstructionBoundary;
        return output;
      }

      const auto selected = registry_.select(main);
      output.selection_status = selected.status;
      output.implementation_id = selected.implementation_id;
      if (!selected.found()) {
        if (!safe_registry_miss(selected.status)) {
          output.reason = CompiledDispatchStopReason::RegistryRejected;
          return output;
        }
        miss_ring_.record(
            DispatchMissKind::RegistryMiss, main.pc,
            static_cast<std::uint32_t>(selected.status), 0U, 0U, 0U, 0U,
            false, main.provenance, scheduler.cycle());
        const auto interpreted = scheduler.run(main, media_engine, memory,
                                               interpreter, 1U, timing, hooks);
        if (!absorb_scheduler(output, interpreted)) {
          output.reason =
              CompiledDispatchStopReason::CompiledProtocolViolation;
          return output;
        }
        if (interpreted.reason == cpu::StopReason::CpuFault) {
          output.reason = CompiledDispatchStopReason::CpuFault;
          return output;
        }
        if (interpreted.reason == cpu::StopReason::BarrierRejected) {
          output.reason =
              CompiledDispatchStopReason::SchedulerBarrierRejected;
          return output;
        }
        if (!single_main_topology(main, media_engine)) {
          output.reason = CompiledDispatchStopReason::InvalidTopology;
          return output;
        }
        if (interpreted.reason != cpu::StopReason::InstructionBudget ||
            interpreted.instructions != 1U) {
          output.reason = CompiledDispatchStopReason::SchedulerStop;
          return output;
        }
        continue;
      }

      const auto remaining = instruction_budget - output.instructions;
      const auto cycle_before = main.retired_cycles;
      const auto media_engine_before = media_engine;
      PspCompiledRuntime runtime(main, memory, timing, remaining);
      PspCompiledExitV1 compiled_exit{};
      const auto invoked = program_.invoke(selected.implementation_id,
                                           runtime, compiled_exit);
      output.compiled_exit = compiled_exit;
      output.cycle = main.retired_cycles;

      if (!cpu::same_cpu_state(media_engine, media_engine_before)) {
        output.reason =
            CompiledDispatchStopReason::CompiledProtocolViolation;
        return output;
      }
      if (invoked.status != PSPRECOMP_COMPILED_INVOKE_DISPATCHED ||
          (invoked.callable_result != 0 && invoked.callable_result != 1)) {
        output.reason =
            CompiledDispatchStopReason::CompiledProtocolViolation;
        return output;
      }
      if (compiled_exit.abi_version !=
              PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION ||
          compiled_exit.struct_size != sizeof(PspCompiledExitV1) ||
          compiled_exit.reserved != 0U ||
          !known_exit_reason(compiled_exit.reason) ||
          compiled_exit.pc != main.pc ||
          compiled_exit.next_pc != main.next_pc ||
          compiled_exit.retired_cycles != main.retired_cycles ||
          main.retired_cycles < cycle_before ||
          compiled_exit.retired_instructions > remaining ||
          compiled_exit.retired_instructions >
              std::numeric_limits<std::size_t>::max()) {
        output.reason =
            CompiledDispatchStopReason::CompiledProtocolViolation;
        return output;
      }
      const bool completed =
          compiled_exit.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE;
      if ((invoked.callable_result != 0) != completed ||
          (completed && compiled_exit.retired_instructions == 0U)) {
        output.reason =
            CompiledDispatchStopReason::CompiledProtocolViolation;
        return output;
      }
      const auto retired =
          static_cast<std::size_t>(compiled_exit.retired_instructions);
      const auto retired_cycles = main.retired_cycles - cycle_before;
      // InstructionTiming is currently pinned to one guest cycle per retired
      // instruction. Variable timing must replace this equality with an
      // invocation-local accumulated-cycle attestation.
      if (retired_cycles != compiled_exit.retired_instructions) {
        output.reason =
            CompiledDispatchStopReason::CompiledProtocolViolation;
        return output;
      }
      if (!add_count(output.instructions, retired) ||
          output.instructions > instruction_budget) {
        output.reason =
            CompiledDispatchStopReason::CompiledProtocolViolation;
        return output;
      }

      const bool captured_fetch_exit =
          compiled_exit.reason ==
              PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT ||
          compiled_exit.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH ||
          compiled_exit.reason ==
              PSPRECOMP_COMPILED_EXIT_UNSUPPORTED_INSTRUCTION ||
          compiled_exit.reason ==
              PSPRECOMP_COMPILED_EXIT_CONTROL_IN_DELAY_SLOT ||
          compiled_exit.reason == PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT ||
          compiled_exit.reason == PSPRECOMP_COMPILED_EXIT_DATA_LOAD_FAULT ||
          // A trapping ADD/SUB overflow declines rather than entering the guest
          // exception, so the interpreter replays it and performs the entry.
          compiled_exit.reason ==
              PSPRECOMP_COMPILED_EXIT_ARITHMETIC_OVERFLOW;
      if (captured_fetch_exit) {
        cpu::StepResult replay;
        const bool consumed = runtime.consume_captured_fetch_exit(
            compiled_exit, interpreter, replay);
        // Recorded regardless of `consumed`: PLAN.md D7 treats every decline
        // as a coverage lead, and a runtime lacking the optional capture
        // capability (consumed == false) still declined the live instruction
        // to the interpreter floor's terminal post-fetch contract just as
        // surely as a successful replay did.
        miss_ring_.record(DispatchMissKind::CompiledDecline, compiled_exit.pc,
                          compiled_exit.reason, compiled_exit.detail,
                          compiled_exit.address, compiled_exit.raw_word,
                          compiled_exit.expected_word, consumed,
                          main.provenance, scheduler.cycle());
        if (consumed) {
          if (!runtime.quiescent_for_handoff()) {
            output.reason =
                CompiledDispatchStopReason::CompiledProtocolViolation;
            return output;
          }
          if (replay.status == cpu::StepStatus::Faulted) {
            output.reason = CompiledDispatchStopReason::CpuFault;
            output.scheduler_reason = cpu::StopReason::CpuFault;
            output.cycle = main.retired_cycles;
            return output;
          }
          if (replay.status != cpu::StepStatus::Retired &&
              replay.status != cpu::StepStatus::ExceptionEntered) {
            output.reason =
                CompiledDispatchStopReason::CompiledProtocolViolation;
            return output;
          }
          const auto replay_cost = timing.cost(replay.instruction);
          if (replay_cost == 0U ||
              main.retired_cycles >
                  std::numeric_limits<std::uint64_t>::max() - replay_cost ||
              output.instructions >= instruction_budget) {
            output.reason =
                CompiledDispatchStopReason::CompiledProtocolViolation;
            return output;
          }
          main.retired_cycles += replay_cost;
          ++output.instructions;
          output.cycle = main.retired_cycles;
          continue;
        }
        // Memory implementations without the optional capture capability
        // retain the historical terminal post-fetch behavior. A failed accept
        // on a claimed ticket is never silently downgraded.
        if (!runtime.quiescent_for_handoff()) {
          output.reason =
              CompiledDispatchStopReason::CompiledProtocolViolation;
          return output;
        }
        output.reason = CompiledDispatchStopReason::CompiledExit;
        return output;
      }

      if (!runtime.quiescent_for_handoff()) {
        output.reason = CompiledDispatchStopReason::CompiledProtocolViolation;
        return output;
      }
      if (!single_main_topology(main, media_engine)) {
        output.reason = CompiledDispatchStopReason::InvalidTopology;
        return output;
      }

      if (completed) {
        if (successors_ != nullptr) {
          output.successor_status =
              successors_->bind(selected.implementation_id, main);
          if (output.successor_status !=
                  CompiledSuccessorStatus::Bound &&
              output.successor_status !=
                  CompiledSuccessorStatus::NoBinding) {
            output.reason =
                CompiledDispatchStopReason::CompiledProtocolViolation;
            return output;
          }
          if (output.successor_status ==
                  CompiledSuccessorStatus::Bound &&
              !add_count(output.successor_bindings, 1U)) {
            output.reason =
                CompiledDispatchStopReason::CompiledProtocolViolation;
            return output;
          }
        }
        continue;
      }
      if (compiled_exit.reason == PSPRECOMP_COMPILED_EXIT_EVENT_BOUNDARY) {
        if (retired == 0U ||
            main.next_event_deadline > main.retired_cycles) {
          output.reason =
              CompiledDispatchStopReason::CompiledProtocolViolation;
          return output;
        }
        continue;
      }
      if (compiled_exit.reason ==
          PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET) {
        if (retired != remaining) {
          output.reason =
              CompiledDispatchStopReason::CompiledProtocolViolation;
          return output;
        }
        // Loop once more so the scheduler services an event or interrupt due
        // exactly at the final compiled cycle before budget exhaustion is
        // reported.
        continue;
      }

      // Every other compiled exit is post-fetch or otherwise terminal. This
      // first dispatcher intentionally performs no interpreter replay.
      output.reason = CompiledDispatchStopReason::CompiledExit;
      return output;
    }
  } catch (...) {
    output.reason = CompiledDispatchStopReason::HostException;
    output.cycle = main.retired_cycles;
    return output;
  }
}

}  // namespace psprecomp::dispatch
