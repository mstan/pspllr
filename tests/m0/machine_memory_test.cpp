#include "machine_memory.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

namespace pcpu = psprecomp::cpu;
namespace pmem = psprecomp::memory;

static_assert(noexcept(std::declval<const pmem::MachineMemory&>()
                           .cached_main_ram_span_offset(
                               std::declval<const pcpu::CpuState&>(), 0U,
                               1U)),
              "cached Main RAM capability must remain noexcept");

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

pmem::CacheProfile pinned_test_cache_profile() {
  pmem::CacheProfile profile;
  profile.media_engine_geometry_pinned = true;
  return profile;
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

}  // namespace

int main() {
  try {
    test_data_alias_and_core_visibility();
    test_instruction_visibility_and_faults();
    test_vram_linear_views_and_visibility();
    test_vram_rejection_boundaries_are_atomic();
    test_snapshot_includes_dirty_vram();
    test_geometry_rejected_before_allocation();
    test_cached_main_ram_classification_capability();
    test_cross_cpu_staleness_and_dirty_eviction();
    test_transactional_quad_access();
    test_invalid_ksu_rejects_before_memory_effects();
    test_exception_vector_fetch_uses_kernel_mapping();
    std::cout << "Machine memory tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
