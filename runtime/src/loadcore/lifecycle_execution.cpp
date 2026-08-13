#include "lifecycle_execution.hpp"

#include "dynamic_prx_admission.hpp"

#include <algorithm>
#include <utility>

namespace psprecomp::loadcore {
namespace {

constexpr std::uint32_t kReturnSentinel = 0x0badf00dU;
constexpr std::uint32_t kInitialStack = 0x09fff000U;
constexpr std::uint32_t kLifecycleBssSentinel = 0x088041a8U;
constexpr std::uint32_t kLife = 0x4c494645U;
constexpr std::size_t kLifecycleStartInstructions = 6U;

#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
thread_local std::optional<LifecycleExecutionTestProbe> lifecycle_test_probe;
#endif

class ReturnBoundary final : public cpu::InstructionBoundary {
 public:
  [[nodiscard]] bool stop_before(const cpu::CoreId core,
                                 const cpu::CpuState& state) noexcept override {
    return core == cpu::CoreId::Main && state.pc == kReturnSentinel;
  }
};

}  // namespace

#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
void set_lifecycle_execution_test_probe(const LifecycleExecutionTestProbe probe) {
  lifecycle_test_probe = probe;
}
#endif

LifecycleExecutionSession::LifecycleExecutionSession(
    memory::MachineMemory& memory, cpu::CooperativeScheduler& scheduler,
    cpu::Interpreter& interpreter)
    : memory_(memory), scheduler_(scheduler), interpreter_(interpreter) {
  media_engine_.runnable = false;
}

LifecycleExecutionReport LifecycleExecutionSession::start(
  const std::uint64_t instance_id, const std::uint64_t memory_epoch,
  const std::size_t exact_instruction_budget) {
  LifecycleExecutionReport report;
  if (exact_instruction_budget != kLifecycleStartInstructions) {
    report.status = LifecycleExecutionStatus::BudgetRejected;
    report.detail = "lifecycle module_start accepts only its pinned six-instruction budget";
    return report;
  }
  const auto modules = memory_.post_seal_modules();
  const auto found = std::find_if(
      modules.begin(), modules.end(), [=](const memory::PostSealModuleRecord& record) {
        return record.instance_id == instance_id && record.memory_epoch == memory_epoch;
      });
  const auto manifest = registered_lifecycle_prx_manifest();
  if (found == modules.end() || found->module_id != manifest.artifact_id ||
      found->raw_artifact_sha256 != manifest.artifact_sha256 ||
      found->relocated_image_digest != manifest.relocated_image_digest ||
      found->machine_profile_digest != manifest.machine_profile_digest ||
      found->entry != manifest.load_address + manifest.entry_offset) {
    report.status = LifecycleExecutionStatus::AuthorizationRejected;
    report.detail = "lifecycle execution requires the exact admitted instance and epoch";
    return report;
  }
  try {
    static_cast<void>(memory_.cosim_checkpoint());
  } catch (...) {
    report.status = LifecycleExecutionStatus::QuiescenceRejected;
    report.detail = "memory authority is not quiescent";
    return report;
  }
  cpu::CpuState candidate(cpu::CoreId::Main, found->entry,
                          cpu::EntryContext::PspProcess);
  candidate.write_gpr(4U, 0U);
  candidate.write_gpr(5U, 0U);
  candidate.write_gpr(29U, kInitialStack);
  candidate.write_gpr(31U, kReturnSentinel);
  candidate.provenance = {found->module_id, ".text", "admitted lifecycle module_start",
                          found->relocated_image_digest, "MachineMemory", memory_epoch};
#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
  const auto test_probe = lifecycle_test_probe;
  lifecycle_test_probe.reset();
  if (test_probe == LifecycleExecutionTestProbe::EligibleInterrupt) {
    candidate.interrupt_control_valid = true;
    candidate.interrupt_control_enabled = true;
    candidate.cop0.status = 0x00000101U;
    candidate.cop0.cause = 0x00000100U;
  }
#endif
  if (!scheduler_.certify_quiescent(memory_, memory_.admission_epoch(), candidate,
                                    media_engine_, interpreter_).has_value()) {
    report.status = LifecycleExecutionStatus::SchedulerRejected;
    report.detail = "scheduler event or eligible interrupt precedes lifecycle entry";
    return report;
  }
  switch (memory_.authorize_post_seal_module_execution(instance_id, memory_epoch)) {
    case memory::PostSealModuleExecutionStatus::Authorized:
      break;
    case memory::PostSealModuleExecutionStatus::AlreadyStarted:
      report.status = LifecycleExecutionStatus::AlreadyStarted;
      report.detail = "lifecycle module instance is one-shot";
      return report;
    case memory::PostSealModuleExecutionStatus::AuthorityActive:
      report.status = LifecycleExecutionStatus::QuiescenceRejected;
      report.detail = "memory authority became active before lifecycle entry";
      return report;
    case memory::PostSealModuleExecutionStatus::FrontierRejected:
      report.status = LifecycleExecutionStatus::AuthorizationRejected;
      report.detail = "runtime memory frontier invalidated lifecycle entry authority";
      return report;
    case memory::PostSealModuleExecutionStatus::IdentityRejected:
      report.status = LifecycleExecutionStatus::AuthorizationRejected;
      report.detail = "lifecycle module instance identity was not authoritative";
      return report;
  }
  const auto finalize = [this, instance_id, memory_epoch](
                            const memory::PostSealModuleExecutionState state) noexcept {
    memory_.finalize_post_seal_module_execution(instance_id, memory_epoch, state);
  };
#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
  if (test_probe == LifecycleExecutionTestProbe::IllegalFetchedInstruction) {
    const auto segment = std::find_if(
        found->segments.begin(), found->segments.end(), [=](const auto& value) {
          return found->entry >= value.virtual_address &&
                 static_cast<std::uint64_t>(found->entry) + 4U <=
                     static_cast<std::uint64_t>(value.virtual_address) + value.size;
        });
    cpu::MemoryFault fault;
    if (segment == found->segments.end() ||
        !memory_.device_write(segment->physical_address +
                                  (found->entry - segment->virtual_address),
                              0xffffffffU, 4U, fault)) {
      finalize(memory::PostSealModuleExecutionState::Faulted);
      report.status = LifecycleExecutionStatus::SchedulerRejected;
      report.detail = "test fault probe could not install its illegal instruction";
      return report;
    }
  }
#endif
  main_ = std::move(candidate);
  ReturnBoundary boundary;
  try {
    // The scheduler observes an InstructionBoundary before dispatch. Give it
    // one observation slot beyond the six instructions that comprise
    // module_start; the boundary prevents a seventh guest instruction.
    const auto summary = scheduler_.run(main_, media_engine_, memory_, interpreter_,
                                        exact_instruction_budget + 1U,
                                        cpu::InstructionTiming{}, nullptr, &boundary);
    report.retired_instructions = summary.instructions;
    report.main = main_;
    if (summary.reason == cpu::StopReason::InstructionBoundary &&
        main_.pc == kReturnSentinel && summary.instructions == exact_instruction_budget) {
      cpu::MemoryFault fault;
      std::uint32_t life{};
      if (memory_.cpu_read(main_, memory::CpuReadKind::Data, kLifecycleBssSentinel,
                           4U, life, fault) && life == kLife) {
        report.memory_digest =
            memory_.cosim_checkpoint().aggregate_digest.lower_hex();
        finalize(memory::PostSealModuleExecutionState::Returned);
        report.status = LifecycleExecutionStatus::Returned;
        return report;
      }
      finalize(memory::PostSealModuleExecutionState::Faulted);
      report.status = LifecycleExecutionStatus::SentinelRejected;
      report.detail = "lifecycle BSS sentinel was not authoritative LIFE";
      return report;
    }
    report.status = summary.reason == cpu::StopReason::CpuFault
                        ? LifecycleExecutionStatus::CpuFault
                        : summary.reason == cpu::StopReason::BarrierRejected
                              ? LifecycleExecutionStatus::SchedulerRejected
                              : LifecycleExecutionStatus::BudgetRejected;
    finalize(memory::PostSealModuleExecutionState::Faulted);
    report.detail = "lifecycle execution did not reach the exact return frontier";
    return report;
  } catch (...) {
    finalize(memory::PostSealModuleExecutionState::Faulted);
    report.status = LifecycleExecutionStatus::SchedulerRejected;
    report.detail = "scheduler rejected lifecycle execution before a coherent return";
    return report;
  }
}

}  // namespace psprecomp::loadcore
