#include "boot_memory_controller.hpp"
#include "boot_interrupt_controller.hpp"
#include "boot_peripherals.hpp"
#include "boot_system_control.hpp"
#include "boot_systimer0.hpp"
#include "boot_system_time.hpp"
#include "kirk_device.hpp"
#include "machine_memory.hpp"
#include "scheduler.hpp"
#include "guest_clock.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
namespace pcpu = psprecomp::cpu;
namespace pdev = psprecomp::devices;
namespace pmem = psprecomp::memory;
using psprecomp::crypto::AesBlock;

static_assert(std::is_invocable_r_v<
                  bool,
                  decltype(&pmem::BootInterruptController::
                               assert_systimer0_pending_source),
                  pmem::BootInterruptController*, pcpu::MemoryFault&> &&
                  !std::is_invocable_v<
                      decltype(&pmem::BootInterruptController::
                                   assert_systimer0_pending_source),
                      pmem::BootInterruptController*,
                      const pcpu::CpuState&, pcpu::MemoryFault&>,
              "SYSTIMER0 source assertion is an internal device-state operation");
static_assert(std::is_invocable_r_v<
                  bool,
                  decltype(&pmem::BootInterruptController::
                               acknowledge_systimer0_pending_source),
                  pmem::BootInterruptController*, pcpu::MemoryFault&> &&
                  !std::is_invocable_v<
                      decltype(&pmem::BootInterruptController::
                                   acknowledge_systimer0_pending_source),
                      pmem::BootInterruptController*,
                      const pcpu::CpuState&, pcpu::MemoryFault&>,
              "SYSTIMER0 acknowledgement is an internal device-state operation");

constexpr std::uint32_t kKirk = 0xbde00000U;
constexpr std::uint32_t kRamConfiguration = 0xbc100040U;
constexpr std::uint32_t kUnknownBootPeripheral = 0xbc000000U;
constexpr std::uint32_t kNmiAck = 0xbc100004U;
constexpr std::uint32_t kNmiAckPhysical = 0x1c100004U;
constexpr std::uint32_t kBusClock = 0xbc100050U;
constexpr std::uint32_t kBusClockPhysical = 0x1c100050U;
constexpr std::uint32_t kInterruptControllerPhysical = 0x1c300000U;
constexpr std::uint32_t kSystemTimePhysical = 0x1c600000U;
constexpr std::uint32_t kSystimer0Physical = 0x1c500000U;
constexpr std::uint32_t kSystimer1Physical = 0x1c500010U;
constexpr std::uint32_t kSystimer2Physical = 0x1c500020U;
constexpr std::uint32_t kSystimer3Physical = 0x1c500030U;

void require(const bool condition, const char* const message) {
  if (!condition) throw std::runtime_error(message);
}

std::vector<std::uint8_t> bytes(const std::string& hex) {
  std::vector<std::uint8_t> result;
  result.reserve(hex.size() / 2U);
  for (std::size_t i = 0U; i < hex.size(); i += 2U) {
    result.push_back(static_cast<std::uint8_t>(
        std::stoul(hex.substr(i, 2U), nullptr, 16)));
  }
  return result;
}

AesBlock block(const std::string& hex) {
  const auto data = bytes(hex);
  require(data.size() == 16U, "AES block fixture size");
  AesBlock value{};
  std::copy(data.begin(), data.end(), value.begin());
  return value;
}

pdev::KirkDeviceConfig kirk_config() {
  return {block("00112233445566778899aabbccddeeff"),
          block("0f0e0d0c0b0a09080706050403020100"),
          "boot-peripherals-test-mesh-v1",
          4U,
          "test KIRK command 8 latency; hardware timing unqualified",
          true,
          "test profile starts with initialized KIRK CPU interface",
          std::nullopt,
          std::string{},
          std::nullopt,
          std::string{},
          std::nullopt,
          std::nullopt,
          std::string{},
          std::nullopt,
          std::string{}};
}

struct Fixture final {
  pcpu::CooperativeScheduler scheduler;
  pdev::KirkDevice* kirk{};
  pmem::BootSystemControl* system_control{};
  std::unique_ptr<pmem::MachineMemory> memory;
  pcpu::CpuState main{pcpu::CoreId::Main, 0x88000000U};
  pcpu::CpuState media{pcpu::CoreId::MediaEngine, 0x88000000U};

  explicit Fixture(const bool route_nmi_ack = false,
                   const bool route_bus_clock = false) {
    auto kirk_device = std::make_unique<pdev::KirkDevice>(kirk_config(), scheduler);
    kirk = kirk_device.get();
    auto ram_controller = std::make_unique<pmem::BootMemoryController>(0x101U);
    std::unique_ptr<pmem::BootPeripherals> boot_peripherals;
    if (route_nmi_ack || route_bus_clock) {
      auto system = std::make_unique<pmem::BootSystemControl>(
          route_bus_clock
              ? pmem::BootSystemControlProfile::ExceptionManNmiInitAckAndMemlmdBusClock01g
              : pmem::BootSystemControlProfile::ExceptionManNmiInitAck01g);
      system_control = system.get();
      boot_peripherals = std::make_unique<pmem::BootPeripherals>(
          std::move(kirk_device), std::move(ram_controller), false, false,
          std::move(system));
    } else {
      boot_peripherals = std::make_unique<pmem::BootPeripherals>(
          std::move(kirk_device), std::move(ram_controller));
    }
    memory = std::make_unique<pmem::MachineMemory>(
        psprecomp::machine::MachineProfile::locked_01g_661(0U),
        pmem::CacheProfile{}, std::move(boot_peripherals));
  }
};

std::uint32_t load_word(pmem::MachineMemory& memory, const pcpu::CpuState& state,
                        const std::uint32_t address) {
  std::uint32_t value = 0U;
  pcpu::MemoryFault fault;
  require(memory.load(state, address, 4U, value, fault), fault.message.c_str());
  return value;
}

void store_word(pmem::MachineMemory& memory, const pcpu::CpuState& state,
                const std::uint32_t address, const std::uint32_t value) {
  pcpu::MemoryFault fault;
  require(memory.store(state, address, value, 4U, fault), fault.message.c_str());
}

bool rejected_load(pmem::MachineMemory& memory, const pcpu::CpuState& state,
                   const std::uint32_t address, const std::uint32_t size,
                   std::uint32_t& value, pcpu::MemoryFault& fault) {
  value = 0xfeedfaceU;
  return !memory.load(state, address, size, value, fault) && value == 0xfeedfaceU;
}

bool rejected_store(pmem::MachineMemory& memory, const pcpu::CpuState& state,
                    const std::uint32_t address, const std::uint32_t value,
                    const std::uint32_t size, pcpu::MemoryFault& fault) {
  return !memory.store(state, address, value, size, fault);
}

void routes_ram_and_kirk_without_cross_mutation() {
  Fixture fixture;
  require(fixture.kirk->diagnostic_state().bound,
          "KIRK endpoint was not bound through boot router");
  const auto initial_checkpoint = fixture.memory->cosim_checkpoint();
  const auto initial_kirk = fixture.kirk->checkpoint();

  require(load_word(*fixture.memory, fixture.main, kRamConfiguration) == 0x101U,
          "RAM configuration read was not routed to the RAM controller");
  store_word(*fixture.memory, fixture.main, kRamConfiguration, 0x101U);
  require(fixture.kirk->checkpoint() == initial_kirk,
          "RAM configuration access mutated KIRK endpoint state");

  require(load_word(*fixture.memory, fixture.main, kKirk + 0x1cU) == 0U,
          "KIRK status read was not routed to KIRK endpoint");
  const auto before_kirk_write = fixture.memory->cosim_checkpoint();
  store_word(*fixture.memory, fixture.main, kKirk + 0x10U, 8U);
  const auto after_kirk_write = fixture.memory->cosim_checkpoint();
  require(before_kirk_write != after_kirk_write,
          "KIRK command write did not affect routed KIRK checkpoint");
  require(load_word(*fixture.memory, fixture.main, kRamConfiguration) == 0x101U,
          "KIRK access changed RAM configuration endpoint state");
  require(initial_checkpoint != after_kirk_write,
          "combined checkpoint did not include routed endpoint state");
}

void rejects_unknown_addresses_widths_and_registers_without_fallback() {
  Fixture fixture;
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;
  const auto kirk_before = fixture.kirk->checkpoint();

  require(rejected_load(*fixture.memory, fixture.main, kUnknownBootPeripheral, 4U,
                        value, fault) &&
              fault.kind == pcpu::MemoryFaultKind::BusError &&
              fault.address == kUnknownBootPeripheral,
          "unknown boot register was accepted or reported the wrong fault");
  require(rejected_store(*fixture.memory, fixture.main, kUnknownBootPeripheral,
                         0xccccccccU, 4U, fault),
          "unknown boot register write was accepted");
  require(fixture.kirk->checkpoint() == kirk_before,
          "unknown boot register access fell through to KIRK endpoint");
  require(load_word(*fixture.memory, fixture.main, kRamConfiguration) == 0x101U,
          "unknown boot register access changed RAM configuration endpoint");

  require(rejected_load(*fixture.memory, fixture.main, kRamConfiguration, 2U,
                        value, fault),
          "partial RAM configuration read was accepted");
  require(load_word(*fixture.memory, fixture.main, kRamConfiguration) == 0x101U,
          "partial RAM configuration read mutated the RAM controller");

  require(rejected_load(*fixture.memory, fixture.main, kKirk + 0x20U, 4U,
                        value, fault),
          "unknown KIRK register read was accepted");
  require(rejected_load(*fixture.memory, fixture.main, kKirk + 0x1cU, 2U,
                        value, fault),
          "partial KIRK status read was accepted");
  require(fixture.kirk->checkpoint() == kirk_before,
          "unknown KIRK register read mutated KIRK endpoint state");

  require(rejected_store(*fixture.memory, fixture.main, kKirk + 0x40U,
                         0x11111111U, 4U, fault),
          "outside-KIRK-aperture write was accepted");
  require(fixture.kirk->checkpoint() == kirk_before &&
              load_word(*fixture.memory, fixture.main, kRamConfiguration) == 0x101U,
          "outside-KIRK-aperture write reached an endpoint");
}

void machine_memory_guards_precede_router() {
  Fixture fixture;
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;
  const auto kirk_before = fixture.kirk->checkpoint();

  auto user = fixture.main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  require(rejected_load(*fixture.memory, user, kRamConfiguration, 4U, value, fault),
          "user access reached boot peripherals");

  require(rejected_load(*fixture.memory, fixture.media, kRamConfiguration, 4U,
                        value, fault),
          "Media Engine access reached boot peripherals");

  require(rejected_load(*fixture.memory, fixture.main, 0x9c100040U, 4U, value,
                        fault),
          "cached peripheral alias reached boot peripherals");
  require(fixture.kirk->checkpoint() == kirk_before &&
              load_word(*fixture.memory, fixture.main, kRamConfiguration) == 0x101U,
          "MachineMemory guard rejection mutated routed endpoints");
}

void nmi_ack_profile_clears_pending_latch_without_readback() {
  Fixture fixture(true);
  require(fixture.system_control != nullptr,
          "NMI endpoint was not retained for inspection");
  require(!fixture.system_control->pending_valid() &&
              !fixture.system_control->ack_valid() &&
              fixture.system_control->nmi_ack_count() == 0U,
          "NMI endpoint did not start with unknown pending latch state");
  const auto ram_before = load_word(*fixture.memory, fixture.main, kRamConfiguration);
  const auto kirk_before = fixture.kirk->checkpoint();

  store_word(*fixture.memory, fixture.main, kNmiAck, 0xffffffffU);
  require(fixture.system_control->pending_valid() &&
              fixture.system_control->pending_mask() == 0U &&
              fixture.system_control->ack_valid() &&
              fixture.system_control->last_ack_mask() == 0xffffffffU &&
              fixture.system_control->nmi_ack_count() == 1U,
          "NMI all-ones acknowledgement did not establish known zero pending state");
  require(load_word(*fixture.memory, fixture.main, kRamConfiguration) == ram_before &&
              fixture.kirk->checkpoint() == kirk_before,
          "NMI acknowledgement mutated unrelated routed endpoints");

  std::uint32_t value = 0U;
  pcpu::MemoryFault fault;
  const auto endpoint_after_ack = fixture.system_control->checkpoint();
  require(rejected_load(*fixture.memory, fixture.main, kNmiAck, 4U, value, fault) &&
              fault.address == kNmiAck &&
              fault.message.find("no qualified readback") != std::string::npos,
          "NMI acknowledgement unexpectedly exposed readable latch state");
  require(fixture.system_control->checkpoint() == endpoint_after_ack,
          "NMI readback rejection mutated endpoint state");

  store_word(*fixture.memory, fixture.main, kNmiAck, 0xffffffffU);
  require(fixture.system_control->pending_valid() &&
              fixture.system_control->pending_mask() == 0U &&
              fixture.system_control->nmi_ack_count() == 2U,
          "NMI acknowledgement reassertion was not recorded deterministically");
}

void nmi_ack_rejections_preserve_endpoint_state() {
  pmem::BootSystemControl endpoint(
      pmem::BootSystemControlProfile::ExceptionManNmiInitAck01g);
  pcpu::CpuState main{pcpu::CoreId::Main, 0x88000000U};
  pcpu::CpuState media{pcpu::CoreId::MediaEngine, 0x88000000U};
  pcpu::MemoryFault fault;
  std::uint32_t value = 0x13572468U;

  auto before = endpoint.checkpoint();
  require(!endpoint.read(main, kNmiAckPhysical, 4U, value, fault) &&
              value == 0x13572468U,
          "NMI endpoint read was accepted or clobbered output");
  require(endpoint.checkpoint() == before,
          "NMI read rejection changed endpoint state");

  require(!endpoint.write(main, kNmiAckPhysical, 2U, 0xffffffffU, fault),
          "partial NMI acknowledgement write was accepted");
  require(endpoint.checkpoint() == before,
          "partial NMI acknowledgement write changed endpoint state");

  require(!endpoint.write(main, kNmiAckPhysical + 4U, 4U, 0xffffffffU, fault),
          "neighbor NMI acknowledgement write was accepted");
  require(endpoint.checkpoint() == before,
          "neighbor NMI acknowledgement write changed endpoint state");

  require(!endpoint.write(main, kNmiAckPhysical, 4U, 0x0000ffffU, fault),
          "non-init NMI acknowledgement mask was accepted");
  require(endpoint.checkpoint() == before,
          "non-init NMI acknowledgement mask changed endpoint state");

  auto user = main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  require(!endpoint.write(user, kNmiAckPhysical, 4U, 0xffffffffU, fault),
          "User-mode NMI acknowledgement was accepted");
  require(endpoint.checkpoint() == before,
          "User-mode NMI acknowledgement changed endpoint state");

  require(!endpoint.write(media, kNmiAckPhysical, 4U, 0xffffffffU, fault),
          "Media Engine NMI acknowledgement was accepted");
  require(endpoint.checkpoint() == before,
          "Media Engine NMI acknowledgement changed endpoint state");

  auto live_ll = main;
  live_ll.ll_valid = true;
  live_ll.ll_address = 0x08800000U;
  require(!endpoint.write(live_ll, kNmiAckPhysical, 4U, 0xffffffffU, fault),
          "live-LL NMI acknowledgement was accepted");
  require(endpoint.checkpoint() == before,
          "live-LL NMI acknowledgement changed endpoint state");

  pmem::BootSystemControl disabled;
  before = disabled.checkpoint();
  require(!disabled.write(main, kNmiAckPhysical, 4U, 0xffffffffU, fault),
          "disabled NMI acknowledgement endpoint accepted a write");
  require(disabled.checkpoint() == before,
          "disabled NMI acknowledgement endpoint changed state");
}

void bus_clock_profile_is_retained_qualified_and_routed() {
  Fixture fixture(true, true);
  require(fixture.system_control != nullptr,
          "bus-clock endpoint was not retained for inspection");
  require(load_word(*fixture.memory, fixture.main, kBusClock) == 0U,
          "bus-clock endpoint did not expose its explicit seed");
  const auto before = fixture.system_control->checkpoint();
  store_word(*fixture.memory, fixture.main, kBusClock, 0x80U);
  require(load_word(*fixture.memory, fixture.main, kBusClock) == 0x80U &&
              fixture.system_control->bus_clock_mask() == 0x80U,
          "bus-clock retained register did not preserve the memlmd RMW value");
  require(fixture.system_control->checkpoint() != before,
          "bus-clock write missing from endpoint checkpoint");

  pmem::BootSystemControl endpoint(
      pmem::BootSystemControlProfile::ExceptionManNmiInitAckAndMemlmdBusClock01g,
      0x11223344U);
  pcpu::CpuState main{pcpu::CoreId::Main, 0x88000000U};
  pcpu::CpuState media{pcpu::CoreId::MediaEngine, 0x88000000U};
  pcpu::MemoryFault fault;
  std::uint32_t value = 0x55667788U;
  const auto unchanged = endpoint.checkpoint();
  require(!endpoint.read(main, kBusClockPhysical, 2U, value, fault) &&
              endpoint.checkpoint() == unchanged,
          "partial bus-clock read was accepted or changed endpoint state");
  require(!endpoint.write(media, kBusClockPhysical, 4U, 0x80U, fault) &&
              endpoint.checkpoint() == unchanged,
          "Media Engine bus-clock write was accepted or changed endpoint state");
  auto user = main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  require(!endpoint.write(user, kBusClockPhysical, 4U, 0x80U, fault) &&
              endpoint.checkpoint() == unchanged,
          "User-mode bus-clock write was accepted or changed endpoint state");
  main.ll_valid = true;
  require(!endpoint.write(main, kBusClockPhysical, 4U, 0x80U, fault) &&
              endpoint.checkpoint() == unchanged,
          "live-LL bus-clock write was accepted or changed endpoint state");
  main.ll_valid = false;
  require(!endpoint.write(main, kBusClockPhysical + 4U, 4U, 0x80U, fault) &&
              endpoint.checkpoint() == unchanged,
          "neighbor bus-clock write was accepted or changed endpoint state");
  require(!endpoint.write(main, kBusClockPhysical + 4U, 4U, 0xffffffffU, fault) &&
              endpoint.checkpoint() == unchanged,
          "neighbor bus-clock write was accepted as an NMI ack");
}

void system_time_init_is_exact_and_fail_closed() {
  pmem::BootSystemTime endpoint(pmem::BootSystemTimeProfile::InterruptManInit01g);
  pcpu::CpuState main{pcpu::CoreId::Main, 0x88000000U};
  main.interrupt_control_valid = true;
  main.interrupt_control_enabled = false;
  pcpu::MemoryFault fault;
  constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 5U> writes{{
      {0x0cU, 1U}, {0x08U, 0x30U}, {0x10U, 0U}, {0x04U, 0xf0000000U}, {0x00U, 0U}}};
  for (std::size_t index = 0U; index < writes.size(); ++index) {
    require(endpoint.write(main, kSystemTimePhysical + writes[index].first, 4U,
                           writes[index].second, fault) && endpoint.valid(index) &&
                endpoint.value(index) == writes[index].second,
            "qualified SystemTime startup write was rejected or not retained");
  }
  const auto after_writes = endpoint.checkpoint();
  std::uint32_t read_value = 0xa5a5a5a5U;
  require(!endpoint.read(main, kSystemTimePhysical, 4U, read_value, fault) &&
              read_value == 0xa5a5a5a5U && endpoint.checkpoint() == after_writes,
          "SystemTime read escaped the startup-only boundary");
  require(!endpoint.write(main, kSystemTimePhysical + 0x0cU, 4U, 2U, fault) &&
              endpoint.checkpoint() == after_writes,
          "SystemTime bad startup value mutated state");
  require(!endpoint.write(main, kSystemTimePhysical + 0x0cU, 2U, 1U, fault) &&
              endpoint.checkpoint() == after_writes,
          "SystemTime narrow write mutated state");
  pmem::BootSystemTime disabled;
  require(!disabled.write(main, kSystemTimePhysical + 0x0cU, 4U, 1U, fault) &&
              !disabled.valid(0U),
          "profile-off SystemTime endpoint admitted a write");
}

pcpu::CpuState functional_system_time_caller() {
  pcpu::CpuState state(pcpu::CoreId::Main, 0x88000000U);
  state.cop0.status = 0x8600U;
  state.cop0.config = 0x480U;
  state.cop0.config_valid = true;
  state.cop0.interrupt_latch_profile = pcpu::Cop0InterruptLatchProfile::StatusIeIsLatch;
  state.interrupt_control_valid = true;
  state.interrupt_control_enabled = false;
  return state;
}

void initialize_functional_system_time(pmem::BootSystemTime& endpoint,
                                       const pcpu::CpuState& state) {
  pcpu::MemoryFault fault;
  for (const auto& write : std::array<std::pair<std::uint32_t, std::uint32_t>, 5>{{
           {0xcU, 1U}, {8U, 0x30U}, {0x10U, 0U}, {4U, 0xf0000000U}, {0U, 0U}}}) {
    require(endpoint.write(state, kSystemTimePhysical + write.first, 4U,
                           write.second, fault), "functional SystemTime startup write rejected");
  }
}

void system_time_functional_seed_progression_and_rejections() {
  pmem::BootSystemTime endpoint(pmem::BootSystemTimeClockSeed{
      0xfffffffeU, 100U, 222U, "explicit caller clock fixture; not a reset epoch"});
  auto state = functional_system_time_caller();
  state.retired_cycles = 100U;
  state.count_active_cycles_valid = true;
  state.count_active_cycles = 7U;
  pcpu::MemoryFault fault;
  std::uint32_t value = 0xdeadbeefU;
  const auto empty = endpoint.checkpoint();
  require(!endpoint.read(state, kSystemTimePhysical, 4U, value, fault) &&
              value == 0xdeadbeefU && endpoint.checkpoint() == empty,
          "functional read admitted an incomplete startup prefix");
  initialize_functional_system_time(endpoint, state);
  const auto initialized = endpoint.checkpoint();
  for (const auto& sample : std::array<std::pair<std::uint64_t, std::uint32_t>, 4>{{
           {100U, 0xfffffffeU}, {321U, 0xfffffffeU}, {322U, 0xffffffffU}, {544U, 0U}}}) {
    state.retired_cycles = sample.first;
    require(endpoint.read(state, kSystemTimePhysical, 4U, value, fault) &&
                value == sample.second && endpoint.checkpoint() == initialized &&
                state.count_active_cycles == 7U,
            "functional clock lost its phase/wrap or used the active-only domain");
  }
  state.retired_cycles = 99U;
  value = 0xdeadbeefU;
  require(!endpoint.read(state, kSystemTimePhysical, 4U, value, fault) &&
              value == 0xdeadbeefU && endpoint.checkpoint() == initialized,
          "pre-epoch functional clock read changed state/output");
  state.retired_cycles = 544U;
  require(!endpoint.read(state, kSystemTimePhysical + 4U, 4U, value, fault) &&
              !endpoint.read(state, kSystemTimePhysical, 1U, value, fault) &&
              value == 0xdeadbeefU && endpoint.checkpoint() == initialized,
          "functional clock admitted unsupported registers/widths");
  require(!endpoint.write(state, kSystemTimePhysical + 4U, 4U, 123U, fault) &&
              !endpoint.write(state, kSystemTimePhysical, 4U, 123U, fault) &&
              endpoint.checkpoint() == initialized,
          "functional clock silently admitted alarm or counter reload semantics");
  state.set_base_privilege(pcpu::PrivilegeMode::User);
  require(!endpoint.read(state, kSystemTimePhysical, 4U, value, fault) &&
              value == 0xdeadbeefU && endpoint.checkpoint() == initialized,
          "functional clock admitted an unsupported caller");
  for (const auto& seed : std::array<pmem::BootSystemTimeClockSeed, 3>{{
           {0U, 0U, 0U, "unsupported zero rate"},
           {0U, 0U, 111U, "unsupported alternate rate"},
           {0U, 0U, 222U, "   "}}}) {
    bool rejected = false;
    try { pmem::BootSystemTime invalid(seed); }
    catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "functional clock accepted invalid rate/provenance");
  }
  pmem::BootSystemTime unseeded(pmem::BootSystemTimeProfile::SeededFunctionalClock01g);
  state = functional_system_time_caller();
  initialize_functional_system_time(unseeded, state);
  require(!unseeded.read(state, kSystemTimePhysical, 4U, value, fault) &&
              value == 0xdeadbeefU,
          "functional profile substituted an implicit epoch");
}

void system_time_functional_clock_includes_scheduler_idle_events() {
  pmem::BootSystemTime endpoint(pmem::BootSystemTimeClockSeed{
      10U, 0U, 222U, "explicit idle/event clock fixture"});
  auto main = functional_system_time_caller();
  initialize_functional_system_time(endpoint, main);
  main.runnable = false;
  main.count_active_cycles_valid = true;
  main.count_active_cycles = 0U;
  pcpu::CpuState media(pcpu::CoreId::MediaEngine);
  media.runnable = false;
  struct Memory final : pcpu::Memory {
    pmem::BootSystemTime& endpoint;
    bool admit_event_barrier{};
    explicit Memory(pmem::BootSystemTime& source) : endpoint(source) {}
    pcpu::MemoryCapabilityStatus dispatch_barrier(pcpu::MemoryBarrierReason reason) noexcept override {
      // This storage double has no executable leases. Explicitly admit only
      // its exercised scheduled-event boundary; keep all other barriers closed.
      return admit_event_barrier && reason == pcpu::MemoryBarrierReason::ScheduledEvent
          ? pcpu::MemoryCapabilityStatus::Success : pcpu::MemoryCapabilityStatus::Unsupported;
    }
    bool fetch_u32(const pcpu::CpuState&, std::uint32_t address,
                   std::uint32_t& value, pcpu::MemoryFault&) override {
      constexpr std::array<std::uint32_t, 3> words{0x3c08bc60U, 0x8d020000U, 0U};
      if (address < 0x88000000U || address >= 0x8800000cU || (address & 3U)) return false;
      value = words[(address - 0x88000000U) / 4U];
      return true;
    }
    bool load(const pcpu::CpuState& state, std::uint32_t address,
              std::uint32_t size, std::uint32_t& value, pcpu::MemoryFault& fault) override {
      return address == 0xbc600000U && endpoint.read(state, kSystemTimePhysical, size, value, fault);
    }
    bool store(const pcpu::CpuState&, std::uint32_t, std::uint32_t,
               std::uint32_t, pcpu::MemoryFault&) override { return false; }
    bool load_u32x4(const pcpu::CpuState&, std::uint32_t,
                    std::array<std::uint32_t, 4>&, pcpu::MemoryFault&) override { return false; }
    bool store_u32x4(const pcpu::CpuState&, std::uint32_t,
                     const std::array<std::uint32_t, 4>&, pcpu::MemoryFault&) override { return false; }
  } memory(endpoint);
  struct Hooks final : pcpu::SchedulerHooks {
    bool before_barrier(pcpu::BarrierReason, pcpu::CoreId, pcpu::CoreId,
                        std::uint64_t) noexcept override { return true; }
    void deliver_event(const pcpu::ScheduledEvent&, pcpu::CpuState& state,
                       pcpu::CpuState&) noexcept override { state.runnable = true; }
  } hooks;
  pcpu::CooperativeScheduler scheduler;
  scheduler.schedule(222000U, pcpu::CoreId::Main, 1U);
  const pcpu::CountClock active_clock(pcpu::CountClockProfile{
      0U, 0U, 1U, 1U, "idle active-Count control", "synthetic active clock input"});
  const auto rejected = scheduler.run(main, media, memory, pcpu::Interpreter{}, 3U,
      pcpu::InstructionTiming::fixed_one(), &hooks, nullptr, &active_clock);
  require(rejected.reason == pcpu::StopReason::BarrierRejected &&
              rejected.instructions == 0U && rejected.events == 0U &&
              main.retired_cycles == 0U && main.count_active_cycles == 0U && !main.runnable,
          "unadmitted event barrier took partial CPU/clock effects");
  memory.admit_event_barrier = true;
  const auto result = scheduler.run(main, media, memory, pcpu::Interpreter{}, 3U,
      pcpu::InstructionTiming::fixed_one(), &hooks, nullptr, &active_clock);
  require(result.instructions == 3U && result.events == 1U &&
              main.read_gpr(2U) == 1010U && main.retired_cycles == 222003U &&
              main.count_active_cycles == 3U && scheduler.cycle() == 222003U,
          "SystemTime failed to include idle/event time independently of active Count");
}

void systimer0_unknown_mode_store_is_exact_and_fail_closed() {
  pmem::BootSystimer0 endpoint(
      pmem::BootSystimer0Profile::CanonicalInitPrefix01g);
  pcpu::CpuState main{pcpu::CoreId::Main, 0x88000000U};
  main.interrupt_control_valid = true;
  main.interrupt_control_enabled = false;
  pcpu::MemoryFault fault;
  const auto initial = endpoint.checkpoint();

  require(!endpoint.write(main, kSystimer0Physical + 8U, 4U, 0xffffffffU,
                          fault) && endpoint.checkpoint() == initial,
          "SYSTIMER0 accepted a prescale numerator before its data word");
  require(!endpoint.write(main, kSystimer0Physical + 12U, 4U, 0xffffffffU,
                          fault) && endpoint.checkpoint() == initial,
          "SYSTIMER0 accepted a prescale denominator before its prefix");
  std::uint32_t read_value = 0xa5a5a5a5U;
  require(!endpoint.read(main, kSystimer0Physical, 4U, read_value, fault) &&
              read_value == 0xa5a5a5a5U && endpoint.checkpoint() == initial,
          "SYSTIMER0 data read escaped its initialization prefix");

  require(endpoint.write(main, kSystimer0Physical, 4U, 0x80000000U, fault) &&
              endpoint.unknown_mode_store_valid() && endpoint.checkpoint() != initial,
          "canonical SYSTIMER0 unknown-mode store was rejected or not checkpointed");
  require(endpoint.write(main, kSystimer0Physical + 8U, 4U, 0xffffffffU,
                         fault) && endpoint.prescale_numerator_store_valid(),
          "canonical SYSTIMER0 prescale-numerator store was rejected");
  require(endpoint.write(main, kSystimer0Physical + 12U, 4U, 0xffffffffU,
                         fault) && endpoint.prescale_denominator_store_valid(),
          "canonical SYSTIMER0 prescale-denominator store was rejected");
  const auto accepted = endpoint.checkpoint();

  read_value = 0xa5a5a5a5U;
  require(!endpoint.read(main, kSystimer0Physical, 4U, read_value, fault) &&
              read_value == 0xa5a5a5a5U && endpoint.checkpoint() == accepted,
          "SYSTIMER0 data read escaped the store-only boundary");
  read_value = 0xa5a5a5a5U;
  require(!endpoint.read(main, kSystimer0Physical + 4U, 4U, read_value, fault) &&
              read_value == 0xa5a5a5a5U && endpoint.checkpoint() == accepted,
          "SYSTIMER0 neighboring read escaped the canonical boundary");
  require(!endpoint.write(main, kSystimer0Physical + 4U, 4U, 0x80000000U, fault) &&
              endpoint.checkpoint() == accepted,
          "SYSTIMER0 neighboring register mutated state");
  require(!endpoint.write(main, kSystimer0Physical + 8U, 4U, 0U, fault) &&
              endpoint.checkpoint() == accepted,
          "SYSTIMER0 incorrect prescale numerator mutated state");
  require(!endpoint.write(main, kSystimer0Physical + 12U, 4U, 0U, fault) &&
              endpoint.checkpoint() == accepted,
          "SYSTIMER0 incorrect prescale denominator mutated state");
  require(!endpoint.write(main, kSystimer0Physical, 2U, 0x80000000U, fault) &&
              endpoint.checkpoint() == accepted,
          "SYSTIMER0 narrow store mutated state");
  require(!endpoint.write(main, kSystimer0Physical, 4U, 0U, fault) &&
              endpoint.checkpoint() == accepted,
          "SYSTIMER0 nonzero store mutated state");
  auto user = main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  require(!endpoint.write(user, kSystimer0Physical, 4U, 0x80000000U, fault) &&
              endpoint.checkpoint() == accepted,
          "User SYSTIMER0 zero store mutated state");
  const pcpu::CpuState media{pcpu::CoreId::MediaEngine, 0x88000000U};
  require(!endpoint.write(media, kSystimer0Physical, 4U, 0x80000000U, fault) &&
              endpoint.checkpoint() == accepted,
          "ME SYSTIMER0 zero store mutated state");
  pmem::BootSystimer0 disabled;
  const auto disabled_initial = disabled.checkpoint();
  require(!disabled.write(main, kSystimer0Physical, 4U, 0x80000000U, fault) &&
              !disabled.unknown_mode_store_valid() &&
              disabled.checkpoint() == disabled_initial,
          "profile-off SYSTIMER0 endpoint accepted a zero store");

  pmem::BootSystimer0 poststore_read(
      pmem::BootSystimer0Profile::CanonicalInitPrefixAndDataRead01g);
  require(poststore_read.write(main, kSystimer0Physical, 4U, 0x80000000U, fault) &&
              poststore_read.write(main, kSystimer0Physical + 8U, 4U, 0xffffffffU,
                                   fault) &&
              poststore_read.write(main, kSystimer0Physical + 12U, 4U,
                                   0xffffffffU, fault),
          "post-store SYSTIMER0 profile did not accept the exact initialization prefix");
  const auto poststore_prefix = poststore_read.checkpoint();
  const auto require_blocked_read = [&](const pcpu::CpuState& blocked,
                                        const char* const message) {
    read_value = 0xa5a5a5a5U;
    require(!poststore_read.read(blocked, kSystimer0Physical, 4U, read_value, fault) &&
                read_value == 0xa5a5a5a5U &&
                poststore_read.checkpoint() == poststore_prefix,
            message);
  };
  auto blocked = main;
  blocked.interrupt_control_enabled = true;
  require_blocked_read(blocked, "enabled-latch SYSTIMER0 read escaped the post-store profile");
  blocked = main;
  blocked.ll_valid = true;
  require_blocked_read(blocked, "LL-valid SYSTIMER0 read escaped the post-store profile");
  blocked = main;
  blocked.pending_exception = true;
  require_blocked_read(blocked, "pending-exception SYSTIMER0 read escaped the post-store profile");
  blocked = main;
  blocked.cop0.status |= 1U << 1U;
  require_blocked_read(blocked, "EXL SYSTIMER0 read escaped the post-store profile");
  blocked = main;
  blocked.set_base_privilege(pcpu::PrivilegeMode::User);
  require_blocked_read(blocked, "user SYSTIMER0 read escaped the post-store profile");
  read_value = 0xa5a5a5a5U;
  require(poststore_read.read(main, kSystimer0Physical, 4U, read_value, fault) &&
              read_value == 0U && poststore_read.data_read_consumed(),
          "observed post-store SYSTIMER0 data read was rejected or not checkpointed");
  const auto poststore_consumed = poststore_read.checkpoint();
  read_value = 0xa5a5a5a5U;
  require(!poststore_read.read(main, kSystimer0Physical, 4U, read_value, fault) &&
              read_value == 0xa5a5a5a5U &&
              poststore_read.checkpoint() == poststore_consumed,
          "SYSTIMER0 post-store profile admitted a second data read");
  require(!poststore_read.write(main, kSystimer0Physical, 4U, 0x80000000U, fault) &&
              poststore_read.checkpoint() == poststore_consumed,
          "SYSTIMER0 post-store profile admitted a repeated initialization prefix");

  pcpu::CooperativeScheduler scheduler;
  auto kirk = std::make_unique<pdev::KirkDevice>(kirk_config(), scheduler);
  auto ram = std::make_unique<pmem::BootMemoryController>(0x101U);
  auto routed_endpoint = std::make_unique<pmem::BootSystimer0>(
      pmem::BootSystimer0Profile::CanonicalInitPrefix01g);
  auto* const routed = routed_endpoint.get();
  pmem::BootPeripherals router(std::move(kirk), std::move(ram), false, false,
                               nullptr, nullptr, nullptr,
                               std::move(routed_endpoint));
  const auto router_initial = router.checkpoint();
  require(!router.write(main, kSystimer0Physical + 4U, 4U, 0x80000000U, fault) &&
              router.checkpoint() == router_initial,
          "router admitted a noncanonical SYSTIMER0 register");
  require(!router.write(main, kSystimer0Physical + 8U, 4U, 0xffffffffU, fault) &&
              router.checkpoint() == router_initial,
          "router admitted a SYSTIMER0 numerator before its data word");
  require(!router.write(main, kSystimer0Physical + 12U, 4U, 0xffffffffU, fault) &&
              router.checkpoint() == router_initial,
          "router admitted a SYSTIMER0 denominator before its prefix");
  require(router.write(main, kSystimer0Physical, 4U, 0x80000000U, fault) &&
              routed->unknown_mode_store_valid() && router.checkpoint() != router_initial,
          "router did not route the canonical SYSTIMER0 unknown-mode store");
  require(router.write(main, kSystimer0Physical + 8U, 4U, 0xffffffffU, fault) &&
              routed->prescale_numerator_store_valid(),
          "router did not route the canonical SYSTIMER0 prescale numerator");
  require(router.write(main, kSystimer0Physical + 12U, 4U, 0xffffffffU, fault) &&
              routed->prescale_denominator_store_valid(),
          "router did not route the canonical SYSTIMER0 prescale denominator");
  read_value = 0xa5a5a5a5U;
  require(!router.read(main, kSystimer0Physical, 4U, read_value, fault) &&
              read_value == 0xa5a5a5a5U,
          "router let SYSTIMER0 data read escape the store-only boundary");
}

void systimer1_poststore_read_is_exact_and_routed() {
  pmem::BootSystimer1 endpoint(
      pmem::BootSystimer1Profile::CanonicalInitPrefixAndDataRead01g);
  pcpu::CpuState main{pcpu::CoreId::Main, 0x88000000U};
  main.interrupt_control_valid = true;
  main.interrupt_control_enabled = false;
  pcpu::MemoryFault fault;
  const auto initial = endpoint.checkpoint();
  std::uint32_t value = 0xa5a5a5a5U;

  require(!endpoint.write(main, kSystimer1Physical + 8U, 4U, 0xffffffffU,
                          fault) && endpoint.checkpoint() == initial,
          "SYSTIMER1 accepted a prescale numerator before its data word");
  require(endpoint.write(main, kSystimer1Physical, 4U, 0x80000000U, fault) &&
              endpoint.write(main, kSystimer1Physical + 8U, 4U, 0xffffffffU,
                             fault) &&
              endpoint.write(main, kSystimer1Physical + 12U, 4U, 0xffffffffU,
                             fault),
          "SYSTIMER1 rejected its exact source- and hardware-backed prefix");
  const auto prefix = endpoint.checkpoint();

  auto blocked = main;
  blocked.interrupt_control_enabled = true;
  require(!endpoint.read(blocked, kSystimer1Physical, 4U, value, fault) &&
              value == 0xa5a5a5a5U && endpoint.checkpoint() == prefix,
          "enabled interrupt latch admitted SYSTIMER1 data read");
  value = 0xa5a5a5a5U;
  require(endpoint.read(main, kSystimer1Physical, 4U, value, fault) &&
              value == 0U && endpoint.data_read_consumed(),
          "SYSTIMER1 did not admit its one observed zero data read");
  const auto consumed = endpoint.checkpoint();
  value = 0xa5a5a5a5U;
  require(!endpoint.read(main, kSystimer1Physical, 4U, value, fault) &&
              value == 0xa5a5a5a5U && endpoint.checkpoint() == consumed,
          "SYSTIMER1 admitted a second data read");
  require(!endpoint.write(main, kSystimer1Physical, 4U, 0x80000000U, fault) &&
              endpoint.checkpoint() == consumed,
          "SYSTIMER1 admitted a repeated initialization prefix");

  pcpu::CooperativeScheduler scheduler;
  auto kirk = std::make_unique<pdev::KirkDevice>(kirk_config(), scheduler);
  auto ram = std::make_unique<pmem::BootMemoryController>(0x101U);
  auto routed_endpoint = std::make_unique<pmem::BootSystimer1>(
      pmem::BootSystimer1Profile::CanonicalInitPrefixAndDataRead01g);
  auto* const routed = routed_endpoint.get();
  pmem::BootPeripherals router(std::move(kirk), std::move(ram), false, false,
                               nullptr, nullptr, nullptr, nullptr,
                               std::move(routed_endpoint));
  const auto router_initial = router.checkpoint();
  require(router.write(main, kSystimer1Physical, 4U, 0x80000000U, fault) &&
              router.write(main, kSystimer1Physical + 8U, 4U, 0xffffffffU,
                           fault) &&
              router.write(main, kSystimer1Physical + 12U, 4U, 0xffffffffU,
                           fault) && routed->prescale_denominator_store_valid(),
          "router did not route SYSTIMER1's exact initialization prefix");
  require(router.checkpoint() != router_initial,
          "SYSTIMER1 routing state is absent from the composite checkpoint");
  value = 0xa5a5a5a5U;
  require(router.read(main, kSystimer1Physical, 4U, value, fault) && value == 0U &&
              routed->data_read_consumed(),
          "router did not route the SYSTIMER1 observed data read");
  require(!router.write(main, kSystimer1Physical + 4U, 4U, 0x80000000U, fault),
          "router admitted unsupported SYSTIMER1 register");
}

void systimer2_poststore_read_is_exact_and_routed() {
  pmem::BootSystimer2 endpoint(
      pmem::BootSystimer2Profile::CanonicalInitPrefixAndDataRead01g);
  pcpu::CpuState main{pcpu::CoreId::Main, 0x88000000U};
  main.interrupt_control_valid = true;
  main.interrupt_control_enabled = false;
  pcpu::MemoryFault fault;
  const auto initial = endpoint.checkpoint();
  std::uint32_t value = 0xa5a5a5a5U;

  require(!endpoint.write(main, kSystimer2Physical + 12U, 4U, 0xffffffffU,
                          fault) && endpoint.checkpoint() == initial,
          "SYSTIMER2 accepted a prescale denominator before its data word");
  require(endpoint.write(main, kSystimer2Physical, 4U, 0x80000000U, fault) &&
              endpoint.write(main, kSystimer2Physical + 8U, 4U, 0xffffffffU,
                             fault) &&
              endpoint.write(main, kSystimer2Physical + 12U, 4U, 0xffffffffU,
                             fault),
          "SYSTIMER2 rejected its exact source- and hardware-backed prefix");
  const auto prefix = endpoint.checkpoint();

  auto blocked = main;
  blocked.ll_valid = true;
  require(!endpoint.read(blocked, kSystimer2Physical, 4U, value, fault) &&
              value == 0xa5a5a5a5U && endpoint.checkpoint() == prefix,
          "LL-valid state admitted SYSTIMER2 data read");
  value = 0xa5a5a5a5U;
  require(endpoint.read(main, kSystimer2Physical, 4U, value, fault) &&
              value == 0U && endpoint.data_read_consumed(),
          "SYSTIMER2 did not admit its one observed zero data read");
  const auto consumed = endpoint.checkpoint();
  require(!endpoint.write(main, kSystimer2Physical, 4U, 0x80000000U, fault) &&
              endpoint.checkpoint() == consumed,
          "SYSTIMER2 admitted a repeated initialization prefix");

  pcpu::CooperativeScheduler scheduler;
  auto kirk = std::make_unique<pdev::KirkDevice>(kirk_config(), scheduler);
  auto ram = std::make_unique<pmem::BootMemoryController>(0x101U);
  auto routed_endpoint = std::make_unique<pmem::BootSystimer2>(
      pmem::BootSystimer2Profile::CanonicalInitPrefixAndDataRead01g);
  auto* const routed = routed_endpoint.get();
  pmem::BootPeripherals router(std::move(kirk), std::move(ram), false, false,
                               nullptr, nullptr, nullptr, nullptr, nullptr,
                               std::move(routed_endpoint));
  require(router.write(main, kSystimer2Physical, 4U, 0x80000000U, fault) &&
              router.write(main, kSystimer2Physical + 8U, 4U, 0xffffffffU,
                           fault) &&
              router.write(main, kSystimer2Physical + 12U, 4U, 0xffffffffU,
                           fault),
          "router did not route SYSTIMER2's exact initialization prefix");
  value = 0xa5a5a5a5U;
  require(router.read(main, kSystimer2Physical, 4U, value, fault) && value == 0U &&
              routed->data_read_consumed(),
          "router did not route the SYSTIMER2 observed data read");
  require(!router.write(main, kSystimer2Physical + 4U, 4U, 0x80000000U, fault),
          "router admitted unsupported SYSTIMER2 register");
}

void systimer3_poststore_read_is_exact_and_routed() {
  pmem::BootSystimer3 endpoint(
      pmem::BootSystimer3Profile::CanonicalInitPrefixAndDataRead01g);
  pcpu::CpuState main{pcpu::CoreId::Main, 0x88000000U};
  main.interrupt_control_valid = true;
  main.interrupt_control_enabled = false;
  pcpu::MemoryFault fault;
  const auto initial = endpoint.checkpoint();
  std::uint32_t value = 0xa5a5a5a5U;

  require(!endpoint.write(main, kSystimer3Physical + 12U, 4U, 0xffffffffU,
                          fault) && endpoint.checkpoint() == initial,
          "SYSTIMER3 accepted a prescale denominator before its data word");
  require(endpoint.write(main, kSystimer3Physical, 4U, 0x80000000U, fault) &&
              endpoint.write(main, kSystimer3Physical + 8U, 4U, 0xffffffffU,
                             fault) &&
              endpoint.write(main, kSystimer3Physical + 12U, 4U, 0xffffffffU,
                             fault),
          "SYSTIMER3 rejected its exact source- and hardware-backed prefix");
  const auto prefix = endpoint.checkpoint();

  auto blocked = main;
  blocked.ll_valid = true;
  require(!endpoint.read(blocked, kSystimer3Physical, 4U, value, fault) &&
              value == 0xa5a5a5a5U && endpoint.checkpoint() == prefix,
          "LL-valid state admitted SYSTIMER3 data read");
  value = 0xa5a5a5a5U;
  require(endpoint.read(main, kSystimer3Physical, 4U, value, fault) &&
              value == 0U && endpoint.data_read_consumed(),
          "SYSTIMER3 did not admit its one observed zero data read");
  const auto consumed = endpoint.checkpoint();
  require(!endpoint.write(main, kSystimer3Physical, 4U, 0x80000000U, fault) &&
              endpoint.checkpoint() == consumed,
          "SYSTIMER3 admitted a repeated initialization prefix");

  pcpu::CooperativeScheduler scheduler;
  auto kirk = std::make_unique<pdev::KirkDevice>(kirk_config(), scheduler);
  auto ram = std::make_unique<pmem::BootMemoryController>(0x101U);
  auto routed_endpoint = std::make_unique<pmem::BootSystimer3>(
      pmem::BootSystimer3Profile::CanonicalInitPrefixAndDataRead01g);
  auto* const routed = routed_endpoint.get();
  pmem::BootPeripherals router(std::move(kirk), std::move(ram), false, false,
                               nullptr, nullptr, nullptr, nullptr, nullptr,
                               nullptr, std::move(routed_endpoint));
  require(router.write(main, kSystimer3Physical, 4U, 0x80000000U, fault) &&
              router.write(main, kSystimer3Physical + 8U, 4U, 0xffffffffU,
                           fault) &&
              router.write(main, kSystimer3Physical + 12U, 4U, 0xffffffffU,
                           fault),
          "router did not route SYSTIMER3's exact initialization prefix");
  value = 0xa5a5a5a5U;
  require(router.read(main, kSystimer3Physical, 4U, value, fault) && value == 0U &&
              routed->data_read_consumed(),
          "router did not route the SYSTIMER3 observed data read");
  require(!router.write(main, kSystimer3Physical + 4U, 4U, 0x80000000U, fault),
          "router admitted unsupported SYSTIMER3 register");
}

void interrupt_controller_readback_and_systemtime_enable_are_exact() {
  pmem::BootInterruptController endpoint(
      pmem::BootInterruptControllerProfile::InterruptManInit01g);
  pcpu::CpuState main{pcpu::CoreId::Main, 0x88000000U};
  main.interrupt_control_valid = true;
  main.interrupt_control_enabled = false;
  pcpu::MemoryFault fault;

  std::uint32_t value = 0xdecafbadU;
  const auto initial = endpoint.checkpoint();
  require(!endpoint.read(main, kInterruptControllerPhysical + 0x08U, 4U,
                         value, fault) &&
              value == 0xdecafbadU && endpoint.checkpoint() == initial,
          "INTC readback before its startup write was accepted");

  constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 3U> disables{{
      {0x08U, 0x2000000fU}, {0x18U, 0U}, {0x28U, 0U}}};
  for (const auto [offset, write] : disables) {
    require(endpoint.write(main, kInterruptControllerPhysical + offset, 4U,
                           write, fault),
            "qualified INTC disable write was rejected");
    value = 0xdecafbadU;
    require(endpoint.read(main, kInterruptControllerPhysical + offset, 4U,
                          value, fault) && value == 0U,
            "qualified INTC disable readback was not zero");
  }

  const auto after_disables = endpoint.checkpoint();
  require(!endpoint.write(main, kInterruptControllerPhysical + 0x08U, 4U,
                          0x2008000eU, fault) &&
              endpoint.checkpoint() == after_disables,
          "unreached INTC enable mask mutated state");
  require(endpoint.write(main, kInterruptControllerPhysical + 0x08U, 4U,
                         0x2008000fU, fault) &&
              endpoint.enabled_mask(0U) == 0x00080000U,
          "reached SystemTime INTC enable was rejected or misrecorded");
  value = 0xdecafbadU;
  require(endpoint.read(main, kInterruptControllerPhysical + 0x08U, 4U,
                        value, fault) && value == 0x00080000U,
          "reached SystemTime INTC enable did not read back its logical mask");

  const auto after_enable = endpoint.checkpoint();
  require(endpoint.write(main, kInterruptControllerPhysical + 0x08U, 4U,
                         0x2008000fU, fault) &&
              endpoint.enabled_mask(0U) == 0x00080000U &&
              endpoint.checkpoint() == after_enable,
          "reached SystemTime INTC enable reassertion changed state or was rejected");
  require(endpoint.write(main, kInterruptControllerPhysical + 0x08U, 4U,
                         0x2048000fU, fault) &&
              endpoint.enabled_mask(0U) == 0x00480000U,
          "reached INTC follow-on enable was rejected or misrecorded");
  const auto after_follow_on_enable = endpoint.checkpoint();
  require(endpoint.write(main, kInterruptControllerPhysical + 0x08U, 4U,
                         0x2048000fU, fault) &&
              endpoint.enabled_mask(0U) == 0x00480000U &&
              endpoint.checkpoint() == after_follow_on_enable,
          "reached INTC follow-on enable reassertion changed state or was rejected");
  require(endpoint.write(main, kInterruptControllerPhysical + 0x08U, 4U,
                         0x20c8000fU, fault) &&
              endpoint.enabled_mask(0U) == 0x00c80000U,
          "source-qualified INTC bank0 encoding was rejected or misrecorded");
  const auto after_encoded_enable = endpoint.checkpoint();
  require(endpoint.write(main, kInterruptControllerPhysical + 0x08U, 4U,
                         0x20c8000fU, fault) &&
              endpoint.enabled_mask(0U) == 0x00c80000U &&
              endpoint.checkpoint() == after_encoded_enable,
          "source-qualified INTC bank0 encoding reassertion changed state");
  require(endpoint.write(main, kInterruptControllerPhysical + 0x08U, 4U,
                         0x21c8000fU, fault) &&
              endpoint.enabled_mask(0U) == 0x01c80000U,
          "firmware-observed INTC bank0 bit 24 restore was rejected or misrecorded");
  const auto after_bit24_enable = endpoint.checkpoint();
  require(endpoint.write(main, kInterruptControllerPhysical + 0x08U, 4U,
                         0x21c8000fU, fault) &&
              endpoint.checkpoint() == after_bit24_enable,
          "firmware-observed INTC bank0 bit 24 reassertion changed state");
  require(!endpoint.write(main, kInterruptControllerPhysical + 0x08U, 4U,
                          0x2208000fU, fault) &&
              endpoint.checkpoint() == after_bit24_enable,
          "INTC bank0 reserved bit was accepted");
  require(!endpoint.write(main, kInterruptControllerPhysical + 0x08U, 2U,
                          0x2008000fU, fault) &&
              endpoint.checkpoint() == after_bit24_enable,
          "narrow INTC enable write mutated state");
}

void interrupt_dispatch_pending_reads_preserve_masks_and_knownness() {
  pcpu::CooperativeScheduler scheduler;
  auto kirk = std::make_unique<pdev::KirkDevice>(kirk_config(), scheduler);
  auto ram = std::make_unique<pmem::BootMemoryController>(0x101U);
  auto endpoint = std::make_unique<pmem::BootInterruptController>(
      pmem::BootInterruptControllerProfile::InterruptManInit01g, true);
  auto* const intc = endpoint.get();
  pmem::BootPeripherals router(
      std::move(kirk), std::move(ram), false, false, nullptr,
      std::move(endpoint), nullptr, nullptr, nullptr, nullptr, nullptr, true);
  pcpu::CpuState main{pcpu::CoreId::Main, 0x88000000U};
  main.interrupt_control_valid = true;
  main.interrupt_control_enabled = false;
  pcpu::MemoryFault fault;
  std::uint32_t value = 0xdecafbadU;
  const auto rejects = [&](const pcpu::CpuState& state,
                           const std::uint32_t offset,
                           const std::uint32_t size = 4U) {
    const auto before = router.checkpoint();
    value = 0xdecafbadU;
    require(!router.read(state, kInterruptControllerPhysical + offset, size,
                         value, fault) && value == 0xdecafbadU &&
                router.checkpoint() == before,
            "unqualified dispatch read changed output or device state");
  };
  for (const auto offset : {0U, 4U, 0x10U, 0x20U}) rejects(main, offset);
  for (const auto bank : {0U, 1U, 2U}) {
    require(router.write(main, kInterruptControllerPhysical + bank * 16U + 8U,
                         4U, bank == 0U ? 0x2000000fU : 0U, fault),
            "dispatch bank initialization failed");
    require(router.read(main, kInterruptControllerPhysical + bank * 16U,
                        4U, value, fault) && value == 0U &&
                !intc->pending_mask_valid(bank),
            "disabled bank masked read invented raw pending knownness");
  }
  rejects(main, 4U);  // Disabled does not imply known raw pending.
  require(router.write(main, kInterruptControllerPhysical + 8U, 4U,
                       0x2100000fU, fault), "KIRK enable failed");
  rejects(main, 0U);  // An enabled bank needs a known source latch.
  require(intc->assert_interrupt_source(0U, 0x01000000U, fault) &&
              intc->assert_systimer0_pending_source(fault),
          "dispatch source assertions failed");
  const auto pending = router.checkpoint();
  require(router.read(main, kInterruptControllerPhysical, 4U, value, fault) &&
              value == 0x01000000U && intc->any_masked_pending(),
          "masked pending exposed disabled SYSTIMER0 or lost KIRK");
  require(router.read(main, kInterruptControllerPhysical + 4U, 4U, value,
                      fault) && value == 0x01008000U &&
              router.checkpoint() == pending,
          "raw pending was masked or read acknowledged a source");
  for (const auto offset : {0x14U, 0x24U, 1U, 0x30U}) rejects(main, offset);
  rejects(main, 0U, 1U);
  rejects(main, 4U, 2U);
  require(!router.write(main, kInterruptControllerPhysical, 4U,
                        0x01000000U, fault) && router.checkpoint() == pending,
          "dispatch profile accidentally admitted MMIO acknowledgement");

  auto blocked = main;
  blocked.interrupt_control_enabled = true;
  blocked.cop0.status = 1U;
  rejects(blocked, 0U);
  blocked.interrupt_control_valid = false;
  rejects(blocked, 0U);
  for (const auto level : {2U, 4U}) {
    blocked.cop0.status = 1U | level;
    require(router.read(blocked, kInterruptControllerPhysical, 4U, value,
                        fault) && value == 0x01000000U,
            "EXL/ERL did not permit an undeliverable pending read");
  }
  blocked = main;
  blocked.ll_valid = true;
  require(router.read(blocked, kInterruptControllerPhysical, 4U, value, fault),
          "interrupted LL reservation incorrectly prohibited pending read");
  blocked = main;
  blocked.core = pcpu::CoreId::MediaEngine;
  rejects(blocked, 0U);
  blocked = main;
  blocked.cop0.status = 0x10U;
  rejects(blocked, 0U);

  require(intc->acknowledge_interrupt_source(0U, 0x01000000U, fault) &&
              !intc->any_masked_pending() &&
              router.read(main, kInterruptControllerPhysical, 4U, value,
                          fault) && value == 0U &&
              router.read(main, kInterruptControllerPhysical + 4U, 4U,
                          value, fault) && value == 0x00008000U,
          "KIRK acknowledgement lost another source or left CPU request set");
  require(router.write(main, kInterruptControllerPhysical + 8U, 4U,
                       0x2000800fU, fault) && intc->any_masked_pending(),
          "unmasking retained source failed to assert request");
  require(intc->acknowledge_systimer0_pending_source(fault) &&
              !intc->any_masked_pending(), "last acknowledgement left request");

  pmem::BootInterruptController profile_off(
      pmem::BootInterruptControllerProfile::InterruptManInit01g);
  pmem::BootInterruptController no_init(
      pmem::BootInterruptControllerProfile::Unsupported, true);
  require(profile_off.checkpoint() != pmem::BootInterruptController(
              pmem::BootInterruptControllerProfile::InterruptManInit01g,
              true).checkpoint(), "dispatch admission absent from identity");
  require(profile_off.write(main, kInterruptControllerPhysical + 8U, 4U,
                            0x2100000fU, fault) &&
              profile_off.assert_interrupt_source(0U, 0x01000000U, fault),
          "profile-off source setup failed");
  for (const auto offset : {0U, 4U, 0x10U, 0x20U}) {
    value = 0xdecafbadU;
    const auto before = profile_off.checkpoint();
    require(!profile_off.read(main, kInterruptControllerPhysical + offset,
                              4U, value, fault) && value == 0xdecafbadU &&
                profile_off.checkpoint() == before &&
                !no_init.read(main, kInterruptControllerPhysical + offset,
                              4U, value, fault),
            "dispatch or INTC-init profile-off pending read escaped");
  }
}

void systimer0_pending_source_is_masked_retained_and_acknowledged() {
  pmem::BootInterruptController endpoint(
      pmem::BootInterruptControllerProfile::InterruptManInit01g);
  pcpu::CpuState main{pcpu::CoreId::Main, 0x88000000U};
  main.interrupt_control_valid = true;
  main.interrupt_control_enabled = false;
  pcpu::MemoryFault fault;

  const auto initial = endpoint.checkpoint();
  require(!endpoint.pending_mask_valid(0U) &&
              !endpoint.systimer0_pending_source() &&
              !endpoint.systimer0_delivery_candidate(),
          "SYSTIMER0 source started with invented pending state");
  require(!endpoint.acknowledge_systimer0_pending_source(fault) &&
              endpoint.checkpoint() == initial,
          "SYSTIMER0 ack without a pending source mutated state");
  require(!endpoint.assert_systimer0_pending_source(fault) &&
              endpoint.checkpoint() == initial,
          "SYSTIMER0 source assertion before known bank0 init mutated state");

  require(endpoint.write(main, kInterruptControllerPhysical + 0x08U, 4U,
                         0x2000000fU, fault),
          "qualified INTC bank0 disable was rejected");
  const auto disabled_bank0 = endpoint.checkpoint();
  require(endpoint.assert_systimer0_pending_source(fault) &&
              endpoint.pending_mask_valid(0U) &&
              endpoint.pending_mask(0U) == 0x00008000U &&
              endpoint.systimer0_pending_source() &&
              !endpoint.systimer0_delivery_candidate() &&
              endpoint.enabled_mask(0U) == 0U,
          "SYSTIMER0 source did not remain pending while bank0 was masked");
  require(endpoint.assert_systimer0_pending_source(fault) &&
              endpoint.pending_mask(0U) == 0x00008000U,
          "SYSTIMER0 duplicate source assertion changed the pending mask");
  const auto pending_masked = endpoint.checkpoint();
  require(pending_masked != disabled_bank0,
          "SYSTIMER0 pending source was absent from checkpoint identity");

  require(endpoint.write(main, kInterruptControllerPhysical + 0x08U, 4U,
                         0x2000800fU, fault) &&
              endpoint.enabled_mask(0U) == 0x00008000U &&
              endpoint.systimer0_delivery_candidate(),
          "SYSTIMER0 pending source did not become a delivery candidate when bit 15 was enabled");
  const auto delivery_candidate = endpoint.checkpoint();
  require(endpoint.acknowledge_systimer0_pending_source(fault) &&
              endpoint.pending_mask_valid(0U) &&
              endpoint.pending_mask(0U) == 0U &&
              !endpoint.systimer0_pending_source() &&
              !endpoint.systimer0_delivery_candidate(),
          "SYSTIMER0 acknowledgement did not clear only the pending source bit");
  const auto acknowledged = endpoint.checkpoint();
  require(acknowledged != delivery_candidate,
          "SYSTIMER0 acknowledgement was absent from checkpoint identity");
  require(!endpoint.acknowledge_systimer0_pending_source(fault) &&
              endpoint.checkpoint() == acknowledged,
          "SYSTIMER0 repeated acknowledgement mutated state");
  require(endpoint.assert_systimer0_pending_source(fault) &&
              endpoint.systimer0_pending_source(),
          "CPU-independent SYSTIMER0 source assertion was rejected after ack");
  require(endpoint.acknowledge_systimer0_pending_source(fault) &&
              !endpoint.systimer0_pending_source(),
          "CPU-independent SYSTIMER0 acknowledgement was rejected after reassert");

  pmem::BootInterruptController disabled;
  const auto disabled_initial = disabled.checkpoint();
  require(!disabled.assert_systimer0_pending_source(fault) &&
              disabled.checkpoint() == disabled_initial,
          "profile-off SYSTIMER0 source assertion mutated state");
}

void systimer0_pending_source_mmio_acknowledgement_stays_fail_closed() {
  pcpu::CooperativeScheduler scheduler;
  auto kirk = std::make_unique<pdev::KirkDevice>(kirk_config(), scheduler);
  auto ram = std::make_unique<pmem::BootMemoryController>(0x101U);
  auto intc_endpoint = std::make_unique<pmem::BootInterruptController>(
      pmem::BootInterruptControllerProfile::InterruptManInit01g);
  auto* const intc = intc_endpoint.get();
  pmem::BootPeripherals router(std::move(kirk), std::move(ram), false, false,
                               nullptr, std::move(intc_endpoint));
  pcpu::CpuState main{pcpu::CoreId::Main, 0x88000000U};
  main.interrupt_control_valid = true;
  main.interrupt_control_enabled = false;
  pcpu::MemoryFault fault;
  std::uint32_t value = 0xa5a5a5a5U;

  require(intc->write(main, kInterruptControllerPhysical + 0x08U, 4U,
                      0x2000000fU, fault),
          "test failed to initialize INTC bank0");
  require(intc->assert_systimer0_pending_source(fault),
          "test failed to seed SYSTIMER0 pending source");
  const auto pending = router.checkpoint();
  require(!router.read(main, kInterruptControllerPhysical + 0x04U, 4U,
                       value, fault) &&
              value == 0xa5a5a5a5U && router.checkpoint() == pending,
          "SYSTIMER0 pending-source readback MMIO escaped its fail-closed boundary");
  require(!router.write(main, kInterruptControllerPhysical + 0x00U, 4U,
                        0x00008000U, fault) &&
              intc->systimer0_pending_source() &&
              router.checkpoint() == pending,
          "SYSTIMER0 pending-source MMIO acknowledgement mutated state");
  require(!router.write(main, kInterruptControllerPhysical + 0x00U, 2U,
                        0x00008000U, fault) &&
              intc->systimer0_pending_source() &&
              router.checkpoint() == pending,
          "SYSTIMER0 narrow MMIO acknowledgement mutated state");
  require(!router.write(main, kInterruptControllerPhysical + 0x04U, 4U,
                        0xffffffffU, fault) &&
              intc->systimer0_pending_source() &&
              router.checkpoint() == pending,
          "SYSTIMER0 pending-source read register accepted a write");
  require(intc->acknowledge_systimer0_pending_source(fault) &&
              !intc->systimer0_pending_source() &&
              router.checkpoint() != pending,
          "explicit SYSTIMER0 acknowledgement scaffold failed");
}

void nmi_ack_routing_is_explicit_and_checkpointed() {
  pcpu::CooperativeScheduler default_scheduler;
  auto default_kirk = std::make_unique<pdev::KirkDevice>(kirk_config(), default_scheduler);
  auto default_ram = std::make_unique<pmem::BootMemoryController>(0x101U);
  pmem::BootPeripherals default_router(std::move(default_kirk),
                                        std::move(default_ram));
  const auto default_router_checkpoint = default_router.checkpoint();

  pcpu::CooperativeScheduler null_scheduler;
  auto null_kirk = std::make_unique<pdev::KirkDevice>(kirk_config(), null_scheduler);
  auto null_ram = std::make_unique<pmem::BootMemoryController>(0x101U);
  pmem::BootPeripherals explicit_null(
      std::move(null_kirk), std::move(null_ram), false, false, nullptr);
  require(default_router_checkpoint == explicit_null.checkpoint(),
          "fifth-null constructor changed default composite checkpoint");

  Fixture default_fixture;
  const auto default_memory_checkpoint = default_fixture.memory->cosim_checkpoint();
  pcpu::MemoryFault fault;

  require(rejected_store(*default_fixture.memory, default_fixture.main, kNmiAck,
                         0xffffffffU, 4U, fault) &&
              fault.address == kNmiAck &&
              fault.message == "unsupported boot peripheral register",
          "unrouted NMI acknowledgement did not preserve old rejection path");
  require(default_fixture.system_control == nullptr,
          "default fixture unexpectedly routed NMI endpoint");

  Fixture routed_fixture(true);
  const auto routed_before = routed_fixture.memory->cosim_checkpoint();
  require(routed_before.control_state != default_memory_checkpoint.control_state,
          "routed NMI endpoint identity missing from composite checkpoint");
  store_word(*routed_fixture.memory, routed_fixture.main, kNmiAck, 0xffffffffU);
  require(routed_fixture.memory->cosim_checkpoint() != routed_before,
          "accepted NMI acknowledgement missing from composite checkpoint");
}

void checkpoint_identity_is_ordered_and_repeatable() {
  pcpu::CooperativeScheduler left_scheduler;
  auto left_kirk = std::make_unique<pdev::KirkDevice>(kirk_config(), left_scheduler);
  auto left_ram = std::make_unique<pmem::BootMemoryController>(0x101U);
  pmem::BootPeripherals left(std::move(left_kirk), std::move(left_ram));
  const auto first = left.checkpoint();
  require(!first.empty() && first == left.checkpoint(),
          "boot peripheral checkpoint is empty or unstable");

  pcpu::CooperativeScheduler right_scheduler;
  auto right_config = kirk_config();
  right_config.mesh_identity = "boot-peripherals-test-mesh-v2";
  auto right_kirk = std::make_unique<pdev::KirkDevice>(right_config, right_scheduler);
  auto right_ram = std::make_unique<pmem::BootMemoryController>(0x101U);
  pmem::BootPeripherals right(std::move(right_kirk), std::move(right_ram));
  require(first != right.checkpoint(),
          "KIRK endpoint identity missing from boot peripheral checkpoint");

  pcpu::CooperativeScheduler ram_scheduler;
  auto ram_kirk = std::make_unique<pdev::KirkDevice>(kirk_config(), ram_scheduler);
  auto changed_ram = std::make_unique<pmem::BootMemoryController>(0x105U);
  pmem::BootPeripherals changed(std::move(ram_kirk), std::move(changed_ram));
  require(first != changed.checkpoint(),
          "RAM endpoint identity missing from boot peripheral checkpoint");
}

void constructor_rejects_missing_endpoint() {
  bool missing_kirk = false;
  try {
    pmem::BootPeripherals invalid(nullptr,
                                  std::make_unique<pmem::BootMemoryController>(0x101U));
  } catch (const std::invalid_argument&) {
    missing_kirk = true;
  }
  require(missing_kirk, "boot router accepted missing KIRK endpoint");

  pcpu::CooperativeScheduler scheduler;
  bool missing_ram = false;
  try {
    pmem::BootPeripherals invalid(
        std::make_unique<pdev::KirkDevice>(kirk_config(), scheduler), nullptr);
  } catch (const std::invalid_argument&) {
    missing_ram = true;
  }
  require(missing_ram, "boot router accepted missing RAM endpoint");
}
}  // namespace

int main() {
  try {
    routes_ram_and_kirk_without_cross_mutation();
    rejects_unknown_addresses_widths_and_registers_without_fallback();
    machine_memory_guards_precede_router();
    nmi_ack_profile_clears_pending_latch_without_readback();
    nmi_ack_rejections_preserve_endpoint_state();
    bus_clock_profile_is_retained_qualified_and_routed();
    system_time_init_is_exact_and_fail_closed();
    system_time_functional_seed_progression_and_rejections();
    system_time_functional_clock_includes_scheduler_idle_events();
    systimer0_unknown_mode_store_is_exact_and_fail_closed();
    systimer1_poststore_read_is_exact_and_routed();
    systimer2_poststore_read_is_exact_and_routed();
    systimer3_poststore_read_is_exact_and_routed();
    interrupt_controller_readback_and_systemtime_enable_are_exact();
    interrupt_dispatch_pending_reads_preserve_masks_and_knownness();
    systimer0_pending_source_is_masked_retained_and_acknowledged();
    systimer0_pending_source_mmio_acknowledgement_stays_fail_closed();
    nmi_ack_routing_is_explicit_and_checkpointed();
    checkpoint_identity_is_ordered_and_repeatable();
    constructor_rejects_missing_endpoint();
    std::cout << "Boot peripheral routing tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "Boot peripheral routing failed: " << error.what() << '\n';
    return 1;
  }
}
