#include "memory_adapter.hpp"

#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace {

namespace pb = psprecomp::baremetal;
namespace pc = psprecomp::cpu;
namespace pl = psprecomp::loadcore;
namespace pm = psprecomp::machine;
namespace pmm = psprecomp::memory;

static_assert(!std::is_move_constructible_v<pmm::MachineMemory>);
static_assert(!std::is_move_assignable_v<pmm::MachineMemory>);

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

void put32(std::vector<std::uint8_t>& bytes, const std::size_t offset,
           const std::uint32_t value) {
  bytes[offset] = static_cast<std::uint8_t>(value);
  bytes[offset + 1U] = static_cast<std::uint8_t>(value >> 8U);
  bytes[offset + 2U] = static_cast<std::uint8_t>(value >> 16U);
  bytes[offset + 3U] = static_cast<std::uint8_t>(value >> 24U);
}

std::uint32_t device_read(pmm::MachineMemory& memory,
                          const std::uint32_t physical_address) {
  pc::MemoryFault fault;
  std::uint32_t value = 0U;
  check(memory.device_read(physical_address, 4U, value, fault),
        "device read failed: " + fault.message);
  return value;
}

std::uint32_t data_read(pmm::MachineMemory& memory, pc::CpuState& main,
                        const std::uint32_t address) {
  pc::MemoryFault fault;
  std::uint32_t value = 0U;
  check(memory.cpu_read(main, pmm::CpuReadKind::Data, address, 4U, value,
                        fault),
        "data read failed: " + fault.message);
  return value;
}

std::uint32_t fetch(pmm::MachineMemory& memory, pc::CpuState& main,
                    const std::uint32_t address) {
  pc::MemoryFault fault;
  std::uint32_t value = 0U;
  check(memory.fetch_u32(main, address, value, fault),
        "instruction fetch failed: " + fault.message);
  return value;
}

std::shared_ptr<pl::MemoryAdapter> attach_image(
    const std::shared_ptr<pmm::MachineMemory>& memory, pb::LoadedPrx& image,
    const pl::CacheImplementation implementation =
        pl::CacheImplementation::dynamic) {
  auto adapter = pl::MemoryAdapter::create(memory, implementation);
  adapter->attach(image);
  adapter->seal();
  return adapter;
}

void test_callback_visibility() {
  constexpr std::uint32_t kVirtual = 0x88001000U;
  constexpr std::uint32_t kPhysical = 0x08001000U;
  auto memory = std::make_shared<pmm::MachineMemory>(
      pm::MachineProfile::locked_01g_661(0U));
  pb::LoadedPrx image;
  image.segments.push_back(
      pb::LoadedSegment{kVirtual, std::vector<std::uint8_t>(0x100U),
                        0U, 0U, 0U, std::nullopt});
  put32(image.segments[0].bytes, 0U, 0x11111111U);
  put32(image.segments[0].bytes, 0x80U, 0x22222222U);
  auto adapter = attach_image(memory, image);
  check(image.memory == adapter && image.segments[0].bytes.empty() &&
            image.segments[0].bytes.capacity() == 0U &&
            image.segments[0].size() == 0x100U &&
            device_read(*memory, kPhysical) == 0x11111111U,
        "attachment retained a second byte authority or lost the image");

  pc::CpuState main(pc::CoreId::Main);
  main.set_base_privilege(pc::PrivilegeMode::Kernel);
  check(fetch(*memory, main, kVirtual) == 0x11111111U,
        "callback fixture did not prime the old instruction");
  adapter->write_u32(kVirtual, 0x33333333U);
  adapter->write_u32(kVirtual + 0x80U, 0x77777777U);
  check(data_read(*memory, main, kVirtual) == 0x33333333U &&
            device_read(*memory, kPhysical) == 0x11111111U &&
            fetch(*memory, main, kVirtual) == 0x11111111U,
        "authoritative linker write bypassed D/I-cache visibility");
  adapter->update({pb::LoadCoreCacheUpdateKind::data_range, kVirtual, 4U});
  check(device_read(*memory, kPhysical) == 0x33333333U &&
            device_read(*memory, kPhysical + 0x80U) == 0x22222222U &&
            data_read(*memory, main, kVirtual + 0x80U) == 0x77777777U &&
            fetch(*memory, main, kVirtual) == 0x11111111U,
        "data-range escaped its span or invalidated instruction state");

  adapter->write_u32(kVirtual, 0x44444444U);
  adapter->update({pb::LoadCoreCacheUpdateKind::range, kVirtual, 4U});
  check(device_read(*memory, kPhysical) == 0x44444444U &&
            fetch(*memory, main, kVirtual) == 0x44444444U,
        "combined range did not publish data and invalidate instructions");

  check(fetch(*memory, main, kVirtual + 0x80U) == 0x22222222U,
        "all-cache fixture did not prime its distant instruction");
  adapter->write_u32(kVirtual, 0x55555555U);
  adapter->write_u32(kVirtual + 0x80U, 0x66666666U);
  adapter->update({pb::LoadCoreCacheUpdateKind::data_all, 0U, 0U});
  check(device_read(*memory, kPhysical) == 0x55555555U &&
            device_read(*memory, kPhysical + 0x80U) == 0x66666666U &&
            fetch(*memory, main, kVirtual) == 0x44444444U &&
            fetch(*memory, main, kVirtual + 0x80U) == 0x22222222U,
        "data-all changed instruction visibility or missed dirty data");
  adapter->update({pb::LoadCoreCacheUpdateKind::all, 0U, 0U});
  check(fetch(*memory, main, kVirtual) == 0x55555555U &&
            fetch(*memory, main, kVirtual + 0x80U) == 0x66666666U,
        "all-cache did not invalidate every primed instruction");
  adapter->update(
      {pb::LoadCoreCacheUpdateKind::range, 0xffffffffU, 0U});
  check(!adapter->callback_faulted(),
        "zero-sized callback translated an intentionally invalid address");
}

void test_static_range_and_attach_rejections() {
  constexpr std::uint32_t kVirtual = 0x08802000U;
  constexpr std::uint32_t kPhysical = 0x08802000U;
  auto memory = std::make_shared<pmm::MachineMemory>(
      pm::MachineProfile::locked_01g_661(0U));
  pb::LoadedPrx image;
  image.segments.push_back(
      pb::LoadedSegment{kVirtual, std::vector<std::uint8_t>(0x100U),
                        0U, 0U, 0U, std::nullopt});
  put32(image.segments[0].bytes, 0U, 0x10101010U);
  put32(image.segments[0].bytes, 0x80U, 0x20202020U);
  auto adapter = attach_image(memory, image,
                              pl::CacheImplementation::static_boot);
  pc::CpuState main(pc::CoreId::Main);
  main.set_base_privilege(pc::PrivilegeMode::Kernel);
  adapter->write_u32(kVirtual, 0x30303030U);
  adapter->write_u32(kVirtual + 0x80U, 0x40404040U);
  adapter->update(
      {pb::LoadCoreCacheUpdateKind::data_range, kVirtual, 4U});
  check(device_read(*memory, kPhysical) == 0x30303030U &&
            device_read(*memory, kPhysical + 0x80U) == 0x40404040U,
        "static data-range did not lower to data-all");

  check(fetch(*memory, main, kVirtual) == 0x30303030U &&
            fetch(*memory, main, kVirtual + 0x80U) == 0x40404040U,
        "static zero-range fixture did not prime instruction state");
  adapter->write_u32(kVirtual, 0x50505050U);
  adapter->write_u32(kVirtual + 0x80U, 0x60606060U);
  adapter->update(
      {pb::LoadCoreCacheUpdateKind::data_range, 0xffffffffU, 0U});
  check(!adapter->callback_faulted() &&
            device_read(*memory, kPhysical) == 0x50505050U &&
            device_read(*memory, kPhysical + 0x80U) == 0x60606060U &&
            fetch(*memory, main, kVirtual) == 0x30303030U &&
            fetch(*memory, main, kVirtual + 0x80U) == 0x40404040U,
        "static zero-sized data-range did not ignore its arguments and "
        "lower to data-all");
  adapter->write_u32(kVirtual, 0x70707070U);
  adapter->write_u32(kVirtual + 0x80U, 0x80808080U);
  adapter->update(
      {pb::LoadCoreCacheUpdateKind::range, 0xffffffffU, 0U});
  check(!adapter->callback_faulted() &&
            device_read(*memory, kPhysical) == 0x70707070U &&
            device_read(*memory, kPhysical + 0x80U) == 0x80808080U &&
            fetch(*memory, main, kVirtual) == 0x70707070U &&
            fetch(*memory, main, kVirtual + 0x80U) == 0x80808080U,
        "static zero-sized range did not ignore its arguments and lower "
        "to all-cache");

  pb::LoadedPrx late;
  late.segments.push_back(pb::LoadedSegment{
      kVirtual + 0x1000U, std::vector<std::uint8_t>(0x20U),
      0U, 0U, 0U, std::nullopt});
  bool rejected_late = false;
  try {
    adapter->attach(late);
  } catch (const std::runtime_error&) {
    rejected_late = true;
  }
  check(rejected_late && late.memory == nullptr &&
            !late.segments[0].bytes.empty(),
        "sealed installation context accepted a late image");

  auto rejection_memory = std::make_shared<pmm::MachineMemory>(
      pm::MachineProfile::locked_01g_661(0U));
  auto rejection_adapter = pl::MemoryAdapter::create(rejection_memory);
  pc::CpuState premature_main(pc::CoreId::Main);
  pc::MemoryFault premature_fault;
  std::uint32_t premature_value = 0U;
  check(!rejection_memory->cpu_read(
            premature_main, pmm::CpuReadKind::Data, 0x08803000U, 4U,
            premature_value, premature_fault),
        "open installation context exposed CPU/cache state before seal");
  bool rejected_second_context = false;
  try {
    static_cast<void>(pl::MemoryAdapter::create(rejection_memory));
  } catch (const std::runtime_error&) {
    rejected_second_context = true;
  }
  check(rejected_second_context,
        "MachineMemory accepted a second installation authority");
  pb::LoadedPrx invalid;
  invalid.segments.push_back(pb::LoadedSegment{
      0x08803000U, std::vector<std::uint8_t>(0x20U, 0x5aU),
      0U, 0U, 0U, std::nullopt});
  invalid.segments.push_back(pb::LoadedSegment{
      0x04000000U, std::vector<std::uint8_t>(0x20U, 0xa5U),
      0U, 0U, 0U, std::nullopt});
  const auto ram_before = rejection_memory->physical_ram();
  bool rejected_invalid = false;
  try {
    rejection_adapter->attach(invalid);
  } catch (const std::runtime_error&) {
    rejected_invalid = true;
  }
  check(rejected_invalid && invalid.memory == nullptr &&
            invalid.segments[0].bytes.size() == 0x20U &&
            invalid.segments[1].bytes.size() == 0x20U &&
            rejection_memory->physical_ram() == ram_before,
        "failed multi-segment attachment changed RAM or image ownership");

  pb::LoadedPrx kernel_alias;
  kernel_alias.segments.push_back(pb::LoadedSegment{
      0x88005000U, std::vector<std::uint8_t>(0x20U, 0x11U),
      0U, 0U, 0U, std::nullopt});
  rejection_adapter->attach(kernel_alias);
  const auto alias_ram_before = rejection_memory->physical_ram();
  pb::LoadedPrx user_alias;
  user_alias.segments.push_back(pb::LoadedSegment{
      0x08005000U, std::vector<std::uint8_t>(0x20U, 0x22U),
      0U, 0U, 0U, std::nullopt});
  bool rejected_alias = false;
  try {
    rejection_adapter->attach(user_alias);
  } catch (const std::runtime_error&) {
    rejected_alias = true;
  }
  check(rejected_alias && user_alias.memory == nullptr &&
            !user_alias.segments[0].bytes.empty() &&
            rejection_memory->physical_ram() == alias_ram_before,
        "physical K0/KU0 alias installed a second byte authority");

  auto used_memory = std::make_shared<pmm::MachineMemory>(
      pm::MachineProfile::locked_01g_661(0U));
  pc::CpuState used_main(pc::CoreId::Main);
  static_cast<void>(data_read(*used_memory, used_main, 0x08806000U));
  bool rejected_late_context = false;
  try {
    static_cast<void>(pl::MemoryAdapter::create(used_memory));
  } catch (const std::runtime_error&) {
    rejected_late_context = true;
  }
  check(rejected_late_context,
        "MachineMemory accepted installation after CPU/cache exposure");

  auto owned_memory = std::make_shared<pmm::MachineMemory>(
      pm::MachineProfile::locked_01g_661(0U));
  std::weak_ptr<pmm::MachineMemory> retained_memory = owned_memory;
  auto owning_adapter = pl::MemoryAdapter::create(owned_memory);
  owned_memory.reset();
  check(!retained_memory.expired(),
        "adapter did not retain authoritative MachineMemory lifetime");
  owning_adapter.reset();
  check(retained_memory.expired(),
        "abandoned installation context leaked MachineMemory ownership");
}

void test_registry_uses_authoritative_memory() {
  constexpr std::uint32_t kBase = 0x08804000U;
  auto memory = std::make_shared<pmm::MachineMemory>(
      pm::MachineProfile::locked_01g_661(0U));
  auto importer = std::make_shared<pb::LoadedPrx>();
  importer->segments.push_back(
      pb::LoadedSegment{kBase, std::vector<std::uint8_t>(0x100U),
                        0U, 0U, 0U, std::nullopt});
  put32(importer->segments[0].bytes, 0U, 0x03e00008U);
  put32(importer->segments[0].bytes, 4U, 0U);
  pb::ImportLibrary imports;
  imports.name = "RuntimeBacked";
  imports.version = 0x0100U;
  imports.function_nids = {0x11111111U};
  imports.function_stubs = kBase;
  imports.runtime_address = kBase + 0x80U;
  importer->imports.push_back(imports);

  auto adapter = pl::MemoryAdapter::create(memory);
  adapter->attach(*importer);
  adapter->seal();
  pb::ResidentRegistry mismatched_registry;
  bool rejected_mismatched_sink = false;
  try {
    static_cast<void>(mismatched_registry.link_client(
        importer, 0U, pb::LibraryPrivilege::kernel));
  } catch (const pb::FormatError&) {
    rejected_mismatched_sink = true;
  }
  check(rejected_mismatched_sink &&
            mismatched_registry.client_count() == 0U,
        "registry accepted a cache sink from a different memory authority");
  pb::ResidentRegistry registry(nullptr, adapter);
  pb::ExportLibrary exports;
  exports.name = "RuntimeBacked";
  exports.version = 0x0100U;
  exports.function_nids = {0x11111111U};
  exports.function_addresses = {0x88010000U};
  const auto resident =
      registry.register_library(exports, pb::LibraryPrivilege::kernel);
  const auto client = registry.link_client(
      importer, 0U, pb::LibraryPrivilege::kernel);
  const auto direct = pb::encode_direct_jump(0x88010000U);
  pc::CpuState main(pc::CoreId::Main);
  check(client.status == pb::FunctionClientRegistrationStatus::linked &&
            device_read(*memory, kBase) == direct &&
            fetch(*memory, main, kBase) == direct,
        "registry link did not publish through authoritative runtime memory");

  const auto correct_owner = importer->memory;
  importer->memory.reset();
  bool rejected_owner_tamper = false;
  try {
    static_cast<void>(registry.unlink_client(*client.registration));
  } catch (const pb::FormatError&) {
    rejected_owner_tamper = true;
  }
  check(rejected_owner_tamper && device_read(*memory, kBase) == direct &&
            fetch(*memory, main, kBase) == direct,
        "durable client owner tampering reached emptied segment vectors");
  importer->memory = correct_owner;

  check(registry.unlink_client(*client.registration) &&
            data_read(*memory, main, kBase) == 0x03e00008U &&
            device_read(*memory, kBase) == direct &&
            fetch(*memory, main, kBase) == direct,
        "explicit unlink unexpectedly performed cache maintenance");
  check(registry.unregister(*resident.registration),
        "runtime-backed registry fixture did not release its resident");
}

void test_uncached_kernel_backing() {
  constexpr std::uint32_t kVirtual = 0xa8007000U;
  constexpr std::uint32_t kPhysical = 0x08007000U;
  auto memory = std::make_shared<pmm::MachineMemory>(
      pm::MachineProfile::locked_01g_661(0U));
  pb::LoadedPrx image;
  image.segments.push_back(
      pb::LoadedSegment{kVirtual, std::vector<std::uint8_t>(0x20U),
                        0U, 0U, 0U, std::nullopt});
  put32(image.segments[0].bytes, 0U, 0x12345678U);
  auto adapter = attach_image(memory, image);
  adapter->write_u32(kVirtual, 0x89abcdefU);
  check(device_read(*memory, kPhysical) == 0x89abcdefU,
        "K1-backed linker write incorrectly entered the cached D view");
  adapter->update(
      {pb::LoadCoreCacheUpdateKind::range, 0x04200000U, 4U});
  bool rejected_after_fault = false;
  try {
    adapter->write_u32(kVirtual, 0U);
  } catch (const std::runtime_error&) {
    rejected_after_fault = true;
  }
  check(adapter->callback_faulted() && rejected_after_fault,
        "invalid callback did not latch runtime memory out of dispatch");
}

}  // namespace

int main() {
  try {
    test_callback_visibility();
    test_static_range_and_attach_rejections();
    test_registry_uses_authoritative_memory();
    test_uncached_kernel_backing();
    std::cout << "LoadCore memory adapter tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
