#pragma once

#include "compiled_program.h"
#include "compiled_registry.hpp"
#include "compiled_runtime.hpp"
#include "compiled_successors.hpp"
#include "dispatch_miss_ring.hpp"

#include <cstddef>
#include <cstdint>

namespace psprecomp::dispatch {

struct CompiledInvocationResult final {
  PspCompiledInvokeStatus status{PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID};
  int callable_result{};
};

// Game-owned generated code implements this integer-only boundary. The
// registry remains data-only and never receives callable host authority.
class CompiledProgramAdapter {
 public:
  virtual ~CompiledProgramAdapter() = default;
  // The immutable manifest is the proof that this adapter's integer switch
  // is bound to the exact descriptors used to construct the registry.
  [[nodiscard]] virtual const PspCompiledProgramManifestV1* manifest()
      const noexcept = 0;
  [[nodiscard]] virtual CompiledInvocationResult invoke(
      CompiledImplementationId implementation_id,
      PspCompiledRuntime& runtime, PspCompiledExitV1& exit) noexcept = 0;
};

enum class CompiledDispatchStopReason : std::uint8_t {
  InstructionBudget,
  NoRunnableCpu,
  CpuFault,
  SchedulerBarrierRejected,
  SchedulerStop,
  InvalidTopology,
  RegistryRejected,
  ProgramBindingMismatch,
  CompiledExit,
  CompiledProtocolViolation,
  HostException,
  InstructionBoundary,
};

struct CompiledDispatchSummary final {
  CompiledDispatchStopReason reason{
      CompiledDispatchStopReason::InstructionBudget};
  std::size_t instructions{};
  std::size_t events{};
  std::size_t interrupts{};
  std::size_t successor_bindings{};
  std::uint64_t cycle{};
  cpu::StopReason scheduler_reason{cpu::StopReason::InstructionBudget};
  CompiledSelectionStatus selection_status{CompiledSelectionStatus::NoEntry};
  CompiledSuccessorStatus successor_status{
      CompiledSuccessorStatus::NoBinding};
  CompiledImplementationId implementation_id{};
  PspCompiledExitV1 compiled_exit{};
};

// This first outer dispatcher deliberately supports one runnable Main CPU
// only. Its precise fetch completion is limited to eligible captured outcomes;
// ME scheduling/core handoff and the remaining exits remain outside this
// contract.
class SingleMainCompiledDispatcher final {
 public:
  SingleMainCompiledDispatcher(const CompiledBlockRegistry& registry,
                               CompiledProgramAdapter& program,
                               const CompiledSuccessorBindings* successors =
                                   nullptr) noexcept;

  [[nodiscard]] CompiledDispatchSummary run(
      cpu::CpuState& main, cpu::CpuState& media_engine, cpu::Memory& memory,
      const cpu::Interpreter& interpreter, cpu::CooperativeScheduler& scheduler,
      std::size_t instruction_budget, const cpu::InstructionTiming& timing,
      cpu::SchedulerHooks* hooks = nullptr,
      cpu::InstructionBoundary* boundary = nullptr) const noexcept;

  // The always-on D7/D12 dispatch-miss ring. Constructed with the dispatcher
  // (never re-armed) and written at every miss site inside run(); see
  // dispatch_miss_ring.hpp. Mutable because run() is const -- recording a
  // miss is observability, not dispatch-affecting state.
  [[nodiscard]] const DispatchMissRing& miss_ring() const noexcept {
    return miss_ring_;
  }

 private:
  [[nodiscard]] bool exact_bindings() const noexcept;

  const CompiledBlockRegistry& registry_;
  CompiledProgramAdapter& program_;
  const CompiledSuccessorBindings* successors_{};
  mutable DispatchMissRing miss_ring_;
};

}  // namespace psprecomp::dispatch
