#define PSP_EMITTED_CANONICAL_BACKEND_API 1
#include "cpu_state.hpp"
#include "crucible/cache.hpp"
#include "interpreter.hpp"
#include "scheduler.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>

#define psp_emitted_load_u32 psp_emitted_canonical_load_u32

namespace {

namespace pc = psp::crucible;
namespace pcpu = psprecomp::cpu;

bool authorize_main(psp_emitted_context* context,
                    const psp_emitted_site* site,
                    psp_emitted_block* block,
                    psp_emitted_lease* lease) {
  psp_emitted_span span{};
  return psp_emitted_classify_span(context, 0x100U, 4U, site->line_size,
                                   PSP_EMITTED_PRIVILEGE_USER, &span) ==
             PSP_EMITTED_FAST &&
         psp_emitted_block_begin(context, 0U, &span, block) ==
             PSP_EMITTED_FAST &&
         psp_emitted_block_authorize(block, site, &span,
                                     PSP_EMITTED_ACCESS_DATA, lease) ==
             PSP_EMITTED_FAST;
}

class NopMemory final : public pcpu::Memory {
 public:
  bool fetch_u32(const pcpu::CpuState&, std::uint32_t address,
                 std::uint32_t& value,
                 pcpu::MemoryFault& fault) override {
    if (address != 0x1000U) {
      fault = {pcpu::MemoryFaultKind::AddressError, address,
               "scheduler barrier test fetch escaped"};
      return false;
    }
    value = 0U;
    return true;
  }

  bool load(const pcpu::CpuState&, std::uint32_t address, std::uint32_t,
            std::uint32_t&, pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::AddressError, address,
             "unexpected scheduler barrier load"};
    return false;
  }

  bool store(const pcpu::CpuState&, std::uint32_t address, std::uint32_t,
             std::uint32_t, pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::AddressError, address,
             "unexpected scheduler barrier store"};
    return false;
  }

  bool load_u32x4(const pcpu::CpuState&, std::uint32_t address,
                  std::array<std::uint32_t, 4>&,
                  pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::AddressError, address,
             "unexpected scheduler barrier quad load"};
    return false;
  }

  bool store_u32x4(const pcpu::CpuState&, std::uint32_t address,
                   const std::array<std::uint32_t, 4>&,
                   pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::AddressError, address,
             "unexpected scheduler barrier quad store"};
    return false;
  }

  pcpu::MemoryCapabilityStatus dispatch_barrier(
      pcpu::MemoryBarrierReason) noexcept override {
    return pcpu::MemoryCapabilityStatus::Success;
  }
};

class LeaseRevokingHooks final : public pcpu::SchedulerHooks {
 public:
  LeaseRevokingHooks(psp_emitted_context* context,
                     pcpu::BarrierReason expected_reason,
                     std::uint64_t expected_cycle)
      : context_(context), expected_reason_(expected_reason),
        expected_cycle_(expected_cycle) {}

  bool before_barrier(pcpu::BarrierReason reason, pcpu::CoreId,
                      pcpu::CoreId, std::uint64_t cycle) noexcept override {
    if (reason != expected_reason_ || cycle != expected_cycle_) {
      valid_ = false;
    }
    const auto emitted_reason =
        reason == pcpu::BarrierReason::ScheduledEvent
            ? PSP_EMITTED_BARRIER_SCHEDULED_EVENT
            : PSP_EMITTED_BARRIER_INTERRUPT_ADMISSION;
    if (psp_emitted_context_barrier(context_, emitted_reason) !=
            PSP_EMITTED_FAST ||
        *context_->active_block_token != 0U) {
      valid_ = false;
    }
    ++barriers_;
    return valid_;
  }

  void deliver_event(const pcpu::ScheduledEvent& event, pcpu::CpuState&,
                     pcpu::CpuState&) noexcept override {
    if (expected_reason_ != pcpu::BarrierReason::ScheduledEvent ||
        event.kind != 0x51U || barriers_ != 1U) {
      valid_ = false;
    }
    ++events_;
  }

  [[nodiscard]] bool valid(std::size_t expected_events) const noexcept {
    return valid_ && barriers_ == 1U && events_ == expected_events;
  }
  [[nodiscard]] std::size_t barriers() const noexcept { return barriers_; }
  [[nodiscard]] std::size_t events() const noexcept { return events_; }

 private:
  psp_emitted_context* context_;
  pcpu::BarrierReason expected_reason_;
  std::uint64_t expected_cycle_{};
  std::size_t barriers_{};
  std::size_t events_{};
  bool valid_{true};
};

}  // namespace

int main() {
  auto emitted = pc::make_emitted_model();
  auto site = emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  std::uint32_t value = 0U;
  if (psp_emitted_load_u32(emitted->emitted_context(), &site, 0x100U,
                           &value) != PSP_EMITTED_REPLAYED) {
    std::cerr << "failed to prime scheduler barrier lease site\n";
    return EXIT_FAILURE;
  }
  psp_emitted_block block{};
  psp_emitted_lease lease{};
  if (!authorize_main(emitted->emitted_context(), &site, &block, &lease)) {
    std::cerr << "failed to authorize scheduler barrier lease\n";
    return EXIT_FAILURE;
  }
  const auto before = emitted->emitted_stats();

  pcpu::CpuState main(pcpu::CoreId::Main, 0x1000U);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  pcpu::CooperativeScheduler scheduler;
  scheduler.schedule(0U, pcpu::CoreId::Main, 0x51U);
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  NopMemory memory;
  const auto scheduled_before = emitted->emitted_context()
                                    ->barrier_reason_counts
                                        [PSP_EMITTED_BARRIER_SCHEDULED_EVENT];
  LeaseRevokingHooks hooks(emitted->emitted_context(),
                           pcpu::BarrierReason::ScheduledEvent, 0U);
  const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                    1U, timing, &hooks);
  const auto after = emitted->emitted_stats();
  if (result.reason != pcpu::StopReason::InstructionBudget ||
      result.events != 1U || !hooks.valid(1U) ||
      *emitted->emitted_context()->active_block_token != 0U ||
      after.block_revocations != before.block_revocations + 1U ||
      emitted->emitted_context()
              ->barrier_reason_counts[PSP_EMITTED_BARRIER_SCHEDULED_EVENT] !=
          scheduled_before + 1U ||
      psp_emitted_block_load_u32(&block, &lease, 0x100U, &value) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "scheduled event did not revoke the active lease before delivery\n";
    return EXIT_FAILURE;
  }
  if (!authorize_main(emitted->emitted_context(), &site, &block, &lease)) {
    std::cerr << "failed to authorize interrupt barrier lease\n";
    return EXIT_FAILURE;
  }
  constexpr std::uint32_t kInterruptEnable = 1U << 0U;
  constexpr std::uint32_t kInterruptPending2 = 1U << 10U;
  pcpu::CpuState interrupt_main(pcpu::CoreId::Main, 0x2000U);
  interrupt_main.interrupt_control_valid = true;
  interrupt_main.interrupt_control_enabled = true;
  pcpu::CpuState interrupt_me(pcpu::CoreId::MediaEngine);
  interrupt_me.runnable = false;
  interrupt_main.cop0.status = kInterruptEnable | kInterruptPending2;
  interrupt_main.cop0.cause = kInterruptPending2;
  interrupt_main.cop0.exception_base = 0x1000U;
  pcpu::CooperativeScheduler interrupt_scheduler;
  LeaseRevokingHooks interrupt_hooks(
      emitted->emitted_context(), pcpu::BarrierReason::InterruptAdmission,
      0U);
  const auto interrupt_before =
      emitted->emitted_context()
          ->barrier_reason_counts[PSP_EMITTED_BARRIER_INTERRUPT_ADMISSION];
  const auto interrupt_result = interrupt_scheduler.run(
      interrupt_main, interrupt_me, memory, interpreter, 0U, timing,
      &interrupt_hooks);
  if (interrupt_result.reason != pcpu::StopReason::InstructionBudget ||
      interrupt_result.interrupts != 1U || interrupt_result.instructions != 0U ||
      !interrupt_hooks.valid(0U) || interrupt_main.pc != 0x1000U ||
      *emitted->emitted_context()->active_block_token != 0U ||
      emitted->emitted_context()
              ->barrier_reason_counts
                  [PSP_EMITTED_BARRIER_INTERRUPT_ADMISSION] !=
          interrupt_before + 1U ||
      psp_emitted_block_load_u32(&block, &lease, 0x100U, &value) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "interrupt admission did not revoke lease before entry\n";
    return EXIT_FAILURE;
  }

  auto rejected = pc::make_emitted_model();
  auto rejected_site =
      rejected->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  if (psp_emitted_load_u32(rejected->emitted_context(), &rejected_site,
                           0x100U, &value) != PSP_EMITTED_REPLAYED ||
      !authorize_main(rejected->emitted_context(), &rejected_site, &block,
                      &lease)) {
    std::cerr << "failed to prepare rejected event barrier\n";
    return EXIT_FAILURE;
  }
  auto* rejected_counts = rejected->emitted_context()->barrier_reason_counts;
  rejected_counts[PSP_EMITTED_BARRIER_SCHEDULED_EVENT] = UINT64_MAX;
  pcpu::CpuState rejected_main(pcpu::CoreId::Main, 0x1000U);
  pcpu::CpuState rejected_me(pcpu::CoreId::MediaEngine);
  rejected_me.runnable = false;
  pcpu::CooperativeScheduler rejected_scheduler;
  rejected_scheduler.schedule(0U, pcpu::CoreId::Main, 0x51U);
  LeaseRevokingHooks rejected_hooks(
      rejected->emitted_context(), pcpu::BarrierReason::ScheduledEvent, 0U);
  const auto rejected_event = rejected_scheduler.run(
      rejected_main, rejected_me, memory, interpreter, 0U, timing,
      &rejected_hooks);
  if (rejected_event.reason != pcpu::StopReason::BarrierRejected ||
      rejected_event.events != 0U || rejected_hooks.barriers() != 1U ||
      rejected_hooks.events() != 0U || rejected_main.pc != 0x1000U ||
      rejected_main.retired_cycles != 0U ||
      rejected_main.gpr != pcpu::CpuState(pcpu::CoreId::Main).gpr ||
      *rejected->emitted_context()->active_block_token != 0U ||
      rejected_counts[PSP_EMITTED_BARRIER_SCHEDULED_EVENT] != UINT64_MAX) {
    std::cerr << "rejected event crossed its pre-delivery frontier\n";
    return EXIT_FAILURE;
  }
  rejected_counts[PSP_EMITTED_BARRIER_SCHEDULED_EVENT] = 0U;
  LeaseRevokingHooks retry_event_hooks(
      rejected->emitted_context(), pcpu::BarrierReason::ScheduledEvent, 0U);
  const auto retried_event = rejected_scheduler.run(
      rejected_main, rejected_me, memory, interpreter, 0U, timing,
      &retry_event_hooks);
  if (retried_event.reason != pcpu::StopReason::InstructionBudget ||
      retried_event.events != 1U || !retry_event_hooks.valid(1U)) {
    std::cerr << "rejected event did not remain pending for exact retry\n";
    return EXIT_FAILURE;
  }

  if (!authorize_main(rejected->emitted_context(), &rejected_site, &block,
                      &lease)) {
    std::cerr << "failed to prepare rejected interrupt barrier\n";
    return EXIT_FAILURE;
  }
  rejected_counts[PSP_EMITTED_BARRIER_INTERRUPT_ADMISSION] = UINT64_MAX;
  pcpu::CpuState rejected_interrupt(pcpu::CoreId::Main, 0x2000U);
  pcpu::CpuState rejected_interrupt_me(pcpu::CoreId::MediaEngine);
  rejected_interrupt_me.runnable = false;
  rejected_interrupt.interrupt_control_valid = true;
  rejected_interrupt.interrupt_control_enabled = true;
  rejected_interrupt.cop0.status = kInterruptEnable | kInterruptPending2;
  rejected_interrupt.cop0.cause = kInterruptPending2;
  rejected_interrupt.cop0.exception_base = 0x1000U;
  const auto original_status = rejected_interrupt.cop0.status;
  const auto original_cause = rejected_interrupt.cop0.cause;
  pcpu::CooperativeScheduler rejected_interrupt_scheduler;
  LeaseRevokingHooks rejected_interrupt_hooks(
      rejected->emitted_context(), pcpu::BarrierReason::InterruptAdmission,
      0U);
  const auto rejected_interrupt_result = rejected_interrupt_scheduler.run(
      rejected_interrupt, rejected_interrupt_me, memory, interpreter, 0U,
      timing, &rejected_interrupt_hooks);
  if (rejected_interrupt_result.reason !=
          pcpu::StopReason::BarrierRejected ||
      rejected_interrupt_result.interrupts != 0U ||
      rejected_interrupt_hooks.barriers() != 1U ||
      rejected_interrupt.pc != 0x2000U ||
      rejected_interrupt.cop0.status != original_status ||
      rejected_interrupt.cop0.cause != original_cause ||
      rejected_interrupt.pending_exception ||
      *rejected->emitted_context()->active_block_token != 0U) {
    std::cerr << "rejected interrupt crossed its pre-admission frontier\n";
    return EXIT_FAILURE;
  }
  rejected_counts[PSP_EMITTED_BARRIER_INTERRUPT_ADMISSION] = 0U;
  LeaseRevokingHooks retry_interrupt_hooks(
      rejected->emitted_context(), pcpu::BarrierReason::InterruptAdmission,
      0U);
  const auto retried_interrupt = rejected_interrupt_scheduler.run(
      rejected_interrupt, rejected_interrupt_me, memory, interpreter, 0U,
      timing, &retry_interrupt_hooks);
  if (retried_interrupt.reason != pcpu::StopReason::InstructionBudget ||
      retried_interrupt.interrupts != 1U ||
      !retry_interrupt_hooks.valid(0U) || rejected_interrupt.pc != 0x1000U) {
    std::cerr << "rejected interrupt did not remain pending for exact retry\n";
    return EXIT_FAILURE;
  }
  std::cout << "PASS scheduler event and interrupt barriers revoke leases "
               "before effects and reject atomically\n";
  return EXIT_SUCCESS;
}
