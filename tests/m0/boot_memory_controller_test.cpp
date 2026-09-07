
#include "boot_memory_controller.hpp"
#include "boot_peripherals.hpp"
#include "machine_memory.hpp"

#include <array>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
namespace pcpu = psprecomp::cpu;
namespace pmem = psprecomp::memory;

constexpr std::uint32_t kCfg = 0xbc100040U;
constexpr std::uint32_t kProt0 = 0xbc000000U;
constexpr std::uint32_t kStartup30 = 0xbc000030U;
constexpr std::uint32_t kStartup44 = 0xbc000044U;
constexpr std::uint32_t kStartup48 = 0xbc000048U;
constexpr std::uint32_t kProtected = 0x08001000U;
constexpr std::uint32_t kProtectedK0 = 0x88001000U;
constexpr std::uint32_t kProtectedK1 = 0xa8001000U;
constexpr std::uint32_t kOutsideProtected = 0x08801000U;
constexpr std::uint32_t kOutsideProtectedK0 = 0x88801000U;

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

pcpu::CpuState main_kernel() {
  pcpu::CpuState state(pcpu::CoreId::Main);
  state.set_base_privilege(pcpu::PrivilegeMode::Kernel);
  return state;
}

pcpu::CpuState main_user() {
  pcpu::CpuState state(pcpu::CoreId::Main);
  state.set_base_privilege(pcpu::PrivilegeMode::User);
  return state;
}

pcpu::CpuState media_kernel() {
  pcpu::CpuState state(pcpu::CoreId::MediaEngine);
  state.set_base_privilege(pcpu::PrivilegeMode::Kernel);
  return state;
}

pmem::CacheProfile pinned_cache_profile() {
  pmem::CacheProfile profile;
  profile.media_engine_geometry_pinned = true;
  return profile;
}

class RejectingMmio final : public pmem::MmioDevice {
 public:
  bool read(const pcpu::CpuState&, std::uint32_t address, std::uint32_t,
            std::uint32_t&, pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, address, "unexpected endpoint"};
    return false;
  }

  bool write(const pcpu::CpuState&, std::uint32_t address, std::uint32_t,
             std::uint32_t, pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, address, "unexpected endpoint"};
    return false;
  }

  [[nodiscard]] std::vector<std::uint8_t> checkpoint() const override {
    return {'N', 'O', 'P'};
  }
};

std::unique_ptr<pmem::MachineMemory> memory_with_profile() {
  return std::make_unique<pmem::MachineMemory>(
      psprecomp::machine::MachineProfile::locked_01g_661(0U),
      pinned_cache_profile(),
      std::make_unique<pmem::BootMemoryController>(
          0x101U, pmem::BootMemoryProtectionProfile::MainKernelCf01g));
}

std::unique_ptr<pmem::MachineMemory> memory_with_startup_profile() {
  return std::make_unique<pmem::MachineMemory>(
      psprecomp::machine::MachineProfile::locked_01g_661(0U),
      pinned_cache_profile(),
      std::make_unique<pmem::BootMemoryController>(
          0x101U, pmem::BootMemoryProtectionProfile::MainKernelCf01g,
          pmem::BootMemoryStartupProfile::NoExtendedPartitions01g));
}

void install_word(pmem::MachineMemory& memory, const std::uint32_t address,
                  const std::uint32_t value) {
  std::vector<std::uint8_t> bytes{
      static_cast<std::uint8_t>(value),
      static_cast<std::uint8_t>(value >> 8U),
      static_cast<std::uint8_t>(value >> 16U),
      static_cast<std::uint8_t>(value >> 24U),
  };
  pcpu::MemoryFault fault;
  const int owner = 1;
  check(memory.claim_installation(&owner), "claim install");
  check(memory.install_bytes(&owner, address | 0x80000000U, bytes, fault),
        fault.message);
  check(memory.seal_installation(&owner), "seal install");
}

std::uint32_t load_word(pmem::MachineMemory& memory,
                        const pcpu::CpuState& state,
                        const std::uint32_t address) {
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;
  check(memory.load(state, address, 4U, value, fault), fault.message);
  return value;
}

bool rejected_load(pmem::MachineMemory& memory, const pcpu::CpuState& state,
                   const std::uint32_t address, std::uint32_t& value,
                   pcpu::MemoryFault& fault) {
  value = 0xfeedfaceU;
  return !memory.load(state, address, 4U, value, fault) &&
         value == 0xfeedfaceU;
}

bool rejected_store(pmem::MachineMemory& memory, const pcpu::CpuState& state,
                    const std::uint32_t address,
                    pcpu::MemoryFault& fault) {
  return !memory.store(state, address, 0xaabbccddU, 4U, fault);
}

void controller_default_identity_is_preserved() {
  pmem::BootMemoryController controller(0x101U);
  const std::vector<std::uint8_t> expected{'P', 'S', 'P', 'R', 'A', 'M', 1U,
                                           0x01U, 0x01U, 0x00U, 0x00U};
  check(controller.checkpoint() == expected,
        "default RAM controller checkpoint changed");

  auto state = main_kernel();
  pcpu::MemoryFault fault;
  std::uint32_t value = 0x12345678U;
  check(!controller.read(state, 0x1c000000U, 4U, value, fault) &&
            value == 0x12345678U,
        "default protection register remains unsupported");
}

void protection_words_program_only_main_kernel_cf_values() {
  pmem::BootMemoryController controller(
      0x101U, pmem::BootMemoryProtectionProfile::MainKernelCf01g);
  for (const auto word : controller.current_protection_words()) {
    check(word == 0xccccccccU, "initial protection word seed");
  }
  for (const auto valid : controller.protection_validity()) {
    check(valid, "initial protection word valid");
  }
  check(controller.checkpoint().size() > 11U,
        "profile checkpoint records protection table");

  auto kernel = main_kernel();
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;
  check(controller.read(kernel, 0x1c000000U, 4U, value, fault) &&
            value == 0xccccccccU,
        "kernel protection register read");
  check(controller.write(kernel, 0x1c000000U, 4U, 0xffffffffU, fault),
        fault.message);
  check(controller.current_protection_words()[0] == 0xffffffffU,
        "protection write took effect");

  auto user = main_user();
  value = 0U;
  check(!controller.read(user, 0x1c000000U, 4U, value, fault),
        "user protection read rejected");
  check(!controller.write(user, 0x1c000000U, 4U, 0xffffffffU, fault),
        "user protection write rejected");
  auto media = media_kernel();
  check(!controller.write(media, 0x1c000000U, 4U, 0xffffffffU, fault),
        "ME protection write rejected");
  kernel.ll_valid = true;
  check(!controller.write(kernel, 0x1c000000U, 4U, 0xffffffffU, fault),
        "LL protection write rejected");
  kernel.ll_valid = false;
  check(!controller.write(kernel, 0x1c000000U, 4U, 0xeeeeeeeeU, fault),
        "non C/F nibble write rejected");
  check(!controller.write(kernel, 0x1c000000U, 2U, 0xffffffffU, fault),
        "narrow protection write rejected");
}

void startup_profile_requires_protection_profile() {
  bool threw = false;
  try {
    pmem::BootMemoryController controller(
        0x101U, pmem::BootMemoryProtectionProfile::Unsupported,
        pmem::BootMemoryStartupProfile::NoExtendedPartitions01g);
    static_cast<void>(controller);
  } catch (const std::invalid_argument&) {
    threw = true;
  }
  check(threw, "startup profile requires protection profile");
}

void startup_registers_admit_only_reached_source_values() {
  pmem::BootMemoryController controller(
      0x101U, pmem::BootMemoryProtectionProfile::MainKernelCf01g,
      pmem::BootMemoryStartupProfile::NoExtendedPartitions01g);
  const std::array<std::uint32_t, 7> expected_words{
      0U, 0U, 0U, 0U, 0U, 0x01ff009fU, 0U};
  const std::array<bool, 7> expected_valid{
      true, true, true, true, true, true, false};
  check(controller.startup_profile() ==
            pmem::BootMemoryStartupProfile::NoExtendedPartitions01g,
        "startup profile getter");
  check(controller.current_startup_words() == expected_words,
        "startup profile initial word ordering");
  check(controller.startup_validity() == expected_valid,
        "startup profile initial validity ordering");
  check(controller.checkpoint().size() > 11U,
        "startup profile extends checkpoint");

  auto kernel = main_kernel();
  auto user = main_user();
  auto media = media_kernel();
  pcpu::MemoryFault fault;
  std::uint32_t value = 0xfeedfaceU;
  const auto before_unknown48 = controller.checkpoint();
  check(!controller.read(kernel, 0x1c000048U, 4U, value, fault) &&
            value == 0xfeedfaceU,
        "startup 0x48 read before source write rejected");
  check(controller.checkpoint() == before_unknown48,
        "rejected 0x48 read does not mutate validity");
  check(!controller.write(kernel, 0x1c000048U, 4U, 0U, fault),
        "startup 0x48 zero transition rejected");
  check(controller.checkpoint() == before_unknown48,
        "rejected 0x48 zero write leaves state unchanged");

  check(controller.read(kernel, 0x1c000044U, 4U, value, fault) &&
            value == 0x01ff009fU,
        "startup 0x44 initial source-compatible value");
  const auto before44 = controller.checkpoint();
  check(!controller.write(kernel, 0x1c000044U, 4U, 0x01ff00dfU, fault),
        "startup 0x44 changed value rejected");
  check(controller.checkpoint() == before44,
        "rejected 0x44 write leaves state unchanged");
  check(controller.write(kernel, 0x1c000044U, 4U, 0x01ff009fU, fault),
        fault.message);

  check(controller.read(kernel, 0x1c000030U, 4U, value, fault) && value == 0U,
        "startup 0x30 reads stage3 zero seed");
  check(controller.write(kernel, 0x1c000030U, 4U, 0U, fault),
        fault.message);
  check(!controller.write(kernel, 0x1c000030U, 4U, 1U, fault),
        "startup 0x30 nonzero write rejected");

  check(!controller.write(user, 0x1c000048U, 4U, 1U, fault),
        "startup user write rejected");
  check(!controller.write(media, 0x1c000048U, 4U, 1U, fault),
        "startup ME write rejected");
  kernel.ll_valid = true;
  check(!controller.write(kernel, 0x1c000048U, 4U, 1U, fault),
        "startup LL write rejected");
  kernel.ll_valid = false;

  check(controller.write(kernel, 0x1c000048U, 4U, 1U, fault),
        fault.message);
  check(controller.read(kernel, 0x1c000048U, 4U, value, fault) && value == 1U,
        "startup 0x48 readback after source write");
  check(controller.write(kernel, 0x1c000048U, 4U, 1U, fault),
        "startup 0x48 reassertion allowed");
  check(!controller.write(kernel, 0x1c000048U, 4U, 0U, fault),
        "startup 0x48 cannot transition back to zero");
  check(!controller.read(user, 0x1c000048U, 4U, value, fault),
        "startup user read rejected");
  check(!controller.read(kernel, 0x1c000048U, 2U, value, fault),
        "startup narrow read rejected");
  check(!controller.write(kernel, 0x1c000048U, 2U, 1U, fault),
        "startup narrow write rejected");
  check(!controller.read(kernel, 0x1c00004cU, 4U, value, fault),
        "startup neighbor remains unsupported");
}

void boot_peripherals_forward_protection_registers() {
  auto default_router = pmem::BootPeripherals(
      std::make_unique<RejectingMmio>(),
      std::make_unique<pmem::BootMemoryController>(
          0x101U, pmem::BootMemoryProtectionProfile::MainKernelCf01g));
  auto kernel = main_kernel();
  pcpu::MemoryFault fault;
  std::uint32_t value = 0xabcdef01U;
  check(!default_router.read(kernel, 0x1c000000U, 4U, value, fault) &&
            value == 0xabcdef01U &&
            fault.message == "unsupported boot peripheral register",
        "default router preserves old protection-register rejection");
  check(!default_router.read(kernel, 0x1c000030U, 4U, value, fault) &&
            fault.message == "unsupported boot peripheral register",
        "default router preserves old startup-register rejection");

  auto router = pmem::BootPeripherals(
      std::make_unique<RejectingMmio>(),
      std::make_unique<pmem::BootMemoryController>(
          0x101U, pmem::BootMemoryProtectionProfile::MainKernelCf01g),
      true);
  value = 0U;
  check(router.read(kernel, 0x1c000000U, 4U, value, fault) &&
            value == 0xccccccccU,
        "router forwards protection register reads");
  check(router.write(kernel, 0x1c000008U, 4U, 0xffffffffU, fault),
        fault.message);
  check(router.read(kernel, 0x1c000008U, 4U, value, fault) &&
            value == 0xffffffffU,
        "router forwards protection register writes");
  check(!router.read(kernel, 0x1c000010U, 4U, value, fault),
        "router still rejects unmapped RAM-controller neighbors");

  auto startup_router = pmem::BootPeripherals(
      std::make_unique<RejectingMmio>(),
      std::make_unique<pmem::BootMemoryController>(
          0x101U, pmem::BootMemoryProtectionProfile::MainKernelCf01g,
          pmem::BootMemoryStartupProfile::NoExtendedPartitions01g),
      true, true);
  check(startup_router.read(kernel, 0x1c000030U, 4U, value, fault) &&
            value == 0U,
        "router forwards startup register reads only when opted in");
  check(startup_router.write(kernel, 0x1c000048U, 4U, 1U, fault),
        fault.message);
  check(startup_router.read(kernel, 0x1c000048U, 4U, value, fault) &&
            value == 1U,
        "router forwards startup register writes only when opted in");
}

void main_kernel_cpu_accesses_survive_c_and_f_slots() {
  auto memory = memory_with_profile();
  install_word(*memory, kProtected, 0x11223344U);
  auto kernel = main_kernel();
  pcpu::MemoryFault fault;

  check(load_word(*memory, kernel, kProtectedK0) == 0x11223344U,
        "kernel read under C seed");
  check(memory->store(kernel, kProtectedK0, 0x55667788U, 4U, fault),
        fault.message);
  check(memory->cache_operation(kernel, pmem::CacheOperation::DataWriteback,
                                kProtectedK0, 4U, fault),
        fault.message);
  check((*memory).physical_ram()[kProtected - pmem::kMainRamPhysicalBase] ==
            0x88U,
        "kernel cache writeback under C seed");

  check(memory->store(kernel, kProt0, 0xffffffffU, 4U, fault), fault.message);
  check(memory->store(kernel, kProtectedK1, 0xa1b2c3d4U, 4U, fault),
        fault.message);
  check(load_word(*memory, kernel, kProtectedK1) == 0xa1b2c3d4U,
        "kernel uncached access under F slot");
}

void covered_user_me_and_dma_reject_before_mutation() {
  auto memory = memory_with_profile();
  install_word(*memory, kProtected, 0x01020304U);
  auto kernel = main_kernel();
  auto user = main_user();
  auto media = media_kernel();
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;

  check(rejected_load(*memory, user, kProtected, value, fault),
        "covered user load rejected");
  check(rejected_store(*memory, user, kProtected, fault),
        "covered user store rejected");
  check(rejected_load(*memory, media, kProtectedK0, value, fault),
        "covered ME load rejected");
  check(rejected_store(*memory, media, kProtectedK0, fault),
        "covered ME store rejected");
  check(!memory->device_dma_span_supported(kProtected, 4U, fault),
        "covered generic device DMA rejected");
  check(!memory->device_read(kProtected, 4U, value, fault),
        "covered generic device scalar read rejected");
  check(!memory->device_write(kProtected, 0x0badf00dU, 4U, fault),
        "covered generic device scalar write rejected");
  check(!memory->device_write_bytes(kProtected,
                                    std::vector<std::uint8_t>{1U, 2U, 3U, 4U},
                                    fault),
        "covered generic device byte write rejected");
  check(load_word(*memory, kernel, kProtectedK1) == 0x01020304U,
        "covered rejects leave backing unchanged");
}

void kirk_busmaster_qualifies_source_compatible_cf_covered_ram() {
  auto memory = memory_with_profile();
  install_word(*memory, kProtected, 0x11223344U);
  auto kernel = main_kernel();
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;

  check(memory->device_dma_span_supported(kProtected, 4U, fault,
                                          pmem::DeviceBusMaster::Kirk),
        fault.message);
  check(memory->device_read(kProtected, 4U, value, fault,
                            pmem::DeviceBusMaster::Kirk) &&
            value == 0x11223344U,
        "KIRK busmaster reads covered C/F RAM");
  check(memory->device_write(kProtected, 0xaabbccddU, 4U, fault,
                             pmem::DeviceBusMaster::Kirk),
        fault.message);
  check(load_word(*memory, kernel, kProtectedK1) == 0xaabbccddU,
        "KIRK busmaster scalar write updates backing");

  check(!memory->device_write_bytes(kProtected + 1U,
                                    std::vector<std::uint8_t>{0x10U, 0x20U},
                                    fault),
        "generic byte write remains rejected in covered RAM");
  check(load_word(*memory, kernel, kProtectedK1) == 0xaabbccddU,
        "rejected generic byte write is atomic");
  check(memory->device_write_bytes(kProtected + 1U,
                                   std::vector<std::uint8_t>{0x10U, 0x20U},
                                   fault, pmem::DeviceBusMaster::Kirk),
        fault.message);
  check(load_word(*memory, kernel, kProtectedK1) == 0xaa2010ddU,
        "KIRK byte write updates only selected bytes");
}

void kirk_busmaster_is_noncoherent_with_dirty_cpu_cache() {
  auto memory = memory_with_profile();
  install_word(*memory, kProtected, 0x01020304U);
  auto kernel = main_kernel();
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;

  check(memory->load(kernel, kProtectedK0, 4U, value, fault) &&
            value == 0x01020304U,
        "warm covered D-cache");
  check(memory->store(kernel, kProtectedK0, 0x55667788U, 4U, fault),
        fault.message);
  check(memory->device_write(kProtected, 0xa1b2c3d4U, 4U, fault,
                             pmem::DeviceBusMaster::Kirk),
        fault.message);
  check(memory->load(kernel, kProtectedK0, 4U, value, fault) &&
            value == 0x55667788U,
        "KIRK write does not update dirty cached CPU line");
  check(memory->load(kernel, kProtectedK1, 4U, value, fault) &&
            value == 0xa1b2c3d4U,
        "KIRK write updates backing visible through uncached kernel load");
}

void absent_profile_preserves_existing_generic_device_dma() {
  auto memory = std::make_unique<pmem::MachineMemory>(
      psprecomp::machine::MachineProfile::locked_01g_661(0U),
      pinned_cache_profile(),
      std::make_unique<pmem::BootMemoryController>(0x101U));
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;

  check(memory->device_dma_span_supported(kProtected, 4U, fault),
        fault.message);
  check(memory->device_write(kProtected, 0x10203040U, 4U, fault),
        fault.message);
  check(memory->device_read(kProtected, 4U, value, fault) &&
            value == 0x10203040U,
        "default generic device DMA remains allowed without protection profile");
  check(memory->device_dma_span_supported(kProtected, 4U, fault,
                                          pmem::DeviceBusMaster::Kirk),
        fault.message);
  check(memory->device_write(kProtected, 0x50607080U, 4U, fault,
                             pmem::DeviceBusMaster::Kirk),
        fault.message);
  check(memory->device_read(kProtected, 4U, value, fault,
                            pmem::DeviceBusMaster::Kirk) &&
            value == 0x50607080U,
        "default KIRK device DMA remains allowed without protection profile");
}

void outside_covered_span_keeps_existing_behavior() {
  auto memory = memory_with_profile();
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;
  auto user = main_user();
  auto media = media_kernel();

  check(memory->device_write(kOutsideProtected, 0x89abcdefU, 4U, fault),
        fault.message);
  check(memory->device_read(kOutsideProtected, 4U, value, fault) &&
            value == 0x89abcdefU,
        "outside covered device read/write allowed");
  check(memory->device_dma_span_supported(kOutsideProtected, 4U, fault),
        fault.message);
  check(memory->load(user, kOutsideProtected, 4U, value, fault) &&
            value == 0x89abcdefU,
        "outside covered user access unchanged");
  check(memory->load(media, kOutsideProtectedK0, 4U, value, fault),
        fault.message);
}

void vector_cache_llsc_and_compiled_paths_are_guarded() {
  auto memory = memory_with_profile();
  install_word(*memory, kProtected, 0x12345678U);
  auto kernel = main_kernel();
  auto user = main_user();
  auto media = media_kernel();
  pcpu::MemoryFault fault;

  std::array<std::uint32_t, 4> values{};
  check(!memory->load_u32x4(user, kProtected, values, fault),
        "user vector load covered rejected");
  check(!memory->store_u32x4(user, kProtected, values, fault),
        "user vector store covered rejected");
  check(!memory->load_u32x4_masked(user, kProtected, 0x1U, values, fault),
        "user masked vector load covered rejected");
  check(!memory->store_u32x4_masked(user, kProtected, 0x1U, values, fault),
        "user masked vector store covered rejected");
  check(!memory->cache_operation(user, pmem::CacheOperation::DataInvalidate,
                                 kProtected, 4U, fault),
        "user cache op covered rejected");
  check(!memory->cache_all(user, pmem::CacheOperation::DataInvalidate, fault),
        "user cache-all covered rejected");
  check(!memory->preflight_local_llsc(user, kProtected, fault),
        "user local LL/SC covered rejected");
  check(!memory->preflight_local_llsc(media, kProtectedK0, fault),
        "ME local LL/SC covered rejected");

  check(memory->preflight_local_llsc(kernel, kProtectedK0, fault),
        fault.message);
  check(memory->cache_all(kernel, pmem::CacheOperation::DataInvalidate, fault),
        fault.message);
  check(memory->cached_main_ram_span_offset(kernel, kProtectedK0, 4U)
            .has_value(),
        "kernel compiled span covered allowed");
  check(!memory->cached_main_ram_span_offset(user, kProtected, 4U).has_value(),
        "user compiled span covered rejected");
  check(!memory->cached_main_ram_span_offset(media, kProtectedK0, 4U)
             .has_value(),
        "ME compiled span covered rejected");
  check(memory->cached_main_ram_span_offset(user, kOutsideProtected, 4U)
            .has_value(),
        "outside covered compiled span unchanged");
}

void cached_lease_acquisition_rejects_unqualified_perspectives() {
  auto memory = memory_with_profile();
  install_word(*memory, kProtected, 0x01020304U);
  auto kernel = main_kernel();
  auto user = main_user();
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;
  check(memory->load(kernel, kProtectedK0, 4U, value, fault), fault.message);

  int owner = 2;
  pcpu::MemoryDispatchToken token;
  check(memory->begin_dispatch(&owner, 1U, user, token) ==
            pcpu::MemoryCapabilityStatus::Success,
        "begin user dispatch");
  pcpu::CachedLoadLease load_lease;
  check(memory->acquire_cached_load_lease(token, user, kProtected, 4U,
                                          load_lease) ==
            pcpu::MemoryCapabilityStatus::Unsupported,
        "user load lease covered unsupported");

  check(memory->release_dispatch(&owner, token) ==
            pcpu::MemoryCapabilityStatus::Success,
        "release dispatch after rejected lease");
  check(memory->begin_dispatch(&owner, 2U, kernel, token) ==
            pcpu::MemoryCapabilityStatus::Success,
        "begin kernel dispatch");
  pcpu::CachedLoadLease kernel_load;
  check(memory->acquire_cached_load_lease(token, kernel, kProtectedK0, 4U,
                                          kernel_load) ==
            pcpu::MemoryCapabilityStatus::Success,
        "kernel load lease covered allowed");
  check(memory->read_cached_load_lease(token, kernel_load, value) ==
            pcpu::MemoryCapabilityStatus::Success,
        "kernel load lease read covered allowed");
}

void protection_transition_preserves_cache_visibility_and_revokes_leases() {
  auto memory = memory_with_profile();
  install_word(*memory, kProtected, 0x24020010U);
  auto kernel = main_kernel();
  pcpu::MemoryFault fault;
  std::uint32_t instruction = 0U;
  check(memory->fetch_u32(kernel, kProtectedK0, instruction, fault) &&
            instruction == 0x24020010U, "warm I-cache");
  check(memory->store(kernel, kProtectedK0, 0x24020020U, 4U, fault), fault.message);
  int owner = 3;
  pcpu::MemoryDispatchToken token;
  pcpu::CachedLoadLease lease;
  check(memory->begin_dispatch(&owner, 1U, kernel, token) ==
            pcpu::MemoryCapabilityStatus::Success, "kernel dispatch");
  check(memory->acquire_cached_load_lease(token, kernel, kProtectedK0, 4U, lease) ==
            pcpu::MemoryCapabilityStatus::Success, "warm dirty load lease");
  check(memory->store(kernel, kProt0, 0xffffffffU, 4U, fault), fault.message);
  check(memory->read_cached_load_lease(token, lease, instruction) !=
            pcpu::MemoryCapabilityStatus::Success, "MMIO revoked prior lease");
  check(load_word(*memory, kernel, kProtectedK1) == 0x24020010U,
        "protection transition must not write back D-cache");
  check(load_word(*memory, kernel, kProtectedK0) == 0x24020020U,
        "protection transition preserves dirty D-cache");
  check(memory->fetch_u32(kernel, kProtectedK0, instruction, fault) &&
            instruction == 0x24020010U, "protection transition preserves stale I-cache");
  auto user = main_user();
  check(rejected_load(*memory, user, kProtected, instruction, fault),
        "F nibble does not qualify user cache-hit semantics");
  check(memory->cache_operation(kernel, pmem::CacheOperation::DataWriteback,
                                kProtectedK0, 4U, fault), fault.message);
  check(memory->fetch_u32(kernel, kProtectedK0, instruction, fault) &&
            instruction == 0x24020010U, "writeback alone preserves stale I-cache");
  check(memory->cache_operation(kernel, pmem::CacheOperation::InstructionInvalidate,
                                kProtectedK0, 4U, fault), fault.message);
  check(memory->fetch_u32(kernel, kProtectedK0, instruction, fault) &&
            instruction == 0x24020020U, "maintenance exposes new instruction");
}

void startup_writes_preserve_cache_and_backing_visibility() {
  auto memory = memory_with_startup_profile();
  install_word(*memory, kProtected, 0x24020010U);
  auto kernel = main_kernel();
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;

  check(memory->fetch_u32(kernel, kProtectedK0, value, fault) &&
            value == 0x24020010U,
        "warm startup I-cache preservation input");
  check(memory->store(kernel, kProtectedK0, 0x24020020U, 4U, fault),
        fault.message);
  check(!memory->load(kernel, 0x8a000000U, 4U, value, fault),
        "locked 32 MiB profile has no extended RAM before startup write");
  check(memory->store(kernel, kStartup30, 0U, 4U, fault), fault.message);
  check(memory->store(kernel, kStartup44, 0x01ff009fU, 4U, fault),
        fault.message);
  check(memory->store(kernel, kStartup48, 1U, 4U, fault), fault.message);
  check(!memory->load(kernel, 0x8a000000U, 4U, value, fault),
        "startup write does not expose extended RAM");
  check(!memory->device_read(0x0a000000U, 4U, value, fault,
                             pmem::DeviceBusMaster::Kirk),
        "startup write does not expose extended KIRK aperture");

  check(load_word(*memory, kernel, kProtectedK1) == 0x24020010U,
        "startup register writes do not write back dirty D-cache");
  check(load_word(*memory, kernel, kProtectedK0) == 0x24020020U,
        "startup register writes preserve dirty D-cache line");
  check(memory->fetch_u32(kernel, kProtectedK0, value, fault) &&
            value == 0x24020010U,
        "startup register writes preserve stale I-cache line");
}

void controller_span_bounds_and_rejection_state() {
  pmem::BootMemoryController controller(
      0x30000001U, pmem::BootMemoryProtectionProfile::MainKernelCf01g);
  auto kernel = main_kernel();
  auto user = main_user();
  pcpu::MemoryFault fault;
  const auto before = controller.checkpoint();
  for (const auto word : {0U, 0xccccccceU, 0x7fffffffU}) {
    check(!controller.write(kernel, 0x1c000008U, 4U, word, fault),
          "unqualified table value rejected");
    check(controller.checkpoint() == before, "rejected table write mutated state");
  }
  check(!controller.qualify_main_ram_cpu_access(kernel, 0xfffffffcU, 8U,
          pmem::MainRamAccessKind::CpuDataRead, fault), "wrapped CPU span rejected");
  check(!controller.qualify_main_ram_device_access(0xfffffffcU, 8U,
          pmem::DeviceBusMaster::Kirk, fault), "wrapped KIRK DMA span rejected");
  check(!controller.qualify_main_ram_cpu_access(user, 0x087ffffcU, 8U,
          pmem::MainRamAccessKind::CpuDataRead, fault), "partial covered span rejected");
  check(controller.qualify_main_ram_cpu_access(user, 0x08800000U, 4U,
          pmem::MainRamAccessKind::CpuDataRead, fault), "first outside byte unchanged");
  check(!controller.qualify_main_ram_device_access(0x087ffffcU, 8U,
          pmem::DeviceBusMaster::Generic, fault), "partial covered generic DMA rejected");
  check(controller.qualify_main_ram_device_access(0x087ffffcU, 8U,
          pmem::DeviceBusMaster::Kirk, fault), "partial covered KIRK DMA allowed by C/F slots");
}

}  // namespace

int main() {
  try {
    controller_default_identity_is_preserved();
    protection_words_program_only_main_kernel_cf_values();
    startup_profile_requires_protection_profile();
    startup_registers_admit_only_reached_source_values();
    boot_peripherals_forward_protection_registers();
    main_kernel_cpu_accesses_survive_c_and_f_slots();
    covered_user_me_and_dma_reject_before_mutation();
    kirk_busmaster_qualifies_source_compatible_cf_covered_ram();
    kirk_busmaster_is_noncoherent_with_dirty_cpu_cache();
    absent_profile_preserves_existing_generic_device_dma();
    outside_covered_span_keeps_existing_behavior();
    vector_cache_llsc_and_compiled_paths_are_guarded();
    cached_lease_acquisition_rejects_unqualified_perspectives();
    protection_transition_preserves_cache_visibility_and_revokes_leases();
    startup_writes_preserve_cache_and_backing_visibility();
    controller_span_bounds_and_rejection_state();
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
  return 0;
}
