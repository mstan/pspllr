#include "crucible/cache.hpp"
#include "machine_memory.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace {

namespace pc = psp::crucible;
namespace pcpu = psprecomp::cpu;
namespace pmem = psprecomp::memory;

pcpu::CpuState& cpu_state(const pc::Cpu cpu, pcpu::CpuState& main,
                          pcpu::CpuState& media_engine) {
  return cpu == pc::Cpu::Main ? main : media_engine;
}

std::uint32_t cached_address(const std::uint32_t offset) {
  return pmem::kMainRamPhysicalBase + offset;
}

std::uint32_t uncached_address(const std::uint32_t offset) {
  return cached_address(offset) | 0x40000000U;
}

pmem::CacheOperation cache_operation(const pc::CacheOp operation) {
  switch (operation) {
    case pc::CacheOp::DWriteback:
      return pmem::CacheOperation::DataWriteback;
    case pc::CacheOp::DInvalidate:
      return pmem::CacheOperation::DataInvalidate;
    case pc::CacheOp::DWritebackInvalidate:
      return pmem::CacheOperation::DataWritebackInvalidate;
    case pc::CacheOp::IInvalidate:
      return pmem::CacheOperation::InstructionInvalidate;
  }
  return pmem::CacheOperation::DataInvalidate;
}

std::optional<std::uint32_t> apply_runtime(
    pmem::MachineMemory& memory, const pc::Action& action,
    pcpu::CpuState& main, pcpu::CpuState& media_engine,
    pcpu::MemoryFault& fault) {
  auto& state = cpu_state(action.cpu, main, media_engine);
  std::uint32_t value = 0U;
  switch (action.kind) {
    case pc::ActionKind::CachedRead:
      if (!memory.cpu_read(state, pmem::CpuReadKind::Data,
                           cached_address(action.address), action.size, value,
                           fault)) {
        return std::nullopt;
      }
      return value;
    case pc::ActionKind::CachedWrite:
      if (!memory.cpu_write(state, cached_address(action.address), action.value,
                            action.size, fault)) {
        return std::nullopt;
      }
      return std::nullopt;
    case pc::ActionKind::UncachedRead:
      if (!memory.cpu_read(state, pmem::CpuReadKind::Data,
                           uncached_address(action.address), action.size, value,
                           fault)) {
        return std::nullopt;
      }
      return value;
    case pc::ActionKind::UncachedWrite:
      if (!memory.cpu_write(state, uncached_address(action.address),
                            action.value, action.size, fault)) {
        return std::nullopt;
      }
      return std::nullopt;
    case pc::ActionKind::DeviceRead:
      if (!memory.device_read(cached_address(action.address), action.size,
                              value, fault)) {
        return std::nullopt;
      }
      return value;
    case pc::ActionKind::DeviceWrite:
      if (!memory.device_write(cached_address(action.address), action.value,
                               action.size, fault)) {
        return std::nullopt;
      }
      return std::nullopt;
    case pc::ActionKind::InstructionFetch:
      if (!memory.cpu_read(state, pmem::CpuReadKind::Instruction,
                           cached_address(action.address), action.size, value,
                           fault)) {
        return std::nullopt;
      }
      return value;
    case pc::ActionKind::CacheOperation:
      if (!memory.cache_operation(state, cache_operation(action.cache_op),
                                  cached_address(action.address), action.size,
                                  fault)) {
        return std::nullopt;
      }
      return std::nullopt;
  }
  return std::nullopt;
}

}  // namespace

int main() {
  constexpr std::size_t kOracleRamSize = pc::kDefaultRamSize;
  constexpr std::size_t kActions = 100000U;
  constexpr std::uint64_t kSeed = 0x52554e54494d454dULL;
  auto strict = pc::make_strict_model(kOracleRamSize);
  pmem::CacheProfile runtime_cache_profile;
  runtime_cache_profile.media_engine_geometry_pinned = true;
  pmem::MachineMemory runtime(
      psprecomp::machine::MachineProfile::locked_01g_661(0U),
      runtime_cache_profile);
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  const auto trace = pc::make_random_trace(kSeed, kActions, kOracleRamSize);

  for (std::size_t index = 0U; index < trace.size(); ++index) {
    const auto& action = trace[index];
    const auto expected = strict->apply(action);
    pcpu::MemoryFault fault;
    const auto actual =
        apply_runtime(runtime, action, main, media_engine, fault);
    if (!fault.message.empty()) {
      std::cerr << "runtime memory rejected action " << index << ": "
                << pc::describe(action) << ": " << fault.message << '\n';
      return EXIT_FAILURE;
    }
    const bool expected_value = expected.has_value();
    if (expected_value != actual.has_value() ||
        (expected_value && expected->value != *actual)) {
      std::cerr << "runtime/strict observation mismatch at action " << index
                << ": " << pc::describe(action) << '\n';
      return EXIT_FAILURE;
    }
  }

  static_cast<void>(strict->drain_and_snapshot());
  static_cast<void>(runtime.drain_and_snapshot());
  const auto& expected_ram = strict->physical_ram();
  const auto& actual_ram = runtime.physical_ram();
  if (!std::equal(expected_ram.begin(), expected_ram.end(),
                  actual_ram.begin())) {
    std::cerr << "runtime/strict physical RAM differs after deterministic drain\n";
    return EXIT_FAILURE;
  }
  std::cout << "PASS runtime memory matched strict cache for " << kActions
            << " randomized actions\n";
  return EXIT_SUCCESS;
}
