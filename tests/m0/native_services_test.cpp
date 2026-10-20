#include "native_services.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace {

namespace pcpu = psprecomp::cpu;
namespace pruntime = psprecomp::runtime;

constexpr std::uint32_t kHeapBegin = 0x08800000U;
constexpr std::uint32_t kHeapSize = 0x1000U;
constexpr std::uint32_t kNameAddress = 0x08810000U;
constexpr std::uint32_t kClockAddress = 0x08811000U;
constexpr std::uint32_t kFplOutputAddress = 0x08812000U;
constexpr std::uint32_t kEntry = 0x08801000U;
constexpr std::uint32_t kReturn = 0x08802000U;

void check(const bool condition, const char* const message) {
  if (!condition) throw std::runtime_error(message);
}

class TestMemory final : public pcpu::Memory {
 public:
  bool fetch_u32(const pcpu::CpuState&, const std::uint32_t address,
                 std::uint32_t& value, pcpu::MemoryFault& fault) override {
    return load_word(address, 4U, value, fault);
  }

  bool load(const pcpu::CpuState&, const std::uint32_t address,
            const std::uint32_t size, std::uint32_t& value,
            pcpu::MemoryFault& fault) override {
    return load_word(address, size, value, fault);
  }

  bool store(const pcpu::CpuState&, const std::uint32_t address,
             const std::uint32_t value, const std::uint32_t size,
             pcpu::MemoryFault& fault) override {
    if (size != 1U && size != 4U) {
      fault = {pcpu::MemoryFaultKind::AddressError, address,
               "unsupported test store size"};
      return false;
    }
    words[address] = value;
    return true;
  }

  bool load_u32x4(const pcpu::CpuState& state, const std::uint32_t address,
                  std::array<std::uint32_t, 4>& values,
                  pcpu::MemoryFault& fault) override {
    for (std::size_t index = 0U; index < values.size(); ++index) {
      if (!load(state, address + static_cast<std::uint32_t>(index * 4U), 4U,
                values[index], fault))
        return false;
    }
    return true;
  }

  bool store_u32x4(const pcpu::CpuState&, const std::uint32_t address,
                   const std::array<std::uint32_t, 4>& values,
                   pcpu::MemoryFault& fault) override {
    for (std::size_t index = 0U; index < values.size(); ++index) {
      if (!store_word(address + static_cast<std::uint32_t>(index * 4U),
                      values[index], 4U, fault))
        return false;
    }
    return true;
  }

  void write_string(const std::uint32_t address, const std::string& value) {
    for (std::size_t index = 0U; index <= value.size(); ++index) {
      words[address + static_cast<std::uint32_t>(index)] = index == value.size()
                                   ? 0U
                                   : static_cast<std::uint8_t>(value[index]);
    }
  }

  std::unordered_map<std::uint32_t, std::uint32_t> words;

 private:
  bool load_word(const std::uint32_t address, const std::uint32_t size,
                 std::uint32_t& value, pcpu::MemoryFault& fault) const {
    if (size != 1U && size != 4U) {
      fault = {pcpu::MemoryFaultKind::AddressError, address,
               "unsupported test load size"};
      return false;
    }
    const auto found = words.find(address);
    if (found == words.end()) {
      fault = {pcpu::MemoryFaultKind::BusError, address,
               "missing test memory byte"};
      return false;
    }
    value = found->second;
    return true;
  }

  bool store_word(const std::uint32_t address, const std::uint32_t value,
                  const std::uint32_t size, pcpu::MemoryFault& fault) {
    if (size != 4U) {
      fault = {pcpu::MemoryFaultKind::AddressError, address,
               "unsupported test quad store size"};
      return false;
    }
    words[address] = value;
    return true;
  }
};

pcpu::CpuState make_state() {
  pcpu::CpuState state(pcpu::CoreId::Main, kEntry,
                       pcpu::EntryContext::PspProcess);
  state.write_gpr(31U, kReturn);
  state.write_gpr(5U, 0xfeed0005U);
  state.write_gpr(6U, 0xfeed0006U);
  state.write_gpr(7U, 0xfeed0007U);
  state.write_gpr(8U, 0xfeed0008U);
  return state;
}

pruntime::NativeServiceCall alloc_call() {
  return {"SysMemUserForUser",
          pruntime::kSysMemAllocPartitionMemoryForUserNid};
}

pruntime::NativeServiceCall head_call() {
  return {"SysMemUserForUser", pruntime::kSysMemGetBlockHeadAddrForUserNid};
}

pruntime::NativeServiceCall free_call() {
  return {"SysMemUserForUser",
          pruntime::kSysMemFreePartitionMemoryForUserNid};
}

pruntime::NativeServiceCall total_mem_call() {
  return {"SysMemUserForUser", pruntime::kSysMemTotalMemSizeNid};
}

pruntime::NativeServiceCall system_time_call() {
  return {"ThreadManForUser", pruntime::kThreadManGetSystemTimeNid};
}

pruntime::NativeServiceCall system_time_wide_call() {
  return {"ThreadManForUser", pruntime::kThreadManGetSystemTimeWideNid};
}

pruntime::NativeServiceCall system_time_low_call() {
  return {"ThreadManForUser", pruntime::kThreadManGetSystemTimeLowNid};
}

pruntime::NativeServiceCall fpl_create_call() {
  return {"ThreadManForUser", pruntime::kThreadManCreateFplNid};
}

pruntime::NativeServiceCall fpl_delete_call() {
  return {"ThreadManForUser", pruntime::kThreadManDeleteFplNid};
}

pruntime::NativeServiceCall fpl_try_allocate_call() {
  return {"ThreadManForUser", pruntime::kThreadManTryAllocateFplNid};
}

pruntime::NativeServiceCall fpl_allocate_call() {
  return {"ThreadManForUser", pruntime::kThreadManAllocateFplNid};
}

pruntime::NativeServiceCall fpl_allocate_cb_call() {
  return {"ThreadManForUser", pruntime::kThreadManAllocateFplCbNid};
}

pruntime::NativeServiceCall fpl_free_call() {
  return {"ThreadManForUser", pruntime::kThreadManFreeFplNid};
}

void set_fpl_create_args(pcpu::CpuState& state, const std::uint32_t name,
                         const std::uint32_t partition,
                         const std::uint32_t attributes,
                         const std::uint32_t block_size,
                         const std::uint32_t block_count,
                         const std::uint32_t option) {
  state.write_gpr(4U, name);
  state.write_gpr(5U, partition);
  state.write_gpr(6U, attributes);
  state.write_gpr(7U, block_size);
  state.write_gpr(8U, block_count);
  state.write_gpr(9U, option);
}

void set_fpl_allocate_args(pcpu::CpuState& state, const std::uint32_t uid,
                           const std::uint32_t output) {
  state.write_gpr(4U, uid);
  state.write_gpr(5U, output);
}

std::uint32_t fpl_output(const TestMemory& memory) {
  const auto found = memory.words.find(kFplOutputAddress);
  check(found != memory.words.end(), "FPL output pointer was not written");
  return found->second;
}

void set_alloc_args(pcpu::CpuState& state, const std::uint32_t type,
                    const std::uint32_t size,
                    const std::uint32_t address = 0U) {
  state.write_gpr(4U, pruntime::kKernelPrimaryUserPartition);
  state.write_gpr(5U, kNameAddress);
  state.write_gpr(6U, type);
  state.write_gpr(7U, size);
  state.write_gpr(8U, address);
}

std::uint32_t service_address(pruntime::NativeServices& services,
                              TestMemory& memory, const std::uint32_t uid) {
  auto state = make_state();
  state.write_gpr(4U, uid);
  const auto result = services.dispatch(head_call(), state, memory);
  check(result.status == pruntime::NativeServiceStatus::Completed,
        "get-head service did not complete");
  return result.return_value;
}

void test_unsupported_and_invalid_boundary_have_no_effect() {
  TestMemory memory;
  memory.write_string(kNameAddress, "alpha");
  pruntime::NativeServices services(kHeapBegin, kHeapSize);
  auto state = make_state();
  set_alloc_args(state, pruntime::kSysMemBlockLow, 0x100U);
  const auto before = state;
  const auto unsupported = services.dispatch(
      {"ThreadManForUser", pruntime::kSysMemAllocPartitionMemoryForUserNid},
      state, memory);
  check(unsupported.status == pruntime::NativeServiceStatus::Unsupported &&
            pcpu::same_cpu_state(state, before) &&
            services.total_free_bytes() == kHeapSize,
        "unrecognized import changed state or allocator");

  state = before;
  state.next_pc = state.pc + 8U;
  const auto invalid_before = state;
  const auto invalid = services.dispatch(alloc_call(), state, memory);
  check(invalid.status == pruntime::NativeServiceStatus::InvalidCaller &&
            pcpu::same_cpu_state(state, invalid_before) &&
            services.total_free_bytes() == kHeapSize,
        "invalid call boundary changed state or allocator");
}

void test_allocation_positions_and_t0_fixed_address() {
  TestMemory memory;
  memory.write_string(kNameAddress, "alpha");
  pruntime::NativeServices services(kHeapBegin, kHeapSize);

  auto low = make_state();
  set_alloc_args(low, pruntime::kSysMemBlockLow, 0x180U);
  const auto low_a1 = low.read_gpr(5U);
  const auto low_a2 = low.read_gpr(6U);
  const auto low_a3 = low.read_gpr(7U);
  const auto low_t0 = low.read_gpr(8U);
  const auto low_result = services.dispatch(alloc_call(), low, memory);
  check(low_result.status == pruntime::NativeServiceStatus::Completed &&
            low_result.return_value == 1U && low.read_gpr(5U) == low_a1 &&
            low.read_gpr(6U) == low_a2 && low.read_gpr(7U) == low_a3 &&
            low.read_gpr(8U) == low_t0 && low.pc == kReturn &&
            low.next_pc == kReturn + 4U,
        "low allocation or continuation contract failed");
  check(service_address(services, memory, low_result.return_value) ==
            kHeapBegin,
        "low allocation did not use the first free segment");
  pcpu::MemoryFault pointer_fault;
  std::uint32_t pointer_value{};
  check(memory.store(low, kHeapBegin, 0xa5a5a5a5U, 4U, pointer_fault) &&
            memory.load(low, kHeapBegin, 4U, pointer_value, pointer_fault) &&
            pointer_value == 0xa5a5a5a5U,
        "allocated guest pointer could not be consumed by the caller memory");

  auto high = make_state();
  set_alloc_args(high, pruntime::kSysMemBlockHigh, 0x100U);
  const auto high_result = services.dispatch(alloc_call(), high, memory);
  check(high_result.return_value == 2U &&
            service_address(services, memory, high_result.return_value) ==
                kHeapBegin + kHeapSize - 0x100U,
        "high allocation did not use the last free segment");

  auto fixed = make_state();
  set_alloc_args(fixed, pruntime::kSysMemBlockAddr, 0x100U,
                 kHeapBegin + 0x410U);
  const auto fixed_result = services.dispatch(alloc_call(), fixed, memory);
  check(fixed_result.return_value == 3U &&
            service_address(services, memory, fixed_result.return_value) ==
                kHeapBegin + 0x400U,
        "t0 fixed-address argument was not rounded to its containing segment");

  auto aligned = make_state();
  set_alloc_args(aligned, pruntime::kSysMemBlockLowAligned, 0x100U, 0x400U);
  const auto aligned_result = services.dispatch(alloc_call(), aligned, memory);
  check(aligned_result.return_value == 4U &&
            service_address(services, memory, aligned_result.return_value) ==
                kHeapBegin + 0x800U,
        "low-aligned allocation did not honor t0 alignment");
}

void test_free_coalesces_and_free_queries_report_gaps() {
  TestMemory memory;
  memory.write_string(kNameAddress, "beta");
  pruntime::NativeServices services(kHeapBegin, kHeapSize);
  auto first = make_state();
  set_alloc_args(first, pruntime::kSysMemBlockLow, 0x100U);
  const auto first_result = services.dispatch(alloc_call(), first, memory);
  auto second = make_state();
  set_alloc_args(second, pruntime::kSysMemBlockLow, 0x200U);
  const auto second_result = services.dispatch(alloc_call(), second, memory);
  check(services.total_free_bytes() == 0xd00U &&
            services.max_free_bytes() == 0xd00U,
        "free-size queries did not report the initial gap");

  auto release = make_state();
  release.write_gpr(4U, first_result.return_value);
  check(services.dispatch(free_call(), release, memory).return_value == 0U,
        "free service rejected a live UID");
  check(services.total_free_bytes() == 0xe00U &&
            services.max_free_bytes() == 0xd00U,
        "free incorrectly merged gaps across a live allocation");

  release = make_state();
  release.write_gpr(4U, second_result.return_value);
  check(services.dispatch(free_call(), release, memory).return_value == 0U &&
            services.total_free_bytes() == kHeapSize &&
            services.max_free_bytes() == kHeapSize,
        "free did not restore the full heap");
}

void test_invalid_arguments_return_errors_without_allocating() {
  TestMemory memory;
  memory.write_string(kNameAddress, "gamma");
  pruntime::NativeServices services(kHeapBegin, kHeapSize);
  const auto free_before = services.total_free_bytes();

  auto check_error = [&](const pcpu::CpuState& input,
                         const std::uint32_t expected,
                         const char* const message) {
    auto state = input;
    const auto result = services.dispatch(alloc_call(), state, memory);
    check(result.status == pruntime::NativeServiceStatus::Completed &&
              result.return_value == expected && state.read_gpr(2U) == expected &&
              state.pc == kReturn && state.next_pc == kReturn + 4U &&
              services.total_free_bytes() == free_before,
          message);
  };

  auto state = make_state();
  set_alloc_args(state, 5U, 0x100U);
  check_error(state, pruntime::kSceErrorKernelIllegalMemblockAllocType,
              "invalid allocation type did not return its PSP error");
  state = make_state();
  set_alloc_args(state, pruntime::kSysMemBlockLow, 0x100U);
  state.write_gpr(4U, 1U);
  check_error(state, pruntime::kSceErrorKernelIllegalPartitionId,
              "invalid partition did not return its PSP error");
  state = make_state();
  set_alloc_args(state, pruntime::kSysMemBlockLow, 0U);
  check_error(state, pruntime::kSceErrorKernelFailedAllocMemblock,
              "zero size did not return allocation failure");
  state = make_state();
  set_alloc_args(state, pruntime::kSysMemBlockLowAligned, 0x100U, 0x180U);
  check_error(state, pruntime::kSceErrorKernelIllegalAlignmentSize,
              "non-power-of-two alignment did not return its PSP error");
  state = make_state();
  set_alloc_args(state, pruntime::kSysMemBlockLow, 0x100U);
  state.write_gpr(5U, 0xdead0000U);
  check_error(state, pruntime::kSceErrorKernelIllegalAddr,
              "invalid name pointer did not return its PSP error");
  state = make_state();
  set_alloc_args(state, pruntime::kSysMemBlockLow, 0x100U);
  state.write_gpr(5U, 0U);
  check_error(state, pruntime::kSceErrorKernelError,
              "null name did not return the UID creation error");

  auto alias_services = pruntime::NativeServices(kHeapBegin, kHeapSize);
  state = make_state();
  set_alloc_args(state, pruntime::kSysMemBlockAddr, 0x100U, 0x88800000U);
  const auto alias_result =
      alias_services.dispatch(alloc_call(), state, memory);
  check(alias_result.return_value ==
            pruntime::kSceErrorKernelFailedAllocMemblock &&
            alias_services.total_free_bytes() == kHeapSize,
        "K0 partition alias did not fail without consuming the KU0 heap");

  memory.write_string(kNameAddress,
                      "0123456789012345678901234567890123456789");
  state = make_state();
  set_alloc_args(state, pruntime::kSysMemBlockLow, 0x100U);
  const auto long_name_result =
      services.dispatch(alloc_call(), state, memory);
  check(long_name_result.return_value == 1U &&
            services.total_free_bytes() == kHeapSize - 0x100U,
        "31-byte bounded UID name was rejected instead of truncated");

  auto get_state = make_state();
  get_state.write_gpr(4U, 0x7fffffffU);
  const auto get_result = services.dispatch(head_call(), get_state, memory);
  check(get_result.status == pruntime::NativeServiceStatus::Completed &&
            get_result.return_value == 0U,
          "invalid UID get-head did not return zero");
  check(services.total_free_bytes() == free_before - 0x100U,
        "invalid arguments consumed heap space");

  auto free_state = make_state();
  free_state.write_gpr(4U, long_name_result.return_value);
  const auto freed = services.dispatch(free_call(), free_state, memory);
  check(freed.status == pruntime::NativeServiceStatus::Completed &&
            freed.return_value == 0U,
          "free did not release the live UID");

  auto freed_head_state = make_state();
  freed_head_state.write_gpr(4U, long_name_result.return_value);
  const auto freed_head =
      services.dispatch(head_call(), freed_head_state, memory);
  check(freed_head.status == pruntime::NativeServiceStatus::Completed &&
            freed_head.return_value == 0U,
          "get-head returned nonzero for a freed UID");

  auto invalid_free_state = make_state();
  invalid_free_state.write_gpr(4U, 0x7ffffffeU);
  const auto invalid_free =
      services.dispatch(free_call(), invalid_free_state, memory);
  check(invalid_free.status == pruntime::NativeServiceStatus::Completed &&
            invalid_free.return_value == pruntime::kSceErrorKernelUnknownUid,
          "free of an invalid UID did not return UNKNOWN_UID");
  check(services.total_free_bytes() == free_before,
          "free of the live UID did not restore the heap");
}

void test_fpl_allocates_reuses_and_releases_real_blocks() {
  TestMemory memory;
  memory.write_string(kNameAddress, "FPL");
  pruntime::NativeServices services(kHeapBegin, kHeapSize);

  auto create = make_state();
  set_fpl_create_args(create, kNameAddress, pruntime::kKernelPrimaryUserPartition,
                      0U, 0x100U, 2U, 0U);
  const auto create_before = create;
  const auto created = services.dispatch(fpl_create_call(), create, memory);
  auto create_expected = create_before;
  create_expected.write_gpr(2U, 1U);
  create_expected.pc = kReturn;
  create_expected.next_pc = kReturn + 4U;
  check(created.status == pruntime::NativeServiceStatus::Completed &&
            created.return_value == 1U &&
            pcpu::same_cpu_state(create, create_expected) &&
            services.total_free_bytes() == kHeapSize - 0x200U,
        "FPL creation did not reserve its rounded backing extent");

  auto wrong_free = make_state();
  wrong_free.write_gpr(4U, created.return_value);
  const auto wrong_free_result =
      services.dispatch(free_call(), wrong_free, memory);
  check(wrong_free_result.return_value == pruntime::kSceErrorKernelUnknownUid &&
            services.total_free_bytes() == kHeapSize - 0x200U,
        "SysMem free released an FPL UID or its backing extent");

  auto first = make_state();
  set_fpl_allocate_args(first, created.return_value, kFplOutputAddress);
  const auto first_result =
      services.dispatch(fpl_try_allocate_call(), first, memory);
  const auto first_address = fpl_output(memory);
  check(first_result.status == pruntime::NativeServiceStatus::Completed &&
            first_result.return_value == 0U && first_address == kHeapBegin,
        "FPL try-allocation did not return the first block");

  pcpu::MemoryFault fault;
  check(memory.store(first, first_address, 0xdecafbadU, 4U, fault),
        "FPL block pointer could not be used for a guest write");
  std::uint32_t block_value{};
  check(memory.load(first, first_address, 4U, block_value, fault) &&
            block_value == 0xdecafbadU,
        "FPL block pointer did not address guest memory");

  auto second = make_state();
  set_fpl_allocate_args(second, created.return_value, kFplOutputAddress);
  const auto second_result =
      services.dispatch(fpl_try_allocate_call(), second, memory);
  const auto second_address = fpl_output(memory);
  check(second_result.return_value == 0U &&
            second_address == kHeapBegin + 0x100U,
        "FPL try-allocation did not use the second block stride");

  memory.words[kFplOutputAddress] = 0xa5a5a5a5U;
  auto exhausted = make_state();
  set_fpl_allocate_args(exhausted, created.return_value, kFplOutputAddress);
  const auto exhausted_before = exhausted;
  const auto exhausted_result =
      services.dispatch(fpl_try_allocate_call(), exhausted, memory);
  check(exhausted_result.status == pruntime::NativeServiceStatus::Completed &&
            exhausted_result.return_value == pruntime::kSceErrorKernelNoMemory &&
            fpl_output(memory) == 0xa5a5a5a5U && exhausted.pc == kReturn &&
            exhausted.next_pc == kReturn + 4U &&
            exhausted.read_gpr(4U) == exhausted_before.read_gpr(4U),
        "full FPL try-allocation changed the output or pool state");

  auto free_first = make_state();
  set_fpl_allocate_args(free_first, created.return_value, first_address);
  check(services.dispatch(fpl_free_call(), free_first, memory).return_value ==
            0U,
        "FPL could not free the first block");

  auto wrapped = make_state();
  set_fpl_allocate_args(wrapped, created.return_value, kFplOutputAddress);
  const auto wrapped_result =
      services.dispatch(fpl_try_allocate_call(), wrapped, memory);
  const auto wrapped_address = fpl_output(memory);
  check(wrapped_result.return_value == 0U && wrapped_address == first_address,
        "FPL cursor did not wrap to the freed first slot");

  auto free_wrapped = make_state();
  set_fpl_allocate_args(free_wrapped, created.return_value, wrapped_address);
  check(services.dispatch(fpl_free_call(), free_wrapped, memory).return_value ==
            0U,
        "FPL could not free the wrapped block");
  auto free_second = make_state();
  set_fpl_allocate_args(free_second, created.return_value, second_address);
  check(services.dispatch(fpl_free_call(), free_second, memory).return_value ==
            0U,
        "FPL could not free the second block");

  auto double_free = make_state();
  set_fpl_allocate_args(double_free, created.return_value, first_address);
  check(services.dispatch(fpl_free_call(), double_free, memory)
                .return_value == pruntime::kSceErrorKernelIllegalMemblock,
        "FPL double-free did not return the illegal-block error");

  auto invalid_free = make_state();
  set_fpl_allocate_args(invalid_free, created.return_value, first_address + 4U);
  check(services.dispatch(fpl_free_call(), invalid_free, memory)
                .return_value == pruntime::kSceErrorKernelIllegalMemblock,
        "FPL rejected pointer error did not preserve ownership");

  auto deleted = make_state();
  deleted.write_gpr(4U, created.return_value);
  check(services.dispatch(fpl_delete_call(), deleted, memory).return_value ==
            0U,
        "FPL delete rejected an empty pool");
  check(services.total_free_bytes() == kHeapSize,
        "FPL delete did not release its backing extent");

  memory.words[kFplOutputAddress] = 0xfacefeedU;
  auto after_delete = make_state();
  set_fpl_allocate_args(after_delete, created.return_value, kFplOutputAddress);
  const auto after_delete_result =
      services.dispatch(fpl_try_allocate_call(), after_delete, memory);
  check(after_delete_result.return_value == pruntime::kSceErrorKernelUnknownFpl &&
            fpl_output(memory) == 0xfacefeedU,
        "deleted FPL UID remained usable or changed output memory");
}

void test_fpl_round_robin_sequence_and_default_stride() {
  TestMemory memory;
  memory.write_string(kNameAddress, "order");
  pruntime::NativeServices services(kHeapBegin, 0x2000U);
  auto create = make_state();
  set_fpl_create_args(create, kNameAddress,
                      pruntime::kKernelPrimaryUserPartition, 0U, 0x10U, 8U,
                      0U);
  const auto created = services.dispatch(fpl_create_call(), create, memory);
  check(created.return_value == 1U, "FPL order fixture did not create");

  const auto allocate = [&](std::uint32_t uid) {
    auto state = make_state();
    set_fpl_allocate_args(state, uid, kFplOutputAddress);
    const auto result =
        services.dispatch(fpl_try_allocate_call(), state, memory);
    check(result.return_value == 0U,
          "FPL order fixture unexpectedly ran out of blocks");
    return fpl_output(memory);
  };
  const auto base = allocate(created.return_value);
  const auto second = allocate(created.return_value);
  check(second == base + 0x10U,
        "FPL second allocation did not use the default stride");

  auto free_base = make_state();
  set_fpl_allocate_args(free_base, created.return_value, base);
  check(services.dispatch(fpl_free_call(), free_base, memory).return_value ==
            0U,
        "FPL order fixture could not free its first slot");
  const auto third = allocate(created.return_value);
  check(third == second + 0x10U,
        "FPL allocator reused an earlier slot instead of advancing");

  auto free_third = make_state();
  set_fpl_allocate_args(free_third, created.return_value, third);
  check(services.dispatch(fpl_free_call(), free_third, memory).return_value ==
            0U,
        "FPL order fixture could not free its third slot");
  const auto fourth = allocate(created.return_value);
  check(fourth == second + 0x20U,
        "FPL allocator did not preserve the recorded cursor order");

  auto free_second = make_state();
  set_fpl_allocate_args(free_second, created.return_value, second);
  check(services.dispatch(fpl_free_call(), free_second, memory).return_value ==
            0U,
        "FPL order fixture could not free its second slot");
  auto free_fourth = make_state();
  set_fpl_allocate_args(free_fourth, created.return_value, fourth);
  check(services.dispatch(fpl_free_call(), free_fourth, memory).return_value ==
            0U,
        "FPL order fixture could not free its fourth slot");

  std::array<std::uint32_t, 4> tail{};
  for (auto& address : tail) address = allocate(created.return_value);
  check(tail[0] == base + 0x40U && tail[1] == base + 0x50U &&
            tail[2] == base + 0x60U && tail[3] == base + 0x70U,
        "FPL cursor did not consume the remaining slots in order");
  for (const auto address : tail) {
    auto release = make_state();
    set_fpl_allocate_args(release, created.return_value, address);
    check(services.dispatch(fpl_free_call(), release, memory).return_value ==
              0U,
          "FPL order fixture could not free a tail slot");
  }
  const auto wrapped = allocate(created.return_value);
  check(wrapped == base, "FPL cursor did not wrap after the last slot");
  auto free_wrapped = make_state();
  set_fpl_allocate_args(free_wrapped, created.return_value, wrapped);
  check(services.dispatch(fpl_free_call(), free_wrapped, memory).return_value ==
            0U,
        "FPL order fixture could not free its wrapped slot");
  auto deleted = make_state();
  deleted.write_gpr(4U, created.return_value);
  check(services.dispatch(fpl_delete_call(), deleted, memory).return_value ==
            0U,
        "FPL order fixture could not delete");

  pruntime::NativeServices stride_services(kHeapBegin, 0x1000U);
  auto odd_create = make_state();
  set_fpl_create_args(odd_create, kNameAddress,
                      pruntime::kKernelPrimaryUserPartition, 0U, 0x2fU, 2U,
                      0U);
  const auto odd_created =
      stride_services.dispatch(fpl_create_call(), odd_create, memory);
  check(odd_created.return_value == 1U,
        "FPL default-stride fixture did not create");
  auto odd_first = make_state();
  set_fpl_allocate_args(odd_first, odd_created.return_value, kFplOutputAddress);
  check(stride_services.dispatch(fpl_try_allocate_call(), odd_first, memory)
                .return_value == 0U,
        "FPL odd-stride first allocation failed");
  const auto odd_base = fpl_output(memory);
  auto odd_second = make_state();
  set_fpl_allocate_args(odd_second, odd_created.return_value,
                        kFplOutputAddress);
  check(stride_services.dispatch(fpl_try_allocate_call(), odd_second, memory)
                .return_value == 0U,
        "FPL odd-stride second allocation failed");
  check(fpl_output(memory) == odd_base + 0x30U,
        "FPL default allocation stride was not four-byte aligned");
}

void test_fpl_blocking_forms_and_malformed_inputs_are_bounded() {
  TestMemory memory;
  memory.write_string(kNameAddress, "pool");
  pruntime::NativeServices services(kHeapBegin, kHeapSize);

  auto create = make_state();
  set_fpl_create_args(create, kNameAddress, pruntime::kKernelPrimaryUserPartition,
                      0U, 0x100U, 1U, 0U);
  const auto created = services.dispatch(fpl_create_call(), create, memory);
  check(created.return_value == 1U, "single-block FPL setup failed");

  memory.words[kFplOutputAddress] = 0U;
  auto malformed_output = make_state();
  set_fpl_allocate_args(malformed_output, created.return_value,
                        kFplOutputAddress + 2U);
  const auto malformed_result =
      services.dispatch(fpl_try_allocate_call(), malformed_output, memory);
  check(malformed_result.return_value == pruntime::kSceErrorKernelIllegalAddr &&
            services.total_free_bytes() == kHeapSize - 0x100U,
        "FPL malformed output pointer changed pool accounting");

  auto allocate = make_state();
  set_fpl_allocate_args(allocate, created.return_value, kFplOutputAddress);
  check(services.dispatch(fpl_allocate_call(), allocate, memory).return_value ==
            0U,
        "FPL nonblocking fast path did not allocate an available block");
  const auto live_address = fpl_output(memory);
  memory.words[kFplOutputAddress] = 0xbad0cafeU;
  auto blocking = make_state();
  set_fpl_allocate_args(blocking, created.return_value, kFplOutputAddress);
  const auto blocking_before = blocking;
  const auto blocking_result =
      services.dispatch(fpl_allocate_call(), blocking, memory);
  check(blocking_result.status == pruntime::NativeServiceStatus::Unsupported &&
            pcpu::same_cpu_state(blocking, blocking_before) &&
            fpl_output(memory) == 0xbad0cafeU,
        "full blocking FPL allocation was completed or mutated state");

  auto free = make_state();
  set_fpl_allocate_args(free, created.return_value, live_address);
  check(services.dispatch(fpl_free_call(), free, memory).return_value == 0U,
        "FPL setup block could not be freed");
  auto cb = make_state();
  set_fpl_allocate_args(cb, created.return_value, kFplOutputAddress);
  check(services.dispatch(fpl_allocate_cb_call(), cb, memory).return_value ==
            0U,
        "FPL callback allocation did not use the available fast path");

  auto free_cb = make_state();
  set_fpl_allocate_args(free_cb, created.return_value, fpl_output(memory));
  check(services.dispatch(fpl_free_call(), free_cb, memory).return_value == 0U,
        "FPL callback block could not be freed");
  auto delete_state = make_state();
  delete_state.write_gpr(4U, created.return_value);
  check(services.dispatch(fpl_delete_call(), delete_state, memory)
                .return_value == 0U,
        "FPL cleanup delete failed");

  const auto check_create_error = [&](const std::uint32_t name,
                                      const std::uint32_t partition,
                                      const std::uint32_t attributes,
                                      const std::uint32_t size,
                                      const std::uint32_t count,
                                      const std::uint32_t option,
                                      const pruntime::NativeServiceStatus status,
                                      const std::uint32_t value,
                                      const char* const message) {
    pruntime::NativeServices isolated(kHeapBegin, kHeapSize);
    auto state = make_state();
    set_fpl_create_args(state, name, partition, attributes, size, count,
                        option);
    const auto before = state;
    const auto result = isolated.dispatch(fpl_create_call(), state, memory);
    if (status == pruntime::NativeServiceStatus::Unsupported) {
      check(result.status == status && pcpu::same_cpu_state(state, before) &&
                isolated.total_free_bytes() == kHeapSize,
            message);
    } else {
      check(result.status == status && result.return_value == value &&
                state.read_gpr(2U) == value && state.pc == kReturn &&
                state.next_pc == kReturn + 4U &&
                isolated.total_free_bytes() == kHeapSize,
            message);
    }
  };

  check_create_error(0U, pruntime::kKernelPrimaryUserPartition, 0U, 0x100U,
                     1U, 0U, pruntime::NativeServiceStatus::Completed,
                     pruntime::kSceErrorKernelNoMemory,
                     "null FPL name did not return the no-memory error");
  check_create_error(0xdead0000U, pruntime::kKernelPrimaryUserPartition, 0U,
                     0x100U, 1U, 0U, pruntime::NativeServiceStatus::Completed,
                     pruntime::kSceErrorKernelIllegalAddr,
                     "invalid FPL name pointer did not return illegal address");
  check_create_error(kNameAddress, pruntime::kKernelPrimaryUserPartition, 0U,
                     0U, 1U, 0U, pruntime::NativeServiceStatus::Completed,
                     pruntime::kSceErrorKernelIllegalMemblockSize,
                     "zero FPL block size did not return illegal size");
  check_create_error(kNameAddress, pruntime::kKernelPrimaryUserPartition, 0U,
                     0x100U, 0U, 0U, pruntime::NativeServiceStatus::Completed,
                     pruntime::kSceErrorKernelIllegalMemblockSize,
                     "zero FPL block count did not return illegal size");
  check_create_error(kNameAddress, pruntime::kKernelPrimaryUserPartition, 1U,
                     0x100U, 1U, 0U, pruntime::NativeServiceStatus::Unsupported,
                     0U, "unsupported FPL attributes changed state");
  check_create_error(kNameAddress, pruntime::kKernelPrimaryUserPartition, 0U,
                     0x100U, 1U, 1U, pruntime::NativeServiceStatus::Unsupported,
                     0U, "unsupported FPL options changed state");
  check_create_error(kNameAddress, 1U, 0U, 0x100U, 1U, 0U,
                     pruntime::NativeServiceStatus::Unsupported, 0U,
                     "unsupported FPL partition changed state");
  check_create_error(kNameAddress, pruntime::kKernelPrimaryUserPartition, 0U,
                     0xffffffffU, 1U, 0U,
                     pruntime::NativeServiceStatus::Completed,
                     pruntime::kSceErrorKernelIllegalMemblockSize,
                     "overflowing FPL block size did not return illegal size");
  check_create_error(kNameAddress, pruntime::kKernelPrimaryUserPartition, 0U,
                     0x2000U, 1U, 0U,
                     pruntime::NativeServiceStatus::Completed,
                     pruntime::kSceErrorKernelNoMemory,
                     "oversized FPL did not return no memory");

  memory.write_string(kNameAddress,
                      "0123456789012345678901234567890123456789");
  pruntime::NativeServices long_name_services(kHeapBegin, kHeapSize);
  auto long_name = make_state();
  set_fpl_create_args(long_name, kNameAddress,
                      pruntime::kKernelPrimaryUserPartition, 0U, 0x100U, 1U,
                      0U);
  check(long_name_services.dispatch(fpl_create_call(), long_name, memory)
                .return_value == 1U,
        "bounded long FPL name was rejected");
}

void test_heap_configuration_is_primary_user_memory_only() {
  const pruntime::NativeServices below(
      pruntime::kPsp01gPrimaryUserBase - 0x100U, 0x100U);
  const pruntime::NativeServices above(pruntime::kPsp01gPrimaryUserEnd - 0x100U,
                                       0x200U);
  check(below.total_free_bytes() == 0U && below.max_free_bytes() == 0U &&
            above.total_free_bytes() == 0U && above.max_free_bytes() == 0U,
        "native service accepted a heap outside PSP primary user RAM");
}

void test_total_partition_size_is_fixed_and_preserves_registers() {
  TestMemory memory;
  constexpr std::uint32_t kConfiguredHeapSize = 0x00f00000U;
  pruntime::NativeServices services(kHeapBegin, kConfiguredHeapSize);
  check(services.total_free_bytes() == kConfiguredHeapSize,
        "partition-size fixture did not retain its configured 15 MiB heap");

  auto state = make_state();
  state.write_gpr(4U, 0xfeed0042U);
  const auto before = state;
  const auto result = services.dispatch(total_mem_call(), state, memory);
  auto expected = before;
  expected.write_gpr(2U, pruntime::kPsp01gPrimaryUserPartitionSize);
  expected.pc = kReturn;
  expected.next_pc = kReturn + 4U;
  check(result.status == pruntime::NativeServiceStatus::Completed &&
            result.return_value == 0x01800000U &&
            pcpu::same_cpu_state(state, expected) &&
            services.total_free_bytes() == kConfiguredHeapSize,
        "sceKernelTotalMemSize did not return the fixed 24 MiB partition or preserve state");
}

void test_clock_is_monotonic_and_has_explicit_low_wrap() {
  TestMemory memory;
  pruntime::NativeServices services(kHeapBegin, kHeapSize);

  auto initial = make_state();
  const auto initial_before = initial;
  const auto initial_result =
      services.dispatch(system_time_low_call(), initial, memory);
  auto initial_expected = initial_before;
  initial_expected.write_gpr(2U, 0U);
  initial_expected.pc = kReturn;
  initial_expected.next_pc = kReturn + 4U;
  check(initial_result.status == pruntime::NativeServiceStatus::Completed &&
            initial_result.return_value == 0U &&
            pcpu::same_cpu_state(initial, initial_expected),
        "system-time epoch was not the explicit zero epoch");

  services.advance_time_us(0xffffffffULL);
  auto before_wrap = make_state();
  const auto before_wrap_snapshot = before_wrap;
  const auto before_wrap_result =
      services.dispatch(system_time_wide_call(), before_wrap, memory);
  auto before_wrap_expected = before_wrap_snapshot;
  before_wrap_expected.write_gpr(2U, 0xffffffffU);
  before_wrap_expected.write_gpr(3U, 0U);
  before_wrap_expected.pc = kReturn;
  before_wrap_expected.next_pc = kReturn + 4U;
  check(before_wrap_result.return_value == 0xffffffffU &&
            pcpu::same_cpu_state(before_wrap, before_wrap_expected),
        "wide system time did not expose the low word before wrap");

  services.advance_time_us(1U);
  auto after_wrap = make_state();
  const auto after_wrap_result =
      services.dispatch(system_time_low_call(), after_wrap, memory);
  check(after_wrap_result.return_value == 0U && after_wrap.pc == kReturn &&
            after_wrap.next_pc == kReturn + 4U,
        "system-time low word did not wrap at 32 bits");

  services.advance_time_us(7U);
  auto monotonic = make_state();
  const auto monotonic_result =
      services.dispatch(system_time_low_call(), monotonic, memory);
  check(monotonic_result.return_value == 7U,
        "system-time advancement was not monotonic after low-word wrap");

  services.advance_time_us(std::numeric_limits<std::uint64_t>::max());
  auto saturated = make_state();
  const auto saturated_result =
      services.dispatch(system_time_wide_call(), saturated, memory);
  check(saturated_result.return_value == std::numeric_limits<std::uint32_t>::max() &&
            saturated.read_gpr(3U) == std::numeric_limits<std::uint32_t>::max(),
        "system-time advancement did not saturate at the 64-bit maximum");
  services.advance_time_us(1U);
  auto still_saturated = make_state();
  const auto still_saturated_result =
      services.dispatch(system_time_wide_call(), still_saturated, memory);
  check(still_saturated_result.return_value ==
                std::numeric_limits<std::uint32_t>::max() &&
            still_saturated.read_gpr(3U) ==
                std::numeric_limits<std::uint32_t>::max(),
        "system-time saturation was not stable under further advancement");
}

void test_clock_wide_and_pointer_abis_preserve_caller_state() {
  TestMemory memory;
  pruntime::NativeServices services(kHeapBegin, kHeapSize);
  services.advance_time_us((static_cast<std::uint64_t>(2U) << 32U) |
                           0x55667788ULL);

  auto wide = make_state();
  wide.write_gpr(3U, 0xa5a5a5a5U);
  const auto wide_before = wide;
  const auto wide_result =
      services.dispatch(system_time_wide_call(), wide, memory);
  auto wide_expected = wide_before;
  wide_expected.write_gpr(2U, 0x55667788U);
  wide_expected.write_gpr(3U, 2U);
  wide_expected.pc = kReturn;
  wide_expected.next_pc = kReturn + 4U;
  check(wide_result.status == pruntime::NativeServiceStatus::Completed &&
            wide_result.return_value == 0x55667788U &&
            pcpu::same_cpu_state(wide, wide_expected),
        "wide system-time ABI did not preserve state or return v0/v1");

  memory.words[kClockAddress] = 0xaaaaaaaaU;
  memory.words[kClockAddress + 4U] = 0xbbbbbbbbU;
  auto pointer = make_state();
  pointer.write_gpr(4U, kClockAddress);
  pointer.write_gpr(3U, 0x12345678U);
  const auto pointer_before = pointer;
  const auto pointer_result =
      services.dispatch(system_time_call(), pointer, memory);
  auto pointer_expected = pointer_before;
  pointer_expected.write_gpr(2U, 0U);
  pointer_expected.pc = kReturn;
  pointer_expected.next_pc = kReturn + 4U;
  check(pointer_result.status == pruntime::NativeServiceStatus::Completed &&
            pointer_result.return_value == 0U &&
            pcpu::same_cpu_state(pointer, pointer_expected) &&
            memory.words[kClockAddress] == 0x55667788U &&
            memory.words[kClockAddress + 4U] == 2U,
        "pointer system-time ABI did not write low/hi or preserve state");
}

void test_clock_invalid_pointer_and_unknown_wait_have_no_effect() {
  TestMemory memory;
  pruntime::NativeServices services(kHeapBegin, kHeapSize);
  services.advance_time_us(0x1234U);
  memory.words[kClockAddress] = 0xaaaaaaaaU;
  memory.words[kClockAddress + 4U] = 0xbbbbbbbbU;

  const std::array<std::uint32_t, 4> invalid_addresses = {
      0U, kClockAddress + 2U, pruntime::kPsp01gPrimaryUserEnd - 4U,
      0xfffffff8U};
  for (const auto address : invalid_addresses) {
    auto invalid = make_state();
    invalid.write_gpr(4U, address);
    const auto invalid_before = invalid;
    const auto memory_before = memory.words;
    const auto invalid_result =
        services.dispatch(system_time_call(), invalid, memory);
    auto invalid_expected = invalid_before;
    invalid_expected.write_gpr(2U, pruntime::kSceErrorKernelIllegalAddr);
    invalid_expected.pc = kReturn;
    invalid_expected.next_pc = kReturn + 4U;
    check(invalid_result.status == pruntime::NativeServiceStatus::Completed &&
              invalid_result.return_value ==
                  pruntime::kSceErrorKernelIllegalAddr &&
              pcpu::same_cpu_state(invalid, invalid_expected) &&
              memory.words == memory_before,
          "invalid system-time pointer exposed an out-of-range effect");
  }

  auto unknown = make_state();
  const auto unknown_before = unknown;
  const auto unknown_result = services.dispatch(
      {"ThreadManForUser", 0x12345678U}, unknown, memory);
  check(unknown_result.status == pruntime::NativeServiceStatus::Unsupported &&
            pcpu::same_cpu_state(unknown, unknown_before),
        "unsupported ThreadMan call was treated as a completed wait/service");

  auto kernel = make_state();
  const auto kernel_result = services.dispatch(
      {"ThreadManForKernel", pruntime::kThreadManGetSystemTimeLowNid},
      kernel, memory);
  check(kernel_result.status == pruntime::NativeServiceStatus::Completed &&
            kernel_result.return_value == 0x1234U,
        "source-backed ThreadManForKernel clock import did not complete");

  auto user_kernel_import = make_state();
  user_kernel_import.set_base_privilege(pcpu::PrivilegeMode::User);
  const auto user_kernel_before = user_kernel_import;
  const auto user_kernel_result = services.dispatch(
      {"ThreadManForKernel", pruntime::kThreadManGetSystemTimeLowNid},
      user_kernel_import, memory);
  check(user_kernel_result.status == pruntime::NativeServiceStatus::InvalidCaller &&
            pcpu::same_cpu_state(user_kernel_import, user_kernel_before),
        "ThreadManForKernel clock import escaped the kernel privilege guard");
}

}  // namespace

int main() {
  try {
    test_unsupported_and_invalid_boundary_have_no_effect();
    test_allocation_positions_and_t0_fixed_address();
    test_free_coalesces_and_free_queries_report_gaps();
    test_invalid_arguments_return_errors_without_allocating();
    test_fpl_allocates_reuses_and_releases_real_blocks();
    test_fpl_round_robin_sequence_and_default_stride();
    test_fpl_blocking_forms_and_malformed_inputs_are_bounded();
    test_heap_configuration_is_primary_user_memory_only();
    test_total_partition_size_is_fixed_and_preserves_registers();
    test_clock_is_monotonic_and_has_explicit_low_wrap();
    test_clock_wide_and_pointer_abis_preserve_caller_state();
    test_clock_invalid_pointer_and_unknown_wait_have_no_effect();
  } catch (const std::exception& error) {
    std::cerr << "native services test failed: " << error.what() << '\n';
    return 1;
  }
  std::cout << "native services tests passed\n";
  return 0;
}
