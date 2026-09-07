#include "boot_memory_controller.hpp"
#include "boot_peripherals.hpp"
#include "boot_system_control.hpp"
#include "kirk_device.hpp"
#include "machine_memory.hpp"
#include "scheduler.hpp"

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace pcpu = psprecomp::cpu;
namespace pdev = psprecomp::devices;
namespace pmem = psprecomp::memory;
using psprecomp::crypto::AesBlock;

constexpr std::uint32_t kKirk = 0xbde00000U;
constexpr std::uint32_t kRamConfiguration = 0xbc100040U;
constexpr std::uint32_t kUnknownBootPeripheral = 0xbc000000U;
constexpr std::uint32_t kNmiAck = 0xbc100004U;
constexpr std::uint32_t kNmiAckPhysical = 0x1c100004U;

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

  explicit Fixture(const bool route_nmi_ack = false) {
    auto kirk_device = std::make_unique<pdev::KirkDevice>(kirk_config(), scheduler);
    kirk = kirk_device.get();
    auto ram_controller = std::make_unique<pmem::BootMemoryController>(0x101U);
    std::unique_ptr<pmem::BootPeripherals> boot_peripherals;
    if (route_nmi_ack) {
      auto system = std::make_unique<pmem::BootSystemControl>(
          pmem::BootSystemControlProfile::ExceptionManNmiInitAck01g);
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
