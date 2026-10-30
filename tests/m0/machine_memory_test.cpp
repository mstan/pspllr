#include "boot_interrupt_controller.hpp"
#include "boot_memory_controller.hpp"
#include "boot_peripherals.hpp"
#include "machine_memory.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

namespace pcpu = psprecomp::cpu;
namespace pmem = psprecomp::memory;

static_assert(noexcept(std::declval<const pmem::MachineMemory&>()
                           .cached_main_ram_span_offset(
                               std::declval<const pcpu::CpuState&>(), 0U,
                               1U)),
              "cached Main RAM capability must remain noexcept");
static_assert(!std::is_copy_constructible_v<pcpu::MemoryDispatchToken> &&
                  !std::is_move_constructible_v<pcpu::MemoryDispatchToken> &&
                  !std::is_copy_constructible_v<pcpu::CachedStoreLease> &&
                  !std::is_move_constructible_v<pcpu::CachedStoreLease> &&
                  !std::is_copy_constructible_v<pcpu::CachedLoadLease> &&
                  !std::is_move_constructible_v<pcpu::CachedLoadLease> &&
                  !std::is_copy_constructible_v<pcpu::CapturedFetchTicket> &&
                  !std::is_move_constructible_v<pcpu::CapturedFetchTicket>,
              "memory authorities must remain opaque and non-copyable");

class RejectingCacheOperationDevice final : public pmem::MmioDevice {
 public:
  bool read(const pcpu::CpuState&, std::uint32_t, std::uint32_t,
            std::uint32_t&, pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, 0U, "unexpected MMIO read"};
    return false;
  }

  bool write(const pcpu::CpuState&, std::uint32_t, std::uint32_t,
             std::uint32_t, pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, 0U, "unexpected MMIO write"};
    return false;
  }

  [[nodiscard]] bool qualify_main_ram_cpu_access(
      const pcpu::CpuState&, const std::uint32_t physical_address,
      const std::uint32_t size, const pmem::MainRamAccessKind kind,
      pcpu::MemoryFault& fault) const override {
    if (kind == pmem::MainRamAccessKind::CpuCacheOperation) {
      fault = {pcpu::MemoryFaultKind::BusError, physical_address,
               "test memory controller rejects CPU cache operation"};
      return false;
    }
    static_cast<void>(size);
    fault = {};
    return true;
  }

  [[nodiscard]] std::vector<std::uint8_t> checkpoint() const override {
    return {1U};
  }
};

pcpu::CpuState interrupt_init_state() {
  pcpu::CpuState state(pcpu::CoreId::Main, 0x88000000U);
  state.interrupt_control_valid = true;
  state.interrupt_control_enabled = false;
  return state;
}

class CapabilityDefaultMemory final : public pcpu::Memory {
 public:
  bool fetch_u32(const pcpu::CpuState&, std::uint32_t, std::uint32_t&,
                 pcpu::MemoryFault&) override { return false; }
  bool load(const pcpu::CpuState&, std::uint32_t, std::uint32_t,
            std::uint32_t&, pcpu::MemoryFault&) override { return false; }
  bool store(const pcpu::CpuState&, std::uint32_t, std::uint32_t,
             std::uint32_t, pcpu::MemoryFault&) override { return false; }
  bool load_u32x4(const pcpu::CpuState&, std::uint32_t,
                  std::array<std::uint32_t, 4>&,
                  pcpu::MemoryFault&) override { return false; }
  bool store_u32x4(const pcpu::CpuState&, std::uint32_t,
                   const std::array<std::uint32_t, 4>&,
                   pcpu::MemoryFault&) override { return false; }
};

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

pmem::CacheProfile pinned_test_cache_profile() {
  pmem::CacheProfile profile;
  profile.media_engine_geometry_pinned = true;
  return profile;
}

pmem::CacheProfile cache_index_policy_profile() {
  auto profile = pinned_test_cache_profile();
  profile.main_index_writeback_invalidate_policy =
      pmem::CacheIndexWritebackInvalidatePolicy::OldestValidResident01g;
  return profile;
}

pmem::CacheProfile cache_create_dirty_profile() {
  auto profile = pinned_test_cache_profile();
  profile.main_create_dirty_policy =
      pmem::CacheCreateDirtyPolicy::RetainSelectedLine01g;
  return profile;
}

pmem::CacheProfile data_writeback_profile() {
  auto profile = pinned_test_cache_profile();
  profile.main_data_writeback =
      pmem::CacheDataWritebackPolicy::ContainingLine01g;
  return profile;
}

pmem::CacheProfile data_writeback_invalidate_profile() {
  auto profile = pinned_test_cache_profile();
  profile.main_data_writeback_invalidate =
      pmem::CacheDataWritebackInvalidatePolicy::ContainingLine01g;
  return profile;
}

pmem::CacheProfile data_writeback_invalidate_boot_scratch_profile() {
  auto profile = pinned_test_cache_profile();
  profile.main_data_writeback_invalidate =
      pmem::CacheDataWritebackInvalidatePolicy::
          ContainingLine01gWithBootDataScratchMiss;
  return profile;
}

pmem::CacheProfile data_writeback_invalidate_memlmd_buffers_profile() {
  auto profile = pinned_test_cache_profile();
  profile.main_data_writeback_invalidate =
      pmem::CacheDataWritebackInvalidatePolicy::
          ContainingLine01gWithMemlmdBuffersMiss;
  return profile;
}

pmem::CacheProfile instruction_index_policy_profile() {
  auto profile = pinned_test_cache_profile();
  profile.main_instruction_index_policy =
      pmem::CacheInstructionIndexPolicy::ZeroTagIndex01g;
  return profile;
}

pmem::CacheProfile instruction_lru_invalidate_policy_profile() {
  auto profile = pinned_test_cache_profile();
  profile.main_instruction_lru_invalidate_policy =
      pmem::CacheInstructionLruInvalidatePolicy::OldestValidResident01g;
  return profile;
}

pmem::CacheProfile instruction_hit_invalidate_policy_profile() {
  auto profile = pinned_test_cache_profile();
  profile.main_instruction_hit_invalidate_policy =
      pmem::CacheInstructionHitInvalidatePolicy::ContainingLine01g;
  return profile;
}

pmem::CacheProfile instruction_hit_invalidate_measured_offsets_policy_profile() {
  auto profile = pinned_test_cache_profile();
  profile.main_instruction_hit_invalidate_policy =
      pmem::CacheInstructionHitInvalidatePolicy::MeasuredContainingOffsets01g;
  return profile;
}

pmem::CacheProfile instruction_hit_invalidate_source_enabled_policy_profile() {
  auto profile = pinned_test_cache_profile();
  profile.main_instruction_hit_invalidate_policy =
      pmem::CacheInstructionHitInvalidatePolicy::SourceEnabledLatchContainingOffsets01g;
  return profile;
}

pmem::CacheProfile combined_cache_instruction_profile() {
  auto profile = cache_index_policy_profile();
  profile.main_instruction_index_policy =
      pmem::CacheInstructionIndexPolicy::ZeroTagIndex01g;
  return profile;
}

pmem::CacheProfile combined_data_writeback_and_index_profile() {
  auto profile = cache_index_policy_profile();
  profile.main_data_writeback =
      pmem::CacheDataWritebackPolicy::ContainingLine01g;
  return profile;
}

pmem::CacheProfile combined_instruction_lru_and_data_profile() {
  auto profile = cache_index_policy_profile();
  profile.main_instruction_lru_invalidate_policy =
      pmem::CacheInstructionLruInvalidatePolicy::OldestValidResident01g;
  return profile;
}

pcpu::CpuState zero_tag_instruction_state() {
  pcpu::CpuState state(pcpu::CoreId::Main);
  state.interrupt_control_valid = true;
  state.interrupt_control_enabled = false;
  state.cop0.config = 0x00000480U;
  state.cop0.config_valid = true;
  state.cop0.tag_lo = 0U;
  state.cop0.tag_lo_valid = true;
  state.cop0.tag_hi = 0U;
  state.cop0.tag_hi_valid = true;
  return state;
}

std::uint32_t k0_alias(const std::uint32_t physical_address) {
  return physical_address | 0x80000000U;
}

void write_device(pmem::MachineMemory& memory, const std::uint32_t address,
                  const std::uint32_t value) {
  pcpu::MemoryFault fault;
  check(memory.device_write(address, value, 4U, fault), fault.message);
}

std::uint32_t read_device(const pmem::MachineMemory& memory,
                          const std::uint32_t address) {
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;
  check(memory.device_read(address, 4U, value, fault), fault.message);
  return value;
}

std::uint32_t read_data(pmem::MachineMemory& memory,
                        const pcpu::CpuState& state,
                        const std::uint32_t address) {
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;
  check(memory.cpu_read(state, pmem::CpuReadKind::Data, address, 4U, value,
                        fault),
        fault.message);
  return value;
}

std::uint32_t fetch(pmem::MachineMemory& memory,
                    const pcpu::CpuState& state,
                    const std::uint32_t address) {
  pcpu::MemoryFault fault;
  std::uint32_t value = 0U;
  check(memory.fetch_u32(state, address, value, fault), fault.message);
  return value;
}

void cache_op(pmem::MachineMemory& memory, const pcpu::CpuState& state,
              const pmem::CacheOperation operation,
              const std::uint32_t address) {
  pcpu::MemoryFault fault;
  check(memory.cache_operation(state, operation, address, 4U, fault),
        fault.message);
}

void test_default_dispatch_capability_is_unsupported() {
  CapabilityDefaultMemory memory;
  pcpu::CpuState state(pcpu::CoreId::Main);
  pcpu::MemoryDispatchToken token;
  pcpu::CachedStoreLease lease;
  pcpu::CapturedFetchTicket fetch_ticket;
  bool fetched = true;
  std::uint32_t fetched_word = 0xa5a5a5a5U;
  pcpu::MemoryFault fetch_fault{pcpu::MemoryFaultKind::BusError, 0x1234U,
                                "sentinel"};
  pcpu::CapturedFetchOutcome fetch_outcome{
      true, 0xa5a5a5a5U, pcpu::MemoryFaultKind::BusError, 0x1234U};
  const int owner = 0;
  check(memory.begin_dispatch(&owner, 1U, state, token) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            !memory.dispatch_active(&owner, token, state) &&
            memory.acquire_cached_store_lease(token, state, 0x08000000U,
                                               4U, lease) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.commit_cached_store_lease(token, lease, 0x12345678U) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.capture_compiled_fetch(
                &owner, token, state, state.pc, fetch_ticket, fetched,
                fetched_word, fetch_fault) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            fetched && fetched_word == 0xa5a5a5a5U &&
            fetch_fault.address == 0x1234U &&
            memory.accept_captured_fetch(&owner, token, fetch_ticket, state,
                                         state.pc, fetch_outcome) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            fetch_outcome.fetched &&
            fetch_outcome.word == 0xa5a5a5a5U &&
            fetch_outcome.fault_address == 0x1234U &&
            memory.abandon_captured_fetch(&owner, fetch_ticket) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.release_dispatch(&owner, token) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.dispatch_barrier(
                pcpu::MemoryBarrierReason::ScheduledEvent) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.execute_cache_instruction(state, 0x14U, 0U, fetch_fault) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            fetch_fault.address == 0x1234U &&
            memory.preflight_local_llsc(state, 0x08000000U, fetch_fault) &&
            fetch_fault.message.empty(),
        "base Memory dispatch capability did not fail closed");
}

pmem::PostIplBootDataWindowConfig boot_data_window_config(
    const std::uint8_t salt = 0U) {
  std::vector<std::uint8_t> bytes(
      pmem::kPostIplBootDataWindowMinimumReachedExtent, 0U);
  for (std::size_t index = 0U; index < bytes.size(); ++index) {
    bytes[index] = static_cast<std::uint8_t>(index + salt);
  }
  bytes[0x200U] = 0x11U;
  bytes[0x201U] = 0x22U;
  bytes[0x202U] = 0x33U;
  bytes[0x203U] = 0x44U;
  return {std::move(bytes), "post-ipl-test-profile",
          "post-ipl-test-evidence", std::nullopt};
}

pmem::PostIplBootDataWindowConfig boot_data_window_with_a00_scratch_config(
    const std::uint8_t salt = 0U) {
  auto config = boot_data_window_config(salt);
  config.writable_scratch = pmem::PostIplBootDataScratchRangeConfig{
      pmem::kPostIplMemlmdA00ScratchOffset,
      pmem::kPostIplMemlmdA00ScratchSize,
      "post-ipl-memlmd-a00-scratch-profile",
      "uOFW memlmd hwbuff_A00 command8 input/output/cleanup lifetime"};
  return config;
}

void test_post_ipl_boot_data_window_scalar_dma_and_rejections() {
  const auto profile = psprecomp::machine::MachineProfile::locked_01g_661(
      pmem::kPostIplBootDataWindowMinimumReachedExtent);
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::MemoryFault fault;
  std::uint32_t value = 0xa5a5a5a5U;

  pmem::MachineMemory unconfigured(profile, pinned_test_cache_profile());
  check(!unconfigured.load_u32(main, 0xbfc00200U, value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            value == 0xa5a5a5a5U &&
            !unconfigured.device_read(0x1fc00200U, 4U, value, fault),
        "unconfigured post-IPL boot data window was implicitly materialized");

  pmem::MachineMemory memory(profile, pinned_test_cache_profile(),
                             boot_data_window_config(), nullptr);
  check(memory.load_u32(main, 0xbfc00200U, value, fault) &&
            value == 0x44332211U,
        "Main/kernel uncached seed read did not use post-IPL data bytes");
  value = 0xa5a5a5a5U;
  check(memory.cpu_read(main, pmem::CpuReadKind::Data, 0xbfc00201U, 1U,
                        value, fault) &&
            value == 0x22U &&
            memory.cpu_read(main, pmem::CpuReadKind::Data, 0xbfc00202U, 2U,
                            value, fault) &&
            value == 0x4433U,
        "post-IPL scalar byte/halfword reads lost byte ordering");
  check(memory.cpu_write(main, 0xbfc00220U, 0xaabbccddU, 4U, fault) &&
            memory.device_read(0x1fc00220U, 4U, value, fault) &&
            value == 0xaabbccddU &&
            memory.cpu_write(main, 0xbfc00224U, 0x00007788U, 2U, fault) &&
            memory.device_read(0x1fc00224U, 2U, value, fault) &&
            value == 0x7788U &&
            memory.cpu_write(main, 0xbfc00226U, 0x00000099U, 1U, fault) &&
            memory.device_read(0x1fc00226U, 1U, value, fault) &&
            value == 0x99U,
        "Main/kernel scalar post-IPL writes were not device visible");
  value = 0xa5a5a5a5U;
  check(!memory.cpu_read(main, pmem::CpuReadKind::Data, 0xbfc00201U, 2U,
                         value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::AddressError &&
            value == 0xa5a5a5a5U &&
            !memory.cpu_write(main, 0xbfc00202U, 0xdeadbeefU, 4U, fault) &&
            fault.kind == pcpu::MemoryFaultKind::AddressError,
        "misaligned post-IPL scalar access was accepted or changed output");
  check(memory.device_write(0x1fc00280U, 0x12345678U, 4U, fault) &&
            memory.load_u32(main, 0xbfc00280U, value, fault) &&
            value == 0x12345678U,
        "physical KIRK scratch DMA did not update CPU-visible post-IPL bytes");
  const std::vector<std::uint8_t> scratch = {0x01U, 0x02U, 0x03U, 0x04U};
  check(memory.device_write_bytes(0x1fc00340U, scratch, fault) &&
            memory.load_u32(main, 0xbfc00340U, value, fault) &&
            value == 0x04030201U,
        "byte DMA to CMD17 scratch did not preserve little-endian CPU reads");
  const auto before_dma_queries = memory.cosim_checkpoint();
  check(memory.device_dma_span_supported(0x08000100U, 0x100U, fault) &&
            memory.device_dma_span_supported(0x1fc00200U, 0x100U, fault) &&
            memory.device_dma_span_supported(0x1fc003ffU, 1U, fault) &&
            !memory.device_dma_span_supported(0x1fc003ffU, 2U, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            !memory.device_dma_span_supported(0xbfc00200U, 4U, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            !memory.device_dma_span_supported(0x04000000U, 4U, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            !memory.device_dma_span_supported(0x1de00000U, 4U, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            !memory.device_dma_span_supported(0x08000000U, 0U, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            before_dma_queries == memory.cosim_checkpoint(),
        "device DMA span query admitted aliases/MMIO/VRAM/crossings or mutated memory state");
  check(!unconfigured.device_dma_span_supported(0x1fc00200U, 4U, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError,
        "unconfigured post-IPL boot data window was admitted for physical DMA");

  const auto tail_before = read_device(memory, 0x1fc003fcU);
  const std::vector<std::uint8_t> crossing = {0xdeU, 0xadU, 0xbeU, 0xefU};
  check(!memory.device_write_bytes(0x1fc003feU, crossing, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            read_device(memory, 0x1fc003fcU) == tail_before,
        "post-IPL DMA crossing the configured extent partially mutated bytes");

  value = 0xaaaaaaaaU;
  check(!memory.fetch_u32(main, 0xbfc00200U, value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            value == 0xaaaaaaaaU,
        "post-IPL data window admitted instruction fetch");
  check(!memory.load_u32(main, 0x9fc00200U, value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError,
        "cached BootRom alias was accepted as post-IPL data");

  pcpu::CpuState user(pcpu::CoreId::Main);
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  check(!memory.load_u32(user, 0xbfc00200U, value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::AddressError,
        "user-mode K1 post-IPL data access was accepted");
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  check(!memory.load_u32(media_engine, 0xbfc00200U, value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError,
        "Media Engine post-IPL data access was accepted");

  std::array<std::uint32_t, 4> quad = {
      0xaaaaaaaaU, 0xbbbbbbbbU, 0xccccccccU, 0xddddddddU};
  const auto quad_before = quad;
  check(!memory.load_u32x4(main, 0xbfc00200U, quad, fault) &&
            quad == quad_before &&
            !memory.store_u32x4(main, 0xbfc00200U, quad, fault) &&
            !memory.load_u32x4_masked(main, 0xbfc00200U, 0x01U,
                                      quad, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            fault.message.find("masked quad") != std::string::npos &&
            quad == quad_before &&
            !memory.store_u32x4_masked(main, 0xbfc00200U, 0x01U,
                                       quad, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            fault.message.find("masked quad") != std::string::npos &&
            !memory.cache_operation(main, pmem::CacheOperation::DataWriteback,
                                    0xbfc00200U, 4U, fault),
        "post-IPL data window admitted vector/cache operations");
}

void test_post_ipl_boot_data_window_sparse_a00_knownness() {
  constexpr std::uint32_t kScratchPhysical =
      pmem::kPostIplBootDataWindowPhysicalBase +
      pmem::kPostIplMemlmdA00ScratchOffset;
  constexpr std::uint32_t kScratchK1 = 0xbfc00000U +
      pmem::kPostIplMemlmdA00ScratchOffset;
  constexpr std::uint32_t kScratchEnd =
      kScratchPhysical + pmem::kPostIplMemlmdA00ScratchSize;
  const auto profile = psprecomp::machine::MachineProfile::locked_01g_661(
      pmem::kPostIplMemlmdA00ScratchOffset +
      pmem::kPostIplMemlmdA00ScratchSize);
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::MemoryFault fault;
  std::uint32_t value = 0xfeedfaceU;

  pmem::MachineMemory memory(profile, pinned_test_cache_profile(),
                             boot_data_window_with_a00_scratch_config(),
                             nullptr);
  const auto before_unknown_dma = memory.cosim_checkpoint();
  check(!memory.device_dma_span_supported(
            kScratchPhysical, pmem::kPostIplMemlmdA00ScratchSize, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            memory.cosim_checkpoint() == before_unknown_dma,
        "unknown A00 DMA span was admitted or mutated state");
  check(memory.device_dma_span_supported(
            kScratchPhysical, pmem::kPostIplMemlmdA00ScratchSize, fault,
            pmem::DeviceBusMaster::Kirk, pmem::DeviceDmaSpanKind::Write) &&
            memory.cosim_checkpoint() == before_unknown_dma,
        "unknown A00 writable DMA span was not admitted as address capacity");

  const auto before_unknown_cpu_read = memory.cosim_checkpoint();
  check(!memory.cpu_read(main, pmem::CpuReadKind::Data, kScratchK1, 4U,
                         value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            value == 0xfeedfaceU &&
            memory.cosim_checkpoint() == before_unknown_cpu_read,
        "unknown A00 CPU read mutated state or produced fabricated bytes");

  const auto before_unknown_device_read = memory.cosim_checkpoint();
  check(!memory.device_read(kScratchPhysical, 4U, value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            value == 0xfeedfaceU &&
            memory.cosim_checkpoint() == before_unknown_device_read,
        "unknown A00 device read mutated state or produced fabricated bytes");

  check(memory.cpu_write(main, kScratchK1 + 0x14U, 0x3dU, 1U, fault),
        fault.message);
  value = 0U;
  check(memory.cpu_read(main, pmem::CpuReadKind::Data, kScratchK1 + 0x14U,
                        1U, value, fault) &&
            value == 0x3dU &&
            memory.device_read(kScratchPhysical + 0x14U, 1U, value, fault) &&
            value == 0x3dU,
        "guest A00 byte write did not initialize CPU/device-visible scratch");

  const auto after_single_byte = memory.cosim_checkpoint();
  value = 0xaaaaaaaaU;
  check(!memory.device_read(kScratchPhysical + 0x12U, 4U, value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            value == 0xaaaaaaaaU &&
            memory.cosim_checkpoint() == after_single_byte,
        "partially unknown A00 device read was not atomic");

  const std::vector<std::uint8_t> header = {0x05U, 0x00U, 0x00U, 0x00U};
  check(memory.device_write_bytes(kScratchPhysical, header, fault),
        fault.message);
  value = 0U;
  check(memory.cpu_read(main, pmem::CpuReadKind::Data, kScratchK1, 4U,
                        value, fault) &&
            value == 0x00000005U,
        "device byte write did not initialize A00 scratch knownness");

  const auto before_known_zero = memory.cosim_checkpoint();
  check(memory.cpu_write(main, kScratchK1 + 0x20U, 0U, 4U, fault),
        fault.message);
  check(memory.cosim_checkpoint() != before_known_zero,
        "known zero in A00 scratch aliased unknown zero checkpoint identity");

  const auto before_hole = memory.cosim_checkpoint();
  check(!memory.device_dma_span_supported(0x1fc00400U, 4U, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            !memory.device_dma_span_supported(
                0x1fc00400U, 4U, fault, pmem::DeviceBusMaster::Kirk,
                pmem::DeviceDmaSpanKind::Write) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            !memory.device_write(0x1fc00400U, 0x12345678U, 4U, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            memory.cosim_checkpoint() == before_hole,
        "post-IPL gap 0x400..0x9ff was exposed or mutated state");

  const auto before_out_of_range = memory.cosim_checkpoint();
  check(!memory.device_write(kScratchEnd, 0x12U, 1U, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            memory.cosim_checkpoint() == before_out_of_range,
        "A00 scratch end was not bounded atomically");

  const auto data_cache_before = memory.cosim_checkpoint().main_data_cache;
  value = 0U;
  check(!memory.cpu_read(main, pmem::CpuReadKind::Data,
                         0x9fc00000U + pmem::kPostIplMemlmdA00ScratchOffset,
                         4U, value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            memory.cosim_checkpoint().main_data_cache == data_cache_before,
        "cached A00 alias filled cache or bypassed K1-only qualification");

  check(!memory.preflight_local_llsc(main, kScratchK1, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError,
        "A00 scratch was admitted for local LL/SC");

  std::vector<std::uint8_t> full_scratch(pmem::kPostIplMemlmdA00ScratchSize,
                                         0U);
  for (std::size_t index = 0; index < full_scratch.size(); ++index) {
    full_scratch[index] = static_cast<std::uint8_t>(index);
  }
  check(memory.device_write_bytes(kScratchPhysical, full_scratch, fault) &&
            memory.device_dma_span_supported(
                kScratchPhysical, pmem::kPostIplMemlmdA00ScratchSize, fault),
        "fully initialized A00 scratch was not admitted for DMA");
}

void test_post_ipl_boot_data_window_identity_and_bounds() {
  const auto profile = psprecomp::machine::MachineProfile::locked_01g_661(
      pmem::kPostIplBootDataWindowMinimumReachedExtent);
  const auto rejects = [&](pmem::PostIplBootDataWindowConfig config) {
    try {
      pmem::MachineMemory memory(profile, pinned_test_cache_profile(),
                                 std::move(config), nullptr);
      static_cast<void>(memory);
      return false;
    } catch (const std::invalid_argument&) {
      return true;
    }
  };
  auto too_small = boot_data_window_config();
  too_small.initial_bytes.resize(
      pmem::kPostIplBootDataWindowMinimumReachedExtent - 1U);
  auto no_profile = boot_data_window_config();
  no_profile.profile_identity.clear();
  auto no_evidence = boot_data_window_config();
  no_evidence.evidence_identity.clear();
  auto too_large = boot_data_window_config();
  too_large.initial_bytes.resize(
      pmem::kPostIplBootDataWindowMaximumExtent + 1U);
  auto wrong_scratch_offset = boot_data_window_config();
  wrong_scratch_offset.writable_scratch =
      pmem::PostIplBootDataScratchRangeConfig{
          pmem::kPostIplMemlmdA00ScratchOffset - 1U,
          pmem::kPostIplMemlmdA00ScratchSize, "scratch-profile",
          "scratch-evidence"};
  auto missing_scratch_evidence = boot_data_window_config();
  missing_scratch_evidence.writable_scratch =
      pmem::PostIplBootDataScratchRangeConfig{
          pmem::kPostIplMemlmdA00ScratchOffset,
          pmem::kPostIplMemlmdA00ScratchSize, "scratch-profile", ""};
  check(rejects(std::move(too_small)) && rejects(std::move(no_profile)) &&
            rejects(std::move(no_evidence)) && rejects(std::move(too_large)) &&
            rejects(std::move(wrong_scratch_offset)) &&
            rejects(std::move(missing_scratch_evidence)),
        "invalid post-IPL boot data window identity or extent was accepted");

  const auto short_profile =
      psprecomp::machine::MachineProfile::locked_01g_661(
          pmem::kPostIplBootDataWindowMinimumReachedExtent - 1U);
  try {
    pmem::MachineMemory memory(short_profile, pinned_test_cache_profile(),
                               boot_data_window_config(), nullptr);
    static_cast<void>(memory);
    check(false, "post-IPL data exceeded profile BootRom extent");
  } catch (const std::invalid_argument&) {
  }
  const auto scratch_short_profile =
      psprecomp::machine::MachineProfile::locked_01g_661(
          pmem::kPostIplMemlmdA00ScratchOffset +
          pmem::kPostIplMemlmdA00ScratchSize - 1U);
  try {
    pmem::MachineMemory memory(
        scratch_short_profile, pinned_test_cache_profile(),
        boot_data_window_with_a00_scratch_config(), nullptr);
    static_cast<void>(memory);
    check(false, "post-IPL writable scratch exceeded profile BootRom extent");
  } catch (const std::invalid_argument&) {
  }

  pmem::MachineMemory baseline(profile, pinned_test_cache_profile(),
                               boot_data_window_config(), nullptr);
  pmem::MachineMemory same(profile, pinned_test_cache_profile(),
                           boot_data_window_config(), nullptr);
  auto different_identity = boot_data_window_config();
  different_identity.evidence_identity = "different-evidence";
  pmem::MachineMemory identity_changed(profile, pinned_test_cache_profile(),
                                       std::move(different_identity), nullptr);
  pmem::MachineMemory bytes_changed(profile, pinned_test_cache_profile(),
                                    boot_data_window_config(), nullptr);
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::MemoryFault fault;
  check(bytes_changed.cpu_write(main, 0xbfc00220U, 0x01020304U, 4U, fault),
        fault.message);
  check(baseline.cosim_checkpoint() == same.cosim_checkpoint() &&
            baseline.cosim_checkpoint() != identity_changed.cosim_checkpoint() &&
            baseline.cosim_checkpoint() != bytes_changed.cosim_checkpoint() &&
            baseline.drain_and_snapshot() == same.drain_and_snapshot() &&
            baseline.drain_and_snapshot() != bytes_changed.drain_and_snapshot(),
        "post-IPL boot data identity/current bytes were omitted from snapshots");

  const auto scratch_profile =
      psprecomp::machine::MachineProfile::locked_01g_661(
          pmem::kPostIplMemlmdA00ScratchOffset +
          pmem::kPostIplMemlmdA00ScratchSize);
  pmem::MachineMemory scratch_a(
      scratch_profile, pinned_test_cache_profile(),
      boot_data_window_with_a00_scratch_config(), nullptr);
  pmem::MachineMemory scratch_b(
      scratch_profile, pinned_test_cache_profile(),
      boot_data_window_with_a00_scratch_config(), nullptr);
  auto scratch_different_evidence = boot_data_window_with_a00_scratch_config();
  scratch_different_evidence.writable_scratch->evidence_identity =
      "different scratch evidence";
  pmem::MachineMemory scratch_identity_changed(
      scratch_profile, pinned_test_cache_profile(),
      std::move(scratch_different_evidence), nullptr);
  check(scratch_a.cosim_checkpoint() == scratch_b.cosim_checkpoint() &&
            scratch_a.cosim_checkpoint() !=
                scratch_identity_changed.cosim_checkpoint(),
        "A00 scratch provenance was omitted from checkpoint identity");
}

void test_data_alias_and_core_visibility() {
  auto profile = psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  constexpr std::uint32_t physical = pmem::kMainRamPhysicalBase + 0x100U;
  constexpr std::uint32_t cached = physical;
  constexpr std::uint32_t uncached = physical | 0x40000000U;

  write_device(memory, physical, 0x11112222U);
  check(read_data(memory, main, cached) == 0x11112222U,
        "main D-cache did not fill from physical RAM");
  write_device(memory, physical, 0x33334444U);
  check(read_data(memory, main, cached) == 0x11112222U &&
            read_data(memory, media_engine, cached) == 0x33334444U &&
            read_data(memory, main, uncached) == 0x33334444U,
        "cached/uncached or independent-core visibility diverged");

  pcpu::MemoryFault fault;
  check(memory.cpu_write(main, cached, 0x55556666U, 4U, fault),
        fault.message);
  check(read_device(memory, physical) == 0x33334444U &&
            read_data(memory, main, uncached) == 0x33334444U,
        "dirty cached store leaked into physical RAM");
  cache_op(memory, main, pmem::CacheOperation::DataWriteback, cached);
  check(read_device(memory, physical) == 0x55556666U,
        "D writeback did not update physical RAM");

  write_device(memory, physical, 0x77778888U);
  check(read_data(memory, main, cached) == 0x55556666U,
        "device write incorrectly updated a valid D-cache line");
  cache_op(memory, main, pmem::CacheOperation::DataInvalidate, cached);
  check(read_data(memory, main, cached) == 0x77778888U,
        "D invalidate did not expose the device write");

  check(memory.cpu_write(main, cached, 0x9999aaaaU, 4U, fault),
        fault.message);
  cache_op(memory, main, pmem::CacheOperation::DataInvalidate, cached);
  check(read_device(memory, physical) == 0x77778888U,
        "D invalidate accidentally wrote back a dirty line");
  check(memory.cpu_write(main, cached, 0xbbbbccccU, 4U, fault),
        fault.message);
  cache_op(memory, main, pmem::CacheOperation::DataWritebackInvalidate,
           cached);
  check(read_device(memory, physical) == 0xbbbbccccU,
        "D writeback-invalidate did not order writeback first");
}

void test_instruction_visibility_and_faults() {
  auto profile = psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  pcpu::MemoryFault fault;
  constexpr std::uint32_t physical = pmem::kMainRamPhysicalBase + 0x400U;

  write_device(memory, physical, 0x24020001U);
  check(fetch(memory, main, physical) == 0x24020001U,
        "main I-cache did not fill from physical RAM");
  write_device(memory, physical, 0x24020002U);
  check(fetch(memory, main, physical) == 0x24020001U &&
            fetch(memory, media_engine, physical) == 0x24020002U,
        "I-cache visibility was coherent across a device write or CPU");
  cache_op(memory, main, pmem::CacheOperation::InstructionInvalidate,
           physical);
  check(fetch(memory, main, physical) == 0x24020002U,
        "I invalidate did not expose the physical instruction bytes");
  const auto uncached = physical | 0x40000000U;
  write_device(memory, physical, 0x24020003U);
  check(fetch(memory, main, uncached) == 0x24020003U,
        "uncached instruction fetch did not bypass the I-cache");
  write_device(memory, physical, 0x24020004U);
  check(fetch(memory, main, uncached) == 0x24020004U,
        "uncached instruction fetch retained stale bytes");

  cache_op(memory, main, pmem::CacheOperation::InstructionInvalidate,
           physical);
  check(fetch(memory, main, physical) == 0x24020004U,
        "directed D/I split setup failed");
  check(memory.cpu_write(main, physical, 0x24020005U, 4U, fault),
        fault.message);
  cache_op(memory, main, pmem::CacheOperation::DataWriteback, physical);
  check(read_device(memory, physical) == 0x24020005U &&
            fetch(memory, main, physical) == 0x24020004U,
        "D writeback incorrectly refreshed the instruction cache");
  cache_op(memory, main, pmem::CacheOperation::InstructionInvalidate,
           physical);
  check(fetch(memory, main, physical) == 0x24020005U,
        "I invalidate did not complete D-to-I visibility");

  std::uint32_t value = 0U;
  pcpu::CpuState user(pcpu::CoreId::Main);
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  check(!memory.load_u32(user, physical | 0x80000000U, value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::AddressError,
        "user access to K0 did not fail as an address error");
  check(memory.load_u32(user, physical, value, fault) &&
            fault.message.empty(),
        "user access to KU0 main RAM was rejected or retained a stale fault");
  const auto before_rejected_store = read_device(memory, physical);
  check(!memory.store_u32(user, physical | 0x80000000U, 0xdeadbeefU,
                          fault) &&
            fault.kind == pcpu::MemoryFaultKind::AddressError &&
            read_device(memory, physical) == before_rejected_store,
        "privilege fault changed memory before rejection");
  check(!memory.load_u32(main, 0x04200000U, value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError,
        "unimplemented swizzled VRAM was not reported as a bus error");
  check(!memory.device_read(pmem::kMainRamPhysicalBase - 4U, 4U, value,
                            fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError,
        "device access below main RAM was accepted");

  pmem::MachineMemory unpinned_me(profile);
  check(!unpinned_me.load_u32(media_engine, physical, value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError,
        "default runtime silently treated the provisional ME geometry as pinned");
}

void test_vram_linear_views_and_visibility() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  pcpu::MemoryFault fault;
  constexpr std::uint32_t offset = 0x140U;
  constexpr std::uint32_t primary = pmem::kVramPhysicalBase + offset;
  constexpr std::uint32_t mirror =
      pmem::kVramLinearMirrorPhysicalBase + offset;
  constexpr std::uint32_t uncached_primary = primary | 0x40000000U;
  constexpr std::uint32_t uncached_mirror = mirror | 0x40000000U;

  check(memory.physical_vram().size() == pmem::kVramSizeBytes,
        "VRAM backing is not exactly 2 MiB");
  write_device(memory, primary, 0x11112222U);
  check(read_data(memory, main, primary) == 0x11112222U,
        "cached VRAM did not fill from its physical backing");
  write_device(memory, mirror, 0x33334444U);
  check(read_device(memory, primary) == 0x33334444U &&
            read_device(memory, mirror) == 0x33334444U &&
            read_data(memory, main, primary) == 0x11112222U &&
            read_data(memory, main, uncached_primary) == 0x33334444U &&
            read_data(memory, main, uncached_mirror) == 0x33334444U &&
            read_data(memory, media_engine, mirror) == 0x33334444U,
        "linear VRAM alias or cache/device visibility diverged");

  cache_op(memory, main, pmem::CacheOperation::DataInvalidate, mirror);
  check(read_data(memory, main, primary) == 0x33334444U,
        "linear mirror cache operation did not target canonical VRAM");
  check(memory.cpu_write(main, mirror, 0x55556666U, 4U, fault),
        fault.message);
  check(read_device(memory, primary) == 0x33334444U &&
            read_data(memory, main, primary) == 0x55556666U,
        "cached linear-mirror write bypassed or duplicated VRAM backing");
  cache_op(memory, main, pmem::CacheOperation::DataWriteback, primary);
  check(read_device(memory, primary) == 0x55556666U &&
            read_device(memory, mirror) == 0x55556666U,
        "VRAM writeback did not update both linear views");

  write_device(memory, primary, 0x24020001U);
  check(fetch(memory, main, mirror) == 0x24020001U,
        "VRAM instruction cache did not fill through the linear mirror");
  write_device(memory, mirror, 0x24020002U);
  check(fetch(memory, main, primary) == 0x24020001U,
        "VRAM device write incorrectly refreshed a valid I-cache line");
  cache_op(memory, main, pmem::CacheOperation::InstructionInvalidate,
           primary);
  check(fetch(memory, main, mirror) == 0x24020002U,
        "VRAM I-cache invalidate did not expose physical bytes");

  const std::vector<std::uint8_t> bytes = {0x10U, 0x20U, 0x30U, 0x40U};
  constexpr std::uint32_t byte_offset = 0x234U;
  check(memory.device_write_bytes(
            pmem::kVramLinearMirrorPhysicalBase + byte_offset, bytes, fault),
        fault.message);
  const auto& vram = memory.physical_vram();
  check(std::equal(bytes.begin(), bytes.end(), vram.begin() + byte_offset),
        "read-only primary VRAM view does not expose mirror writes");
}

void test_vram_rejection_boundaries_are_atomic() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::MemoryFault fault;
  std::uint32_t value = 0xa5a5a5a5U;
  constexpr std::uint32_t swizzled1 = pmem::kVramPhysicalBase +
                                      pmem::kVramSizeBytes;
  constexpr std::uint32_t swizzled3 =
      pmem::kVramLinearMirrorPhysicalBase + pmem::kVramSizeBytes;

  for (const auto address : {swizzled1, swizzled3,
                             swizzled1 | 0x40000000U,
                             swizzled3 | 0x40000000U}) {
    value = 0xa5a5a5a5U;
    check(!memory.cpu_read(main, pmem::CpuReadKind::Data, address, 4U,
                           value, fault) &&
              fault.kind == pcpu::MemoryFaultKind::BusError &&
              value == 0xa5a5a5a5U,
          "swizzled VRAM CPU view was accepted or changed load output");
    check(!memory.cpu_write(main, address, 0xdeadbeefU, 4U, fault) &&
              fault.kind == pcpu::MemoryFaultKind::BusError,
          "swizzled VRAM CPU write was accepted");
  }
  check(!memory.cache_operation(main, pmem::CacheOperation::DataWriteback,
                                swizzled1, 4U, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError,
        "swizzled VRAM cache operation was accepted");

  write_device(memory, pmem::kVramPhysicalBase + pmem::kVramSizeBytes - 4U,
               0x11223344U);
  const auto tail_before =
      read_device(memory, pmem::kVramPhysicalBase + pmem::kVramSizeBytes - 4U);
  check(!memory.device_write(
            pmem::kVramPhysicalBase + pmem::kVramSizeBytes - 2U,
            0xdeadbeefU, 4U, fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            read_device(memory, pmem::kVramPhysicalBase +
                                    pmem::kVramSizeBytes - 4U) == tail_before,
        "device write crossing into swizzled VRAM partially changed backing");
  check(!memory.device_read(swizzled1, 4U, value, fault) &&
            value == 0xa5a5a5a5U &&
            fault.kind == pcpu::MemoryFaultKind::BusError,
        "device read accepted swizzled VRAM or changed output");
  check(!memory.device_read(pmem::kVramPhysicalBase, 0U, value, fault) &&
            !memory.device_read(pmem::kVramPhysicalBase, 5U, value, fault) &&
            !memory.device_read(pmem::kVramPhysicalBase | 0x40000000U,
                                4U, value, fault) &&
            !memory.device_read(0x20000000U, 4U, value, fault),
        "invalid or virtual device VRAM ranges were accepted");

  std::array<std::uint32_t, 4> quad = {
      0xaaaaaaaaU, 0xbbbbbbbbU, 0xccccccccU, 0xddddddddU};
  const auto sentinel = quad;
  check(!memory.load_u32x4(
            main, pmem::kVramPhysicalBase + pmem::kVramSizeBytes - 8U,
            quad, fault) &&
            quad == sentinel,
        "VRAM quad crossing a view boundary was not rejected atomically");
}

void test_snapshot_includes_dirty_vram() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory baseline(profile);
  pmem::MachineMemory changed(profile);
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::MemoryFault fault;
  constexpr std::uint32_t address = pmem::kVramPhysicalBase + 0x400U;
  check(changed.cpu_write(main, address, 0x12345678U, 4U, fault),
        fault.message);
  check(changed.physical_vram()[0x400U] == 0U,
        "cached VRAM snapshot setup leaked before drain");
  const auto baseline_digest = baseline.drain_and_snapshot();
  const auto changed_digest = changed.drain_and_snapshot();
  check(baseline_digest != changed_digest &&
            changed.physical_vram()[0x400U] == 0x78U &&
            changed.physical_vram()[0x403U] == 0x12U,
        "terminal memory snapshot omitted or failed to drain VRAM");
}

void test_cross_cpu_staleness_and_dirty_eviction() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  pcpu::MemoryFault fault;
  constexpr std::uint32_t shared = pmem::kMainRamPhysicalBase + 0x1000U;
  write_device(memory, shared, 0x10101010U);
  check(read_data(memory, media_engine, shared) == 0x10101010U,
        "ME stale-line setup failed");
  check(memory.cpu_write(main, shared, 0x20202020U, 4U, fault),
        fault.message);
  cache_op(memory, main, pmem::CacheOperation::DataWriteback, shared);
  check(read_device(memory, shared) == 0x20202020U &&
            read_data(memory, media_engine, shared) == 0x10101010U,
        "Main writeback incorrectly refreshed the ME D-cache");
  cache_op(memory, media_engine, pmem::CacheOperation::DataInvalidate,
           shared);
  check(read_data(memory, media_engine, shared) == 0x20202020U,
        "ME invalidate did not expose Main's writeback");

  constexpr std::uint32_t set_stride = 128U * 64U;
  constexpr std::uint32_t first = pmem::kMainRamPhysicalBase + 0x4000U;
  constexpr std::uint32_t second = first + set_stride;
  constexpr std::uint32_t third = second + set_stride;
  check(memory.cpu_write(main, first, 0xaaaa0001U, 4U, fault) &&
            memory.cpu_write(main, second, 0xbbbb0002U, 4U, fault) &&
            memory.cpu_write(main, third, 0xcccc0003U, 4U, fault),
        "same-set dirty eviction setup failed");
  check(read_device(memory, first) == 0xaaaa0001U &&
            read_device(memory, second) == 0U &&
            read_device(memory, third) == 0U,
        "LRU dirty conflict eviction wrote back the wrong cache line");
}

void test_transactional_quad_access() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::MemoryFault fault;
  constexpr std::uint32_t address = pmem::kMainRamPhysicalBase + 0x2800U;
  const std::array<std::uint32_t, 4> written = {
      0x80000000U, 0x7fa12345U, 0x01234567U, 0xfedcba98U};
  check(memory.store_u32x4(main, address, written, fault), fault.message);
  std::array<std::uint32_t, 4> loaded{};
  check(memory.load_u32x4(main, address, loaded, fault) && loaded == written,
        "transactional cached quad did not round trip");
  check(read_device(memory, address) == 0U &&
            read_device(memory, address + 12U) == 0U,
        "cached quad store leaked to physical RAM before writeback");
  check(memory.cache_operation(main, pmem::CacheOperation::DataWriteback,
                               address, 16U, fault),
        fault.message);
  for (std::uint32_t index = 0U; index < 4U; ++index) {
    check(read_device(memory, address + index * 4U) == written[index],
          "quad cache writeback lost a lane");
  }

  const auto uncached = address | 0x40000000U;
  const std::array<std::uint32_t, 4> immediate = {
      1U, 2U, 3U, 4U};
  check(memory.store_u32x4(main, uncached, immediate, fault), fault.message);
  for (std::uint32_t index = 0U; index < 4U; ++index) {
    check(read_device(memory, address + index * 4U) == immediate[index],
          "uncached transactional quad store was not device-visible");
  }

  const auto end = pmem::kMainRamPhysicalBase +
                   profile.identity().ram_size_bytes;
  const auto crossing = end - 8U;
  write_device(memory, crossing, 0x11111111U);
  write_device(memory, crossing + 4U, 0x22222222U);
  std::array<std::uint32_t, 4> rejected_load = {
      0xaaaaaaaaU, 0xbbbbbbbbU, 0xccccccccU, 0xddddddddU};
  const auto rejected_sentinel = rejected_load;
  check(!memory.load_u32x4(main, crossing, rejected_load, fault) &&
            rejected_load == rejected_sentinel,
        "rejected quad load partially changed its output");
  check(!memory.store_u32x4(main, crossing, immediate, fault) &&
            read_device(memory, crossing) == 0x11111111U &&
            read_device(memory, crossing + 4U) == 0x22222222U,
        "rejected quad store partially changed memory");
}

void test_transactional_masked_quad_access() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::MemoryFault fault;
  constexpr std::uint32_t address = pmem::kMainRamPhysicalBase + 0x2c00U;
  for (std::uint32_t lane = 0U; lane < 4U; ++lane) {
    write_device(memory, address + lane * 4U, 0x11000000U | lane);
  }

  std::array<std::uint32_t, 4> loaded{
      0xa0a0a0a0U, 0xb0b0b0b0U, 0xc0c0c0c0U, 0xd0d0d0d0U};
  check(memory.load_u32x4_masked(main, address, 0x06U, loaded, fault) &&
            loaded[0] == 0xa0a0a0a0U &&
            loaded[1] == 0x11000001U &&
            loaded[2] == 0x11000002U &&
            loaded[3] == 0xd0d0d0d0U,
        "masked cached quad load changed unselected output words");

  const std::array<std::uint32_t, 4> cached_values{
      0x22000000U, 0x22000001U, 0x22000002U, 0x22000003U};
  check(memory.store_u32x4_masked(
            main, address, 0x09U, cached_values, fault) &&
            read_data(memory, main, address) == 0x22000000U &&
            read_data(memory, main, address + 4U) == 0x11000001U &&
            read_data(memory, main, address + 8U) == 0x11000002U &&
            read_data(memory, main, address + 12U) == 0x22000003U,
        "masked cached quad store changed an unselected word");
  check(read_device(memory, address) == 0x11000000U &&
            read_device(memory, address + 12U) == 0x11000003U,
        "masked cached quad store bypassed the data cache");
  check(memory.cache_operation(main, pmem::CacheOperation::DataWriteback,
                               address, 16U, fault),
        fault.message);
  check(read_device(memory, address) == 0x22000000U &&
            read_device(memory, address + 4U) == 0x11000001U &&
            read_device(memory, address + 8U) == 0x11000002U &&
            read_device(memory, address + 12U) == 0x22000003U,
        "masked cached quad writeback lost selection boundaries");

  const auto uncached = address | 0x40000000U;
  const std::array<std::uint32_t, 4> uncached_values{
      0x33000000U, 0x33000001U, 0x33000002U, 0x33000003U};
  check(memory.store_u32x4_masked(
            main, uncached, 0x06U, uncached_values, fault) &&
            read_device(memory, address) == 0x22000000U &&
            read_device(memory, address + 4U) == 0x33000001U &&
            read_device(memory, address + 8U) == 0x33000002U &&
            read_device(memory, address + 12U) == 0x22000003U,
        "masked uncached quad store was not immediate or stayed selected");
  std::array<std::uint32_t, 4> uncached_load{
      0x44000000U, 0x44000001U, 0x44000002U, 0x44000003U};
  check(memory.load_u32x4_masked(
            main, uncached, 0x09U, uncached_load, fault) &&
            uncached_load[0] == 0x22000000U &&
            uncached_load[1] == 0x44000001U &&
            uncached_load[2] == 0x44000002U &&
            uncached_load[3] == 0x22000003U,
        "masked uncached quad load changed unselected output words");

  const auto rejected_load = uncached_load;
  check(!memory.load_u32x4_masked(
            main, address + 4U, 0x01U, uncached_load, fault) &&
            uncached_load == rejected_load &&
            !memory.load_u32x4_masked(
                main, address, 0x00U, uncached_load, fault) &&
            uncached_load == rejected_load &&
            !memory.load_u32x4_masked(
                main, address, 0x10U, uncached_load, fault) &&
            uncached_load == rejected_load,
        "invalid masked quad load changed its output or was accepted");
  const auto before_invalid_store = std::array<std::uint32_t, 4>{
      read_device(memory, address), read_device(memory, address + 4U),
      read_device(memory, address + 8U), read_device(memory, address + 12U)};
  check(!memory.store_u32x4_masked(
            main, address + 4U, 0x01U, cached_values, fault) &&
            !memory.store_u32x4_masked(
                main, address, 0x00U, cached_values, fault) &&
            !memory.store_u32x4_masked(
                main, address, 0x10U, cached_values, fault) &&
            read_device(memory, address) == before_invalid_store[0] &&
            read_device(memory, address + 4U) == before_invalid_store[1] &&
            read_device(memory, address + 8U) == before_invalid_store[2] &&
            read_device(memory, address + 12U) == before_invalid_store[3],
        "invalid masked quad store changed memory or was accepted");

  const auto end = pmem::kMainRamPhysicalBase +
                   profile.identity().ram_size_bytes;
  std::array<std::uint32_t, 4> rejected_span{
      0x66000000U, 0x66000001U, 0x66000002U, 0x66000003U};
  const auto rejected_span_sentinel = rejected_span;
  check(!memory.load_u32x4_masked(
            main, end, 0x03U, rejected_span, fault) &&
            rejected_span == rejected_span_sentinel &&
            !memory.store_u32x4_masked(
                main, end, 0x03U, cached_values, fault),
        "unmapped masked quad span was accepted or partially returned");
}

void test_geometry_rejected_before_allocation() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  const auto rejected = [&](const pmem::CacheGeometry geometry) {
    pmem::CacheProfile caches;
    caches.main_cpu = geometry;
    try {
      pmem::MachineMemory memory(profile, caches);
      static_cast<void>(memory);
      return false;
    } catch (const std::invalid_argument&) {
      return true;
    }
  };
  check(rejected({0U, 128U, 2U}) && rejected({48U, 128U, 2U}) &&
            rejected({64U, 0U, 2U}) &&
            rejected({64U, 4097U, 1U}) &&
            rejected({64U, std::numeric_limits<std::size_t>::max(), 2U}) &&
            rejected({64U, 128U, std::numeric_limits<std::size_t>::max()}),
        "invalid cache geometry reached allocation or was accepted");
}

void test_cached_main_ram_classification_capability() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory unpinned(profile);
  pmem::MachineMemory pinned(profile, pinned_test_cache_profile());
  constexpr std::uint32_t ku0 = pmem::kMainRamPhysicalBase + 0x1234U;
  constexpr std::uint32_t k0 = ku0 | 0x80000000U;
  constexpr std::uint32_t ku1 = ku0 | 0x40000000U;
  constexpr std::uint32_t k1 = ku0 | 0xA0000000U;

  pcpu::CpuState user(pcpu::CoreId::Main);
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  pcpu::CpuState kernel(pcpu::CoreId::Main);
  const auto offset = std::optional<std::uint32_t>{0x1234U};
  check(unpinned.cached_main_ram_span_offset(user, ku0, 1U) == offset &&
            unpinned.cached_main_ram_span_offset(user, ku0, 2U) == offset &&
            unpinned.cached_main_ram_span_offset(user, ku0, 4U) == offset &&
            unpinned.cached_main_ram_span_offset(user, ku0, 64U) == offset &&
            unpinned.cached_main_ram_span_offset(kernel, ku0, 4U) == offset &&
            unpinned.cached_main_ram_span_offset(kernel, k0, 4U) == offset,
        "authoritative KU0/K0 cached Main RAM aliases diverged");
  check(!unpinned.cached_main_ram_span_offset(user, k0, 4U).has_value() &&
            !unpinned.cached_main_ram_span_offset(user, ku1, 4U).has_value() &&
            !unpinned.cached_main_ram_span_offset(kernel, k1, 4U).has_value(),
        "user K0 or uncached aliases gained fast-path eligibility");

  for (const auto address :
       std::array<std::uint32_t, 8>{{0x00010000U, 0x04000000U,
                                    0x04400000U, 0x1C000000U,
                                    0x1FC00000U, 0x28000000U,
                                    0x68000000U, 0xC8000000U}}) {
    check(!unpinned.cached_main_ram_span_offset(kernel, address, 4U)
               .has_value(),
          "non-RAM or unsupported region gained fast-path eligibility");
  }
  check(unpinned.cached_main_ram_span_offset(
            user, pmem::kMainRamPhysicalBase, 1U) == 0U &&
            unpinned.cached_main_ram_span_offset(user, 0x09FFFFFFU, 1U) ==
                0x01FFFFFFU &&
            unpinned.cached_main_ram_span_offset(user, 0x09FFFFFCU, 4U) ==
                0x01FFFFFCU &&
            !unpinned.cached_main_ram_span_offset(user, ku0, 0U).has_value() &&
            !unpinned.cached_main_ram_span_offset(user, 0x09FFFFFFU, 2U)
                 .has_value() &&
            !unpinned.cached_main_ram_span_offset(kernel, 0xFFFFFFFFU, 2U)
                 .has_value(),
        "cached Main RAM boundary or wrap classification diverged");

  for (const auto raw_ksu : {1U, 3U}) {
    pcpu::CpuState invalid(pcpu::CoreId::Main);
    invalid.cop0.status = raw_ksu << 3U;
    check(!invalid.effective_privilege().has_value() &&
              !unpinned.cached_main_ram_span_offset(invalid, ku0, 4U)
                   .has_value() &&
              !unpinned.cached_main_ram_span_offset(invalid, k0, 4U)
                   .has_value(),
          "unsupported KSU gained classification eligibility");
  }
  pcpu::CpuState exl(pcpu::CoreId::Main);
  exl.cop0.status = (1U << 3U) | (1U << 1U);
  pcpu::CpuState erl(pcpu::CoreId::Main);
  erl.set_base_privilege(pcpu::PrivilegeMode::User);
  erl.cop0.status |= 1U << 2U;
  check(exl.effective_privilege() == pcpu::PrivilegeMode::Kernel &&
            erl.effective_privilege() == pcpu::PrivilegeMode::Kernel &&
            unpinned.cached_main_ram_span_offset(exl, k0, 4U) == offset &&
            unpinned.cached_main_ram_span_offset(erl, k0, 4U) == offset,
        "EXL/ERL did not authoritatively elevate classification to Kernel");

  pcpu::CpuState me(pcpu::CoreId::MediaEngine);
  check(!unpinned.cached_main_ram_span_offset(me, ku0, 4U).has_value() &&
            !unpinned.cached_main_ram_span_offset(me, k0, 4U).has_value() &&
            pinned.cached_main_ram_span_offset(me, ku0, 4U) == offset &&
            pinned.cached_main_ram_span_offset(me, k0, 4U) == offset,
        "ME classification ignored its pinned cache-profile gate");
  for (const auto raw_core : {2U, 255U}) {
    pcpu::CpuState invalid(static_cast<pcpu::CoreId>(raw_core));
    check(!unpinned.cached_main_ram_span_offset(invalid, ku0, 4U)
               .has_value() &&
              !pinned.cached_main_ram_span_offset(invalid, k0, 4U)
                   .has_value(),
          "unknown CPU core gained classification eligibility");
  }

  const auto ram_before = unpinned.physical_ram();
  const auto vram_before = unpinned.physical_vram();
  const int installation_owner = 0;
  check(unpinned.claim_installation(&installation_owner),
        "classification incorrectly counted as runtime memory access");
  unpinned.abandon_installation(&installation_owner);
  check(unpinned.physical_ram() == ram_before &&
            unpinned.physical_vram() == vram_before,
        "classification changed authoritative physical backing");
}

void test_cached_store_dispatch_lease() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  pmem::MachineMemory foreign(profile, pinned_test_cache_profile());
  pcpu::CpuState main(pcpu::CoreId::Main);
  constexpr std::uint32_t address = pmem::kMainRamPhysicalBase + 0x5000U;
  constexpr std::uint32_t set_stride = 128U * 64U;
  const int owner = 0;
  const int other_owner = 0;

  write_device(memory, address, 0x11223344U);
  check(read_data(memory, main, address) == 0x11223344U,
        "lease setup did not prime the D-cache line");

  pcpu::MemoryDispatchToken token;
  pcpu::MemoryDispatchToken busy_token;
  pcpu::MemoryDispatchToken forged_token;
  check(memory.begin_dispatch(&owner, 1U, main, token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.dispatch_active(&owner, token, main) &&
            !memory.dispatch_active(&other_owner, token, main) &&
            memory.begin_dispatch(&other_owner, 2U, main, busy_token) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.release_dispatch(&owner, forged_token) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.dispatch_active(&owner, token, main),
        "dispatch owner, busy, or forged-token checks diverged");

  pcpu::CachedStoreLease lease;
  check(memory.acquire_cached_store_lease(token, main, address, 4U, lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            foreign.commit_cached_store_lease(token, lease, 0xdeadbeefU) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.commit_cached_store_lease(token, lease, 0xa1b2c3d4U) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_store_lease(token, main, address + 4U, 4U,
                                               lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.commit_cached_store_lease(token, lease, 0x55667788U) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_store_lease(token, main, address + 64U,
                                               4U, lease) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.commit_cached_store_lease(token, lease, 0xdeadbeefU) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.dispatch_active(&owner, token, main) &&
            read_data(memory, main, address) == 0xa1b2c3d4U &&
            read_data(memory, main, address + 4U) == 0x55667788U,
        "lease was not exact, same-line reusable, or cross-line fail-closed");
  check(read_device(memory, address) == 0x11223344U,
        "lease commit bypassed the authoritative dirty D-cache line");
  check(!memory.dispatch_active(&owner, token, main),
        "device read did not revoke compiled dispatch");
  cache_op(memory, main, pmem::CacheOperation::DataWriteback, address);
  check(read_device(memory, address) == 0xa1b2c3d4U,
        "lease commit did not survive authoritative D-cache writeback");

  pcpu::MemoryDispatchToken second;
  check(memory.begin_dispatch(&owner, 1U, main, second) ==
            pcpu::MemoryCapabilityStatus::Success,
        "a new runtime could not start its nonzero invocation generation");
  pcpu::CachedStoreLease released;
  check(memory.acquire_cached_store_lease(second, main, address, 4U,
                                           released) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.release_dispatch(&owner, second) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.commit_cached_store_lease(second, released,
                                              0x55667788U) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            read_data(memory, main, address) == 0xa1b2c3d4U,
        "release did not consume the outstanding lease atomically");

  // A hit-only miss must neither fill nor evict. Keep two same-set lines
  // resident, reject a third, then prove the first still qualifies.
  const auto second_address = address + set_stride;
  const auto miss_address = second_address + set_stride;
  check(read_data(memory, main, second_address) == 0U,
        "same-set lease miss setup failed");
  pcpu::MemoryDispatchToken hit_only;
  check(memory.begin_dispatch(&owner, 3U, main, hit_only) ==
            pcpu::MemoryCapabilityStatus::Success,
        "hit-only dispatch setup failed");
  pcpu::CachedStoreLease untouched;
  check(memory.acquire_cached_store_lease(hit_only, main, miss_address, 4U,
                                           untouched) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.acquire_cached_store_lease(hit_only, main, address, 4U,
                                               untouched) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.release_dispatch(&owner, hit_only) ==
                pcpu::MemoryCapabilityStatus::Success,
        "lease miss filled, evicted, or mutated replacement state");

  // Ordinary CPU traffic is not an implicit barrier, but replacement changes
  // the set identity generation and must stale the outstanding authority.
  pcpu::MemoryDispatchToken conflict;
  pcpu::CachedStoreLease stale;
  check(memory.begin_dispatch(&owner, 4U, main, conflict) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_store_lease(conflict, main, address, 4U,
                                               stale) ==
                pcpu::MemoryCapabilityStatus::Success &&
            read_data(memory, main, miss_address) == 0U &&
            memory.dispatch_active(&owner, conflict, main) &&
            memory.commit_cached_store_lease(conflict, stale,
                                              0x99999999U) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.release_dispatch(&owner, conflict) ==
                pcpu::MemoryCapabilityStatus::Success,
        "conflict replacement did not stale its outstanding lease");
}

void test_cached_load_dispatch_lease() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  pmem::MachineMemory foreign(profile, pinned_test_cache_profile());
  pcpu::CpuState main(pcpu::CoreId::Main);
  constexpr std::uint32_t address = pmem::kMainRamPhysicalBase + 0x5400U;
  constexpr std::uint32_t set_stride = 128U * 64U;
  constexpr std::uint32_t conflict = address + set_stride * 2U;
  const int owner = 0;
  write_device(memory, address, 0x11223344U);
  write_device(memory, address + 4U, 0x55667788U);
  check(read_data(memory, main, address) == 0x11223344U,
        "load lease setup did not prime the D-cache line");
  check(read_data(memory, main, address + set_stride) == 0U,
        "load lease setup did not fill the second set way");

  pcpu::MemoryDispatchToken token;
  pcpu::CachedLoadLease lease;
  std::uint32_t value = 0xa5a5a5a5U;
  check(memory.begin_dispatch(&owner, 1U, main, token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_load_lease(token, main, address, 4U,
                                             lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            foreign.read_cached_load_lease(token, lease, value) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            value == 0xa5a5a5a5U &&
            memory.read_cached_load_lease(token, lease, value) ==
                pcpu::MemoryCapabilityStatus::Success &&
            value == 0x11223344U &&
            memory.acquire_cached_load_lease(token, main, address + 4U, 4U,
                                             lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.read_cached_load_lease(token, lease, value) ==
                pcpu::MemoryCapabilityStatus::Success &&
            value == 0x55667788U,
        "load lease did not bind exact same-line hits or preserve output");

  // A retained proof is tied to the original opaque object.  Substituting a
  // fresh object is forged authority, not a shape that may generic-fallback.
  pcpu::CachedLoadLease substituted;
  check(memory.acquire_cached_load_lease(token, main, address + 8U, 4U,
                                         substituted) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.acquire_cached_load_lease(token, main, address + 64U, 4U,
                                             lease) ==
                pcpu::MemoryCapabilityStatus::Unsupported,
        "substituted retained load authority did not fail closed atomically");

  // Compare an exact retained-read prefix to the same prefix followed by a
  // substituted object.  Capability state is intentionally unobservable, so
  // release both dispatches before comparing every cache/physical byte.
  pmem::MachineMemory baseline(profile, pinned_test_cache_profile());
  pmem::MachineMemory forged(profile, pinned_test_cache_profile());
  for (auto* candidate : {&baseline, &forged}) {
    write_device(*candidate, address, 0x11223344U);
    check(read_data(*candidate, main, address) == 0x11223344U,
          "substitution comparison did not prime its D-cache line");
  }
  pcpu::MemoryDispatchToken baseline_token;
  pcpu::MemoryDispatchToken forged_token;
  pcpu::CachedLoadLease baseline_lease;
  pcpu::CachedLoadLease forged_lease;
  pcpu::CachedLoadLease substituted_lease;
  std::uint32_t baseline_value = 0U;
  std::uint32_t forged_value = 0U;
  check(baseline.begin_dispatch(&owner, 1U, main, baseline_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            forged.begin_dispatch(&owner, 1U, main, forged_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            baseline.acquire_cached_load_lease(baseline_token, main, address,
                                               4U, baseline_lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            forged.acquire_cached_load_lease(forged_token, main, address, 4U,
                                             forged_lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            baseline.read_cached_load_lease(baseline_token, baseline_lease,
                                            baseline_value) ==
                pcpu::MemoryCapabilityStatus::Success &&
            forged.read_cached_load_lease(forged_token, forged_lease,
                                          forged_value) ==
                pcpu::MemoryCapabilityStatus::Success &&
            baseline_value == forged_value &&
            forged.acquire_cached_load_lease(forged_token, main, address,
                                             4U, substituted_lease) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            baseline.release_dispatch(&owner, baseline_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            forged.release_dispatch(&owner, forged_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            baseline.cosim_checkpoint() == forged.cosim_checkpoint(),
        "substituted authority changed a value or cache checkpoint");

  // Replacement changes the exact set generation, so a prepared read must
  // reject before exposing a value.  A barrier must do the same.
  check(memory.acquire_cached_load_lease(token, main, address, 4U, lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            read_data(memory, main, conflict) == 0U &&
            memory.read_cached_load_lease(token, lease, value) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.dispatch_barrier(pcpu::MemoryBarrierReason::ScheduledEvent) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.read_cached_load_lease(token, lease, value) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "stale or event-revoked load lease exposed a value");
  pcpu::MemoryDispatchToken cache_token;
  pcpu::MemoryDispatchToken interrupt_token;
  pcpu::MemoryFault cache_fault;
  check(memory.begin_dispatch(&owner, 3U, main, cache_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_load_lease(cache_token, main, address, 4U,
                                             lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.cache_operation(main, pmem::CacheOperation::DataInvalidate,
                                   address, 4U, cache_fault) &&
            memory.read_cached_load_lease(cache_token, lease, value) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.begin_dispatch(&owner, 4U, main, interrupt_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_load_lease(interrupt_token, main, address,
                                             4U, lease) ==
                pcpu::MemoryCapabilityStatus::Unsupported,
        "cache operation did not revoke the exact load lease");
  // The invalidation made the resident proof unsupported.  Re-prime and
  // separately assert that interrupt admission consumes a valid authority.
  check(read_data(memory, main, address) == 0x11223344U &&
            memory.acquire_cached_load_lease(interrupt_token, main, address,
                                             4U, lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.dispatch_barrier(
                pcpu::MemoryBarrierReason::InterruptAdmission) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.read_cached_load_lease(interrupt_token, lease, value) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "interrupt admission did not revoke the exact load lease");

  // Store and load proofs are deliberately distinct.  Crossing the kinds is
  // a generic fallback, never a terminal outcome or a reinterpretation of
  // write authority as read authority.
  pcpu::MemoryDispatchToken mixed;
  pcpu::CachedStoreLease store;
  pcpu::MemoryFault mixed_fault;
  check(memory.begin_dispatch(&owner, 2U, main, mixed) ==
            pcpu::MemoryCapabilityStatus::Success,
        "mixed store/load dispatch begin failed");
  check(memory.acquire_cached_store_lease(mixed, main, address, 4U, store) ==
            pcpu::MemoryCapabilityStatus::Success,
        "mixed store/load initial store authorization failed");
  check(memory.commit_cached_store_lease(mixed, store, 0xa1b2c3d4U) ==
            pcpu::MemoryCapabilityStatus::Success,
        "mixed store/load initial store commit failed");
  check(memory.acquire_cached_load_lease(mixed, main, address, 4U, lease) ==
            pcpu::MemoryCapabilityStatus::Unsupported,
        "mixed store/load did not fall back from retained store proof");
  check(memory.load(main, address, 4U, value, mixed_fault) &&
            value == 0xa1b2c3d4U,
        "mixed store/load generic load lost the committed value");
  check(memory.acquire_cached_store_lease(mixed, main, address + 4U, 4U,
                                          store) ==
            pcpu::MemoryCapabilityStatus::Success,
        "mixed store/load final store authorization failed");
  check(memory.commit_cached_store_lease(mixed, store, 0x778899aaU) ==
            pcpu::MemoryCapabilityStatus::Success &&
            read_data(memory, main, address + 4U) == 0x778899aaU &&
            memory.release_dispatch(&owner, mixed) ==
                pcpu::MemoryCapabilityStatus::Success,
        "mixed store/load final store did not commit exactly");

  pcpu::MemoryDispatchToken reverse_mixed;
  check(memory.begin_dispatch(&owner, 5U, main, reverse_mixed) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_load_lease(reverse_mixed, main, address, 4U,
                                             lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.read_cached_load_lease(reverse_mixed, lease, value) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_store_lease(reverse_mixed, main, address,
                                              4U, store) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.store(main, address, 0x33445566U, 4U, mixed_fault) &&
            read_data(memory, main, address) == 0x33445566U &&
            memory.release_dispatch(&owner, reverse_mixed) ==
                pcpu::MemoryCapabilityStatus::Success,
        "reverse mixed load/store transition was not a safe generic fallback");
}

void test_captured_fetch_ticket_is_exact_and_one_shot() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  pmem::MachineMemory foreign(profile, pinned_test_cache_profile());
  constexpr std::uint32_t address = pmem::kMainRamPhysicalBase + 0x5800U;
  constexpr std::uint32_t actual = 0x2402002aU;
  pcpu::CpuState state(pcpu::CoreId::Main, address);
  const int owner = 0;
  const int other_owner = 0;
  write_device(memory, address, actual);
  check(read_data(memory, state, address) == actual,
        "captured-fetch lease setup did not prime D-cache");

  pcpu::MemoryDispatchToken leased_token;
  pcpu::CachedStoreLease outstanding_lease;
  pcpu::CapturedFetchTicket lease_rejected_ticket;
  bool lease_rejected_fetched = true;
  std::uint32_t lease_rejected_word = 0xa5a5a5a5U;
  pcpu::MemoryFault lease_rejected_fault{
      pcpu::MemoryFaultKind::BusError, 0x1234U, "sentinel"};
  check(memory.begin_dispatch(&owner, 6U, state, leased_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_store_lease(leased_token, state, address,
                                               4U, outstanding_lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.capture_compiled_fetch(
                &owner, leased_token, state, address, lease_rejected_ticket,
                lease_rejected_fetched, lease_rejected_word,
                lease_rejected_fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            lease_rejected_fetched &&
            lease_rejected_word == 0xa5a5a5a5U &&
            lease_rejected_fault.address == 0x1234U &&
            memory.release_dispatch(&owner, leased_token) ==
                pcpu::MemoryCapabilityStatus::Success,
        "uncommitted store lease did not reject fetch capture untouched");

  pcpu::MemoryDispatchToken token;
  pcpu::CapturedFetchTicket ticket;
  bool fetched = false;
  std::uint32_t word = 0U;
  pcpu::MemoryFault fault;
  check(memory.begin_dispatch(&owner, 7U, state, token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.capture_compiled_fetch(&owner, token, state, address,
                                          ticket, fetched, word, fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            fetched && word == actual &&
            memory.begin_dispatch(&other_owner, 8U, state, token) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "captured fetch did not bind one ordinary fetch to its dispatch");

  pcpu::CpuState stale = state;
  stale.gpr[2] = 1U;
  const pcpu::CpuState identical_clone = state;
  pcpu::CpuState stale_provenance = state;
  ++stale_provenance.provenance.instruction_visibility_epoch;
  pcpu::MemoryDispatchToken wrong_token;
  pcpu::CapturedFetchOutcome untouched{
      false, 0xa5a5a5a5U, pcpu::MemoryFaultKind::BusError, 0x1234U};
  check(memory.accept_captured_fetch(&other_owner, token, ticket, state,
                                     address, untouched) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.accept_captured_fetch(&owner, wrong_token, ticket, state,
                                         address, untouched) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.accept_captured_fetch(&owner, token, ticket,
                                         identical_clone, address,
                                         untouched) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.accept_captured_fetch(&owner, token, ticket, state,
                                         address + 4U, untouched) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.accept_captured_fetch(&owner, token, ticket, stale,
                                         address, untouched) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.accept_captured_fetch(&owner, token, ticket,
                                         stale_provenance, address,
                                         untouched) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            foreign.accept_captured_fetch(&owner, token, ticket, state,
                                           address, untouched) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            !untouched.fetched && untouched.word == 0xa5a5a5a5U &&
            untouched.fault_address == 0x1234U &&
            memory.dispatch_active(&owner, token, state),
        "rejected captured-fetch accept was not atomic");
  check(memory.accept_captured_fetch(&owner, token, ticket, state, address,
                                     untouched) ==
                pcpu::MemoryCapabilityStatus::Success &&
            untouched.fetched && untouched.word == actual &&
            !memory.dispatch_active(&owner, token, state),
        "exact captured-fetch accept did not atomically release dispatch");
  untouched = {false, 0x5a5a5a5aU, pcpu::MemoryFaultKind::AddressError,
               0x5678U};
  check(memory.accept_captured_fetch(&owner, token, ticket, state, address,
                                     untouched) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            !untouched.fetched && untouched.word == 0x5a5a5a5aU &&
            untouched.fault_address == 0x5678U,
        "captured fetch was accepted twice");

  pcpu::MemoryDispatchToken revoked_token;
  pcpu::CapturedFetchTicket revoked_ticket;
  check(memory.begin_dispatch(&owner, 9U, state, revoked_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.capture_compiled_fetch(&owner, revoked_token, state,
                                          address, revoked_ticket, fetched,
                                          word, fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.fetch_u32(state, address, word, fault) &&
            memory.accept_captured_fetch(&owner, revoked_token,
                                         revoked_ticket, state, address,
                                         untouched) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.dispatch_active(&owner, revoked_token, state) &&
            memory.release_dispatch(&owner, revoked_token) ==
                pcpu::MemoryCapabilityStatus::Success,
        "ordinary CPU access did not revoke only the speculative fetch");

  pcpu::MemoryDispatchToken abandoned_token;
  pcpu::CapturedFetchTicket abandoned_ticket;
  check(memory.begin_dispatch(&owner, 10U, state, abandoned_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.capture_compiled_fetch(&owner, abandoned_token, state,
                                          address, abandoned_ticket, fetched,
                                          word, fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.abandon_captured_fetch(&owner, abandoned_ticket) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.release_dispatch(&owner, abandoned_token) ==
                pcpu::MemoryCapabilityStatus::Success,
        "generic captured-fetch abandonment retained authority");

  pcpu::MemoryDispatchToken barrier_token;
  pcpu::CapturedFetchTicket barrier_ticket;
  check(memory.begin_dispatch(&owner, 11U, state, barrier_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.capture_compiled_fetch(&owner, barrier_token, state,
                                          address, barrier_ticket, fetched,
                                          word, fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.dispatch_barrier(
                pcpu::MemoryBarrierReason::ScheduledEvent) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.accept_captured_fetch(&owner, barrier_token,
                                         barrier_ticket, state, address,
                                         untouched) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.begin_dispatch(&owner, 12U, state, barrier_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.release_dispatch(&owner, barrier_token) ==
                pcpu::MemoryCapabilityStatus::Success,
        "scheduler barrier did not revoke captured fetch and dispatch");

  pcpu::MemoryDispatchToken intervening_lease_token;
  pcpu::CapturedFetchTicket intervening_lease_ticket;
  pcpu::CachedStoreLease intervening_lease;
  check(memory.begin_dispatch(&owner, 13U, state,
                              intervening_lease_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.capture_compiled_fetch(
                &owner, intervening_lease_token, state, address,
                intervening_lease_ticket, fetched, word, fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_store_lease(
                intervening_lease_token, state, address, 4U,
                intervening_lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.commit_cached_store_lease(
                intervening_lease_token, intervening_lease,
                UINT32_C(0xfeedbeef)) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.accept_captured_fetch(
                &owner, intervening_lease_token, intervening_lease_ticket,
                state, address, untouched) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.release_dispatch(&owner, intervening_lease_token) ==
                pcpu::MemoryCapabilityStatus::Success,
        "intervening cached-store capability did not revoke captured fetch");

  constexpr std::uint32_t unmapped = UINT32_C(0x04200000);
  pcpu::CpuState fault_state(pcpu::CoreId::Main, unmapped);
  pcpu::MemoryDispatchToken fault_token;
  pcpu::CapturedFetchTicket fault_ticket;
  bool fault_fetched = true;
  std::uint32_t fault_word = 0xa5a5a5a5U;
  pcpu::MemoryFault captured_fault;
  pcpu::CapturedFetchOutcome fault_outcome{
      true, 0x5a5a5a5aU, pcpu::MemoryFaultKind::AddressError, 0x1234U};
  auto stale_fault_state = fault_state;
  stale_fault_state.cop0.cause = 1U;
  check(memory.begin_dispatch(&owner, 14U, fault_state, fault_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.capture_compiled_fetch(
                &owner, fault_token, fault_state, unmapped, fault_ticket,
                fault_fetched, fault_word, captured_fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            !fault_fetched &&
            captured_fault.kind == pcpu::MemoryFaultKind::BusError &&
            captured_fault.address == unmapped &&
            memory.accept_captured_fetch(&owner, fault_token, fault_ticket,
                                         stale_fault_state, unmapped,
                                         fault_outcome) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            fault_outcome.fetched && fault_outcome.word == 0x5a5a5a5aU &&
            fault_outcome.fault_address == 0x1234U &&
            memory.accept_captured_fetch(&owner, fault_token, fault_ticket,
                                         fault_state, unmapped,
                                         fault_outcome) ==
                pcpu::MemoryCapabilityStatus::Success &&
            !fault_outcome.fetched && fault_outcome.word == 0U &&
            fault_outcome.fault_kind == pcpu::MemoryFaultKind::BusError &&
            fault_outcome.fault_address == unmapped &&
            !memory.dispatch_active(&owner, fault_token, fault_state) &&
            memory.accept_captured_fetch(&owner, fault_token, fault_ticket,
                                         fault_state, unmapped,
                                         fault_outcome) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "failed MachineMemory fetch did not produce one exact one-shot ticket");
}

void test_retained_lease_staleness_and_generic_lru_parity() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::CacheProfile one_way;
  one_way.main_cpu = {64U, 1U, 1U};
  pmem::MachineMemory generic(profile, one_way);
  pmem::MachineMemory leased(profile, one_way);
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::MemoryFault fault;
  constexpr std::uint32_t first = pmem::kMainRamPhysicalBase + 0x7000U;
  constexpr std::uint32_t conflict = first + 64U;
  constexpr std::uint32_t stored = 0xcafebabeU;
  const int owner = 0;

  for (auto* memory : {&generic, &leased}) {
    write_device(*memory, first, 0x01020304U);
    write_device(*memory, conflict, 0x11121314U);
    check(read_data(*memory, main, first) == 0x01020304U,
          "retained-lease parity setup failed");
  }
  check(generic.cpu_write(main, first, stored, 4U, fault), fault.message);

  pcpu::MemoryDispatchToken token;
  pcpu::CachedStoreLease lease;
  check(leased.begin_dispatch(&owner, 1U, main, token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            leased.acquire_cached_store_lease(token, main, first, 4U,
                                               lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            leased.commit_cached_store_lease(token, lease, stored) ==
                pcpu::MemoryCapabilityStatus::Success,
        "retained-lease parity commit failed");

  check(read_data(generic, main, conflict) == 0x11121314U &&
            read_data(leased, main, conflict) == 0x11121314U &&
            leased.dispatch_active(&owner, token, main),
        "ordinary conflict load diverged or became an implicit barrier");
  check(leased.acquire_cached_store_lease(token, main, first, 4U, lease) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            leased.commit_cached_store_lease(token, lease, 0xdeadbeefU) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            generic.physical_ram() == leased.physical_ram(),
        "retained lease survived replacement or changed generic LRU effects");
  check(leased.release_dispatch(&owner, token) ==
            pcpu::MemoryCapabilityStatus::Success,
        "retained-lease fallback prevented dispatch release");
}

void test_cached_store_lease_rejections_and_barriers() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  pcpu::CpuState main(pcpu::CoreId::Main);
  constexpr std::uint32_t address = pmem::kMainRamPhysicalBase + 0x6400U;
  const int owner = 0;
  pcpu::MemoryFault fault;
  write_device(memory, address, 0x01020304U);
  check(read_data(memory, main, address) == 0x01020304U,
        "lease rejection setup failed");

  pcpu::MemoryDispatchToken token;
  check(memory.begin_dispatch(&owner, 1U, main, token) ==
            pcpu::MemoryCapabilityStatus::Success,
        "lease rejection dispatch setup failed");
  std::uint32_t rejected_device_value = 0xa5a5a5a5U;
  check(!memory.device_read(0x20000000U, 4U, rejected_device_value, fault) &&
            rejected_device_value == 0xa5a5a5a5U &&
            !memory.cache_operation(main, pmem::CacheOperation::DataInvalidate,
                                    0xffffffffU, 4U, fault) &&
            !memory.cache_all(main, static_cast<pmem::CacheOperation>(255U),
                              fault) &&
            memory.dispatch_active(&owner, token, main),
        "rejected device/cache request revoked unrelated dispatch");
  pcpu::CachedStoreLease rejected;
  pcpu::CpuState user(pcpu::CoreId::Main);
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  pcpu::CpuState me(pcpu::CoreId::MediaEngine);
  check(memory.acquire_cached_store_lease(token, main, address, 0U,
                                           rejected) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.acquire_cached_store_lease(token, main, address, 3U,
                                               rejected) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.acquire_cached_store_lease(token, main, address + 1U, 2U,
                                               rejected) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.acquire_cached_store_lease(token, main,
                                               (address & ~63U) + 63U, 2U,
                                               rejected) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.acquire_cached_store_lease(token, main,
                                               address | 0x40000000U, 4U,
                                               rejected) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.acquire_cached_store_lease(token, main,
                                               pmem::kVramPhysicalBase, 4U,
                                               rejected) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.acquire_cached_store_lease(token, user, address, 4U,
                                               rejected) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.acquire_cached_store_lease(token, me, address, 4U,
                                               rejected) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.acquire_cached_store_lease(token, main, address, 4U,
                                               rejected) ==
                pcpu::MemoryCapabilityStatus::Success,
        "address, size, alignment, core, or privilege lease gate diverged");

  check(memory.cache_operation(main, pmem::CacheOperation::DataInvalidate,
                               address, 4U, fault) &&
            !memory.dispatch_active(&owner, token, main) &&
            memory.commit_cached_store_lease(token, rejected,
                                              0xdeadbeefU) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "range cache operation did not revoke before its effect");
  check(read_data(memory, main, address) == 0x01020304U,
        "rejected stale lease changed the invalidated line");

  pcpu::MemoryDispatchToken cache_all_token;
  check(memory.begin_dispatch(&owner, 2U, main, cache_all_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.cache_all(main, pmem::CacheOperation::DataInvalidate,
                             fault) &&
            !memory.dispatch_active(&owner, cache_all_token, main),
        "cache-all did not revoke compiled dispatch");

  check(read_data(memory, main, address) == 0x01020304U,
        "cache-all barrier setup did not refill");
  pcpu::MemoryDispatchToken device_token;
  check(memory.begin_dispatch(&owner, 3U, main, device_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.device_write(address, 0x55667788U, 4U, fault) &&
            !memory.dispatch_active(&owner, device_token, main),
        "device action did not revoke compiled dispatch");

  pcpu::MemoryDispatchToken device_bytes_token;
  check(memory.begin_dispatch(&owner, 31U, main, device_bytes_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.device_write_bytes(address + 4U,
                                      std::vector<std::uint8_t>{0x5aU},
                                      fault) &&
            !memory.dispatch_active(&owner, device_bytes_token, main),
        "device byte write did not revoke compiled dispatch");

  pcpu::MemoryDispatchToken explicit_token;
  check(memory.begin_dispatch(&owner, 4U, main, explicit_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.dispatch_barrier(
                pcpu::MemoryBarrierReason::InterruptAdmission) ==
                pcpu::MemoryCapabilityStatus::Success &&
            !memory.dispatch_active(&owner, explicit_token, main),
        "explicit attributed barrier did not revoke compiled dispatch");

  pcpu::MemoryDispatchToken sync_token;
  check(memory.begin_dispatch(&owner, 40U, main, sync_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.dispatch_barrier(
                pcpu::MemoryBarrierReason::Synchronization) ==
                pcpu::MemoryCapabilityStatus::Success &&
            !memory.dispatch_active(&owner, sync_token, main),
        "SYNC ordering barrier did not revoke compiled dispatch");

  pcpu::MemoryDispatchToken malformed_barrier_token;
  check(memory.begin_dispatch(&owner, 41U, main, malformed_barrier_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.dispatch_barrier(
                static_cast<pcpu::MemoryBarrierReason>(255U)) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            !memory.dispatch_active(&owner, malformed_barrier_token, main),
        "malformed barrier reason did not reject after revocation");

  pcpu::MemoryDispatchToken snapshot_token;
  check(memory.begin_dispatch(&owner, 5U, main, snapshot_token) ==
            pcpu::MemoryCapabilityStatus::Success,
        "snapshot barrier setup failed");
  static_cast<void>(memory.drain_and_snapshot());
  check(!memory.dispatch_active(&owner, snapshot_token, main),
        "snapshot did not revoke compiled dispatch before draining");

  pcpu::CpuState user_dispatch(pcpu::CoreId::Main);
  user_dispatch.set_base_privilege(pcpu::PrivilegeMode::User);
  check(read_data(memory, user_dispatch, address) == 0x55667788U,
        "user dispatch lease setup failed");
  pcpu::MemoryDispatchToken user_token;
  pcpu::CachedStoreLease privilege_lease;
  check(memory.begin_dispatch(&owner, 6U, user_dispatch, user_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_store_lease(
                user_token, user_dispatch, address | 0x80000000U, 4U,
                privilege_lease) == pcpu::MemoryCapabilityStatus::Unsupported &&
            memory.acquire_cached_store_lease(user_token, user_dispatch,
                                               address, 4U,
                                               privilege_lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.release_dispatch(&owner, user_token) ==
                pcpu::MemoryCapabilityStatus::Success,
        "user dispatch accepted K0 or rejected its cached KU0 line");

  pcpu::CpuState exl(pcpu::CoreId::Main);
  exl.cop0.status = (1U << 3U) | (1U << 1U);
  pcpu::MemoryDispatchToken exl_token;
  check(memory.begin_dispatch(&owner, 7U, exl, exl_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_store_lease(exl_token, exl,
                                               address | 0x80000000U, 4U,
                                               privilege_lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.release_dispatch(&owner, exl_token) ==
                pcpu::MemoryCapabilityStatus::Success,
        "EXL did not bind effective Kernel privilege to the lease");

  pcpu::CpuState erl(pcpu::CoreId::Main);
  erl.set_base_privilege(pcpu::PrivilegeMode::User);
  erl.cop0.status |= 1U << 2U;
  pcpu::MemoryDispatchToken erl_token;
  check(memory.begin_dispatch(&owner, 8U, erl, erl_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_store_lease(erl_token, erl,
                                               address | 0x80000000U, 4U,
                                               privilege_lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.release_dispatch(&owner, erl_token) ==
                pcpu::MemoryCapabilityStatus::Success,
        "ERL did not bind effective Kernel privilege to the lease");

  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  check(read_data(memory, media_engine, address) == 0x55667788U,
        "ME dispatch lease setup failed");
  pcpu::MemoryDispatchToken me_token;
  check(memory.begin_dispatch(&owner, 9U, media_engine, me_token) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.acquire_cached_store_lease(me_token, media_engine,
                                               address, 4U,
                                               privilege_lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            memory.release_dispatch(&owner, me_token) ==
                pcpu::MemoryCapabilityStatus::Success,
        "pinned ME core could not acquire its own exact D-cache lease");

  pcpu::CpuState invalid_ksu(pcpu::CoreId::Main);
  invalid_ksu.cop0.status = 1U << 3U;
  pcpu::CpuState unknown(static_cast<pcpu::CoreId>(255U));
  pcpu::MemoryDispatchToken invalid;
  check(memory.begin_dispatch(&owner, 10U, invalid_ksu, invalid) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.begin_dispatch(&owner, 10U, unknown, invalid) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.begin_dispatch(nullptr, 10U, main, invalid) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            memory.begin_dispatch(&owner, 0U, main, invalid) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "invalid KSU/core/owner/generation gained dispatch authority");
}

void test_exception_vector_fetch_uses_kernel_mapping() {
  auto profile = psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile);
  constexpr std::uint32_t entry = pmem::kMainRamPhysicalBase + 0x800U;
  constexpr std::uint32_t mapped_ebase = 0x88000180U;
  constexpr std::uint32_t vector = mapped_ebase;
  write_device(memory, entry, 0x8c080003U);  // lw t0,3(zero): AdEL.
  write_device(memory, pmem::kMainRamPhysicalBase + 0x180U,
               0x42000018U);  // eret

  pcpu::CpuState state(pcpu::CoreId::Main, entry);
  pcpu::MemoryFault fault;
  state.set_base_privilege(pcpu::PrivilegeMode::User);
  state.cop0.exception_base = mapped_ebase;
  pcpu::Interpreter interpreter;
  check(interpreter.step(state, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            state.pc == vector &&
            state.effective_privilege() == pcpu::PrivilegeMode::Kernel,
        "exception entry did not select the mapped EBase in kernel mode");
  state.cop0.epc = entry + 4U;
  check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            state.pc == entry + 4U &&
            state.effective_privilege() == pcpu::PrivilegeMode::User,
        "production AddressMap could not fetch ERET or restore user KSU");
  std::uint32_t rejected = 0U;
  check(!memory.load_u32(state, vector, rejected, fault) &&
            fault.kind == pcpu::MemoryFaultKind::AddressError,
        "post-ERET user state retained kernel-segment memory access");
}

void test_invalid_ksu_rejects_before_memory_effects() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  constexpr std::uint32_t address = pmem::kMainRamPhysicalBase + 0x3400U;
  pcpu::CpuState kernel(pcpu::CoreId::Main);
  pcpu::MemoryFault fault;
  check(memory.cpu_write(kernel, address, 0x11223344U, 4U, fault),
        "invalid-KSU setup write failed");
  check(read_device(memory, address) == 0U,
        "invalid-KSU setup unexpectedly bypassed D-cache");

  pcpu::CpuState invalid(pcpu::CoreId::Main);
  invalid.cop0.status = 1U << 3U;
  const auto rejected = [&](const auto& action) {
    try {
      action();
      return false;
    } catch (const std::invalid_argument&) {
      return true;
    }
  };
  std::uint32_t scalar = 0xa5a5a5a5U;
  std::array<std::uint32_t, 4> quad = {
      0xaaaaaaaaU, 0xbbbbbbbbU, 0xccccccccU, 0xddddddddU};
  const auto quad_sentinel = quad;
  check(rejected([&] {
          (void)memory.cpu_read(invalid, pmem::CpuReadKind::Data, address,
                                4U, scalar, fault);
        }) &&
            rejected([&] {
              (void)memory.cpu_write(invalid, address, 0xdeadbeefU, 4U,
                                     fault);
            }) &&
            rejected([&] {
              (void)memory.load_u32x4(invalid, address, quad, fault);
            }) &&
            rejected([&] {
              (void)memory.store_u32x4(invalid, address, quad, fault);
            }) &&
            rejected([&] {
              (void)memory.cache_operation(
                  invalid, pmem::CacheOperation::DataWriteback, address, 16U,
                  fault);
            }) &&
            rejected([&] {
              (void)memory.cache_all(
                  invalid, pmem::CacheOperation::DataWriteback, fault);
            }) &&
            scalar == 0xa5a5a5a5U && quad == quad_sentinel &&
            read_device(memory, address) == 0U,
        "unsupported KSU reached a memory/cache effect or changed outputs");
  check(memory.cache_operation(kernel, pmem::CacheOperation::DataWriteback,
                               address, 4U, fault) &&
            read_device(memory, address) == 0x11223344U,
        "invalid-KSU rejection corrupted the preexisting valid cache line");
}

void test_unknown_core_rejects_before_memory_effects() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile, pinned_test_cache_profile());
  constexpr std::uint32_t address = pmem::kMainRamPhysicalBase + 0x3800U;
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::MemoryFault fault;
  check(memory.cpu_write(main, address, 0x55667788U, 4U, fault) &&
            read_device(memory, address) == 0U,
        "unknown-core setup did not remain dirty in Main D-cache");

  for (const auto raw_core : {2U, 255U}) {
    pcpu::CpuState invalid(static_cast<pcpu::CoreId>(raw_core));
    std::uint32_t scalar = 0xa5a5a5a5U;
    std::array<std::uint32_t, 4> quad = {
        0xaaaaaaaaU, 0xbbbbbbbbU, 0xccccccccU, 0xddddddddU};
    const auto quad_sentinel = quad;
    check(!memory.fetch_u32(invalid, address, scalar, fault) &&
              fault.kind == pcpu::MemoryFaultKind::BusError &&
              !memory.cpu_read(invalid, pmem::CpuReadKind::Data, address, 4U,
                               scalar, fault) &&
              !memory.cpu_write(invalid, address, 0xdeadbeefU, 4U, fault) &&
              !memory.load_u32x4(invalid, address, quad, fault) &&
              !memory.store_u32x4(invalid, address, quad, fault) &&
              !memory.cache_operation(
                  invalid, pmem::CacheOperation::DataWriteback, address, 16U,
                  fault) &&
              !memory.cache_all(
                  invalid, pmem::CacheOperation::DataWriteback, fault) &&
              scalar == 0xa5a5a5a5U && quad == quad_sentinel &&
              read_device(memory, address) == 0U,
          "unknown core reached memory/cache state or changed outputs");
  }
  check(memory.cache_operation(main, pmem::CacheOperation::DataWriteback,
                               address, 4U, fault) &&
            read_device(memory, address) == 0x55667788U,
        "unknown-core rejection corrupted the valid Main cache line");
}

void test_cache_index_writeback_invalidate_policy() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t a = pmem::kMainRamPhysicalBase + 0x4000U;
  constexpr std::uint32_t b = a + 0x2000U;
  constexpr std::uint32_t off_index = a + 64U;
  constexpr std::uint32_t bare_index = 0U;
  constexpr std::uint32_t k0_b = b | 0x80000000U;
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::MemoryFault fault{pcpu::MemoryFaultKind::BusError, 0x12345678U,
                          "sentinel"};

  pmem::MachineMemory unsupported(machine, pinned_test_cache_profile());
  check(unsupported.execute_cache_instruction(main, 0x14U, bare_index, fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            fault.address == 0x12345678U,
        "default CACHE instruction policy changed fault state or became active");

  const auto dirty_pair = [&](const bool touch_a_after_b) {
    pmem::MachineMemory memory(machine, cache_index_policy_profile());
    write_device(memory, a, 0x11111111U);
    write_device(memory, b, 0x22222222U);
    write_device(memory, off_index, 0x33333333U);
    check(read_data(memory, main, a) == 0x11111111U &&
              memory.cpu_write(main, a, 0xaaaaaaaaU, 4U, fault) &&
              read_data(memory, main, b) == 0x22222222U &&
              memory.cpu_write(main, b, 0xbbbbbbbbU, 4U, fault) &&
              read_data(memory, main, off_index) == 0x33333333U &&
              memory.cpu_write(main, off_index, 0xccccccccU, 4U, fault),
          "CACHE14 dirty pair setup failed");
    if (touch_a_after_b) {
      check(read_data(memory, main, a) == 0xaaaaaaaaU,
            "CACHE14 touch-order setup failed");
    }
    const auto expected_first = touch_a_after_b ? b : a;
    const auto expected_second = touch_a_after_b ? a : b;
    const auto first_value = touch_a_after_b ? 0xbbbbbbbbU : 0xaaaaaaaaU;
    const auto second_value = touch_a_after_b ? 0xaaaaaaaaU : 0xbbbbbbbbU;
    check(memory.execute_cache_instruction(main, 0x14U, bare_index, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              read_device(memory, expected_first) == first_value &&
              read_device(memory, expected_second) ==
                  (touch_a_after_b ? 0x11111111U : 0x22222222U) &&
              read_device(memory, off_index) == 0x33333333U,
          "first CACHE14 did not select only the oldest valid resident line");
    check(memory.execute_cache_instruction(main, 0x14U, k0_b, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              read_device(memory, expected_second) == second_value &&
              read_device(memory, off_index) == 0x33333333U,
          "second CACHE14 did not write back the remaining same-index line");
  };
  dirty_pair(false);
  dirty_pair(true);

  pmem::MachineMemory single(machine, cache_index_policy_profile());
  write_device(single, a, 0x01020304U);
  check(read_data(single, main, a) == 0x01020304U &&
            single.cpu_write(main, a, 0x55667788U, 4U, fault) &&
            single.execute_cache_instruction(main, 0x14U, bare_index, fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            read_device(single, a) == 0x55667788U,
        "single resident CACHE14 did not write back and invalidate");

  pmem::MachineMemory empty(machine, cache_index_policy_profile());
  const auto empty_before = empty.cosim_checkpoint();
  check(empty.execute_cache_instruction(main, 0x14U, bare_index, fault) ==
            pcpu::MemoryCapabilityStatus::Success &&
            empty.cosim_checkpoint() != empty_before,
        "empty CACHE14 did not retire under the active policy");
  const auto empty_after = empty.cosim_checkpoint();
  check(empty.execute_cache_instruction(main, 0x14U, bare_index, fault) ==
            pcpu::MemoryCapabilityStatus::Success &&
            empty.cosim_checkpoint() == empty_after,
        "empty CACHE14 changed cache identity after runtime access was already recorded");

  pmem::MachineMemory clean(machine, cache_index_policy_profile());
  write_device(clean, a, 0x12121212U);
  check(read_data(clean, main, a) == 0x12121212U,
        "clean CACHE14 setup failed");
  write_device(clean, a, 0x34343434U);
  check(clean.execute_cache_instruction(main, 0x14U, bare_index, fault) ==
            pcpu::MemoryCapabilityStatus::Success &&
            read_data(clean, main, a) == 0x34343434U,
        "clean CACHE14 did not invalidate before the next refill");

  pmem::MachineMemory leased(machine, cache_index_policy_profile());
  write_device(leased, a, 0x77777777U);
  check(read_data(leased, main, a) == 0x77777777U,
        "CACHE14 lease setup failed");
  const int owner = 17;
  pcpu::MemoryDispatchToken token;
  pcpu::CachedLoadLease lease;
  std::uint32_t leased_value = 0U;
  check(leased.begin_dispatch(&owner, 1U, main, token) ==
            pcpu::MemoryCapabilityStatus::Success &&
            leased.acquire_cached_load_lease(token, main, a, 4U, lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            leased.execute_cache_instruction(main, 0x14U, bare_index, fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            !leased.dispatch_active(&owner, token, main) &&
            leased.read_cached_load_lease(token, lease, leased_value) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "CACHE14 generation change did not reject a retained load lease");

  pmem::MachineMemory fetch_memory(machine, cache_index_policy_profile());
  constexpr std::uint32_t code = pmem::kMainRamPhysicalBase + 0x6000U;
  write_device(fetch_memory, code, 0x2402002aU);
  pcpu::CpuState fetch_state(pcpu::CoreId::Main, code);
  pcpu::MemoryDispatchToken fetch_token;
  pcpu::CapturedFetchTicket fetch_ticket;
  bool fetched_word_valid = false;
  std::uint32_t fetched_word = 0U;
  pcpu::CapturedFetchOutcome fetch_outcome{};
  check(fetch_memory.begin_dispatch(&owner, 2U, fetch_state, fetch_token) ==
            pcpu::MemoryCapabilityStatus::Success &&
            fetch_memory.capture_compiled_fetch(
                &owner, fetch_token, fetch_state, code, fetch_ticket,
                fetched_word_valid, fetched_word, fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            fetched_word_valid && fetched_word == 0x2402002aU &&
            fetch_memory.execute_cache_instruction(main, 0x14U, bare_index,
                                                   fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            !fetch_memory.dispatch_active(&owner, fetch_token, fetch_state) &&
            fetch_memory.accept_captured_fetch(&owner, fetch_token,
                                               fetch_ticket, fetch_state, code,
                                               fetch_outcome) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "CACHE14 direct capability did not revoke a pending captured fetch");

  pmem::MachineMemory rejected(machine, cache_index_policy_profile());
  write_device(rejected, a, 0x88888888U);
  check(read_data(rejected, main, a) == 0x88888888U &&
            rejected.cpu_write(main, a, 0x99999999U, 4U, fault),
        "CACHE14 rejection setup failed");
  pcpu::CpuState user(pcpu::CoreId::Main);
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  pcpu::CpuState me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState live_ll(pcpu::CoreId::Main);
  live_ll.ll_valid = true;
  live_ll.ll_address = a;
  pmem::CacheProfile bad_geometry = cache_index_policy_profile();
  bad_geometry.main_cpu.set_count = 64U;
  pmem::MachineMemory wrong_geometry(machine, bad_geometry);
  check(rejected.execute_cache_instruction(main, 0x03U, bare_index, fault) ==
            pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x14U, bare_index + 4U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x14U, 0x2000U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x14U, 0x84000000U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(user, 0x14U, bare_index, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(me, 0x14U, bare_index, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(live_ll, 0x14U, bare_index,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            wrong_geometry.execute_cache_instruction(main, 0x14U, bare_index,
                                                     fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            read_device(rejected, a) == 0x88888888U,
        "unsupported CACHE14 form reached a dirty writeback effect");
}

void test_cache_create_dirty_policy_observed_row_classes() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::MemoryFault fault;
  constexpr std::uint32_t t = pmem::kMainRamPhysicalBase + 0x10000U;
  constexpr std::uint32_t a = t + 0x2000U;
  constexpr std::uint32_t b = t + 0x4000U;
  constexpr std::uint32_t x = t + 64U;
  constexpr std::uint32_t seed_t = 0x11111111U;
  constexpr std::uint32_t dirty_t = 0x22222222U;
  constexpr std::uint32_t probe_t = 0x33333333U;
  constexpr std::uint32_t seed_a = 0x44444444U;
  constexpr std::uint32_t dirty_a = 0x55555555U;
  constexpr std::uint32_t seed_b = 0x66666666U;
  constexpr std::uint32_t dirty_b = 0x77777777U;
  constexpr std::uint32_t seed_x = 0x88888888U;
  constexpr std::uint32_t dirty_x = 0x99999999U;

  const auto seed_backing = [](pmem::MachineMemory& memory) {
    write_device(memory, t, seed_t);
    write_device(memory, a, seed_a);
    write_device(memory, b, seed_b);
    write_device(memory, x, seed_x);
  };
  const auto execute18 = [&](pmem::MachineMemory& memory) {
    check(memory.execute_cache_instruction(main, 0x18U, k0_alias(t) + 4U,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
  };
  const auto writeback_target = [&](pmem::MachineMemory& memory) {
    check(memory.cache_operation(main,
                                 pmem::CacheOperation::DataWritebackInvalidate,
                                 k0_alias(t), 4U, fault),
          fault.message);
  };

  {
    pmem::MachineMemory memory(machine, cache_create_dirty_profile());
    seed_backing(memory);
    check(read_data(memory, main, k0_alias(t)) == seed_t,
          "CACHE18 hit-clean setup did not fill target clean");
    execute18(memory);
    check(read_data(memory, main, k0_alias(t)) == seed_t &&
              read_device(memory, t) == seed_t,
          "CACHE18 hit-clean did not retain the target bytes");
    write_device(memory, t, probe_t);
    writeback_target(memory);
    check(read_device(memory, t) == seed_t,
          "CACHE18 hit-clean did not mark the retained line dirty");
  }

  {
    pmem::MachineMemory memory(machine, cache_create_dirty_profile());
    seed_backing(memory);
    check(memory.cpu_write(main, k0_alias(t), dirty_t, 4U, fault),
          fault.message);
    execute18(memory);
    check(read_device(memory, t) == seed_t &&
              read_data(memory, main, k0_alias(t)) == dirty_t,
          "CACHE18 hit-dirty did not retain the dirty target line");
    writeback_target(memory);
    check(read_device(memory, t) == dirty_t,
          "CACHE18 hit-dirty target was not dirty after cleanup");
  }

  {
    pmem::MachineMemory memory(machine, cache_create_dirty_profile());
    seed_backing(memory);
    check(memory.cpu_write(main, k0_alias(a), dirty_a, 4U, fault) &&
              memory.cpu_write(main, k0_alias(b), dirty_b, 4U, fault),
          fault.message);
    cache_op(memory, main, pmem::CacheOperation::DataWritebackInvalidate,
             k0_alias(a));
    cache_op(memory, main, pmem::CacheOperation::DataWritebackInvalidate,
             k0_alias(b));
    execute18(memory);
    check(read_data(memory, main, k0_alias(t)) == dirty_a,
          "CACHE18 did not select first logical invalid-way bytes");
    write_device(memory, t, probe_t);
    writeback_target(memory);
    check(read_device(memory, t) == dirty_a,
          "CACHE18 invalid-way retained bytes were not marked dirty");
  }

  for (const bool touch_a : {false, true}) {
    pmem::MachineMemory memory(machine, cache_create_dirty_profile());
    seed_backing(memory);
    check(memory.cpu_write(main, k0_alias(a), dirty_a, 4U, fault) &&
              memory.cpu_write(main, k0_alias(b), dirty_b, 4U, fault),
          fault.message);
    cache_op(memory, main, pmem::CacheOperation::DataWritebackInvalidate,
             k0_alias(touch_a ? b : a));
    if (touch_a) {
      check(read_data(memory, main, k0_alias(a)) == dirty_a,
            "CACHE18 one-invalid touch setup did not make A recent");
    }
    execute18(memory);
    check(read_data(memory, main, k0_alias(t)) ==
              (touch_a ? dirty_b : dirty_a),
          "CACHE18 one-invalid case did not retain the observed selected bytes");
  }

  for (const bool touch_a_after_b : {false, true}) {
    pmem::MachineMemory memory(machine, cache_create_dirty_profile());
    seed_backing(memory);
    check(read_data(memory, main, k0_alias(a)) == seed_a &&
              read_data(memory, main, k0_alias(b)) == seed_b,
          "CACHE18 full-clean setup failed");
    if (touch_a_after_b) {
      check(read_data(memory, main, k0_alias(a)) == seed_a,
            "CACHE18 full-clean touch setup failed");
    }
    execute18(memory);
    check(read_data(memory, main, k0_alias(t)) ==
              (touch_a_after_b ? seed_b : seed_a),
          "CACHE18 full-clean case did not retain oldest clean bytes");
    write_device(memory, t, probe_t);
    writeback_target(memory);
    check(read_device(memory, t) == (touch_a_after_b ? seed_b : seed_a),
          "CACHE18 full-clean retained line was not marked dirty");
  }

  for (const bool touch_a_after_b : {false, true}) {
    pmem::MachineMemory memory(machine, cache_create_dirty_profile());
    seed_backing(memory);
    check(memory.cpu_write(main, k0_alias(a), dirty_a, 4U, fault) &&
              memory.cpu_write(main, k0_alias(b), dirty_b, 4U, fault),
          fault.message);
    if (touch_a_after_b) {
      check(read_data(memory, main, k0_alias(a)) == dirty_a,
            "CACHE18 full-dirty touch setup failed");
    }
    execute18(memory);
    const std::uint32_t selected_address = touch_a_after_b ? b : a;
    const std::uint32_t selected_value = touch_a_after_b ? dirty_b : dirty_a;
    check(read_device(memory, selected_address) == selected_value &&
              read_data(memory, main, k0_alias(t)) == selected_value,
          "CACHE18 full-dirty did not write back and retain oldest dirty bytes");
    writeback_target(memory);
    check(read_device(memory, t) == selected_value,
          "CACHE18 full-dirty retained line did not write back under T tag");
  }

  {
    pmem::MachineMemory memory(machine, cache_create_dirty_profile());
    seed_backing(memory);
    check(memory.cpu_write(main, k0_alias(x), dirty_x, 4U, fault),
          fault.message);
    execute18(memory);
    check(read_device(memory, x) == seed_x,
          "CACHE18 touched the off-index dirty control line");
    cache_op(memory, main, pmem::CacheOperation::DataWritebackInvalidate,
             k0_alias(x));
    check(read_device(memory, x) == dirty_x,
          "off-index dirty control setup was not actually resident and dirty");
  }
}

void test_cache_create_dirty_cached_alias_contract() {
  const auto machine = psprecomp::machine::MachineProfile::locked_01g_661(0U);
  auto profile = cache_create_dirty_profile();
  profile.main_create_dirty_policy =
      pmem::CacheCreateDirtyPolicy::RetainSelectedLineCachedAliases01g;
  pcpu::CpuState main(pcpu::CoreId::Main);
  main.cop0.config_valid = true; main.cop0.config = 0x480U;
  pcpu::MemoryFault fault;
  constexpr std::uint32_t target = 0x08400000U;
  constexpr std::uint32_t a = target + 0x2000U;
  constexpr std::uint32_t b = target + 0x4000U;
  constexpr std::uint32_t x = target + 64U;
  for (unsigned scenario = 0; scenario < 4U; ++scenario) {
    pmem::MachineMemory ku(machine, profile), k0(machine, profile);
    for (auto* memory : {&ku, &k0}) {
      write_device(*memory, target, 0x11111111U);
      write_device(*memory, a, 0x22222222U);
      write_device(*memory, b, 0x33333333U);
      write_device(*memory, x, 0x44444444U);
      if (scenario < 2U) {
        check(read_data(*memory, main, k0_alias(target)) == 0x11111111U,
              "cached-alias target setup");
        if (scenario == 1U)
          check(memory->cpu_write(main, k0_alias(target), 0x55555555U, 4U, fault), fault.message);
      } else {
        check(memory->cpu_write(main, k0_alias(a), 0x66666666U, 4U, fault) &&
                  memory->cpu_write(main, k0_alias(b), 0x77777777U, 4U, fault), fault.message);
        if (scenario == 2U) {
          cache_op(*memory, main, pmem::CacheOperation::DataWritebackInvalidate, k0_alias(a));
          cache_op(*memory, main, pmem::CacheOperation::DataWritebackInvalidate, k0_alias(b));
        }
      }
      check(memory->cpu_write(main, k0_alias(x), 0x88888888U, 4U, fault), fault.message);
    }
    check(ku.cosim_checkpoint() == k0.cosim_checkpoint(), "alias pair setup mismatch");
    const std::uint32_t offset = scenario == 3U ? 63U : 0U;
    check(ku.execute_cache_instruction(main, 0x18U, target + offset, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              k0.execute_cache_instruction(main, 0x18U, k0_alias(target) + offset, fault) ==
              pcpu::MemoryCapabilityStatus::Success, fault.message);
    check(ku.cosim_checkpoint() == k0.cosim_checkpoint(),
          "KU0/K0 CACHE18 changed physical cache/backing identity");
    const std::uint32_t expected = scenario == 0U ? 0x11111111U :
        (scenario == 1U ? 0x55555555U : 0x66666666U);
    for (auto* memory : {&ku, &k0}) {
      check(read_device(*memory, target) == 0x11111111U &&
                read_device(*memory, x) == 0x44444444U &&
                read_data(*memory, main, target) == expected,
            "CACHE18 alias filled backing, lost retained data or wrote off-index dirty data");
      if (scenario == 3U)
        check(read_device(*memory, a) == 0x66666666U &&
                  read_device(*memory, b) == 0x33333333U,
              "CACHE18 alias changed dirty victim writeback selection");
      write_device(*memory, target, 0x99999999U);
      cache_op(*memory, main, pmem::CacheOperation::DataWritebackInvalidate, k0_alias(target));
      check(read_device(*memory, target) == expected &&
                read_data(*memory, main, k0_alias(x)) == 0x88888888U &&
                read_device(*memory, x) == 0x44444444U,
            "CACHE18 alias did not mark retained bytes dirty or changed bus visibility");
    }
    check(ku.cosim_checkpoint() == k0.cosim_checkpoint(), "alias cleanup identity mismatch");
  }
  pmem::MachineMemory rejected(machine, profile);
  write_device(rejected, target, 0x12345678U);
  check(rejected.cpu_write(main, k0_alias(target), 0x87654321U, 4U, fault), fault.message);
  const auto before = rejected.cosim_checkpoint();
  for (const auto address : {0x48400000U, 0xa8400000U, 0xc8400000U,
                            0x04000000U, 0x1c000000U, 0x1fc00a00U,
                            0x00010000U, 0x0a000000U}) {
    check(rejected.execute_cache_instruction(main, 0x18U, address, fault) ==
              pcpu::MemoryCapabilityStatus::Rejected && rejected.cosim_checkpoint() == before,
          "unsupported CACHE18 alias/region mutated state");
  }
  for (unsigned kind = 0; kind < 5U; ++kind) {
    auto state = main;
    if (kind == 0U) state.set_base_privilege(pcpu::PrivilegeMode::User);
    if (kind == 1U) state.core = pcpu::CoreId::MediaEngine;
    if (kind == 2U) state.ll_valid = true;
    if (kind == 3U) state.cop0.config_valid = false;
    if (kind == 4U) state.cop0.config = 0x481U;
    check(rejected.execute_cache_instruction(state, 0x18U, target, fault) ==
              pcpu::MemoryCapabilityStatus::Rejected && rejected.cosim_checkpoint() == before,
          "unsupported CACHE18 caller changed cache/backing state");
  }
  pmem::MachineMemory old(machine, cache_create_dirty_profile());
  pmem::MachineMemory fresh(machine, profile);
  const auto old_before = old.cosim_checkpoint();
  check(old.execute_cache_instruction(main, 0x18U, target, fault) ==
            pcpu::MemoryCapabilityStatus::Rejected && old.cosim_checkpoint() == old_before &&
            old_before != fresh.cosim_checkpoint(),
        "measured CACHE18 scope or new profile identity changed");
}

void test_cache_create_dirty_policy_rejections_and_checkpoint_identity() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::MemoryFault fault{pcpu::MemoryFaultKind::BusError, 0x12345678U,
                          "sentinel"};
  constexpr std::uint32_t target = pmem::kMainRamPhysicalBase + 0x18000U;
  const auto k0_target = k0_alias(target);

  pmem::MachineMemory unsupported(machine, pinned_test_cache_profile());
  check(unsupported.execute_cache_instruction(main, 0x18U, k0_target + 4U,
                                              fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            fault.address == 0x12345678U,
        "default CACHE18 policy changed fault state or became active");

  pmem::MachineMemory rejected(machine, cache_create_dirty_profile());
  write_device(rejected, target, 0x01020304U);
  check(rejected.cpu_write(main, k0_target, 0xaabbccddU, 4U, fault),
        fault.message);
  pcpu::CpuState user(pcpu::CoreId::Main);
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  pcpu::CpuState me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState live_ll(pcpu::CoreId::Main);
  live_ll.ll_valid = true;
  live_ll.ll_address = target;
  pmem::CacheProfile bad_geometry = cache_create_dirty_profile();
  bad_geometry.main_cpu.set_count = 64U;
  pmem::MachineMemory wrong_geometry(machine, bad_geometry);
  check(rejected.execute_cache_instruction(main, 0x03U, k0_target, fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            rejected.execute_cache_instruction(main, 0x18U, target + 4U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x18U,
                                               (target | 0xA0000000U) + 4U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(user, 0x18U, k0_target + 4U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(me, 0x18U, k0_target + 4U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(live_ll, 0x18U, k0_target + 4U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            wrong_geometry.execute_cache_instruction(main, 0x18U,
                                                     k0_target + 4U,
                                                     fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            read_device(rejected, target) == 0x01020304U,
        "unsupported CACHE18 form reached a dirty writeback effect");

  pmem::MachineMemory default_policy(machine, pinned_test_cache_profile());
  pmem::MachineMemory same_default(machine, pinned_test_cache_profile());
  pmem::MachineMemory cache14_policy(machine, cache_index_policy_profile());
  pmem::MachineMemory cache18_policy(machine, cache_create_dirty_profile());
  pmem::MachineMemory same_cache18(machine, cache_create_dirty_profile());
  pmem::MachineMemory instruction_policy(machine,
                                         instruction_index_policy_profile());
  check(default_policy.cosim_checkpoint() == same_default.cosim_checkpoint() &&
            cache18_policy.cosim_checkpoint() ==
                same_cache18.cosim_checkpoint() &&
            default_policy.cosim_checkpoint() !=
                cache18_policy.cosim_checkpoint() &&
            cache14_policy.cosim_checkpoint() !=
                cache18_policy.cosim_checkpoint() &&
            instruction_policy.cosim_checkpoint() !=
                cache18_policy.cosim_checkpoint(),
        "CACHE18 policy identity is missing or aliases another cache identity");
}


void test_cache_data_writeback_policy_observed_rows() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t a = pmem::kMainRamPhysicalBase + 0x4000U;
  constexpr std::uint32_t b = a + 0x2000U;
  constexpr std::uint32_t c = a + 64U;
  constexpr std::uint32_t seed_a = 0x11121314U;
  constexpr std::uint32_t seed_b = 0x21222324U;
  constexpr std::uint32_t seed_c = 0x31323334U;
  constexpr std::uint32_t dirty_a = 0xa1a2a3a4U;
  constexpr std::uint32_t dirty_b = 0xb1b2b3b4U;
  constexpr std::uint32_t dirty_c = 0xc1c2c3c4U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault;

  const auto seed = [&](pmem::MachineMemory& memory) {
    write_device(memory, a, seed_a);
    write_device(memory, b, seed_b);
    write_device(memory, c, seed_c);
  };

  const auto dirty_a_b_c = [&](pmem::MachineMemory& memory) {
    check(memory.cpu_write(main, k0_alias(a), dirty_a, 4U, fault),
          fault.message);
    check(memory.cpu_write(main, k0_alias(b), dirty_b, 4U, fault),
          fault.message);
    check(memory.cpu_write(main, k0_alias(c), dirty_c, 4U, fault),
          fault.message);
    check(read_device(memory, a) == seed_a &&
              read_device(memory, b) == seed_b &&
              read_device(memory, c) == seed_c,
          "CACHE1A setup did not leave dirty lines resident");
  };

  {
    pmem::MachineMemory memory(machine, data_writeback_profile());
    seed(memory);
    dirty_a_b_c(memory);
    const auto before = memory.cosim_checkpoint();
    check(memory.execute_cache_instruction(main, 0x1aU, k0_alias(a) + 0x28U,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    const auto after_first = memory.cosim_checkpoint();
    check(read_device(memory, a) == dirty_a &&
              read_device(memory, b) == seed_b &&
              read_device(memory, c) == seed_c &&
              read_data(memory, main, k0_alias(a)) == dirty_a,
          "CACHE1A dirty hit did not write back and retain only the containing line");
    write_device(memory, a, 0x51525354U);
    check(read_data(memory, main, k0_alias(a)) == dirty_a &&
              read_device(memory, a) == 0x51525354U,
          "CACHE1A dirty hit did not retain clean resident bytes after writeback");
    check(memory.execute_cache_instruction(main, 0x1aU, k0_alias(a) + 0x3cU,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              read_device(memory, a) == 0x51525354U &&
              read_device(memory, b) == seed_b &&
              read_device(memory, c) == seed_c,
          "second CACHE1A changed backing after the selected line was clean");
    check(after_first != before,
          "CACHE1A dirty clear did not change data-cache identity");
  }

  {
    pmem::MachineMemory memory(machine, data_writeback_profile());
    seed(memory);
    check(read_data(memory, main, k0_alias(a)) == seed_a,
          "CACHE1A clean setup did not fill A");
    check(memory.execute_cache_instruction(main, 0x1aU, k0_alias(a) + 0x28U,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    write_device(memory, a, 0x61626364U);
    check(read_data(memory, main, k0_alias(a)) == seed_a &&
              read_device(memory, a) == 0x61626364U,
          "CACHE1A clean hit did not retain the selected resident line");
  }

  {
    pmem::MachineMemory memory(machine, data_writeback_profile());
    seed(memory);
    check(memory.cpu_write(main, k0_alias(b), dirty_b, 4U, fault),
          fault.message);
    check(memory.cpu_write(main, k0_alias(c), dirty_c, 4U, fault),
          fault.message);
    check(memory.execute_cache_instruction(main, 0x1aU, k0_alias(a) + 0x28U,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    check(read_device(memory, a) == seed_a &&
              read_device(memory, b) == seed_b &&
              read_device(memory, c) == seed_c,
          "CACHE1A miss filled or wrote back same/off-index controls");
    write_device(memory, a, 0x71727374U);
    check(read_data(memory, main, k0_alias(a)) == 0x71727374U &&
              read_device(memory, a) == 0x71727374U,
          "CACHE1A miss filled or retained the target line before the later cached read");
  }

  {
    pmem::MachineMemory memory(machine,
                               combined_data_writeback_and_index_profile());
    seed(memory);
    dirty_a_b_c(memory);
    check(memory.execute_cache_instruction(main, 0x1aU, k0_alias(a) + 0x28U,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              read_device(memory, a) == dirty_a,
          "combined CACHE14/CACHE1A profile routed selector 1A to the wrong policy");
  }
}

void test_cache_data_writeback_policy_rejections_and_checkpoint_identity() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t target = pmem::kMainRamPhysicalBase + 0x18000U;
  constexpr std::uint32_t peer = target + 0x2000U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault{pcpu::MemoryFaultKind::BusError, 0x12345678U,
                          "sentinel"};

  pmem::MachineMemory unsupported(machine, pinned_test_cache_profile());
  check(unsupported.execute_cache_instruction(main, 0x1aU, k0_alias(target),
                                              fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            fault.address == 0x12345678U,
        "default CACHE1A policy changed fault state or became active");

  pmem::MachineMemory cache14_only(machine, cache_index_policy_profile());
  check(cache14_only.execute_cache_instruction(main, 0x1aU, k0_alias(target),
                                               fault) ==
            pcpu::MemoryCapabilityStatus::Rejected,
        "CACHE14-only profile no longer preserves the historical selector diagnostic");

  pmem::MachineMemory rejected(machine, data_writeback_profile());
  write_device(rejected, target, 0x01020304U);
  write_device(rejected, peer, 0x11121314U);
  check(rejected.cpu_write(main, k0_alias(target), 0xaabbccddU, 4U, fault),
        fault.message);
  check(rejected.cpu_write(main, k0_alias(peer), 0x55667788U, 4U, fault),
        fault.message);
  const auto before_rejections = rejected.cosim_checkpoint();

  pcpu::CpuState user = main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  pcpu::CpuState me = main;
  me.core = pcpu::CoreId::MediaEngine;
  pcpu::CpuState live_ll = main;
  live_ll.ll_valid = true;
  live_ll.ll_address = target;
  pcpu::CpuState no_interrupt_seed = main;
  no_interrupt_seed.interrupt_control_valid = false;
  pcpu::CpuState interrupts_enabled = main;
  interrupts_enabled.interrupt_control_enabled = true;
  pcpu::CpuState no_config = main;
  no_config.cop0.config_valid = false;
  pcpu::CpuState wrong_config = main;
  wrong_config.cop0.config = 0U;
  pcpu::CpuState no_tag = main;
  no_tag.cop0.tag_lo_valid = false;
  pcpu::CpuState nonzero_tag = main;
  nonzero_tag.cop0.tag_hi = 1U;
  pmem::CacheProfile bad_geometry = data_writeback_profile();
  bad_geometry.main_cpu.set_count = 64U;
  pmem::MachineMemory wrong_geometry(machine, bad_geometry);

  check(rejected.execute_cache_instruction(main, 0x18U, k0_alias(target),
                                           fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            rejected.execute_cache_instruction(main, 0x1aU,
                                               target + 0x28U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x1aU,
                                               (target | 0xA0000000U) + 0x28U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(user, 0x1aU,
                                               k0_alias(target) + 0x28U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(me, 0x1aU,
                                               k0_alias(target) + 0x28U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(live_ll, 0x1aU,
                                               k0_alias(target) + 0x28U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_interrupt_seed, 0x1aU,
                                               k0_alias(target) + 0x28U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(interrupts_enabled, 0x1aU,
                                               k0_alias(target) + 0x28U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_config, 0x1aU,
                                               k0_alias(target) + 0x28U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(wrong_config, 0x1aU,
                                               k0_alias(target) + 0x28U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_tag, 0x1aU,
                                               k0_alias(target) + 0x28U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(nonzero_tag, 0x1aU,
                                               k0_alias(target) + 0x28U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            wrong_geometry.execute_cache_instruction(main, 0x1aU,
                                                     k0_alias(target) + 0x28U,
                                                     fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.cosim_checkpoint() == before_rejections,
        "unsupported CACHE1A form mutated memory/cache state before rejection");

  pmem::MachineMemory revoke(machine, data_writeback_profile());
  write_device(revoke, target, 0x01020304U);
  check(revoke.cpu_write(main, k0_alias(target), 0xaabbccddU, 4U, fault),
        fault.message);
  const int owner = 31;
  pcpu::MemoryDispatchToken token;
  pcpu::CachedLoadLease load_lease;
  std::uint32_t leased_value = 0U;
  check(revoke.begin_dispatch(&owner, 4U, main, token) ==
            pcpu::MemoryCapabilityStatus::Success &&
            revoke.dispatch_active(&owner, token, main) &&
            revoke.acquire_cached_load_lease(token, main, target, 4U,
                                             load_lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            revoke.execute_cache_instruction(main, 0x1aU,
                                             k0_alias(target) + 0x28U,
                                             fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            !revoke.dispatch_active(&owner, token, main) &&
            revoke.read_cached_load_lease(token, load_lease, leased_value) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "CACHE1A did not revoke dispatch authority and stale leases");

  pmem::MachineMemory protected_memory(
      machine, data_writeback_profile(),
      std::make_unique<RejectingCacheOperationDevice>());
  write_device(protected_memory, target, 0x01020304U);
  check(protected_memory.cpu_write(main, k0_alias(target), 0xaabbccddU, 4U,
                                   fault),
        fault.message);
  const auto protected_before = protected_memory.cosim_checkpoint();
  check(protected_memory.execute_cache_instruction(
            main, 0x1aU, k0_alias(target) + 0x28U, fault) ==
            pcpu::MemoryCapabilityStatus::Rejected &&
            protected_memory.cosim_checkpoint() == protected_before &&
            read_device(protected_memory, target) == 0x01020304U,
        "CACHE1A ignored the Main RAM protection guard before effects");

  pmem::MachineMemory default_policy(machine, pinned_test_cache_profile());
  pmem::MachineMemory same_default(machine, pinned_test_cache_profile());
  pmem::MachineMemory cache14_policy(machine, cache_index_policy_profile());
  pmem::MachineMemory cache18_policy(machine, cache_create_dirty_profile());
  pmem::MachineMemory cache1a_policy(machine, data_writeback_profile());
  pmem::MachineMemory same_cache1a(machine, data_writeback_profile());
  pmem::MachineMemory instruction_policy(machine,
                                          instruction_index_policy_profile());
  pmem::MachineMemory lru_instruction_policy(
      machine, instruction_lru_invalidate_policy_profile());
  check(default_policy.cosim_checkpoint() == same_default.cosim_checkpoint() &&
            cache1a_policy.cosim_checkpoint() ==
                same_cache1a.cosim_checkpoint() &&
            default_policy.cosim_checkpoint() !=
                cache1a_policy.cosim_checkpoint() &&
            cache14_policy.cosim_checkpoint() !=
                cache1a_policy.cosim_checkpoint() &&
            cache18_policy.cosim_checkpoint() !=
                cache1a_policy.cosim_checkpoint() &&
            instruction_policy.cosim_checkpoint() !=
                cache1a_policy.cosim_checkpoint() &&
            lru_instruction_policy.cosim_checkpoint() !=
                cache1a_policy.cosim_checkpoint(),
        "CACHE1A policy identity is missing or aliases another cache identity");
}

void test_cache_data_writeback_invalidate_policy_observed_rows() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t a = pmem::kMainRamPhysicalBase + 0x1c000U;
  constexpr std::uint32_t b = a + 0x2000U;
  constexpr std::uint32_t c = a + 64U;
  constexpr std::uint32_t code = a + 0x4000U;
  constexpr std::uint32_t seed_base = 0x10100000U;
  constexpr std::uint32_t dirty_a_base = 0xa1000000U;
  constexpr std::uint32_t dirty_b_base = 0xb1000000U;
  constexpr std::uint32_t dirty_c_base = 0xc1000000U;
  constexpr std::uint32_t poison_a_base = 0x51000000U;
  constexpr std::uint32_t poison_b_base = 0x61000000U;
  constexpr std::uint32_t poison_c_base = 0x71000000U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault;

  const auto seed_line = [&](pmem::MachineMemory& memory,
                             const std::uint32_t base,
                             const std::uint32_t value_base) {
    for (std::uint32_t i = 0U; i < 16U; ++i) {
      write_device(memory, base + i * 4U, value_base + i);
    }
  };
  const auto expect_device_line = [&](pmem::MachineMemory& memory,
                                      const std::uint32_t base,
                                      const std::uint32_t value_base,
                                      const char* message) {
    for (std::uint32_t i = 0U; i < 16U; ++i) {
      check(read_device(memory, base + i * 4U) == value_base + i, message);
    }
  };
  const auto expect_cached_line = [&](pmem::MachineMemory& memory,
                                      const std::uint32_t base,
                                      const std::uint32_t value_base,
                                      const char* message) {
    for (std::uint32_t i = 0U; i < 16U; ++i) {
      check(read_data(memory, main, k0_alias(base + i * 4U)) == value_base + i,
            message);
    }
  };
  const auto dirty_line = [&](pmem::MachineMemory& memory,
                              const std::uint32_t base,
                              const std::uint32_t value_base) {
    for (std::uint32_t i = 0U; i < 16U; ++i) {
      check(memory.cpu_write(main, k0_alias(base + i * 4U), value_base + i,
                             4U, fault),
            fault.message);
    }
  };

  {
    pmem::MachineMemory memory(machine, data_writeback_invalidate_profile());
    seed_line(memory, a, seed_base);
    seed_line(memory, b, seed_base + 0x100U);
    seed_line(memory, c, seed_base + 0x200U);
    seed_line(memory, code, 0x24020010U);
    dirty_line(memory, a, dirty_a_base);
    dirty_line(memory, b, dirty_b_base);
    dirty_line(memory, c, dirty_c_base);
    check(fetch(memory, main, k0_alias(code)) == 0x24020010U,
          "CACHE1B setup did not fill the instruction control line");
    write_device(memory, code, 0x24020020U);
    const auto instruction_before = memory.cosim_checkpoint().main_instruction_cache;
    const auto before = memory.cosim_checkpoint();
    check(memory.execute_cache_instruction(main, 0x1bU, k0_alias(a) + 0x2cU,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    const auto after_first = memory.cosim_checkpoint();
    expect_device_line(memory, a, dirty_a_base,
                       "CACHE1B dirty hit did not write back the full selected line");
    expect_device_line(memory, b, seed_base + 0x100U,
                       "CACHE1B dirty hit wrote back the same-index peer");
    expect_device_line(memory, c, seed_base + 0x200U,
                       "CACHE1B dirty hit wrote back the off-index peer");
    check(after_first.main_instruction_cache == instruction_before &&
              fetch(memory, main, k0_alias(code)) == 0x24020010U,
          "CACHE1B data operation changed instruction-cache state");
    seed_line(memory, a, poison_a_base);
    seed_line(memory, b, poison_b_base);
    seed_line(memory, c, poison_c_base);
    expect_cached_line(memory, a, poison_a_base,
                       "CACHE1B dirty hit did not invalidate the selected line");
    expect_cached_line(memory, b, dirty_b_base,
                       "CACHE1B dirty hit invalidated or lost the same-index peer");
    expect_cached_line(memory, c, dirty_c_base,
                       "CACHE1B dirty hit invalidated or lost the off-index peer");
    check(after_first != before,
          "CACHE1B dirty hit did not change data-cache identity");
  }

  {
    pmem::MachineMemory memory(machine, data_writeback_invalidate_profile());
    seed_line(memory, a, seed_base);
    expect_cached_line(memory, a, seed_base,
                       "CACHE1B clean-hit setup did not fill A cleanly");
    const auto before_clean = memory.cosim_checkpoint();
    check(memory.execute_cache_instruction(main, 0x1bU, k0_alias(a) + 0x3cU,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    const auto after_clean = memory.cosim_checkpoint();
    seed_line(memory, a, poison_a_base);
    expect_cached_line(memory, a, poison_a_base,
                       "CACHE1B clean hit did not invalidate the selected line");
    check(after_clean != before_clean,
          "CACHE1B clean hit did not change data-cache identity");
  }

  {
    pmem::MachineMemory memory(machine, data_writeback_invalidate_profile());
    seed_line(memory, a, seed_base);
    seed_line(memory, b, seed_base + 0x100U);
    seed_line(memory, c, seed_base + 0x200U);
    dirty_line(memory, b, dirty_b_base);
    dirty_line(memory, c, dirty_c_base);
    const auto before = memory.cosim_checkpoint();
    check(memory.execute_cache_instruction(main, 0x1bU, k0_alias(a) + 0x3cU,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    const auto after = memory.cosim_checkpoint();
    check(after.main_data_cache == before.main_data_cache &&
              after.physical_ram == before.physical_ram,
          "CACHE1B miss changed data-cache or backing identity");
    seed_line(memory, a, poison_a_base);
    expect_cached_line(memory, a, poison_a_base,
                       "CACHE1B miss filled or retained the target line");
    expect_cached_line(memory, b, dirty_b_base,
                       "CACHE1B miss changed the same-index peer");
    expect_cached_line(memory, c, dirty_c_base,
                       "CACHE1B miss changed the off-index peer");
  }
}

// HW-CACHE1B-BFC-001. The firmware D-cache writeback-invalidate loop issues
// four CACHE 0x1B words against the staged memlmd A00 boot-data scratch
// (0xbfc00a00/a40/a80/ac0). Hardware showed a pure miss for the measured line:
// no fill, no eviction, no writeback, no tag or state change.
void test_cache_data_writeback_invalidate_boot_data_scratch_miss() {
  constexpr std::uint32_t kBootExtent =
      pmem::kPostIplMemlmdA00ScratchOffset + pmem::kPostIplMemlmdA00ScratchSize;
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(kBootExtent);
  constexpr std::uint32_t kScratchK1 =
      0xbfc00000U + pmem::kPostIplMemlmdA00ScratchOffset;
  // 0x1fc00a00 selects D-cache set 0x28. These two Main RAM lines are the two
  // ways of that same set, mirroring the dirty owned peers held on hardware.
  constexpr std::uint32_t way0 = pmem::kMainRamPhysicalBase + 0x0a00U;
  constexpr std::uint32_t way1 = pmem::kMainRamPhysicalBase + 0x2a00U;
  constexpr std::uint32_t seed0_base = 0x10100000U;
  constexpr std::uint32_t seed1_base = 0x10200000U;
  constexpr std::uint32_t dirty0_base = 0xa1000000U;
  constexpr std::uint32_t dirty1_base = 0xb1000000U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault;
  std::uint32_t value = 0xfeedfaceU;

  pmem::MachineMemory memory(machine,
                             data_writeback_invalidate_boot_scratch_profile(),
                             boot_data_window_with_a00_scratch_config(),
                             nullptr);
  for (std::uint32_t i = 0U; i < 16U; ++i) {
    write_device(memory, way0 + i * 4U, seed0_base + i);
    write_device(memory, way1 + i * 4U, seed1_base + i);
  }
  for (std::uint32_t i = 0U; i < 16U; ++i) {
    check(memory.cpu_write(main, k0_alias(way0 + i * 4U), dirty0_base + i, 4U,
                           fault),
          fault.message);
    check(memory.cpu_write(main, k0_alias(way1 + i * 4U), dirty1_base + i, 4U,
                           fault),
          fault.message);
  }
  check(!memory.cpu_read(main, pmem::CpuReadKind::Data, kScratchK1, 4U, value,
                         fault) &&
            value == 0xfeedfaceU,
        "staged A00 scratch bytes were known before the CACHE1B words");

  const auto before = memory.cosim_checkpoint();
  // The four containing lines the firmware loop touches, plus one within-line
  // offset to pin containing-line selection rather than exact-base selection.
  const std::uint32_t operands[] = {
      kScratchK1,         kScratchK1 + 0x40U, kScratchK1 + 0x80U,
      kScratchK1 + 0xc0U, kScratchK1 + 0x2cU,
  };
  for (const auto operand : operands) {
    check(memory.execute_cache_instruction(main, 0x1bU, operand, fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
  }
  const auto after = memory.cosim_checkpoint();
  check(after.main_data_cache == before.main_data_cache &&
            after.physical_ram == before.physical_ram,
        "CACHE1B boot-data scratch miss changed data-cache or backing identity");
  check(after == before,
        "CACHE1B boot-data scratch miss changed observable memory identity");

  value = 0xfeedfaceU;
  check(!memory.cpu_read(main, pmem::CpuReadKind::Data, kScratchK1, 4U, value,
                         fault) &&
            value == 0xfeedfaceU,
        "CACHE1B boot-data scratch miss marked scratch bytes known");
  for (std::uint32_t i = 0U; i < 16U; ++i) {
    check(read_data(memory, main, k0_alias(way0 + i * 4U)) == dirty0_base + i,
          "CACHE1B boot-data scratch miss lost the dirty way-0 peer");
    check(read_data(memory, main, k0_alias(way1 + i * 4U)) == dirty1_base + i,
          "CACHE1B boot-data scratch miss lost the dirty way-1 peer");
    check(read_device(memory, way0 + i * 4U) == seed0_base + i,
          "CACHE1B boot-data scratch miss wrote back the way-0 peer");
    check(read_device(memory, way1 + i * 4U) == seed1_base + i,
          "CACHE1B boot-data scratch miss wrote back the way-1 peer");
  }
}

void test_cache_data_writeback_invalidate_memlmd_scratch_tail_miss() {
  constexpr std::uint32_t kExtent =
      pmem::kPostIplMemlmdA00ScratchOffset + pmem::kPostIplMemlmdA00ScratchSize;
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(kExtent);
  auto policy = data_writeback_invalidate_memlmd_buffers_profile();
  policy.main_data_writeback_invalidate =
      pmem::CacheDataWritebackInvalidatePolicy::
          ContainingLine01gWithMemlmdScratchTailMiss;
  pmem::MachineMemory memory(machine, policy,
                             boot_data_window_with_a00_scratch_config(), nullptr);
  constexpr std::uint32_t kLine = 0xbfc00b40U;
  constexpr std::uint32_t kPeer0 = pmem::kMainRamPhysicalBase + 0xb40U;
  constexpr std::uint32_t kPeer1 = kPeer0 + 0x2000U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault;
  for (std::uint32_t word = 0U; word < 16U; ++word) {
    write_device(memory, kPeer0 + word * 4U, 0x11110000U + word);
    write_device(memory, kPeer1 + word * 4U, 0x22220000U + word);
    check(memory.cpu_write(main, k0_alias(kPeer0 + word * 4U),
                           0xaaaa0000U + word, 4U, fault), fault.message);
    check(memory.cpu_write(main, k0_alias(kPeer1 + word * 4U),
                           0xbbbb0000U + word, 4U, fault), fault.message);
  }
  const auto before = memory.cosim_checkpoint();
  // Every operand that still names a declared scratch byte in the partial
  // final line is a pure tag miss. No suffix byte is made addressable.
  for (std::uint32_t offset = 0U; offset < 0x24U; ++offset) {
    check(memory.execute_cache_instruction(main, 0x1bU, kLine + offset,
                                            fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    check(memory.cosim_checkpoint() == before,
          "scratch-tail CACHE1B changed cache/backing/knownness state");
  }
  // New policy inherits both source buffer classes and complete scratch lines.
  for (const auto operand : {0xbfc00280U, 0xbfc00300U, 0xbfc003c0U,
                             0xbfc00a00U, 0xbfc00b00U}) {
    check(memory.execute_cache_instruction(main, 0x1bU, operand, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              memory.cosim_checkpoint() == before,
          "scratch-tail policy lost an inherited checked-miss class");
  }
  std::uint32_t value = 0xfeedfaceU;
  check(!memory.cpu_read(main, pmem::CpuReadKind::Data, kLine, 4U, value,
                         fault) && value == 0xfeedfaceU,
        "scratch-tail miss fabricated known scratch bytes");
  for (const auto address : {0xbfc00b64U, 0xbfc00b7fU, 0xbfc00b80U}) {
    value = 0xfeedfaceU;
    check(!memory.cpu_read(main, pmem::CpuReadKind::Data, address, 1U, value,
                           fault) && value == 0xfeedfaceU,
          "scratch-tail miss mapped a suffix data read");
    check(!memory.cpu_write(main, address, 0x55U, 1U, fault),
          "scratch-tail miss mapped a suffix data write");
    check(memory.execute_cache_instruction(main, 0x1bU, address, fault) ==
              pcpu::MemoryCapabilityStatus::Rejected,
          "scratch-tail model admitted an operand beyond the declared scratch");
    check(memory.cosim_checkpoint() == before,
          "scratch-tail rejection changed memory state");
  }
  for (std::uint32_t word = 0U; word < 16U; ++word) {
    check(read_data(memory, main, k0_alias(kPeer0 + word * 4U)) ==
              0xaaaa0000U + word &&
              read_data(memory, main, k0_alias(kPeer1 + word * 4U)) ==
                  0xbbbb0000U + word,
          "scratch-tail miss evicted a same-index dirty peer");
    check(read_device(memory, kPeer0 + word * 4U) == 0x11110000U + word &&
              read_device(memory, kPeer1 + word * 4U) == 0x22220000U + word,
          "scratch-tail miss wrote back a same-index dirty peer");
  }
  for (const auto address : {0x9fc00b40U, 0x1fc00b40U, 0xbfc00400U}) {
    check(memory.execute_cache_instruction(main, 0x1bU, address, fault) ==
              pcpu::MemoryCapabilityStatus::Rejected,
          "scratch-tail class admitted a different alias or hole");
  }
  auto user = main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  auto media_engine = main;
  media_engine.core = pcpu::CoreId::MediaEngine;
  auto live_ll = main;
  live_ll.ll_valid = true;
  auto no_latch = main;
  no_latch.interrupt_control_valid = false;
  auto no_config = main;
  no_config.cop0.config_valid = false;
  auto nonzero_tag = main;
  nonzero_tag.cop0.tag_lo = 1U;
  const auto guarded = memory.cosim_checkpoint();
  for (const auto* state : {&user, &media_engine, &live_ll, &no_latch,
                            &no_config, &nonzero_tag}) {
    check(memory.execute_cache_instruction(*state, 0x1bU, kLine, fault) ==
              pcpu::MemoryCapabilityStatus::Rejected &&
              memory.cosim_checkpoint() == guarded,
          "scratch-tail class bypassed an existing CPU qualification");
  }
  pmem::MachineMemory old_policy(
      machine, data_writeback_invalidate_memlmd_buffers_profile(),
      boot_data_window_with_a00_scratch_config(), nullptr);
  check(old_policy.execute_cache_instruction(main, 0x1bU, kLine, fault) ==
            pcpu::MemoryCapabilityStatus::Rejected &&
            fault.kind == pcpu::MemoryFaultKind::AddressError,
        "old checked-miss model lost its original scratch-tail rejection");
  pmem::MachineMemory no_scratch(machine, policy, boot_data_window_config(),
                                 nullptr);
  check(no_scratch.execute_cache_instruction(main, 0x1bU, kLine, fault) ==
            pcpu::MemoryCapabilityStatus::Rejected,
        "scratch-tail class admitted a missing scratch declaration");
  pmem::MachineMemory same_policy(machine, policy,
                                  boot_data_window_with_a00_scratch_config(),
                                  nullptr);
  check(same_policy.cosim_checkpoint() != old_policy.cosim_checkpoint(),
        "old and scratch-tail cache model identities were aliased");
}

void test_cache_data_writeback_invalidate_boot_data_scratch_rejections() {
  constexpr std::uint32_t kBootExtent =
      pmem::kPostIplMemlmdA00ScratchOffset + pmem::kPostIplMemlmdA00ScratchSize;
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(kBootExtent);
  const auto bare_machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t kScratchK1 =
      0xbfc00000U + pmem::kPostIplMemlmdA00ScratchOffset;
  const std::string k0_only =
      "CACHE data writeback-invalidate admits only K0 Main RAM containing lines";
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault;

  const auto rejects = [&](pmem::MachineMemory& memory,
                           const std::uint32_t address,
                           const pcpu::MemoryFaultKind kind,
                           const char* message) {
    const auto before = memory.cosim_checkpoint();
    fault = {};
    check(memory.execute_cache_instruction(main, 0x1bU, address, fault) ==
              pcpu::MemoryCapabilityStatus::Rejected,
          "CACHE1B boot-data scratch guard admitted an unqualified operand");
    check(fault.kind == kind, "CACHE1B rejection used an unexpected fault kind");
    if (message != nullptr) {
      check(fault.message == message,
            "CACHE1B rejection changed the pinned diagnostic: " + fault.message);
    }
    check(memory.cosim_checkpoint() == before,
          "CACHE1B rejection mutated observable memory identity");
  };

  // Profile off: the base CACHE1B admission keeps the exact K0 diagnostic.
  pmem::MachineMemory profile_off(machine, data_writeback_invalidate_profile(),
                                  boot_data_window_with_a00_scratch_config(),
                                  nullptr);
  rejects(profile_off, kScratchK1, pcpu::MemoryFaultKind::BusError,
          k0_only.c_str());
  rejects(profile_off, kScratchK1 + 0xc0U, pcpu::MemoryFaultKind::BusError,
          k0_only.c_str());

  pmem::MachineMemory admitted(machine,
                               data_writeback_invalidate_boot_scratch_profile(),
                               boot_data_window_with_a00_scratch_config(),
                               nullptr);
  // Inside the staged window, outside the writable scratch range.
  rejects(admitted, 0xbfc00400U, pcpu::MemoryFaultKind::BusError,
          k0_only.c_str());
  // Line 0x1fc00b40..0x1fc00b7f leaves the bounded BootRom profile extent.
  rejects(admitted, 0xbfc00b40U, pcpu::MemoryFaultKind::AddressError, nullptr);
  // K1 Main RAM alias stays outside the admitted class.
  rejects(admitted, 0xa8000000U, pcpu::MemoryFaultKind::BusError,
          k0_only.c_str());
  // K0 alias of the window is neither Main RAM nor the BootRom K1 class.
  rejects(admitted, 0x9fc00a00U, pcpu::MemoryFaultKind::BusError,
          k0_only.c_str());

  // Window staged without the writable scratch range.
  pmem::MachineMemory no_scratch(
      machine, data_writeback_invalidate_boot_scratch_profile(),
      boot_data_window_config(), nullptr);
  rejects(no_scratch, kScratchK1, pcpu::MemoryFaultKind::BusError,
          k0_only.c_str());

  // No boot data window staged at all: the operand does not translate.
  pmem::MachineMemory no_window(
      bare_machine, data_writeback_invalidate_boot_scratch_profile());
  rejects(no_window, kScratchK1, pcpu::MemoryFaultKind::AddressError, nullptr);

  // Every existing qualification stays required for the new class.
  pcpu::CpuState user = main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  pcpu::CpuState me = main;
  me.core = pcpu::CoreId::MediaEngine;
  pcpu::CpuState live_ll = main;
  live_ll.ll_valid = true;
  pcpu::CpuState no_latch = main;
  no_latch.interrupt_control_valid = false;
  pcpu::CpuState wrong_config = main;
  wrong_config.cop0.config = 0x00000680U;
  pcpu::CpuState nonzero_tag = main;
  nonzero_tag.cop0.tag_hi = 1U;
  const pcpu::CpuState* const unqualified[] = {&user, &me,           &live_ll,
                                               &no_latch, &wrong_config,
                                               &nonzero_tag};
  const auto guarded = admitted.cosim_checkpoint();
  for (const auto* const unqualified_state : unqualified) {
    fault = {};
    check(admitted.execute_cache_instruction(*unqualified_state, 0x1bU,
                                             kScratchK1, fault) ==
              pcpu::MemoryCapabilityStatus::Rejected,
          "CACHE1B boot-data scratch class dropped an existing qualification");
    check(admitted.cosim_checkpoint() == guarded,
          "CACHE1B boot-data scratch rejection mutated memory identity");
  }
  pmem::CacheProfile bad_geometry =
      data_writeback_invalidate_boot_scratch_profile();
  bad_geometry.main_cpu.set_count = 64U;
  pmem::MachineMemory wrong_geometry(machine, bad_geometry,
                                     boot_data_window_with_a00_scratch_config(),
                                     nullptr);
  rejects(wrong_geometry, kScratchK1, pcpu::MemoryFaultKind::BusError,
          "CACHE data writeback-invalidate requires the pinned 01g 64-byte/128-set/2-way D-cache geometry");
}

// The source-backed memlmd buffer extents occupy [0x280,0x310) and [0x340,0x3f4)
// in the explicit initial BootRom window.  CACHE1B qualifies the containing
// line, so the opt-in source-backed extent class admits exactly six 64-byte lines.
// It is a checked miss: no backing bytes, knownness, cache lines, or dirty
// same-index peers may change.
void test_cache_data_writeback_invalidate_memlmd_buffers_miss() {
  constexpr std::uint32_t kWindowK1 = 0xbfc00000U;
  constexpr std::array<std::uint32_t, 6> kBufferLineOffsets = {
      0x280U, 0x2c0U, 0x300U, 0x340U, 0x380U, 0x3c0U};
  constexpr std::uint32_t kBootExtent =
      pmem::kPostIplBootDataWindowMinimumReachedExtent;
  constexpr std::uint32_t kScratchExtent =
      pmem::kPostIplMemlmdA00ScratchOffset +
      pmem::kPostIplMemlmdA00ScratchSize;
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(kBootExtent);
  const auto bare_machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  const auto scratch_machine =
      psprecomp::machine::MachineProfile::locked_01g_661(kScratchExtent);
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault;

  // No writable A00 metadata is needed for the source-backed class.  Seed two
  // dirty Main RAM ways at the 0x340 line's cache set so a mistaken eviction
  // or writeback is visible in both the cache and physical backing.
  constexpr std::uint32_t kTargetOffset = 0x340U;
  constexpr std::uint32_t kWay0 = pmem::kMainRamPhysicalBase + kTargetOffset;
  constexpr std::uint32_t kWay1 = kWay0 + 0x2000U;
  constexpr std::uint32_t kSeed0 = 0x11110000U;
  constexpr std::uint32_t kSeed1 = 0x22220000U;
  constexpr std::uint32_t kDirty0 = 0xa1000000U;
  constexpr std::uint32_t kDirty1 = 0xb1000000U;
  pmem::MachineMemory memory(
      machine, data_writeback_invalidate_memlmd_buffers_profile(),
      boot_data_window_config(), nullptr);
  for (std::uint32_t word = 0U; word < 16U; ++word) {
    write_device(memory, kWay0 + word * 4U, kSeed0 + word);
    write_device(memory, kWay1 + word * 4U, kSeed1 + word);
    check(memory.cpu_write(main, k0_alias(kWay0 + word * 4U),
                           kDirty0 + word, 4U, fault),
          fault.message);
    check(memory.cpu_write(main, k0_alias(kWay1 + word * 4U),
                           kDirty1 + word, 4U, fault),
          fault.message);
  }

  std::array<std::uint32_t, 6> initial_words{};
  for (std::size_t index = 0U; index < kBufferLineOffsets.size(); ++index) {
    check(memory.cpu_read(main, pmem::CpuReadKind::Data,
                          kWindowK1 + kBufferLineOffsets[index], 4U,
                          initial_words[index], fault),
          fault.message);
  }
  const auto before = memory.cosim_checkpoint();
  for (const auto offset : kBufferLineOffsets) {
    check(memory.execute_cache_instruction(main, 0x1bU,
                                           kWindowK1 + offset + 0x2cU,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
  }
  const auto after = memory.cosim_checkpoint();
  check(after == before,
        "memlmd-buffer CACHE1B miss changed observable memory identity");
  for (std::size_t index = 0U; index < kBufferLineOffsets.size(); ++index) {
    std::uint32_t value = 0U;
    check(memory.cpu_read(main, pmem::CpuReadKind::Data,
                          kWindowK1 + kBufferLineOffsets[index], 4U, value,
                          fault) &&
              value == initial_words[index],
          "memlmd-buffer CACHE1B miss changed a known BootRom byte");
  }
  for (std::uint32_t word = 0U; word < 16U; ++word) {
    check(read_data(memory, main, k0_alias(kWay0 + word * 4U)) ==
              kDirty0 + word &&
              read_data(memory, main, k0_alias(kWay1 + word * 4U)) ==
              kDirty1 + word,
          "memlmd-buffer CACHE1B miss changed a dirty same-index peer");
    check(read_device(memory, kWay0 + word * 4U) == kSeed0 + word &&
              read_device(memory, kWay1 + word * 4U) == kSeed1 + word,
          "memlmd-buffer CACHE1B miss wrote back a dirty same-index peer");
  }

  // Containing-line boundaries: 0x27f is in the preceding line and 0x400 is
  // outside the configured initial window; the source endpoints themselves
  // remain covered by their containing lines (0x300 and 0x3c0).
  const auto rejects = [&](const std::uint32_t address,
                           const pcpu::MemoryFaultKind expected_kind) {
    const auto checkpoint = memory.cosim_checkpoint();
    fault = {};
    check(memory.execute_cache_instruction(main, 0x1bU, address, fault) ==
              pcpu::MemoryCapabilityStatus::Rejected,
          "memlmd-buffer CACHE1B boundary/alias guard admitted an operand");
    check(fault.kind == expected_kind,
          "memlmd-buffer CACHE1B boundary/alias used an unexpected fault kind");
    check(memory.cosim_checkpoint() == checkpoint,
          "memlmd-buffer CACHE1B rejection changed memory identity");
  };
  check(memory.execute_cache_instruction(main, 0x1bU, kWindowK1 + 0x30fU,
                                         fault) ==
            pcpu::MemoryCapabilityStatus::Success &&
            memory.execute_cache_instruction(main, 0x1bU, kWindowK1 + 0x3f4U,
                                             fault) ==
                pcpu::MemoryCapabilityStatus::Success,
        "memlmd-buffer CACHE1B source endpoint lost containing-line admission");
  rejects(kWindowK1 + 0x27fU, pcpu::MemoryFaultKind::BusError);
  rejects(kWindowK1 + kBootExtent, pcpu::MemoryFaultKind::AddressError);
  rejects(k0_alias(pmem::kPostIplBootDataWindowPhysicalBase + 0x280U) +
              0x2cU,
          pcpu::MemoryFaultKind::BusError);
  rejects(0xa0000000U + kWay0 + 0x2cU,
          pcpu::MemoryFaultKind::BusError);

  pmem::MachineMemory no_window(
      bare_machine, data_writeback_invalidate_memlmd_buffers_profile());
  const auto no_window_before = no_window.cosim_checkpoint();
  fault = {};
  check(no_window.execute_cache_instruction(main, 0x1bU,
                                            kWindowK1 + 0x280U + 0x2cU,
                                            fault) ==
              pcpu::MemoryCapabilityStatus::Rejected &&
            fault.kind == pcpu::MemoryFaultKind::AddressError &&
            no_window.cosim_checkpoint() == no_window_before,
        "memlmd-buffer CACHE1B admitted an unconfigured BootRom window");

  // The previous A00 policy identity remains narrower: 0x340 is inside the
  // initial window but is not inside its declared writable scratch range.
  pmem::MachineMemory old_policy(
      scratch_machine, data_writeback_invalidate_boot_scratch_profile(),
      boot_data_window_with_a00_scratch_config(), nullptr);
  const auto old_before = old_policy.cosim_checkpoint();
  check(old_policy.execute_cache_instruction(main, 0x1bU, kWindowK1 + 0x340U,
                                             fault) ==
              pcpu::MemoryCapabilityStatus::Rejected &&
            old_policy.cosim_checkpoint() == old_before,
        "old A00 CACHE1B policy admitted the new 0x340 buffer line");

  // The new policy inherits A00's checked miss when the optional scratch is
  // actually configured, while the initial-only window rejects A00 before any
  // fabricated knownness can appear.
  std::uint32_t value = 0xfeedfaceU;
  check(!memory.cpu_read(main, pmem::CpuReadKind::Data,
                         kWindowK1 + pmem::kPostIplMemlmdA00ScratchOffset, 4U,
                         value, fault) &&
            fault.kind == pcpu::MemoryFaultKind::AddressError &&
            value == 0xfeedfaceU,
        "initial-only memlmd window materialized the unconfigured A00 scratch");
  pmem::MachineMemory scratch(
      scratch_machine, data_writeback_invalidate_memlmd_buffers_profile(),
      boot_data_window_with_a00_scratch_config(), nullptr);
  value = 0xfeedfaceU;
  check(!scratch.cpu_read(main, pmem::CpuReadKind::Data,
                          kWindowK1 + pmem::kPostIplMemlmdA00ScratchOffset,
                          4U, value, fault) &&
            value == 0xfeedfaceU,
        "new memlmd policy made A00 scratch known before CACHE1B");
  value = 0U;
  check(scratch.cpu_read(main, pmem::CpuReadKind::Data, kWindowK1 + 0x280U,
                         4U, value, fault),
        fault.message);
  const auto scratch_before = scratch.cosim_checkpoint();
  check(scratch.execute_cache_instruction(
              main, 0x1bU, kWindowK1 + pmem::kPostIplMemlmdA00ScratchOffset,
              fault) == pcpu::MemoryCapabilityStatus::Success &&
            scratch.cosim_checkpoint() == scratch_before,
        "new memlmd policy did not inherit the A00 checked miss");
  value = 0xfeedfaceU;
  check(!scratch.cpu_read(main, pmem::CpuReadKind::Data,
                          kWindowK1 + pmem::kPostIplMemlmdA00ScratchOffset,
                          4U, value, fault) &&
            value == 0xfeedfaceU,
        "new memlmd CACHE1B miss changed A00 scratch knownness");

  // Every existing CPU/tag/config/latch/residency guard still rejects the
  // newly admitted address without changing the checkpoint.
  pcpu::CpuState user = main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  pcpu::CpuState media_engine = main;
  media_engine.core = pcpu::CoreId::MediaEngine;
  pcpu::CpuState live_ll = main;
  live_ll.ll_valid = true;
  pcpu::CpuState no_latch = main;
  no_latch.interrupt_control_valid = false;
  pcpu::CpuState no_config = main;
  no_config.cop0.config_valid = false;
  pcpu::CpuState wrong_config = main;
  wrong_config.cop0.config = 0x00000680U;
  pcpu::CpuState no_tag_lo = main;
  no_tag_lo.cop0.tag_lo_valid = false;
  pcpu::CpuState no_tag_hi = main;
  no_tag_hi.cop0.tag_hi_valid = false;
  pcpu::CpuState nonzero_tag_hi = main;
  nonzero_tag_hi.cop0.tag_hi = 1U;
  pcpu::CpuState nonzero_tag_lo = main;
  nonzero_tag_lo.cop0.tag_lo = 1U;
  const std::array<const pcpu::CpuState*, 10> guards = {
      &user,          &media_engine, &live_ll,       &no_latch,
      &no_config,     &wrong_config, &no_tag_lo,     &no_tag_hi,
      &nonzero_tag_hi, &nonzero_tag_lo};
  const auto guarded = memory.cosim_checkpoint();
  for (const auto* state : guards) {
    fault = {};
    check(memory.execute_cache_instruction(*state, 0x1bU,
                                           kWindowK1 + 0x280U + 0x2cU,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Rejected &&
              memory.cosim_checkpoint() == guarded,
          "memlmd-buffer CACHE1B dropped an existing qualification guard");
  }
  pmem::CacheProfile bad_geometry =
      data_writeback_invalidate_memlmd_buffers_profile();
  bad_geometry.main_cpu.set_count = 64U;
  pmem::MachineMemory wrong_geometry(machine, bad_geometry,
                                     boot_data_window_config(), nullptr);
  const auto wrong_geometry_before = wrong_geometry.cosim_checkpoint();
  check(wrong_geometry.execute_cache_instruction(
              main, 0x1bU, kWindowK1 + 0x280U + 0x2cU, fault) ==
              pcpu::MemoryCapabilityStatus::Rejected &&
            wrong_geometry.cosim_checkpoint() == wrong_geometry_before,
        "memlmd-buffer CACHE1B dropped the pinned geometry guard");

  // Constructor-level lower bound remains in force; the class does not invent
  // a short initial window merely because its ranges begin at 0x280.
  auto short_window = boot_data_window_config();
  short_window.initial_bytes.resize(0x3c0U);
  bool rejected_short_window = false;
  try {
    pmem::MachineMemory invalid_window(
        machine, data_writeback_invalidate_memlmd_buffers_profile(),
        std::move(short_window), nullptr);
    static_cast<void>(invalid_window);
  } catch (const std::invalid_argument&) {
    rejected_short_window = true;
  }
  check(rejected_short_window,
        "memlmd-buffer policy admitted a short initial BootRom window");

  pmem::MachineMemory old_identity(
      machine, data_writeback_invalidate_boot_scratch_profile(),
      boot_data_window_config(), nullptr);
  pmem::MachineMemory new_identity(
      machine, data_writeback_invalidate_memlmd_buffers_profile(),
      boot_data_window_config(), nullptr);
  check(old_identity.cosim_checkpoint() != new_identity.cosim_checkpoint(),
        "A00 and memlmd-buffer CACHE1B policy identities were aliased");
}

void test_cache_data_writeback_invalidate_policy_rejections_and_checkpoint_identity() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t target = pmem::kMainRamPhysicalBase + 0x28000U;
  constexpr std::uint32_t peer = target + 0x2000U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault{pcpu::MemoryFaultKind::BusError, 0x12345678U,
                          "sentinel"};

  pmem::MachineMemory unsupported(machine, pinned_test_cache_profile());
  check(unsupported.execute_cache_instruction(main, 0x1bU, k0_alias(target),
                                              fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            fault.address == 0x12345678U,
        "default CACHE1B policy changed fault state or became active");

  pmem::MachineMemory cache14_only(machine, cache_index_policy_profile());
  check(cache14_only.execute_cache_instruction(main, 0x1bU, k0_alias(target),
                                               fault) ==
            pcpu::MemoryCapabilityStatus::Rejected,
        "CACHE14-only profile no longer preserves the historical selector diagnostic");

  pmem::MachineMemory rejected(machine, data_writeback_invalidate_profile());
  write_device(rejected, target, 0x01020304U);
  write_device(rejected, peer, 0x11121314U);
  check(rejected.cpu_write(main, k0_alias(target), 0xaabbccddU, 4U, fault),
        fault.message);
  check(rejected.cpu_write(main, k0_alias(peer), 0x55667788U, 4U, fault),
        fault.message);
  const auto before_rejections = rejected.cosim_checkpoint();

  pcpu::CpuState user = main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  pcpu::CpuState me = main;
  me.core = pcpu::CoreId::MediaEngine;
  pcpu::CpuState live_ll = main;
  live_ll.ll_valid = true;
  live_ll.ll_address = target;
  pcpu::CpuState no_interrupt_seed = main;
  no_interrupt_seed.interrupt_control_valid = false;
  pcpu::CpuState interrupts_enabled = main;
  interrupts_enabled.interrupt_control_enabled = true;
  pcpu::CpuState no_config = main;
  no_config.cop0.config_valid = false;
  pcpu::CpuState wrong_config_span = main;
  wrong_config_span.cop0.config = 0U;
  pcpu::CpuState wrong_config_value = main;
  wrong_config_value.cop0.config = 0x00000680U;
  pcpu::CpuState no_tag = main;
  no_tag.cop0.tag_lo_valid = false;
  pcpu::CpuState no_tag_hi = main;
  no_tag_hi.cop0.tag_hi_valid = false;
  pcpu::CpuState nonzero_tag = main;
  nonzero_tag.cop0.tag_hi = 1U;
  pmem::CacheProfile bad_geometry = data_writeback_invalidate_profile();
  bad_geometry.main_cpu.set_count = 64U;
  pmem::MachineMemory wrong_geometry(machine, bad_geometry);
  pmem::CacheProfile invalid_policy_profile = data_writeback_invalidate_profile();
  invalid_policy_profile.main_data_writeback_invalidate =
      static_cast<pmem::CacheDataWritebackInvalidatePolicy>(0xffU);
  pmem::MachineMemory invalid_policy(machine, invalid_policy_profile);

  check(rejected.execute_cache_instruction(main, 0x1aU, k0_alias(target),
                                           fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            rejected.execute_cache_instruction(main, 0x1bU,
                                               target + 0x2cU, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x1bU,
                                               (target | 0xA0000000U) + 0x2cU,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x1bU,
                                               pmem::kVramPhysicalBase |
                                                   0x80000000U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x1bU, 0x9c000000U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x1bU, 0x8a000000U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(user, 0x1bU,
                                               k0_alias(target) + 0x2cU,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(me, 0x1bU,
                                               k0_alias(target) + 0x2cU,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(live_ll, 0x1bU,
                                               k0_alias(target) + 0x2cU,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_interrupt_seed, 0x1bU,
                                               k0_alias(target) + 0x2cU,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_config, 0x1bU,
                                               k0_alias(target) + 0x2cU,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(wrong_config_span, 0x1bU,
                                               k0_alias(target) + 0x2cU,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(wrong_config_value, 0x1bU,
                                               k0_alias(target) + 0x2cU,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_tag, 0x1bU,
                                               k0_alias(target) + 0x2cU,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_tag_hi, 0x1bU,
                                               k0_alias(target) + 0x2cU,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(nonzero_tag, 0x1bU,
                                               k0_alias(target) + 0x2cU,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            wrong_geometry.execute_cache_instruction(main, 0x1bU,
                                                     k0_alias(target) + 0x2cU,
                                                     fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            invalid_policy.execute_cache_instruction(main, 0x1bU,
                                                     k0_alias(target) + 0x2cU,
                                                     fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.cosim_checkpoint() == before_rejections,
        "unsupported CACHE1B form mutated memory/cache state before rejection");

  {
    pmem::MachineMemory enabled(machine, data_writeback_invalidate_profile());
    write_device(enabled, target, 0x01020304U);
    check(enabled.cpu_write(interrupts_enabled, k0_alias(target), 0xaabbccddU,
                            4U, fault) &&
              enabled.execute_cache_instruction(interrupts_enabled, 0x1bU,
                                                k0_alias(target) + 0x2cU,
                                                fault) ==
                  pcpu::MemoryCapabilityStatus::Success &&
              read_device(enabled, target) == 0xaabbccddU,
          "enabled-latch CACHE1B dirty hit did not write back");
    write_device(enabled, target, 0x55667788U);
    std::uint32_t observed = 0U;
    check(enabled.cpu_read(interrupts_enabled, pmem::CpuReadKind::Data,
                           k0_alias(target), 4U, observed, fault) &&
              observed == 0x55667788U,
          "enabled-latch CACHE1B dirty hit did not invalidate and refill");
  }

  pmem::MachineMemory protected_memory(
      machine, data_writeback_invalidate_profile(),
      std::make_unique<RejectingCacheOperationDevice>());
  write_device(protected_memory, target, 0x01020304U);
  check(protected_memory.cpu_write(main, k0_alias(target), 0xaabbccddU, 4U,
                                   fault),
        fault.message);
  const auto protected_before = protected_memory.cosim_checkpoint();
  check(protected_memory.execute_cache_instruction(
            main, 0x1bU, k0_alias(target) + 0x2cU, fault) ==
            pcpu::MemoryCapabilityStatus::Rejected &&
            protected_memory.cosim_checkpoint() == protected_before &&
            read_device(protected_memory, target) == 0x01020304U,
        "CACHE1B ignored the Main RAM protection guard before effects");

  pmem::MachineMemory revoke(machine, data_writeback_invalidate_profile());
  write_device(revoke, target, 0x01020304U);
  check(revoke.cpu_write(main, k0_alias(target), 0xaabbccddU, 4U, fault),
        fault.message);
  const int owner = 37;
  pcpu::MemoryDispatchToken token;
  pcpu::CachedLoadLease load_lease;
  std::uint32_t leased_value = 0U;
  check(revoke.begin_dispatch(&owner, 4U, main, token) ==
            pcpu::MemoryCapabilityStatus::Success &&
            revoke.dispatch_active(&owner, token, main) &&
            revoke.acquire_cached_load_lease(token, main, target, 4U,
                                             load_lease) ==
                pcpu::MemoryCapabilityStatus::Success &&
            revoke.execute_cache_instruction(main, 0x1bU,
                                             k0_alias(target) + 0x2cU,
                                             fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            !revoke.dispatch_active(&owner, token, main) &&
            revoke.read_cached_load_lease(token, load_lease, leased_value) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "CACHE1B did not revoke dispatch authority and stale leases");

  pmem::MachineMemory default_policy(machine, pinned_test_cache_profile());
  pmem::MachineMemory same_default(machine, pinned_test_cache_profile());
  pmem::MachineMemory cache14_policy(machine, cache_index_policy_profile());
  pmem::MachineMemory cache18_policy(machine, cache_create_dirty_profile());
  pmem::MachineMemory cache1a_policy(machine, data_writeback_profile());
  pmem::MachineMemory cache1b_policy(machine, data_writeback_invalidate_profile());
  pmem::MachineMemory same_cache1b(machine,
                                   data_writeback_invalidate_profile());
  pmem::MachineMemory instruction_policy(machine,
                                          instruction_index_policy_profile());
  pmem::MachineMemory lru_instruction_policy(
      machine, instruction_lru_invalidate_policy_profile());
  pmem::MachineMemory hit_instruction_policy(
      machine, instruction_hit_invalidate_policy_profile());
  check(default_policy.cosim_checkpoint() == same_default.cosim_checkpoint() &&
            cache1b_policy.cosim_checkpoint() ==
                same_cache1b.cosim_checkpoint() &&
            default_policy.cosim_checkpoint() !=
                cache1b_policy.cosim_checkpoint() &&
            cache14_policy.cosim_checkpoint() !=
                cache1b_policy.cosim_checkpoint() &&
            cache18_policy.cosim_checkpoint() !=
                cache1b_policy.cosim_checkpoint() &&
            cache1a_policy.cosim_checkpoint() !=
                cache1b_policy.cosim_checkpoint() &&
            instruction_policy.cosim_checkpoint() !=
                cache1b_policy.cosim_checkpoint() &&
            lru_instruction_policy.cosim_checkpoint() !=
                cache1b_policy.cosim_checkpoint() &&
            hit_instruction_policy.cosim_checkpoint() !=
                cache1b_policy.cosim_checkpoint(),
        "CACHE1B policy identity is missing or aliases another cache identity");
}

void test_cache_instruction_index_policy_observed_rows() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t a = pmem::kMainRamPhysicalBase + 0x4000U;
  constexpr std::uint32_t b = a + 0x2000U;
  constexpr std::uint32_t c = a + 64U;
  constexpr std::uint32_t old_a = 0x03e00008U;
  constexpr std::uint32_t old_b = 0x24020010U;
  constexpr std::uint32_t old_c = 0x24020020U;
  constexpr std::uint32_t new_a = 0x24030030U;
  constexpr std::uint32_t new_b = 0x24040040U;
  constexpr std::uint32_t new_c = 0x24050050U;
  constexpr std::uint32_t d = a + 128U;
  constexpr std::uint32_t seed_d = 0x51515151U;
  constexpr std::uint32_t dirty_d = 0xd1d1d1d1U;
  constexpr std::uint32_t bare_index0 = 0x00000000U;
  constexpr std::uint32_t bare_index_bit2000 = 0x00002000U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault;

  const auto seed_and_fill = [&](pmem::MachineMemory& memory) {
    write_device(memory, a, old_a);
    write_device(memory, b, old_b);
    write_device(memory, c, old_c);
    check(fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(b)) == old_b &&
              fetch(memory, main, k0_alias(c)) == old_c,
          "I-cache setup did not fill stale A/B/C words");
    write_device(memory, a, new_a);
    write_device(memory, b, new_b);
    write_device(memory, c, new_c);
    write_device(memory, d, seed_d);
    check(memory.cpu_write(main, k0_alias(d), dirty_d, 4U, fault),
          "I-cache policy D-cache sentinel setup failed");
  };

  {
    pmem::MachineMemory memory(machine, instruction_index_policy_profile());
    seed_and_fill(memory);
    const auto data_before = memory.cosim_checkpoint().main_data_cache;
    check(memory.execute_cache_instruction(main, 0x01U, bare_index0, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              memory.cosim_checkpoint().main_data_cache == data_before,
          "CACHE1 changed D-cache state");
    check(fetch(memory, main, k0_alias(a)) == new_a &&
              fetch(memory, main, k0_alias(b)) == new_b &&
              fetch(memory, main, k0_alias(c)) == old_c &&
              read_device(memory, a) == new_a &&
              read_device(memory, b) == new_b &&
              read_device(memory, c) == new_c &&
              read_device(memory, d) == seed_d &&
              read_data(memory, main, k0_alias(d)) == dirty_d,
          "CACHE1 did not invalidate both same-index I-cache ways only or preserve the dirty D-cache sentinel");
  }

  {
    pmem::MachineMemory memory(machine, instruction_index_policy_profile());
    seed_and_fill(memory);
    check(memory.execute_cache_instruction(main, 0x01U, bare_index_bit2000,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              fetch(memory, main, k0_alias(a)) == new_a &&
              fetch(memory, main, k0_alias(b)) == new_b &&
              fetch(memory, main, k0_alias(c)) == old_c,
          "CACHE1 bare bit-0x2000 index did not select the same 128-set index");
  }

  {
    pmem::MachineMemory memory(machine, instruction_index_policy_profile());
    seed_and_fill(memory);
    const auto before = memory.cosim_checkpoint();
    check(memory.execute_cache_instruction(main, 0x03U, bare_index0, fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    const auto after = memory.cosim_checkpoint();
    check(fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(b)) == old_b &&
              fetch(memory, main, k0_alias(c)) == old_c &&
              read_device(memory, d) == seed_d &&
              read_data(memory, main, k0_alias(d)) == dirty_d && before == after,
          "CACHE3 changed fetch-visible I-cache, D-cache, or checkpoint state");
  }

  {
    pmem::MachineMemory memory(machine, instruction_index_policy_profile());
    seed_and_fill(memory);
    check(memory.execute_cache_instruction(main, 0x01U, bare_index0, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              memory.execute_cache_instruction(main, 0x03U, bare_index0, fault) ==
                  pcpu::MemoryCapabilityStatus::Success &&
              fetch(memory, main, k0_alias(a)) == new_a &&
              fetch(memory, main, k0_alias(b)) == new_b &&
              fetch(memory, main, k0_alias(c)) == old_c,
          "CACHE1 followed by CACHE3 did not preserve the observed paired-loop result");
  }

  {
    pmem::MachineMemory memory(machine, combined_cache_instruction_profile());
    seed_and_fill(memory);
    check(memory.execute_cache_instruction(main, 0x01U, bare_index0, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              fetch(memory, main, k0_alias(a)) == new_a,
          "combined CACHE14/CACHE1 profile routed selector 1 to the wrong policy");
  }
}

void test_cache_instruction_index_policy_rejections_and_revocation() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t code = pmem::kMainRamPhysicalBase + 0x8000U;
  constexpr std::uint32_t same_index = code + 0x2000U;
  constexpr std::uint32_t off_index = code + 64U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault{pcpu::MemoryFaultKind::BusError, 0x12345678U,
                          "sentinel"};

  pmem::MachineMemory unsupported(machine, pinned_test_cache_profile());
  check(unsupported.execute_cache_instruction(main, 0x01U, 0U, fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            fault.address == 0x12345678U,
        "default CACHE1 policy changed fault state or became active");

  const int owner = 19;
  for (const auto selector : {0x01U, 0x03U}) {
    pmem::MachineMemory memory(machine, instruction_index_policy_profile());
    write_device(memory, code, 0x11111111U + selector);
    check(fetch(memory, main, k0_alias(code)) == 0x11111111U + selector,
          "CACHE instruction-index revocation setup did not fill I-cache");
    pcpu::CpuState fetch_state = main;
    fetch_state.pc = k0_alias(code);
    pcpu::MemoryDispatchToken token;
    pcpu::CapturedFetchTicket ticket;
    bool fetched_word_valid = false;
    std::uint32_t fetched_word = 0U;
    pcpu::CapturedFetchOutcome outcome{};
    check(memory.begin_dispatch(&owner, selector, fetch_state, token) ==
              pcpu::MemoryCapabilityStatus::Success &&
              memory.capture_compiled_fetch(&owner, token, fetch_state,
                                            fetch_state.pc, ticket,
                                            fetched_word_valid, fetched_word,
                                            fault) ==
                  pcpu::MemoryCapabilityStatus::Success &&
              fetched_word_valid && fetched_word == 0x11111111U + selector &&
              memory.execute_cache_instruction(main, selector, 0U, fault) ==
                  pcpu::MemoryCapabilityStatus::Success &&
              !memory.dispatch_active(&owner, token, fetch_state) &&
              memory.accept_captured_fetch(&owner, token, ticket, fetch_state,
                                           fetch_state.pc, outcome) ==
                  pcpu::MemoryCapabilityStatus::Rejected,
          "CACHE instruction-index did not revoke dispatch and captured fetch authority");
  }

  pmem::MachineMemory rejected(machine, instruction_index_policy_profile());
  write_device(rejected, code, 0x22222222U);
  write_device(rejected, same_index, 0x33333333U);
  write_device(rejected, off_index, 0x44444444U);
  check(fetch(rejected, main, k0_alias(code)) == 0x22222222U &&
            fetch(rejected, main, k0_alias(same_index)) == 0x33333333U &&
            fetch(rejected, main, k0_alias(off_index)) == 0x44444444U,
        "CACHE1 rejection setup did not fill I-cache lines");
  write_device(rejected, code, 0xaaaaaaaaU);
  write_device(rejected, same_index, 0xbbbbbbbbU);
  write_device(rejected, off_index, 0xccccccccU);
  const auto before_rejections = rejected.cosim_checkpoint();

  pcpu::CpuState user = main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  pcpu::CpuState me = main;
  me.core = pcpu::CoreId::MediaEngine;
  pcpu::CpuState live_ll = main;
  live_ll.ll_valid = true;
  live_ll.ll_address = code;
  pcpu::CpuState no_interrupt_seed = main;
  no_interrupt_seed.interrupt_control_valid = false;
  pcpu::CpuState interrupts_enabled = main;
  interrupts_enabled.interrupt_control_enabled = true;
  pcpu::CpuState no_config = main;
  no_config.cop0.config_valid = false;
  pcpu::CpuState wrong_config = main;
  wrong_config.cop0.config = 0U;
  pcpu::CpuState no_tag = main;
  no_tag.cop0.tag_lo_valid = false;
  pcpu::CpuState nonzero_tag = main;
  nonzero_tag.cop0.tag_hi = 1U;
  pmem::CacheProfile bad_geometry = instruction_index_policy_profile();
  bad_geometry.main_cpu.set_count = 64U;
  pmem::MachineMemory wrong_geometry(machine, bad_geometry);

  check(rejected.execute_cache_instruction(main, 0x14U, 0U, fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            rejected.execute_cache_instruction(main, 0x02U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            rejected.execute_cache_instruction(main, 0x01U, 4U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x01U, 0x4000U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x01U, k0_alias(code),
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x03U, k0_alias(code),
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x03U, 0x4000U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x01U,
                                               code | 0xA0000000U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(user, 0x01U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(me, 0x01U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(live_ll, 0x01U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_interrupt_seed, 0x01U, 0U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(interrupts_enabled, 0x01U, 0U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_config, 0x01U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_config, 0x03U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(wrong_config, 0x01U, 0U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_tag, 0x01U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(nonzero_tag, 0x01U, 0U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            wrong_geometry.execute_cache_instruction(main, 0x01U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.cosim_checkpoint() == before_rejections,
        "unsupported CACHE1 form mutated memory/cache state before rejection");
}


void test_cache_instruction_lru_invalidate_policy_observed_rows() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t a = pmem::kMainRamPhysicalBase + 0x4000U;
  constexpr std::uint32_t b = a + 0x2000U;
  constexpr std::uint32_t c = a + 64U;
  constexpr std::uint32_t d = a + 128U;
  constexpr std::uint32_t old_a = 0x24020010U;
  constexpr std::uint32_t old_b = 0x24030010U;
  constexpr std::uint32_t old_c = 0x24040010U;
  constexpr std::uint32_t new_a = 0x24020020U;
  constexpr std::uint32_t new_b = 0x24030020U;
  constexpr std::uint32_t new_c = 0x24040020U;
  constexpr std::uint32_t seed_d = 0x51525354U;
  constexpr std::uint32_t dirty_d = 0xdadbdcddU;
  constexpr std::uint32_t bare_index0 = 0x00000000U;
  constexpr std::uint32_t bare_index_bit2000 = 0x00002000U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault;

  const auto seed_fill_and_mutate = [&](pmem::MachineMemory& memory) {
    write_device(memory, a, old_a);
    write_device(memory, b, old_b);
    write_device(memory, c, old_c);
    write_device(memory, d, seed_d);
    check(fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(b)) == old_b &&
              fetch(memory, main, k0_alias(c)) == old_c,
          "CACHE4 setup did not fill stale instruction lines");
    write_device(memory, a, new_a);
    write_device(memory, b, new_b);
    write_device(memory, c, new_c);
    check(memory.cpu_write(main, k0_alias(d), dirty_d, 4U, fault),
          "CACHE4 setup did not dirty the D-cache sentinel");
    check(fetch(memory, main, k0_alias(c)) == old_c &&
              fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(b)) == old_b,
          "CACHE4 stale observation setup changed instruction visibility");
  };

  {
    pmem::MachineMemory memory(machine,
                               instruction_lru_invalidate_policy_profile());
    seed_fill_and_mutate(memory);
    const auto data_before = memory.cosim_checkpoint().main_data_cache;
    check(memory.execute_cache_instruction(main, 0x04U, bare_index0, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              memory.cosim_checkpoint().main_data_cache == data_before,
          "CACHE4 changed D-cache state");
    check(fetch(memory, main, k0_alias(a)) == new_a &&
              fetch(memory, main, k0_alias(b)) == old_b &&
              fetch(memory, main, k0_alias(c)) == old_c &&
              read_device(memory, d) == seed_d &&
              read_data(memory, main, k0_alias(d)) == dirty_d,
          "CACHE4 did not invalidate exactly the oldest resident I-cache line");
  }

  {
    pmem::MachineMemory memory(machine,
                               instruction_lru_invalidate_policy_profile());
    seed_fill_and_mutate(memory);
    check(fetch(memory, main, k0_alias(a)) == old_a,
          "CACHE4 touch-A setup failed");
    check(memory.execute_cache_instruction(main, 0x04U, bare_index0, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(b)) == new_b &&
              fetch(memory, main, k0_alias(c)) == old_c,
          "CACHE4 did not use resident I-cache recency when selecting a line");
  }

  {
    pmem::MachineMemory memory(machine,
                               instruction_lru_invalidate_policy_profile());
    seed_fill_and_mutate(memory);
    check(memory.execute_cache_instruction(main, 0x04U, bare_index_bit2000,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              fetch(memory, main, k0_alias(a)) == new_a &&
              fetch(memory, main, k0_alias(b)) == old_b &&
              fetch(memory, main, k0_alias(c)) == old_c,
          "CACHE4 bit-0x2000 bare operand did not select the same index");
  }

  {
    pmem::MachineMemory memory(machine,
                               instruction_lru_invalidate_policy_profile());
    seed_fill_and_mutate(memory);
    check(memory.execute_cache_instruction(main, 0x04U, bare_index0, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              memory.execute_cache_instruction(main, 0x04U, bare_index0,
                                               fault) ==
                  pcpu::MemoryCapabilityStatus::Success &&
              fetch(memory, main, k0_alias(a)) == new_a &&
              fetch(memory, main, k0_alias(b)) == new_b &&
              fetch(memory, main, k0_alias(c)) == old_c,
          "two CACHE4 operations did not drain the two valid resident I-cache ways");
  }

  {
    pmem::MachineMemory empty(machine,
                              instruction_lru_invalidate_policy_profile());
    const auto before = empty.cosim_checkpoint();
    check(empty.execute_cache_instruction(main, 0x04U, bare_index0, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              empty.cosim_checkpoint() != before,
          "empty CACHE4 did not retire under the active policy");
    const auto after = empty.cosim_checkpoint();
    check(empty.execute_cache_instruction(main, 0x04U, bare_index0, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              empty.cosim_checkpoint() == after,
          "empty CACHE4 changed cache identity after runtime access was recorded");
  }

  {
    pmem::MachineMemory clean(machine,
                              instruction_lru_invalidate_policy_profile());
    write_device(clean, a, old_a);
    check(fetch(clean, main, k0_alias(a)) == old_a,
          "clean CACHE4 setup failed");
    write_device(clean, a, new_a);
    check(clean.execute_cache_instruction(main, 0x04U, bare_index0, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              fetch(clean, main, k0_alias(a)) == new_a,
          "CACHE4 did not invalidate a clean selected instruction line");
  }

  {
    pmem::MachineMemory memory(machine,
                               combined_instruction_lru_and_data_profile());
    seed_fill_and_mutate(memory);
    check(memory.execute_cache_instruction(main, 0x04U, bare_index0, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              fetch(memory, main, k0_alias(a)) == new_a,
          "combined CACHE14/CACHE4 profile routed selector 4 to the wrong policy");
  }
}


void test_cache_instruction_hit_invalidate_policy_observed_rows() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t a = pmem::kMainRamPhysicalBase + 0x7000U;
  constexpr std::uint32_t b = a + 0x2000U;
  constexpr std::uint32_t c = a + 64U;
  constexpr std::uint32_t m = a + 0x4000U;
  constexpr std::uint32_t d = a + 128U;
  constexpr std::uint32_t old_a = 0x24020010U;
  constexpr std::uint32_t old_b = 0x24030010U;
  constexpr std::uint32_t old_c = 0x24040010U;
  constexpr std::uint32_t old_m = 0x24050010U;
  constexpr std::uint32_t new_a = 0x24020020U;
  constexpr std::uint32_t new_b = 0x24030020U;
  constexpr std::uint32_t new_c = 0x24040020U;
  constexpr std::uint32_t new_m = 0x24050030U;
  constexpr std::uint32_t seed_d = 0x61626364U;
  constexpr std::uint32_t dirty_d = 0xd6d7d8d9U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault;

  const auto seed_fill_and_mutate = [&](pmem::MachineMemory& memory) {
    write_device(memory, a, old_a);
    write_device(memory, b, old_b);
    write_device(memory, c, old_c);
    write_device(memory, m, old_m);
    write_device(memory, d, seed_d);
    check(fetch(memory, main, k0_alias(c)) == old_c &&
              fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(b)) == old_b,
          "CACHE8 setup did not fill stale C/A/B instruction lines");
    write_device(memory, a, new_a);
    write_device(memory, b, new_b);
    write_device(memory, c, new_c);
    check(memory.cpu_write(main, k0_alias(d), dirty_d, 4U, fault),
          "CACHE8 setup did not dirty the D-cache sentinel");
    check(fetch(memory, main, k0_alias(c)) == old_c &&
              fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(b)) == old_b,
          "CACHE8 stale C/A/B observation setup changed instruction visibility");
  };

  {
    pmem::MachineMemory memory(machine,
                               instruction_hit_invalidate_policy_profile());
    seed_fill_and_mutate(memory);
    const auto data_before = memory.cosim_checkpoint().main_data_cache;
    check(memory.execute_cache_instruction(main, 0x08U, k0_alias(a), fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    const auto after = memory.cosim_checkpoint();
    check(after.main_data_cache == data_before,
          "CACHE8 hit invalidation changed D-cache state");
    write_device(memory, m, new_m);
    check(fetch(memory, main, k0_alias(c)) == old_c &&
              fetch(memory, main, k0_alias(b)) == old_b &&
              fetch(memory, main, k0_alias(a)) == new_a &&
              fetch(memory, main, k0_alias(m)) == new_m &&
              read_device(memory, a) == new_a &&
              read_device(memory, b) == new_b &&
              read_device(memory, c) == new_c &&
              read_device(memory, m) == new_m &&
              read_device(memory, d) == seed_d &&
              read_data(memory, main, k0_alias(d)) == dirty_d,
          "CACHE8 hit did not selectively invalidate the matching physical I-cache line or preserve D-cache state");
  }

  {
    pmem::MachineMemory memory(machine,
                               instruction_hit_invalidate_policy_profile());
    seed_fill_and_mutate(memory);
    const auto instruction_before =
        memory.cosim_checkpoint().main_instruction_cache;
    check(memory.execute_cache_instruction(main, 0x08U, k0_alias(m), fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    check(memory.cosim_checkpoint().main_instruction_cache ==
              instruction_before,
          "CACHE8 miss filled or changed I-cache set generation");
    write_device(memory, m, new_m);
    check(fetch(memory, main, k0_alias(c)) == old_c &&
              fetch(memory, main, k0_alias(b)) == old_b &&
              fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(m)) == new_m &&
              read_data(memory, main, k0_alias(d)) == dirty_d,
          "CACHE8 miss changed resident I-cache lines, filled M, or disturbed D-cache state");
  }

  {
    pmem::MachineMemory memory(machine,
                               instruction_hit_invalidate_policy_profile());
    seed_fill_and_mutate(memory);
    check(memory.execute_cache_instruction(main, 0x08U, k0_alias(b), fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    write_device(memory, m, new_m);
    check(fetch(memory, main, k0_alias(c)) == old_c &&
              fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(b)) == new_b &&
              fetch(memory, main, k0_alias(m)) == new_m,
          "CACHE8 did not use the translated physical tag; same-index A was incorrectly invalidated for B");
  }
}

void test_cache_instruction_hit_invalidate_measured_offsets_policy_observed_rows() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t a = pmem::kMainRamPhysicalBase + 0xb000U;
  constexpr std::uint32_t b = a + 0x2000U;
  constexpr std::uint32_t c = a + 64U;
  constexpr std::uint32_t m = a + 0x4000U;
  constexpr std::uint32_t d = a + 128U;
  constexpr std::uint32_t old_a = 0x24420001U;
  constexpr std::uint32_t old_b = 0x24420011U;
  constexpr std::uint32_t old_c = 0x24420021U;
  constexpr std::uint32_t old_m = 0x24420031U;
  constexpr std::uint32_t new_a = 0x24420002U;
  constexpr std::uint32_t new_b = 0x24420012U;
  constexpr std::uint32_t new_c = 0x24420022U;
  constexpr std::uint32_t new_m = 0x24420033U;
  constexpr std::uint32_t seed_d = 0xc8c8c8c8U;
  constexpr std::uint32_t dirty_d = 0xd8d8d8d8U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault;

  const auto seed_fill_and_mutate = [&](pmem::MachineMemory& memory) {
    write_device(memory, a, old_a);
    write_device(memory, b, old_b);
    write_device(memory, c, old_c);
    write_device(memory, m, old_m);
    write_device(memory, d, seed_d);
    check(fetch(memory, main, k0_alias(c)) == old_c &&
              fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(b)) == old_b,
          "CACHE8 measured-offset setup did not fill stale C/A/B instruction lines");
    write_device(memory, a, new_a);
    write_device(memory, b, new_b);
    write_device(memory, c, new_c);
    check(memory.cpu_write(main, k0_alias(d), dirty_d, 4U, fault),
          "CACHE8 measured-offset setup did not dirty the D-cache sentinel");
    check(fetch(memory, main, k0_alias(c)) == old_c &&
              fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(b)) == old_b,
          "CACHE8 measured-offset stale observation setup changed instruction visibility");
  };

  for (const auto offset : {0U, 0x28U, 0x3cU}) {
    pmem::MachineMemory memory(
        machine, instruction_hit_invalidate_measured_offsets_policy_profile());
    seed_fill_and_mutate(memory);
    const auto data_before = memory.cosim_checkpoint().main_data_cache;
    check(memory.execute_cache_instruction(main, 0x08U, k0_alias(a) + offset,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    const auto after = memory.cosim_checkpoint();
    check(after.main_data_cache == data_before,
          "CACHE8 measured-offset hit changed D-cache state");
    write_device(memory, m, new_m);
    check(fetch(memory, main, k0_alias(c)) == old_c &&
              fetch(memory, main, k0_alias(b)) == old_b &&
              fetch(memory, main, k0_alias(a)) == new_a &&
              fetch(memory, main, k0_alias(m)) == new_m &&
              read_device(memory, a) == new_a &&
              read_device(memory, b) == new_b &&
              read_device(memory, c) == new_c &&
              read_device(memory, m) == new_m &&
              read_device(memory, d) == seed_d &&
              read_data(memory, main, k0_alias(d)) == dirty_d,
          "CACHE8 measured-offset hit did not invalidate the containing instruction line or preserve controls");
  }

  {
    pmem::MachineMemory memory(
        machine, instruction_hit_invalidate_measured_offsets_policy_profile());
    seed_fill_and_mutate(memory);
    const auto instruction_before =
        memory.cosim_checkpoint().main_instruction_cache;
    check(memory.execute_cache_instruction(main, 0x08U, k0_alias(m) + 0x3cU,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    check(memory.cosim_checkpoint().main_instruction_cache ==
              instruction_before,
          "CACHE8 measured-offset miss filled or changed I-cache set generation");
    write_device(memory, m, new_m);
    check(fetch(memory, main, k0_alias(c)) == old_c &&
              fetch(memory, main, k0_alias(b)) == old_b &&
              fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(m)) == new_m &&
              read_data(memory, main, k0_alias(d)) == dirty_d,
          "CACHE8 measured-offset miss changed resident instruction lines, filled M, or disturbed D-cache state");
  }

  {
    pmem::MachineMemory memory(
        machine, instruction_hit_invalidate_measured_offsets_policy_profile());
    seed_fill_and_mutate(memory);
    check(memory.execute_cache_instruction(main, 0x08U, k0_alias(b) + 0x28U,
                                           fault) ==
              pcpu::MemoryCapabilityStatus::Success,
          fault.message);
    write_device(memory, m, new_m);
    check(fetch(memory, main, k0_alias(c)) == old_c &&
              fetch(memory, main, k0_alias(a)) == old_a &&
              fetch(memory, main, k0_alias(b)) == new_b &&
              fetch(memory, main, k0_alias(m)) == new_m,
          "CACHE8 measured-offset did not use the containing physical line for the selected tag");
  }
}

void test_cache_instruction_hit_invalidate_measured_offsets_policy_rejections_and_identity() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t code = pmem::kMainRamPhysicalBase + 0xd000U;
  constexpr std::uint32_t same_index = code + 0x2000U;
  constexpr std::uint32_t off_index = code + 64U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault{pcpu::MemoryFaultKind::BusError, 0x12345678U,
                          "sentinel"};

  // A valid containing line at the RAM boundary must not be checked as EA+63:
  // offset 0x3c still operates entirely on the final mapped 64-byte line.
  pmem::MachineMemory last_line_memory(
      machine, instruction_hit_invalidate_measured_offsets_policy_profile());
  constexpr std::uint32_t last_line = 0x09ffffc0U;
  write_device(last_line_memory, last_line, 0x24420001U);
  check(fetch(last_line_memory, main, k0_alias(last_line)) == 0x24420001U,
        "CACHE8 final RAM line setup failed");
  write_device(last_line_memory, last_line, 0x24420002U);
  check(last_line_memory.execute_cache_instruction(
            main, 0x08U, k0_alias(last_line) + 0x3cU, fault) ==
            pcpu::MemoryCapabilityStatus::Success &&
            fetch(last_line_memory, main, k0_alias(last_line)) == 0x24420002U,
        "CACHE8 containing-line validation crossed the valid RAM boundary");

  pmem::MachineMemory aligned_policy(machine,
                                     instruction_hit_invalidate_policy_profile());
  write_device(aligned_policy, code, 0x11111111U);
  check(fetch(aligned_policy, main, k0_alias(code)) == 0x11111111U,
        "CACHE8 aligned-policy regression setup did not fill I-cache");
  write_device(aligned_policy, code, 0x22222222U);
  const auto aligned_before = aligned_policy.cosim_checkpoint();
  check(aligned_policy.execute_cache_instruction(main, 0x08U,
                                                 k0_alias(code) + 0x28U,
                                                 fault) ==
            pcpu::MemoryCapabilityStatus::Rejected &&
            fault.message ==
                "CACHE instruction hit-invalidate effective address must be line aligned" &&
            aligned_policy.cosim_checkpoint() == aligned_before,
        "existing aligned CACHE8 policy did not preserve its offset rejection");

  pmem::MachineMemory rejected(
      machine, instruction_hit_invalidate_measured_offsets_policy_profile());
  write_device(rejected, code, 0x11111111U);
  write_device(rejected, same_index, 0x22222222U);
  write_device(rejected, off_index, 0x33333333U);
  check(fetch(rejected, main, k0_alias(code)) == 0x11111111U &&
            fetch(rejected, main, k0_alias(same_index)) == 0x22222222U &&
            fetch(rejected, main, k0_alias(off_index)) == 0x33333333U,
        "CACHE8 measured-offset rejection setup did not fill I-cache lines");
  write_device(rejected, code, 0xaaaaaaaaU);
  write_device(rejected, same_index, 0xbbbbbbbbU);
  write_device(rejected, off_index, 0xccccccccU);
  const auto before_rejections = rejected.cosim_checkpoint();

  pcpu::CpuState user = main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  pcpu::CpuState me = main;
  me.core = pcpu::CoreId::MediaEngine;
  pcpu::CpuState live_ll = main;
  live_ll.ll_valid = true;
  live_ll.ll_address = code;
  pcpu::CpuState no_interrupt_seed = main;
  no_interrupt_seed.interrupt_control_valid = false;
  pcpu::CpuState interrupts_enabled = main;
  interrupts_enabled.interrupt_control_enabled = true;
  pcpu::CpuState no_config = main;
  no_config.cop0.config_valid = false;
  pcpu::CpuState wrong_config = main;
  wrong_config.cop0.config = 0x00000680U;
  pcpu::CpuState no_tag = main;
  no_tag.cop0.tag_lo_valid = false;
  pcpu::CpuState no_tag_hi = main;
  no_tag_hi.cop0.tag_hi_valid = false;
  pcpu::CpuState nonzero_tag = main;
  nonzero_tag.cop0.tag_hi = 1U;
  pmem::CacheProfile bad_geometry =
      instruction_hit_invalidate_measured_offsets_policy_profile();
  bad_geometry.main_cpu.set_count = 64U;
  pmem::MachineMemory wrong_geometry(machine, bad_geometry);
  pmem::CacheProfile invalid_policy_profile =
      instruction_hit_invalidate_measured_offsets_policy_profile();
  invalid_policy_profile.main_instruction_hit_invalidate_policy =
      static_cast<pmem::CacheInstructionHitInvalidatePolicy>(0xffU);
  pmem::MachineMemory invalid_policy(machine, invalid_policy_profile);
  pmem::MachineMemory protected_memory(
      machine, instruction_hit_invalidate_measured_offsets_policy_profile(),
      std::make_unique<RejectingCacheOperationDevice>());
  write_device(protected_memory, code, 0x44444444U);
  write_device(protected_memory, off_index, 0x55555555U);
  check(fetch(protected_memory, main, k0_alias(code)) == 0x44444444U,
        "CACHE8 measured-offset protected setup did not fill I-cache");
  check(protected_memory.cpu_write(main, k0_alias(off_index), 0xd0d0d0d0U,
                                   4U, fault),
        "CACHE8 measured-offset protected setup did not dirty D-cache");
  write_device(protected_memory, code, 0xaaaaaaaaU);
  const auto before_protected_rejection = protected_memory.cosim_checkpoint();

  const auto check_reject_preserves = [&](pmem::MachineMemory& memory,
                                          const pcpu::CpuState& state,
                                          const std::uint32_t selector,
                                          const std::uint32_t address) {
    return memory.execute_cache_instruction(state, selector, address, fault) ==
           pcpu::MemoryCapabilityStatus::Rejected;
  };

  check(check_reject_preserves(rejected, main, 0x08U, k0_alias(code) + 4U) &&
            check_reject_preserves(rejected, main, 0x08U,
                                   code | 0xA0000000U) &&
            check_reject_preserves(rejected, main, 0x08U,
                                   pmem::kVramPhysicalBase | 0x80000000U) &&
            check_reject_preserves(rejected, main, 0x08U, 0x9c000028U) &&
            check_reject_preserves(rejected, main, 0x08U, 0x8a000028U) &&
            check_reject_preserves(rejected, main, 0x08U, 0x28U) &&
            check_reject_preserves(rejected, user, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            check_reject_preserves(rejected, me, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            check_reject_preserves(rejected, live_ll, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            check_reject_preserves(rejected, no_interrupt_seed, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            check_reject_preserves(rejected, interrupts_enabled, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            check_reject_preserves(rejected, no_config, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            check_reject_preserves(rejected, wrong_config, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            check_reject_preserves(rejected, no_tag, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            check_reject_preserves(rejected, no_tag_hi, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            check_reject_preserves(rejected, nonzero_tag, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            check_reject_preserves(wrong_geometry, main, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            check_reject_preserves(invalid_policy, main, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            check_reject_preserves(protected_memory, main, 0x08U,
                                   k0_alias(code) + 0x28U) &&
            protected_memory.cosim_checkpoint() == before_protected_rejection &&
            rejected.cosim_checkpoint() == before_rejections,
        "unsupported measured-offset CACHE8 form mutated state before rejection");

  pmem::MachineMemory revoke(
      machine, instruction_hit_invalidate_measured_offsets_policy_profile());
  write_device(revoke, code, 0x24020010U);
  check(fetch(revoke, main, k0_alias(code)) == 0x24020010U,
        "CACHE8 measured-offset revocation setup did not fill I-cache");
  const int owner = 39;
  pcpu::CpuState fetch_state = main;
  fetch_state.pc = k0_alias(code);
  pcpu::MemoryDispatchToken token;
  pcpu::CapturedFetchTicket ticket;
  bool fetched_word_valid = false;
  std::uint32_t fetched_word = 0U;
  pcpu::CapturedFetchOutcome outcome{};
  check(revoke.begin_dispatch(&owner, 8U, fetch_state, token) ==
            pcpu::MemoryCapabilityStatus::Success &&
            revoke.capture_compiled_fetch(&owner, token, fetch_state,
                                          fetch_state.pc, ticket,
                                          fetched_word_valid, fetched_word,
                                          fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            fetched_word_valid && fetched_word == 0x24020010U &&
            revoke.execute_cache_instruction(main, 0x08U,
                                             k0_alias(code) + 0x28U,
                                             fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            !revoke.dispatch_active(&owner, token, fetch_state) &&
            revoke.accept_captured_fetch(&owner, token, ticket, fetch_state,
                                         fetch_state.pc, outcome) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "CACHE8 measured-offset did not revoke dispatch and captured fetch authority");

  pmem::MachineMemory default_policy(machine, pinned_test_cache_profile());
  pmem::MachineMemory same_default(machine, pinned_test_cache_profile());
  pmem::MachineMemory aligned_policy_identity(
      machine, instruction_hit_invalidate_policy_profile());
  pmem::MachineMemory same_aligned_policy(
      machine, instruction_hit_invalidate_policy_profile());
  pmem::MachineMemory measured_policy(
      machine, instruction_hit_invalidate_measured_offsets_policy_profile());
  pmem::MachineMemory same_measured_policy(
      machine, instruction_hit_invalidate_measured_offsets_policy_profile());
  pmem::MachineMemory lru_policy(
      machine, instruction_lru_invalidate_policy_profile());
  check(default_policy.cosim_checkpoint() == same_default.cosim_checkpoint() &&
            aligned_policy_identity.cosim_checkpoint() ==
                same_aligned_policy.cosim_checkpoint() &&
            measured_policy.cosim_checkpoint() ==
                same_measured_policy.cosim_checkpoint() &&
            default_policy.cosim_checkpoint() !=
                aligned_policy_identity.cosim_checkpoint() &&
            default_policy.cosim_checkpoint() !=
                measured_policy.cosim_checkpoint() &&
            aligned_policy_identity.cosim_checkpoint() !=
                measured_policy.cosim_checkpoint() &&
            lru_policy.cosim_checkpoint() !=
                measured_policy.cosim_checkpoint(),
        "CACHE8 measured-offset policy identity is missing or aliases another cache policy");
}

void test_cache8_source_enabled_latch_contract() {
  const auto machine = psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t a = pmem::kMainRamPhysicalBase + 0xd000U;
  constexpr std::uint32_t b = a + 0x2000U;
  constexpr std::uint32_t c = a + 64U;
  constexpr std::uint32_t cold = a + 0x4000U;
  constexpr std::uint32_t d = a + 128U;
  auto enabled = zero_tag_instruction_state();
  enabled.interrupt_control_enabled = true;
  enabled.cop0.status |= 1U;
  const auto cpu_before = enabled;
  pcpu::MemoryFault fault;

  // These test the source-backed model, not a new hardware observation.
  for (const auto offset : {0U, 0x28U, 0x3cU}) {
    pmem::MachineMemory memory(
        machine, instruction_hit_invalidate_source_enabled_policy_profile());
    write_device(memory, a, 0x24420001U);
    write_device(memory, b, 0x24420011U);
    write_device(memory, c, 0x24420021U);
    write_device(memory, cold, 0x24420031U);
    write_device(memory, d, 0x61626364U);
    check(fetch(memory, enabled, k0_alias(c)) == 0x24420021U &&
              fetch(memory, enabled, k0_alias(a)) == 0x24420001U &&
              fetch(memory, enabled, k0_alias(b)) == 0x24420011U,
          "CACHE8 enabled-latch setup failed");
    write_device(memory, a, 0x24420002U);
    write_device(memory, b, 0x24420012U);
    write_device(memory, c, 0x24420022U);
    check(memory.cpu_write(enabled, k0_alias(d), 0xd6d7d8d9U, 4U, fault),
          "CACHE8 enabled-latch D-cache setup failed");
    const auto before = memory.cosim_checkpoint();
    check(memory.execute_cache_instruction(enabled, 0x08U,
                                            k0_alias(cold) + offset, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              memory.cosim_checkpoint() == before,
          "CACHE8 enabled-latch miss filled or changed resident state");
    write_device(memory, cold, 0x24420032U);
    check(memory.execute_cache_instruction(enabled, 0x08U,
                                            k0_alias(a) + offset, fault) ==
              pcpu::MemoryCapabilityStatus::Success &&
              memory.cosim_checkpoint().main_data_cache == before.main_data_cache,
          "CACHE8 enabled-latch hit changed D-cache state");
    check(fetch(memory, enabled, k0_alias(c)) == 0x24420021U &&
              fetch(memory, enabled, k0_alias(b)) == 0x24420011U &&
              fetch(memory, enabled, k0_alias(a)) == 0x24420002U &&
              fetch(memory, enabled, k0_alias(cold)) == 0x24420032U &&
              read_device(memory, d) == 0x61626364U &&
              read_data(memory, enabled, k0_alias(d)) == 0xd6d7d8d9U &&
              pcpu::same_cpu_state(enabled, cpu_before),
          "CACHE8 enabled-latch model changed peers, dirty D, or CPU/IRQ state");
  }

  pmem::MachineMemory memory(
      machine, instruction_hit_invalidate_source_enabled_policy_profile());
  write_device(memory, a, 0x24420001U);
  check(fetch(memory, enabled, k0_alias(a)) == 0x24420001U,
        "CACHE8 enabled-latch rejection setup failed");
  write_device(memory, a, 0x24420002U);
  const auto before = memory.cosim_checkpoint();
  const auto reject = [&](const pcpu::CpuState& state, std::uint32_t address) {
    const auto state_before = state;
    check(memory.execute_cache_instruction(state, 0x08U, address, fault) ==
              pcpu::MemoryCapabilityStatus::Rejected &&
              memory.cosim_checkpoint() == before &&
              pcpu::same_cpu_state(state, state_before),
          "CACHE8 enabled-latch unsupported caller changed state");
  };
  auto state = enabled;
  state.interrupt_control_valid = false;
  reject(state, k0_alias(a));
  state = enabled;
  state.cop0.status &= ~1U;
  reject(state, k0_alias(a));
  state = enabled;
  state.interrupt_control_enabled = false;
  reject(state, k0_alias(a));
  state = enabled;
  state.ll_valid = true;
  reject(state, k0_alias(a));
  state = enabled;
  state.core = pcpu::CoreId::MediaEngine;
  reject(state, k0_alias(a));
  state = enabled;
  state.set_base_privilege(pcpu::PrivilegeMode::User);
  reject(state, k0_alias(a));
  state = enabled;
  state.cop0.config = 0x680U;
  reject(state, k0_alias(a));
  state = enabled;
  state.cop0.tag_hi = 1U;
  reject(state, k0_alias(a));
  reject(enabled, k0_alias(a) + 4U);
  reject(enabled, a | 0xa0000000U);
  reject(enabled, pmem::kVramPhysicalBase | 0x80000000U);
  reject(enabled, 0x8a000000U);

  // The older measured models retain their explicit disabled-latch guard.
  for (const auto profile : {instruction_hit_invalidate_policy_profile(),
                            instruction_hit_invalidate_measured_offsets_policy_profile()}) {
    pmem::MachineMemory old(machine, profile);
    write_device(old, a, 0x24420001U);
    check(fetch(old, enabled, k0_alias(a)) == 0x24420001U,
          "CACHE8 legacy rejection setup failed");
    const auto old_before = old.cosim_checkpoint();
    check(old.execute_cache_instruction(enabled, 0x08U, k0_alias(a), fault) ==
              pcpu::MemoryCapabilityStatus::Rejected &&
              fault.message.find("explicit disabled") != std::string::npos &&
              old.cosim_checkpoint() == old_before,
          "CACHE8 source model weakened a legacy profile");
  }
  const auto disabled = zero_tag_instruction_state();
  check(memory.execute_cache_instruction(disabled, 0x08U, k0_alias(a), fault) ==
            pcpu::MemoryCapabilityStatus::Success &&
            fetch(memory, disabled, k0_alias(a)) == 0x24420002U,
        "CACHE8 source model lost the existing disabled-latch contract");
  pmem::MachineMemory same(machine,
      instruction_hit_invalidate_source_enabled_policy_profile());
  pmem::MachineMemory measured(machine,
      instruction_hit_invalidate_measured_offsets_policy_profile());
  pmem::MachineMemory source(machine,
      instruction_hit_invalidate_source_enabled_policy_profile());
  check(same.cosim_checkpoint() == source.cosim_checkpoint() &&
            source.cosim_checkpoint() != measured.cosim_checkpoint(),
        "CACHE8 source model identity aliases the measured policy");
}

void test_cache_instruction_hit_invalidate_policy_rejections_and_revocation() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t code = pmem::kMainRamPhysicalBase + 0x9000U;
  constexpr std::uint32_t same_index = code + 0x2000U;
  constexpr std::uint32_t off_index = code + 64U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault{pcpu::MemoryFaultKind::BusError, 0x12345678U,
                          "sentinel"};

  pmem::MachineMemory unsupported(machine, pinned_test_cache_profile());
  check(unsupported.execute_cache_instruction(main, 0x08U, k0_alias(code),
                                              fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            fault.address == 0x12345678U,
        "default CACHE8 policy changed fault state or became active");

  pmem::MachineMemory revoke(machine,
                             instruction_hit_invalidate_policy_profile());
  write_device(revoke, code, 0x24020010U);
  check(fetch(revoke, main, k0_alias(code)) == 0x24020010U,
        "CACHE8 revocation setup did not fill I-cache");
  const int owner = 29;
  pcpu::CpuState fetch_state = main;
  fetch_state.pc = k0_alias(code);
  pcpu::MemoryDispatchToken token;
  pcpu::CapturedFetchTicket ticket;
  bool fetched_word_valid = false;
  std::uint32_t fetched_word = 0U;
  pcpu::CapturedFetchOutcome outcome{};
  check(revoke.begin_dispatch(&owner, 8U, fetch_state, token) ==
            pcpu::MemoryCapabilityStatus::Success &&
            revoke.capture_compiled_fetch(&owner, token, fetch_state,
                                          fetch_state.pc, ticket,
                                          fetched_word_valid, fetched_word,
                                          fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            fetched_word_valid && fetched_word == 0x24020010U &&
            revoke.execute_cache_instruction(main, 0x08U, k0_alias(code),
                                             fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            !revoke.dispatch_active(&owner, token, fetch_state) &&
            revoke.accept_captured_fetch(&owner, token, ticket, fetch_state,
                                         fetch_state.pc, outcome) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "CACHE8 did not revoke dispatch and captured fetch authority");

  pmem::MachineMemory rejected(machine,
                               instruction_hit_invalidate_policy_profile());
  write_device(rejected, code, 0x11111111U);
  write_device(rejected, same_index, 0x22222222U);
  write_device(rejected, off_index, 0x33333333U);
  check(fetch(rejected, main, k0_alias(code)) == 0x11111111U &&
            fetch(rejected, main, k0_alias(same_index)) == 0x22222222U &&
            fetch(rejected, main, k0_alias(off_index)) == 0x33333333U,
        "CACHE8 rejection setup did not fill I-cache lines");
  write_device(rejected, code, 0xaaaaaaaaU);
  write_device(rejected, same_index, 0xbbbbbbbbU);
  write_device(rejected, off_index, 0xccccccccU);
  const auto before_rejections = rejected.cosim_checkpoint();

  pcpu::CpuState user = main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  pcpu::CpuState me = main;
  me.core = pcpu::CoreId::MediaEngine;
  pcpu::CpuState live_ll = main;
  live_ll.ll_valid = true;
  live_ll.ll_address = code;
  pcpu::CpuState no_interrupt_seed = main;
  no_interrupt_seed.interrupt_control_valid = false;
  pcpu::CpuState interrupts_enabled = main;
  interrupts_enabled.interrupt_control_enabled = true;
  pcpu::CpuState no_config = main;
  no_config.cop0.config_valid = false;
  pcpu::CpuState wrong_config_span = main;
  wrong_config_span.cop0.config = 0U;
  pcpu::CpuState wrong_config_value = main;
  wrong_config_value.cop0.config = 0x00000680U;
  pcpu::CpuState no_tag = main;
  no_tag.cop0.tag_lo_valid = false;
  pcpu::CpuState no_tag_hi = main;
  no_tag_hi.cop0.tag_hi_valid = false;
  pcpu::CpuState nonzero_tag = main;
  nonzero_tag.cop0.tag_hi = 1U;
  pmem::CacheProfile bad_geometry = instruction_hit_invalidate_policy_profile();
  bad_geometry.main_cpu.set_count = 64U;
  pmem::MachineMemory wrong_geometry(machine, bad_geometry);
  pmem::CacheProfile invalid_policy_profile = instruction_hit_invalidate_policy_profile();
  invalid_policy_profile.main_instruction_hit_invalidate_policy =
      static_cast<pmem::CacheInstructionHitInvalidatePolicy>(0xffU);
  pmem::MachineMemory invalid_policy(machine, invalid_policy_profile);
  pmem::MachineMemory protected_memory(
      machine, instruction_hit_invalidate_policy_profile(),
      std::make_unique<RejectingCacheOperationDevice>());
  write_device(protected_memory, code, 0x44444444U);
  write_device(protected_memory, off_index, 0x55555555U);
  check(fetch(protected_memory, main, k0_alias(code)) == 0x44444444U,
        "CACHE8 protected-memory setup did not fill I-cache");
  check(protected_memory.cpu_write(main, k0_alias(off_index), 0xd0d0d0d0U,
                                   4U, fault),
        "CACHE8 protected-memory setup did not dirty D-cache");
  write_device(protected_memory, code, 0xaaaaaaaaU);
  const auto before_protected_rejection = protected_memory.cosim_checkpoint();

  check(rejected.execute_cache_instruction(main, 0x01U, k0_alias(code),
                                           fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            rejected.execute_cache_instruction(main, 0x04U, k0_alias(code),
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            rejected.execute_cache_instruction(main, 0x08U, k0_alias(code) + 4U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x08U,
                                               code | 0xA0000000U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x08U,
                                               pmem::kVramPhysicalBase |
                                                   0x80000000U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x08U, 0x9c000000U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x08U, 0x8a000000U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x08U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(user, 0x08U, k0_alias(code),
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(me, 0x08U, k0_alias(code),
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(live_ll, 0x08U, k0_alias(code),
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_interrupt_seed, 0x08U,
                                               k0_alias(code), fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(interrupts_enabled, 0x08U,
                                               k0_alias(code), fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_config, 0x08U, k0_alias(code),
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(wrong_config_span, 0x08U,
                                               k0_alias(code), fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(wrong_config_value, 0x08U,
                                               k0_alias(code), fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_tag, 0x08U, k0_alias(code),
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_tag_hi, 0x08U,
                                               k0_alias(code), fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(nonzero_tag, 0x08U,
                                               k0_alias(code), fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            wrong_geometry.execute_cache_instruction(main, 0x08U,
                                                     k0_alias(code), fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            invalid_policy.execute_cache_instruction(main, 0x08U,
                                                     k0_alias(code), fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            protected_memory.execute_cache_instruction(main, 0x08U,
                                                       k0_alias(code), fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            protected_memory.cosim_checkpoint() == before_protected_rejection &&
            rejected.cosim_checkpoint() == before_rejections,
        "unsupported CACHE8 form mutated memory/cache state before rejection");
}

void test_cache_instruction_lru_invalidate_policy_rejections_and_revocation() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  constexpr std::uint32_t code = pmem::kMainRamPhysicalBase + 0x8000U;
  constexpr std::uint32_t same_index = code + 0x2000U;
  constexpr std::uint32_t off_index = code + 64U;
  const auto main = zero_tag_instruction_state();
  pcpu::MemoryFault fault{pcpu::MemoryFaultKind::BusError, 0x12345678U,
                          "sentinel"};

  pmem::MachineMemory unsupported(machine, pinned_test_cache_profile());
  check(unsupported.execute_cache_instruction(main, 0x04U, 0U, fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            fault.address == 0x12345678U,
        "default CACHE4 policy changed fault state or became active");

  pmem::MachineMemory cache14_only(machine, cache_index_policy_profile());
  check(cache14_only.execute_cache_instruction(main, 0x04U, 0U, fault) ==
            pcpu::MemoryCapabilityStatus::Rejected,
        "CACHE14-only profile no longer preserves the historical selector diagnostic");

  pmem::MachineMemory revoke(machine,
                             instruction_lru_invalidate_policy_profile());
  write_device(revoke, code, 0x24020010U);
  check(fetch(revoke, main, k0_alias(code)) == 0x24020010U,
        "CACHE4 revocation setup did not fill I-cache");
  const int owner = 23;
  pcpu::CpuState fetch_state = main;
  fetch_state.pc = k0_alias(code);
  pcpu::MemoryDispatchToken token;
  pcpu::CapturedFetchTicket ticket;
  bool fetched_word_valid = false;
  std::uint32_t fetched_word = 0U;
  pcpu::CapturedFetchOutcome outcome{};
  check(revoke.begin_dispatch(&owner, 4U, fetch_state, token) ==
            pcpu::MemoryCapabilityStatus::Success &&
            revoke.capture_compiled_fetch(&owner, token, fetch_state,
                                          fetch_state.pc, ticket,
                                          fetched_word_valid, fetched_word,
                                          fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            fetched_word_valid && fetched_word == 0x24020010U &&
            revoke.execute_cache_instruction(main, 0x04U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Success &&
            !revoke.dispatch_active(&owner, token, fetch_state) &&
            revoke.accept_captured_fetch(&owner, token, ticket, fetch_state,
                                         fetch_state.pc, outcome) ==
                pcpu::MemoryCapabilityStatus::Rejected,
        "CACHE4 did not revoke dispatch and captured fetch authority");

  pmem::MachineMemory enabled_latch(machine,
                                   instruction_lru_invalidate_policy_profile());
  write_device(enabled_latch, code, 0x11111111U);
  write_device(enabled_latch, same_index, 0x22222222U);
  check(fetch(enabled_latch, main, k0_alias(code)) == 0x11111111U &&
            fetch(enabled_latch, main, k0_alias(same_index)) == 0x22222222U,
        "enabled-latch CACHE4 setup did not fill I-cache lines");
  write_device(enabled_latch, code, 0xaaaaaaaaU);
  write_device(enabled_latch, same_index, 0xbbbbbbbbU);
  auto enabled_interrupts = main;
  enabled_interrupts.interrupt_control_enabled = true;
  check(enabled_latch.execute_cache_instruction(enabled_interrupts, 0x04U, 0U,
                                                fault) ==
            pcpu::MemoryCapabilityStatus::Success &&
            fetch(enabled_latch, main, k0_alias(code)) == 0xaaaaaaaaU &&
            fetch(enabled_latch, main, k0_alias(same_index)) == 0x22222222U,
        "enabled-latch CACHE4 did not retain the qualified oldest-resident result");

  pmem::MachineMemory rejected(machine,
                               instruction_lru_invalidate_policy_profile());
  write_device(rejected, code, 0x11111111U);
  write_device(rejected, same_index, 0x22222222U);
  write_device(rejected, off_index, 0x33333333U);
  check(fetch(rejected, main, k0_alias(code)) == 0x11111111U &&
            fetch(rejected, main, k0_alias(same_index)) == 0x22222222U &&
            fetch(rejected, main, k0_alias(off_index)) == 0x33333333U,
        "CACHE4 rejection setup did not fill I-cache lines");
  write_device(rejected, code, 0xaaaaaaaaU);
  write_device(rejected, same_index, 0xbbbbbbbbU);
  write_device(rejected, off_index, 0xccccccccU);
  const auto before_rejections = rejected.cosim_checkpoint();

  pcpu::CpuState user = main;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  pcpu::CpuState me = main;
  me.core = pcpu::CoreId::MediaEngine;
  pcpu::CpuState live_ll = main;
  live_ll.ll_valid = true;
  live_ll.ll_address = code;
  pcpu::CpuState no_interrupt_seed = main;
  no_interrupt_seed.interrupt_control_valid = false;
  pcpu::CpuState interrupts_enabled = main;
  interrupts_enabled.interrupt_control_enabled = true;
  pcpu::CpuState no_config = main;
  no_config.cop0.config_valid = false;
  pcpu::CpuState wrong_config = main;
  wrong_config.cop0.config = 0U;
  pcpu::CpuState no_tag = main;
  no_tag.cop0.tag_lo_valid = false;
  pcpu::CpuState nonzero_tag = main;
  nonzero_tag.cop0.tag_hi = 1U;
  pmem::CacheProfile bad_geometry = instruction_lru_invalidate_policy_profile();
  bad_geometry.main_cpu.set_count = 64U;
  pmem::MachineMemory wrong_geometry(machine, bad_geometry);

  check(rejected.execute_cache_instruction(main, 0x01U, 0U, fault) ==
            pcpu::MemoryCapabilityStatus::Unsupported &&
            rejected.execute_cache_instruction(main, 0x14U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Unsupported &&
            rejected.execute_cache_instruction(main, 0x04U, 4U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x04U, 0x4000U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x04U, k0_alias(code),
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(main, 0x04U,
                                               code | 0xA0000000U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(user, 0x04U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(me, 0x04U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(live_ll, 0x04U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_interrupt_seed, 0x04U, 0U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_config, 0x04U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(wrong_config, 0x04U, 0U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(no_tag, 0x04U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.execute_cache_instruction(nonzero_tag, 0x04U, 0U,
                                               fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            wrong_geometry.execute_cache_instruction(main, 0x04U, 0U, fault) ==
                pcpu::MemoryCapabilityStatus::Rejected &&
            rejected.cosim_checkpoint() == before_rejections,
        "unsupported CACHE4 form mutated memory/cache state before rejection");
}



void test_boot_interrupt_controller_profile_and_routing() {
  constexpr std::uint32_t kIntcBase = 0xbc300000U;
  constexpr std::uint32_t kIntcPhysicalBase = 0x1c300000U;
  constexpr std::array<std::uint32_t, 3> offsets{0x08U, 0x18U, 0x28U};
  constexpr std::array<std::uint32_t, 3> values{0x2000000fU, 0U, 0U};

  pcpu::MemoryFault fault;
  std::uint32_t read_value = 0xfeedfaceU;
  auto state = interrupt_init_state();

  pmem::BootInterruptController disabled;
  const auto disabled_before = disabled.checkpoint();
  check(!disabled.write(state, kIntcPhysicalBase + offsets[0], 4U, values[0],
                        fault) &&
            disabled.checkpoint() == disabled_before,
        "disabled InterruptMan INTC endpoint accepted a startup write");
  check(!disabled.read(state, kIntcPhysicalBase + offsets[0], 4U, read_value,
                       fault) &&
            read_value == 0xfeedfaceU &&
            disabled.checkpoint() == disabled_before,
        "disabled InterruptMan INTC endpoint exposed readback or mutated state");

  pmem::BootInterruptController endpoint(
      pmem::BootInterruptControllerProfile::InterruptManInit01g);
  const auto initial_endpoint = endpoint.checkpoint();
  std::array<bool, 3> expected_valid{};
  for (const auto index : std::array<std::size_t, 3>{2U, 0U, 1U}) {
    check(!endpoint.bank_valid(index) &&
              !endpoint.enabled_mask_valid(index),
          "InterruptMan INTC endpoint started with invented valid bank state");
    check(endpoint.write(state, kIntcPhysicalBase + offsets[index], 4U,
                         values[index], fault),
          fault.message);
    check(endpoint.bank_valid(index) &&
              endpoint.last_write(index) == values[index] &&
              endpoint.enabled_mask_valid(index) &&
              endpoint.enabled_mask(index) == 0U,
          "InterruptMan INTC write did not record literal value and known disabled bank");
    expected_valid[index] = true;
    for (std::size_t bank = 0U; bank < offsets.size(); ++bank) {
      check(endpoint.bank_valid(bank) == expected_valid[bank] &&
                endpoint.enabled_mask_valid(bank) == expected_valid[bank],
            "InterruptMan INTC write changed another bank's validity");
    }
    const auto after_first = endpoint.checkpoint();
    check(endpoint.write(state, kIntcPhysicalBase + offsets[index], 4U,
                         values[index], fault) &&
              endpoint.checkpoint() == after_first,
          "InterruptMan INTC qualified reassertion was not idempotent");
  }
  check(endpoint.checkpoint() != initial_endpoint,
        "InterruptMan INTC accepted writes missing from checkpoint identity");
  const auto initialized_endpoint = endpoint.checkpoint();
  for (std::size_t bank = 0U; bank < offsets.size(); ++bank) {
    check(!endpoint.write(state, kIntcPhysicalBase + offsets[bank], 4U,
                          values[bank] ^ 1U, fault) &&
              endpoint.checkpoint() == initialized_endpoint,
          "rejected INTC value changed an initialized bank");
    read_value = 0xfeedfaceU;
    check(endpoint.read(state, kIntcPhysicalBase + offsets[bank], 4U,
                        read_value, fault) && read_value == 0U &&
              endpoint.checkpoint() == initialized_endpoint,
          "INTC readback did not return the initialized disabled mask");
  }

  const auto reject_endpoint = [&](pcpu::CpuState candidate,
                                   const std::uint32_t address,
                                   const std::uint32_t size,
                                   const std::uint32_t value,
                                   const char* label) {
    pmem::BootInterruptController rejected(
        pmem::BootInterruptControllerProfile::InterruptManInit01g);
    const auto before = rejected.checkpoint();
    check(!rejected.write(candidate, address, size, value, fault) &&
              rejected.checkpoint() == before,
          label);
  };
  const auto reject_readback = [&](pcpu::CpuState candidate,
                                   const char* label) {
    read_value = 0xfeedfaceU;
    check(!endpoint.read(candidate, kIntcPhysicalBase + offsets[0], 4U,
                         read_value, fault) &&
              read_value == 0xfeedfaceU &&
              endpoint.checkpoint() == initialized_endpoint,
          label);
  };
  auto uninitialized_read_endpoint = pmem::BootInterruptController(
      pmem::BootInterruptControllerProfile::InterruptManInit01g);
  read_value = 0xfeedfaceU;
  check(!uninitialized_read_endpoint.read(state, kIntcPhysicalBase + offsets[0],
                                          4U, read_value, fault) &&
            read_value == 0xfeedfaceU &&
            uninitialized_read_endpoint.checkpoint() == initial_endpoint,
        "uninitialized InterruptMan INTC readback was accepted");
  reject_endpoint(state, kIntcPhysicalBase + offsets[0], 2U, values[0],
                  "partial InterruptMan INTC write was accepted");
  reject_endpoint(state, kIntcPhysicalBase + 0x0cU, 4U, values[0],
                  "unqualified InterruptMan INTC neighbor write was accepted");
  reject_endpoint(state, kIntcPhysicalBase + offsets[0], 4U, 0xffffffffU,
                  "wrong InterruptMan INTC startup value was accepted");
  auto user = state;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  reject_endpoint(user, kIntcPhysicalBase + offsets[0], 4U, values[0],
                  "User InterruptMan INTC write was accepted");
  reject_readback(user, "User InterruptMan INTC readback was accepted");
  auto media = state;
  media.core = pcpu::CoreId::MediaEngine;
  reject_endpoint(media, kIntcPhysicalBase + offsets[0], 4U, values[0],
                  "ME InterruptMan INTC write was accepted");
  reject_readback(media, "ME InterruptMan INTC readback was accepted");
  auto live_ll = state;
  live_ll.ll_valid = true;
  reject_endpoint(live_ll, kIntcPhysicalBase + offsets[0], 4U, values[0],
                  "live-LL InterruptMan INTC write was accepted");
  reject_readback(live_ll, "live-LL InterruptMan INTC readback was accepted");
  auto irq_unknown = state;
  irq_unknown.interrupt_control_valid = false;
  reject_endpoint(irq_unknown, kIntcPhysicalBase + offsets[0], 4U, values[0],
                  "InterruptMan INTC write without IRQ latch was accepted");
  reject_readback(irq_unknown,
                  "InterruptMan INTC readback without IRQ latch was accepted");
  auto irq_enabled = state;
  irq_enabled.interrupt_control_enabled = true;
  reject_endpoint(irq_enabled, kIntcPhysicalBase + offsets[0], 4U, values[0],
                  "InterruptMan INTC write with IRQ enabled was accepted");
  reject_readback(irq_enabled,
                  "InterruptMan INTC readback with IRQ enabled was accepted");
  auto pending = state;
  pending.pending_exception = true;
  reject_endpoint(pending, kIntcPhysicalBase + offsets[0], 4U, values[0],
                  "InterruptMan INTC write with pending exception was accepted");
  reject_readback(pending,
                  "InterruptMan INTC readback with pending exception was accepted");
  auto exl = state;
  exl.cop0.status = 1U << 1U;
  reject_endpoint(exl, kIntcPhysicalBase + offsets[0], 4U, values[0],
                  "InterruptMan INTC write with EXL was accepted");
  reject_readback(exl, "InterruptMan INTC readback with EXL was accepted");
  auto erl = state;
  erl.cop0.status = 1U << 2U;
  reject_endpoint(erl, kIntcPhysicalBase + offsets[0], 4U, values[0],
                  "InterruptMan INTC write with ERL was accepted");
  reject_readback(erl, "InterruptMan INTC readback with ERL was accepted");

  pmem::BootPeripherals short_default(
      std::make_unique<RejectingCacheOperationDevice>(),
      std::make_unique<pmem::BootMemoryController>(0x101U));
  auto default_router = std::make_unique<pmem::BootPeripherals>(
      std::make_unique<RejectingCacheOperationDevice>(),
      std::make_unique<pmem::BootMemoryController>(0x101U), false, false,
      nullptr, nullptr);
  const auto default_router_identity = default_router->checkpoint();
  check(short_default.checkpoint() == default_router_identity,
        "sixth-null InterruptMan INTC child changed default router checkpoint");
  pmem::MachineMemory default_memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U),
      pinned_test_cache_profile(), std::move(default_router));
  // The first runtime access closes the installation phase, including rejected
  // accesses. Establish that phase before comparing an MMIO rejection's effects.
  check(default_memory.load(state, 0xa8000000U, 4U, read_value, fault),
        "failed to establish runtime phase before unrouted INTC rejection");
  const auto default_memory_before = default_memory.cosim_checkpoint();
  check(!default_memory.store(state, kIntcBase + offsets[0], values[0], 4U,
                              fault) &&
            fault.kind == pcpu::MemoryFaultKind::BusError &&
            fault.address == kIntcBase + offsets[0] &&
            fault.message == "unsupported boot peripheral register" &&
            default_memory.cosim_checkpoint() == default_memory_before,
        "unrouted InterruptMan INTC write changed MachineMemory state");

  auto routed_endpoint = std::make_unique<pmem::BootInterruptController>(
      pmem::BootInterruptControllerProfile::InterruptManInit01g);
  auto* routed = routed_endpoint.get();
  auto routed_router = std::make_unique<pmem::BootPeripherals>(
      std::make_unique<RejectingCacheOperationDevice>(),
      std::make_unique<pmem::BootMemoryController>(0x101U), false, false,
      nullptr, std::move(routed_endpoint));
  check(default_router_identity != routed_router->checkpoint(),
        "InterruptMan INTC route identity aliases default router checkpoint");
  pmem::MachineMemory routed_memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U),
      pinned_test_cache_profile(), std::move(routed_router));
  const auto routed_before = routed_memory.cosim_checkpoint();
  check(routed_memory.store(state, kIntcBase + offsets[0], values[0], 4U,
                            fault),
        fault.message);
  check(routed->bank_valid(0U) && routed->enabled_mask_valid(0U) &&
            routed->enabled_mask(0U) == 0U &&
            routed_memory.cosim_checkpoint() != routed_before,
        "routed InterruptMan INTC write did not reach endpoint checkpoint");
  read_value = 0xfeedfaceU;
  const auto routed_after_write = routed_memory.cosim_checkpoint();
  check(routed_memory.load(state, kIntcBase + offsets[0], 4U, read_value,
                           fault) &&
            read_value == 0U &&
            routed_memory.cosim_checkpoint() == routed_after_write,
        "routed InterruptMan INTC readback did not return the initialized disabled mask");
  check(!routed_memory.store(state, kIntcBase + 0x38U, 0U, 4U, fault),
        "unqualified InterruptMan INTC routed neighbor was accepted");
}

void test_cache_index_writeback_invalidate_checkpoint_identity() {
  const auto machine =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory default_policy(machine, pinned_test_cache_profile());
  pmem::MachineMemory same_default(machine, pinned_test_cache_profile());
  pmem::MachineMemory active_policy(machine, cache_index_policy_profile());
  pmem::MachineMemory same_active(machine, cache_index_policy_profile());
  pmem::MachineMemory instruction_policy(machine,
                                          instruction_index_policy_profile());
  pmem::MachineMemory same_instruction(machine,
                                        instruction_index_policy_profile());
  pmem::MachineMemory lru_instruction_policy(
      machine, instruction_lru_invalidate_policy_profile());
  pmem::MachineMemory same_lru_instruction(
      machine, instruction_lru_invalidate_policy_profile());
  pmem::MachineMemory hit_instruction_policy(
      machine, instruction_hit_invalidate_policy_profile());
  pmem::MachineMemory same_hit_instruction(
      machine, instruction_hit_invalidate_policy_profile());
  check(default_policy.cosim_checkpoint() == same_default.cosim_checkpoint() &&
            active_policy.cosim_checkpoint() == same_active.cosim_checkpoint() &&
            instruction_policy.cosim_checkpoint() ==
                same_instruction.cosim_checkpoint() &&
            lru_instruction_policy.cosim_checkpoint() ==
                same_lru_instruction.cosim_checkpoint() &&
            hit_instruction_policy.cosim_checkpoint() ==
                same_hit_instruction.cosim_checkpoint() &&
            default_policy.cosim_checkpoint() !=
                active_policy.cosim_checkpoint() &&
            default_policy.cosim_checkpoint() !=
                instruction_policy.cosim_checkpoint() &&
            default_policy.cosim_checkpoint() !=
                lru_instruction_policy.cosim_checkpoint() &&
            default_policy.cosim_checkpoint() !=
                hit_instruction_policy.cosim_checkpoint() &&
            active_policy.cosim_checkpoint() !=
                instruction_policy.cosim_checkpoint() &&
            active_policy.cosim_checkpoint() !=
                lru_instruction_policy.cosim_checkpoint() &&
            active_policy.cosim_checkpoint() !=
                hit_instruction_policy.cosim_checkpoint() &&
            instruction_policy.cosim_checkpoint() !=
                lru_instruction_policy.cosim_checkpoint() &&
            instruction_policy.cosim_checkpoint() !=
                hit_instruction_policy.cosim_checkpoint() &&
            lru_instruction_policy.cosim_checkpoint() !=
                hit_instruction_policy.cosim_checkpoint(),
        "CACHE14/CACHE1/CACHE4/CACHE8 policy identities are missing or aliased");
}

}  // namespace

int main() {
  try {
    test_default_dispatch_capability_is_unsupported();
    test_post_ipl_boot_data_window_scalar_dma_and_rejections();
    test_post_ipl_boot_data_window_sparse_a00_knownness();
    test_post_ipl_boot_data_window_identity_and_bounds();
    test_data_alias_and_core_visibility();
    test_instruction_visibility_and_faults();
    test_vram_linear_views_and_visibility();
    test_vram_rejection_boundaries_are_atomic();
    test_snapshot_includes_dirty_vram();
    test_geometry_rejected_before_allocation();
    test_cached_main_ram_classification_capability();
    test_cached_store_dispatch_lease();
    test_cached_load_dispatch_lease();
    test_captured_fetch_ticket_is_exact_and_one_shot();
    test_retained_lease_staleness_and_generic_lru_parity();
    test_cached_store_lease_rejections_and_barriers();
    test_cross_cpu_staleness_and_dirty_eviction();
    test_transactional_quad_access();
    test_transactional_masked_quad_access();
    test_invalid_ksu_rejects_before_memory_effects();
    test_unknown_core_rejects_before_memory_effects();
    test_cache_index_writeback_invalidate_policy();
    test_cache_create_dirty_policy_observed_row_classes();
    test_cache_create_dirty_policy_rejections_and_checkpoint_identity();
    test_cache_create_dirty_cached_alias_contract();
    test_cache_data_writeback_policy_observed_rows();
    test_cache_data_writeback_policy_rejections_and_checkpoint_identity();
    test_cache_data_writeback_invalidate_policy_observed_rows();
    test_cache_data_writeback_invalidate_policy_rejections_and_checkpoint_identity();
    test_cache_data_writeback_invalidate_boot_data_scratch_miss();
    test_cache_data_writeback_invalidate_boot_data_scratch_rejections();
    test_cache_data_writeback_invalidate_memlmd_buffers_miss();
    test_cache_data_writeback_invalidate_memlmd_scratch_tail_miss();
    test_cache_instruction_index_policy_observed_rows();
    test_cache_instruction_index_policy_rejections_and_revocation();
    test_cache_instruction_lru_invalidate_policy_observed_rows();
    test_cache_instruction_lru_invalidate_policy_rejections_and_revocation();
    test_cache_instruction_hit_invalidate_policy_observed_rows();
    test_cache_instruction_hit_invalidate_measured_offsets_policy_observed_rows();
    test_cache_instruction_hit_invalidate_measured_offsets_policy_rejections_and_identity();
    test_cache8_source_enabled_latch_contract();
    test_cache_instruction_hit_invalidate_policy_rejections_and_revocation();
    test_cache_index_writeback_invalidate_checkpoint_identity();
    test_boot_interrupt_controller_profile_and_routing();
    test_exception_vector_fetch_uses_kernel_mapping();
    std::cout << "Machine memory tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
