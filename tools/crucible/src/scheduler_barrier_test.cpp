#include "cpu_state.hpp"
#include "crucible/cache.hpp"
#include "interpreter.hpp"
#include "scheduler.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>

namespace {

namespace pc = psp::crucible;
namespace pcpu = psprecomp::cpu;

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
};

class LeaseRevokingHooks final : public pcpu::SchedulerHooks {
 public:
  explicit LeaseRevokingHooks(psp_emitted_context* context)
      : context_(context) {}

  void before_barrier(pcpu::BarrierReason reason, pcpu::CoreId,
                      pcpu::CoreId, std::uint64_t cycle) noexcept override {
    if (reason != pcpu::BarrierReason::ScheduledEvent || cycle != 0U) {
      valid_ = false;
    }
    psp_emitted_context_revoke_block(context_);
    ++barriers_;
  }

  void deliver_event(const pcpu::ScheduledEvent& event, pcpu::CpuState&,
                     pcpu::CpuState&) noexcept override {
    if (event.kind != 0x51U || barriers_ != 1U) valid_ = false;
    ++events_;
  }

  [[nodiscard]] bool valid() const noexcept {
    return valid_ && barriers_ == 1U && events_ == 1U;
  }

 private:
  psp_emitted_context* context_;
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
  if (psp_emitted_block_begin(emitted->emitted_context(), &block) !=
          PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100U, 4U, &lease) !=
          PSP_EMITTED_FAST) {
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
  LeaseRevokingHooks hooks(emitted->emitted_context());
  const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                    1U, timing, &hooks);
  const auto after = emitted->emitted_stats();
  if (result.reason != pcpu::StopReason::InstructionBudget ||
      result.events != 1U || !hooks.valid() ||
      *emitted->emitted_context()->active_block_token != 0U ||
      after.block_revocations != before.block_revocations + 1U ||
      psp_emitted_block_load_u32(&block, &lease, 0x100U, &value) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "scheduled event did not revoke the active lease before delivery\n";
    return EXIT_FAILURE;
  }
  std::cout << "PASS scheduler event revokes block lease before delivery\n";
  return EXIT_SUCCESS;
}
