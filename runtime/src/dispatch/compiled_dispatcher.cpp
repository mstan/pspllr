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

bool same_diagnostic(const allegrex::Diagnostic& left,
                     const allegrex::Diagnostic& right) noexcept {
  return left.status == right.status && left.pc == right.pc &&
         left.raw_word == right.raw_word && left.profile == right.profile &&
         left.module == right.module && left.segment == right.segment &&
         left.edge_provenance == right.edge_provenance &&
         left.post_relocation_digest == right.post_relocation_digest &&
         left.last_executable_writer == right.last_executable_writer &&
         left.instruction_visibility_epoch ==
             right.instruction_visibility_epoch &&
         left.message == right.message;
}

bool same_fault(const cpu::CpuFault& left,
                const cpu::CpuFault& right) noexcept {
  return left.kind == right.kind && left.pc == right.pc &&
         left.address == right.address && left.raw_word == right.raw_word &&
         same_diagnostic(left.decode, right.decode) &&
         left.message == right.message;
}

bool same_prefix(const cpu::VfpuState::Prefix& left,
                 const cpu::VfpuState::Prefix& right) noexcept {
  return left.raw == right.raw && left.valid == right.valid &&
         left.pending == right.pending;
}

bool same_cpu_state(const cpu::CpuState& left,
                    const cpu::CpuState& right) noexcept {
  return left.core == right.core && left.gpr == right.gpr &&
         left.hi == right.hi && left.lo == right.lo &&
         left.pc == right.pc && left.next_pc == right.next_pc &&
         left.in_delay_slot == right.in_delay_slot &&
         left.delay_slot_owner_pc == right.delay_slot_owner_pc &&
         left.ll_valid == right.ll_valid &&
         left.ll_address == right.ll_address &&
         left.cop0.status == right.cop0.status &&
         left.cop0.cause == right.cop0.cause &&
         left.cop0.epc == right.cop0.epc &&
         left.cop0.error_epc == right.cop0.error_epc &&
         left.cop0.bad_virtual_address == right.cop0.bad_virtual_address &&
         left.cop0.exception_base == right.cop0.exception_base &&
         left.cop0.sccode == right.cop0.sccode &&
         left.cop1.fpr == right.cop1.fpr &&
         left.cop1.fcr31 == right.cop1.fcr31 &&
         left.vfpu.vpr == right.vfpu.vpr &&
         left.vfpu.valid == right.vfpu.valid &&
         same_prefix(left.vfpu.source_prefix, right.vfpu.source_prefix) &&
         same_prefix(left.vfpu.target_prefix, right.vfpu.target_prefix) &&
         same_prefix(left.vfpu.destination_prefix,
                     right.vfpu.destination_prefix) &&
         left.pending_exception == right.pending_exception &&
         left.retired_cycles == right.retired_cycles &&
         left.next_event_deadline == right.next_event_deadline &&
         left.runnable == right.runnable &&
         same_fault(left.fault, right.fault) &&
         same_provenance(left.provenance, right.provenance);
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
         reason <= PSPRECOMP_COMPILED_EXIT_RUNTIME_BARRIER;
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
    CompiledProgramAdapter& program) noexcept
    : registry_(registry), program_(program) {}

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
    cpu::SchedulerHooks* hooks) const noexcept {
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

      const auto selected = registry_.select(main);
      output.selection_status = selected.status;
      output.implementation_id = selected.implementation_id;
      if (!selected.found()) {
        if (!safe_registry_miss(selected.status)) {
          output.reason = CompiledDispatchStopReason::RegistryRejected;
          return output;
        }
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

      if (!runtime.quiescent_for_handoff() ||
          !same_cpu_state(media_engine, media_engine_before)) {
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
      if (!single_main_topology(main, media_engine)) {
        output.reason = CompiledDispatchStopReason::InvalidTopology;
        return output;
      }

      if (completed) continue;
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
    output.cycle = scheduler.cycle();
    return output;
  }
}

}  // namespace psprecomp::dispatch
