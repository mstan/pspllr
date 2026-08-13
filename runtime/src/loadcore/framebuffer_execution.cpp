#include "framebuffer_execution.hpp"

#include "dynamic_prx_admission.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <sstream>
#include <utility>

namespace psprecomp::loadcore {
namespace {

constexpr std::uint32_t kReturnAddress = 0x0880407cU;
constexpr std::uint32_t kInitialStack = 0x09fff000U;
// This is a cached-VRAM CPU execution witness only.  It does not configure
// display MMIO, latch a scanout buffer, synchronize vblank, swap, encode a
// frame, or otherwise claim a render.
// `psp-objdump` of the SHA-pinned image establishes: 13 initial instructions,
// 272*480*11 inner instructions, 272*2 outer branch instructions, 271 taken
// likely delays, 271*4 target-side row setup instructions, and JAL+delay.
constexpr std::size_t kBoundaryRetirements = 1438074U;

#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
thread_local std::optional<FramebufferExecutionTestProbe> framebuffer_test_probe;
#endif

class FramebufferBoundary final : public cpu::InstructionBoundary {
 public:
  explicit FramebufferBoundary(const std::uint32_t boundary) noexcept
      : boundary_(boundary) {}

  [[nodiscard]] bool stop_before(const cpu::CoreId core,
                                 const cpu::CpuState& state) noexcept override {
    if (core == cpu::CoreId::Main && state.pc >= 0x08804000U &&
        state.pc < 0x08804090U && (state.pc & 3U) == 0U) {
      ++counts_[(state.pc - 0x08804000U) / 4U];
    }
    return core == cpu::CoreId::Main && state.pc == boundary_;
  }

  [[nodiscard]] std::string receipt() const {
    std::ostringstream output;
    for (std::size_t index = 0U; index < counts_.size(); ++index) {
      if (counts_[index] != 0U) {
        output << " pc+" << index * 4U << '=' << counts_[index];
      }
    }
    return output.str();
  }

 private:
  std::uint32_t boundary_{};
  std::array<std::uint64_t, 36U> counts_{};
};

}  // namespace

#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
void set_framebuffer_execution_test_probe(const FramebufferExecutionTestProbe probe) {
  framebuffer_test_probe = probe;
}
#endif

FramebufferExecutionSession::FramebufferExecutionSession(
    memory::MachineMemory& memory, cpu::CooperativeScheduler& scheduler,
    cpu::Interpreter& interpreter)
    : memory_(memory), scheduler_(scheduler), interpreter_(interpreter) {
  media_engine_.runnable = false;
}

FramebufferExecutionReport FramebufferExecutionSession::start(
    const std::uint64_t instance_id, const std::uint64_t memory_epoch) {
  FramebufferExecutionReport report;
  const auto manifest = registered_framebuffer_blit_prx_manifest();
  const auto modules = memory_.post_seal_modules();
  const auto found = std::find_if(
      modules.begin(), modules.end(), [=](const memory::PostSealModuleRecord& record) {
        return record.instance_id == instance_id && record.memory_epoch == memory_epoch;
      });
  const auto expected_entry = manifest.load_address + manifest.entry_offset;
  const auto boundary = manifest.load_address + manifest.boundary_offset;
  if (found == modules.end() || found->module_id != manifest.artifact_id ||
      found->raw_artifact_sha256 != manifest.artifact_sha256 ||
      found->relocated_image_digest != manifest.relocated_image_digest ||
      found->machine_profile_digest != manifest.machine_profile_digest ||
      found->entry != expected_entry || boundary != 0x08804000U) {
    report.status = FramebufferExecutionStatus::AuthorizationRejected;
    report.detail = "framebuffer execution requires the exact admitted writer identity";
    return report;
  }
  try {
    static_cast<void>(memory_.cosim_checkpoint());
  } catch (...) {
    report.status = FramebufferExecutionStatus::QuiescenceRejected;
    report.detail = "memory authority is not quiescent";
    return report;
  }
  cpu::CpuState candidate(cpu::CoreId::Main, expected_entry,
                          cpu::EntryContext::PspProcess);
  candidate.write_gpr(4U, 0U);
  candidate.write_gpr(5U, 0U);
  candidate.write_gpr(29U, kInitialStack);
  candidate.write_gpr(31U, kReturnAddress);
  candidate.provenance = {found->module_id, ".text", "admitted framebuffer writer",
                          found->relocated_image_digest, "MachineMemory", memory_epoch};
#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
  const auto test_probe = framebuffer_test_probe;
  framebuffer_test_probe.reset();
  if (test_probe == FramebufferExecutionTestProbe::EligibleInterrupt) {
    candidate.interrupt_control_valid = true;
    candidate.interrupt_control_enabled = true;
    candidate.cop0.status = 0x00000101U;
    candidate.cop0.cause = 0x00000100U;
  }
#endif
  if (!scheduler_.certify_quiescent(memory_, memory_.admission_epoch(), candidate,
                                    media_engine_, interpreter_).has_value()) {
    report.status = FramebufferExecutionStatus::SchedulerRejected;
    report.detail = "scheduler event or eligible interrupt precedes framebuffer entry";
    return report;
  }
  switch (memory_.authorize_post_seal_module_execution(instance_id, memory_epoch)) {
    case memory::PostSealModuleExecutionStatus::Authorized:
      break;
    case memory::PostSealModuleExecutionStatus::AlreadyStarted:
      report.status = FramebufferExecutionStatus::AlreadyStarted;
      report.detail = "framebuffer module instance is one-shot";
      return report;
    case memory::PostSealModuleExecutionStatus::AuthorityActive:
      report.status = FramebufferExecutionStatus::QuiescenceRejected;
      report.detail = "memory authority became active before framebuffer entry";
      return report;
    case memory::PostSealModuleExecutionStatus::FrontierRejected:
    case memory::PostSealModuleExecutionStatus::IdentityRejected:
      report.status = FramebufferExecutionStatus::AuthorizationRejected;
      report.detail = "framebuffer execution authority was invalidated";
      return report;
  }
  const auto finalize = [this, instance_id, memory_epoch](
                            const memory::PostSealModuleExecutionState state) noexcept {
    memory_.finalize_post_seal_module_execution(instance_id, memory_epoch, state);
  };
#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
  if (test_probe == FramebufferExecutionTestProbe::IllegalFetchedInstruction) {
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
      report.status = FramebufferExecutionStatus::SchedulerRejected;
      report.detail = "test fault probe could not install its illegal instruction";
      return report;
    }
  }
#endif
  main_ = std::move(candidate);
  FramebufferBoundary stop(boundary);
  try {
    std::size_t scheduler_budget = kBoundaryRetirements + 1U;
#if defined(PSPRECOMP_DYNAMIC_PRX_ADMISSION_TESTING)
    if (test_probe == FramebufferExecutionTestProbe::BudgetMinusOne) {
      scheduler_budget = kBoundaryRetirements - 1U;
    } else if (test_probe == FramebufferExecutionTestProbe::BudgetPlusOne) {
      scheduler_budget = kBoundaryRetirements + 2U;
    }
#endif
    const auto summary = scheduler_.run(main_, media_engine_, memory_, interpreter_,
                                        scheduler_budget,
                                        cpu::InstructionTiming{}, nullptr, &stop);
    report.retired_instructions = summary.instructions;
    report.main = main_;
    if (summary.reason == cpu::StopReason::InstructionBoundary &&
        main_.pc == boundary && summary.instructions == kBoundaryRetirements) {
      report.checkpoint_digest = memory_.cosim_checkpoint().aggregate_digest.lower_hex();
      finalize(memory::PostSealModuleExecutionState::BoundaryReached);
      report.status = FramebufferExecutionStatus::BoundaryReached;
      report.detail = stop.receipt();
      return report;
    }
    finalize(memory::PostSealModuleExecutionState::Faulted);
    report.status = summary.reason == cpu::StopReason::CpuFault
                        ? FramebufferExecutionStatus::CpuFault
                        : summary.reason == cpu::StopReason::BarrierRejected
                              ? FramebufferExecutionStatus::SchedulerRejected
                              : FramebufferExecutionStatus::BudgetRejected;
    report.detail = "framebuffer writer did not reach the exact post-store boundary;" +
                    stop.receipt();
    return report;
  } catch (...) {
    finalize(memory::PostSealModuleExecutionState::Faulted);
    report.status = FramebufferExecutionStatus::SchedulerRejected;
    report.detail = "scheduler rejected framebuffer execution before its boundary";
    return report;
  }
}

}  // namespace psprecomp::loadcore
