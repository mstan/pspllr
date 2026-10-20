#include "native_services.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>

namespace psprecomp::runtime {
namespace {

constexpr std::uint32_t kGranularity = 0x100U;
// uOFW AllocSceUIDnamestr uses strnlen(str1, 31), then stores at most those
// 31 bytes plus a terminator.
constexpr std::uint32_t kMaxNameBytes = 31U;

[[nodiscard]] std::uint32_t align_up(const std::uint32_t value,
                                     const std::uint32_t alignment) noexcept {
  const auto remainder = value % alignment;
  if (remainder == 0U) return value;
  const auto delta = alignment - remainder;
  if (value > std::numeric_limits<std::uint32_t>::max() - delta) return 0U;
  return value + delta;
}

[[nodiscard]] std::uint32_t align_down(const std::uint32_t value,
                                       const std::uint32_t alignment) noexcept {
  return value - (value % alignment);
}

[[nodiscard]] bool is_power_of_two(const std::uint32_t value) noexcept {
  return value != 0U && (value & (value - 1U)) == 0U;
}

[[nodiscard]] const char* error_detail(const std::uint32_t value) noexcept {
  switch (value) {
    case kSceErrorKernelIllegalArgument:
      return "invalid allocation argument";
    case kSceErrorKernelError:
      return "null memory block name";
    case kSceErrorKernelIllegalAddr:
      return "invalid guest pointer or fixed address";
    case kSceErrorKernelIllegalPartitionId:
      return "unsupported memory partition";
    case kSceErrorKernelIllegalMemblockAllocType:
      return "unsupported memory block type";
    case kSceErrorKernelIllegalAlignmentSize:
      return "invalid alignment";
    case kSceErrorKernelUnknownUid:
      return "unknown memory block UID";
    case kSceErrorKernelFailedAllocMemblock:
      return "user heap has no suitable free block";
    case kSceErrorKernelNoMemory:
      return "FPL has no backing memory or free block";
    case kSceErrorKernelUnknownFpl:
      return "unknown FPL UID";
    case kSceErrorKernelIllegalMemblock:
      return "FPL block pointer is not owned or is already free";
    case kSceErrorKernelIllegalMemblockSize:
      return "invalid FPL block size or count";
    default:
      return "native service completed";
  }
}

}  // namespace

NativeServices::NativeServices(const std::uint32_t user_heap_begin,
                               const std::uint32_t user_heap_size) noexcept {
  // Allocator blocks are PSP system-memory segments. Trim a partially
  // specified host range to complete 256-byte segments so no block can escape
  // the caller-owned range.
  const std::uint64_t raw_end = static_cast<std::uint64_t>(user_heap_begin) +
                                static_cast<std::uint64_t>(user_heap_size);
  if (user_heap_begin < kPsp01gPrimaryUserBase ||
      raw_end > kPsp01gPrimaryUserEnd) {
    return;
  }
  const auto begin = align_up(user_heap_begin, kGranularity);
  const auto end = align_down(static_cast<std::uint32_t>(raw_end), kGranularity);
  if (begin == 0U || end <= begin) return;
  heap_begin_ = begin;
  heap_end_ = end;
}

bool NativeServices::recognized(const NativeServiceCall& call) const noexcept {
  if (call.library == "ThreadManForUser" ||
      call.library == "ThreadManForKernel") {
    switch (call.nid) {
      case kThreadManGetSystemTimeNid:
      case kThreadManGetSystemTimeWideNid:
      case kThreadManGetSystemTimeLowNid:
      case kThreadManCreateFplNid:
      case kThreadManDeleteFplNid:
      case kThreadManAllocateFplNid:
      case kThreadManAllocateFplCbNid:
      case kThreadManTryAllocateFplNid:
      case kThreadManFreeFplNid:
        return true;
      default:
        return false;
    }
  }
  if (call.library != "SysMemUserForUser") return false;
  switch (call.nid) {
    case kSysMemAllocPartitionMemoryForUserNid:
    case kSysMemGetBlockHeadAddrForUserNid:
    case kSysMemPartitionMaxFreeMemSizeForUserNid:
    case kSysMemFreePartitionMemoryForUserNid:
    case kSysMemPartitionTotalFreeMemSizeForUserNid:
    case kSysMemTotalMemSizeNid:
      return true;
    default:
      return false;
  }
}

bool NativeServices::valid_call_boundary(const cpu::CpuState& state) const
    noexcept {
  if (state.core != cpu::CoreId::Main || !state.runnable ||
      state.pending_exception || state.fault.kind != cpu::FaultKind::None ||
      state.in_delay_slot || (state.pc & 3U) != 0U ||
      state.pc > std::numeric_limits<std::uint32_t>::max() - 4U ||
      state.next_pc != state.pc + 4U) {
    return false;
  }
  const auto return_pc = state.read_gpr(31U);
  return return_pc != 0U && (return_pc & 3U) == 0U &&
         return_pc <= std::numeric_limits<std::uint32_t>::max() - 4U;
}

NativeServiceResult NativeServices::complete(cpu::CpuState& state,
                                             const std::uint32_t return_value,
                                             std::string detail) const {
  const auto return_pc = state.read_gpr(31U);
  state.write_gpr(2U, return_value);
  state.pc = return_pc;
  state.next_pc = return_pc + 4U;
  return {NativeServiceStatus::Completed, return_value, std::move(detail)};
}

NativeServiceResult NativeServices::complete_wide(
    cpu::CpuState& state, const std::uint32_t low, const std::uint32_t high,
    std::string detail) const {
  const auto return_pc = state.read_gpr(31U);
  // SceInt64 returns the low and high words in v0/v1.  This is the one
  // additional GPR write in the wide getter; every other caller register is
  // preserved by the native boundary.
  state.write_gpr(2U, low);
  state.write_gpr(3U, high);
  state.pc = return_pc;
  state.next_pc = return_pc + 4U;
  return {NativeServiceStatus::Completed, low, std::move(detail)};
}

NativeServiceResult NativeServices::get_system_time(cpu::CpuState& state,
                                                     cpu::Memory& memory) {
  const auto address = state.read_gpr(4U);
  const auto low = static_cast<std::uint32_t>(time_us_);
  const auto high = static_cast<std::uint32_t>(time_us_ >> 32U);

  // SceKernelSysClock is two 32-bit words (low then hi).  This current native
  // family models only an aligned, complete eight-byte span in the PSP-01g
  // primary KU0 user range.  The SDK promises a negative error for invalid
  // output pointers; the uOFW body is currently unimplemented, so this boundary does not claim
  // measured behavior outside the admitted range or atomic rollback if a
  // backend rejects a store after the range check.
  cpu::MemoryFault fault;
  if (address < kPsp01gPrimaryUserBase || (address & 3U) != 0U ||
      address > kPsp01gPrimaryUserEnd - 8U) {
    return complete(state, kSceErrorKernelIllegalAddr,
                    "sceKernelGetSystemTime rejected a pointer outside the modeled KU0 clock range");
  }

  if (!memory.store(state, address, low, 4U, fault) ||
      !memory.store(state, address + 4U, high, 4U, fault)) {
    return complete(state, kSceErrorKernelIllegalAddr,
                    "sceKernelGetSystemTime rejected an inaccessible clock pointer");
  }
  return complete(state, 0U, "returned the process-relative system clock");
}

NativeServiceResult NativeServices::invalid_caller() const {
  return {NativeServiceStatus::InvalidCaller, 0U,
          "service requires an aligned Main-core call boundary"};
}

NativeServiceResult NativeServices::unsupported() const {
  return {NativeServiceStatus::Unsupported, 0U,
          "library/NID is outside the bounded native service family"};
}

void NativeServices::advance_time_us(const std::uint64_t delta) noexcept {
  const auto maximum = std::numeric_limits<std::uint64_t>::max();
  if (delta > maximum - time_us_) {
    time_us_ = maximum;
  } else {
    time_us_ += delta;
  }
}

bool NativeServices::read_name(const cpu::CpuState& state, cpu::Memory& memory,
                               const std::uint32_t address,
                               std::string& name) const noexcept {
  if (address == 0U) return false;
  try {
    name.clear();
    name.reserve(kMaxNameBytes);
    for (std::uint32_t index = 0U; index < kMaxNameBytes; ++index) {
      if (address > std::numeric_limits<std::uint32_t>::max() - index)
        return false;
      std::uint32_t value{};
      cpu::MemoryFault fault;
      if (!memory.load(state, address + index, 1U, value, fault)) return false;
      if ((value & 0xffU) == 0U) return true;
      name.push_back(static_cast<char>(value & 0xffU));
    }
  } catch (...) {
    return false;
  }
  return true;
}

bool NativeServices::range_free(const std::uint32_t address,
                                const std::uint32_t size) const noexcept {
  if (heap_begin_ == 0U || size == 0U || address < heap_begin_ ||
      address > heap_end_ || size > heap_end_ - address) {
    return false;
  }
  const auto end = address + size;
  for (const auto& allocation : allocations_) {
    const auto allocation_end = allocation.address + allocation.size;
    if (address < allocation_end && allocation.address < end) return false;
  }
  return true;
}

bool NativeServices::select_address(const std::uint32_t type,
                                    const std::uint32_t size,
                                    const std::uint32_t requested_address,
                                    std::uint32_t& address) const noexcept {
  if (heap_begin_ == 0U || size == 0U || size > heap_end_ - heap_begin_) {
    return false;
  }

  if (type == kSysMemBlockAddr) {
    if (requested_address < heap_begin_ || requested_address >= heap_end_ ||
        (requested_address & (kGranularity - 1U)) != 0U ||
        !range_free(requested_address, size)) {
      return false;
    }
    address = requested_address;
    return true;
  }

  const auto alignment =
      (type == kSysMemBlockLowAligned || type == kSysMemBlockHighAligned)
          ? std::max(requested_address, kGranularity)
          : kGranularity;
  if (!is_power_of_two(alignment)) return false;

  if (type == kSysMemBlockLow || type == kSysMemBlockLowAligned) {
    std::uint32_t candidate = align_up(heap_begin_, alignment);
    while (candidate != 0U && candidate <= heap_end_ &&
           size <= heap_end_ - candidate) {
      bool moved = false;
      for (const auto& allocation : allocations_) {
        const auto allocation_end = allocation.address + allocation.size;
        if (candidate < allocation_end &&
            allocation.address < candidate + size) {
          candidate = align_up(allocation_end, alignment);
          moved = true;
          break;
        }
      }
      if (!moved) {
        address = candidate;
        return true;
      }
    }
    return false;
  }

  if (type == kSysMemBlockHigh || type == kSysMemBlockHighAligned) {
    std::uint32_t candidate = align_down(heap_end_ - size, alignment);
    while (candidate >= heap_begin_) {
      bool moved = false;
      for (const auto& allocation : allocations_) {
        const auto allocation_end = allocation.address + allocation.size;
        if (candidate < allocation_end &&
            allocation.address < candidate + size) {
          if (allocation.address < heap_begin_ + size) return false;
          candidate = align_down(allocation.address - size, alignment);
          moved = true;
          break;
        }
      }
      if (!moved) {
        address = candidate;
        return true;
      }
      if (candidate < heap_begin_) return false;
    }
  }
  return false;
}

std::uint32_t NativeServices::allocate(const NativeServiceCall&,
                                       cpu::CpuState& state,
                                       cpu::Memory& memory) {
  const auto partition = state.read_gpr(4U);
  const auto name_address = state.read_gpr(5U);
  const auto type = state.read_gpr(6U);
  const auto size = state.read_gpr(7U);
  const auto requested_address = state.read_gpr(8U);

  if (type > kSysMemBlockHighAligned)
    return kSceErrorKernelIllegalMemblockAllocType;
  if (partition != kKernelPrimaryUserPartition)
    return kSceErrorKernelIllegalPartitionId;
  if ((type == kSysMemBlockLowAligned || type == kSysMemBlockHighAligned) &&
      !is_power_of_two(requested_address)) {
    return kSceErrorKernelIllegalAlignmentSize;
  }
  if (size == 0U || size > std::numeric_limits<std::uint32_t>::max() -
                            (kGranularity - 1U)) {
    return kSceErrorKernelFailedAllocMemblock;
  }

  if (name_address == 0U) return kSceErrorKernelError;
  std::string name;
  if (!read_name(state, memory, name_address, name))
    return kSceErrorKernelIllegalAddr;

  const auto rounded_size = align_up(size, kGranularity);
  if (rounded_size == 0U) return kSceErrorKernelFailedAllocMemblock;

  std::uint32_t effective_address = requested_address;
  std::uint32_t effective_size = rounded_size;
  if (type == kSysMemBlockAddr) {
    if (requested_address < heap_begin_ || requested_address >= heap_end_)
      return kSceErrorKernelFailedAllocMemblock;
    const auto offset = requested_address & (kGranularity - 1U);
    const std::uint64_t total = static_cast<std::uint64_t>(offset) + size;
    if (total > std::numeric_limits<std::uint32_t>::max())
      return kSceErrorKernelFailedAllocMemblock;
    effective_address = requested_address - offset;
    effective_size = align_up(static_cast<std::uint32_t>(total), kGranularity);
    if (effective_size == 0U) return kSceErrorKernelFailedAllocMemblock;
  }

  std::uint32_t address{};
  if (!select_address(type, effective_size,
                      type == kSysMemBlockAddr ? effective_address
                                               : requested_address,
                      address)) {
    return kSceErrorKernelFailedAllocMemblock;
  }
  constexpr std::uint64_t kMaxPositiveUid = 0x7fffffffULL;
  if (next_uid_ > kMaxPositiveUid)
    return kSceErrorKernelFailedAllocMemblock;
  const auto uid = static_cast<std::uint32_t>(next_uid_);
  try {
    allocations_.push_back(
        {address, effective_size, uid, std::move(name), false});
  } catch (...) {
    return kSceErrorKernelFailedAllocMemblock;
  }
  ++next_uid_;
  return uid;
}

const NativeServices::Allocation* NativeServices::find(
    const std::uint32_t uid) const noexcept {
  for (const auto& allocation : allocations_) {
    if (!allocation.fpl_backing && allocation.uid == uid) return &allocation;
  }
  return nullptr;
}

NativeServices::FixedPool* NativeServices::find_fpl(
    const std::uint32_t uid) noexcept {
  for (auto& pool : fpls_) {
    if (pool.uid == uid) return &pool;
  }
  return nullptr;
}

bool NativeServices::valid_user_word_pointer(
    const std::uint32_t address) const noexcept {
  return (address & 3U) == 0U && address >= kPsp01gPrimaryUserBase &&
         address <= kPsp01gPrimaryUserEnd - 4U;
}

NativeServiceResult NativeServices::create_fpl(cpu::CpuState& state,
                                               cpu::Memory& memory) {
  const auto name_address = state.read_gpr(4U);
  const auto partition = state.read_gpr(5U);
  const auto attributes = state.read_gpr(6U);
  const auto block_size = state.read_gpr(7U);
  const auto block_count = state.read_gpr(8U);
  const auto option = state.read_gpr(9U);

  // This native family has only the primary user partition and the default
  // pool attributes/options. Other forms remain visible as an explicit
  // boundary so they cannot silently acquire guessed semantics.
  if (partition != kKernelPrimaryUserPartition)
    return unsupported();
  if (attributes != 0U || option != 0U)
    return unsupported();
  if (name_address == 0U)
    return complete(state, kSceErrorKernelNoMemory,
                    "FPL creation rejected a null name pointer");

  std::string name;
  if (!read_name(state, memory, name_address, name)) {
    return complete(state, kSceErrorKernelIllegalAddr,
                    "FPL creation rejected an inaccessible name pointer");
  }
  if (block_size == 0U || block_count == 0U)
    return complete(state, kSceErrorKernelIllegalMemblockSize,
                    "FPL creation rejected a zero block size or count");

  // The public status retains the requested block size, while the default
  // pool layout rounds each block stride to a four-byte boundary.  This is
  // the admitted default-alignment subset; explicit option alignment remains
  // outside this family.
  const auto block_stride = align_up(block_size, 4U);
  if (block_stride == 0U)
    return complete(state, kSceErrorKernelIllegalMemblockSize,
                    "FPL creation rejected an unrepresentable block stride");
  const auto raw_size = static_cast<std::uint64_t>(block_stride) *
                        static_cast<std::uint64_t>(block_count);
  if (raw_size > std::numeric_limits<std::uint32_t>::max()) {
    return complete(state, kSceErrorKernelIllegalMemblockSize,
                    "FPL creation rejected an overflowing block extent");
  }
  const auto backing_size = align_up(static_cast<std::uint32_t>(raw_size),
                                     kGranularity);
  if (backing_size == 0U)
    return complete(state, kSceErrorKernelIllegalMemblockSize,
                    "FPL creation rejected an unrepresentable block extent");

  std::uint32_t backing_address{};
  if (!select_address(kSysMemBlockLow, backing_size, 0U, backing_address)) {
    return complete(state, kSceErrorKernelNoMemory,
                    "FPL creation could not reserve its backing extent");
  }
  constexpr std::uint64_t kMaxPositiveUid = 0x7fffffffULL;
  if (next_uid_ > kMaxPositiveUid) {
    return complete(state, kSceErrorKernelNoMemory,
                    "FPL creation exhausted positive service UIDs");
  }

  FixedPool pool;
  const auto uid = static_cast<std::uint32_t>(next_uid_);
  try {
    pool.uid = uid;
    pool.backing_address = backing_address;
    pool.backing_size = backing_size;
    pool.block_size = block_size;
    pool.block_stride = block_stride;
    pool.block_count = block_count;
    pool.next_index = 0U;
    pool.name = std::move(name);
    pool.used.assign(block_count, 0U);
    allocations_.push_back(
        {backing_address, backing_size, uid, std::string{}, true});
    try {
      fpls_.push_back(std::move(pool));
    } catch (...) {
      allocations_.pop_back();
      throw;
    }
  } catch (...) {
    return complete(state, kSceErrorKernelNoMemory,
                    "FPL creation could not reserve host pool metadata");
  }
  ++next_uid_;
  return complete(state, uid, "created a bounded fixed-pool object");
}

NativeServiceResult NativeServices::allocate_fpl(
    const NativeServiceCall& call, cpu::CpuState& state, cpu::Memory& memory,
    const bool blocking) {
  auto* pool = find_fpl(state.read_gpr(4U));
  if (pool == nullptr)
    return complete(state, kSceErrorKernelUnknownFpl,
                    "FPL allocation referenced an unknown UID");

  std::uint32_t free_index = pool->block_count;
  for (std::uint32_t step = 0U; step < pool->block_count; ++step) {
    const auto candidate = static_cast<std::uint32_t>(
        (static_cast<std::uint64_t>(pool->next_index) + step) %
        static_cast<std::uint64_t>(pool->block_count));
    if (pool->used[candidate] == 0U) {
      free_index = candidate;
      break;
    }
  }
  if (free_index == pool->block_count) {
    if (blocking) {
      return {NativeServiceStatus::Unsupported, 0U,
              "FPL allocation would block and scheduling is outside this family"};
    }
    return complete(state, kSceErrorKernelNoMemory,
                    "FPL try-allocation found no free block");
  }

  const auto output_address = state.read_gpr(5U);
  if (!valid_user_word_pointer(output_address)) {
    return complete(state, kSceErrorKernelIllegalAddr,
                    "FPL allocation rejected an inaccessible output pointer");
  }
  const auto offset = static_cast<std::uint64_t>(free_index) *
                      static_cast<std::uint64_t>(pool->block_stride);
  if (offset > std::numeric_limits<std::uint32_t>::max() -
                   pool->backing_address) {
    return complete(state, kSceErrorKernelNoMemory,
                    "FPL allocation found an unrepresentable block address");
  }
  const auto block_address = pool->backing_address +
                             static_cast<std::uint32_t>(offset);
  cpu::MemoryFault fault;
  if (!memory.store(state, output_address, block_address, 4U, fault)) {
    return complete(state, kSceErrorKernelIllegalAddr,
                    "FPL allocation could not write its output pointer");
  }
  pool->used[free_index] = 1U;
  pool->next_index = free_index + 1U < pool->block_count
                         ? free_index + 1U
                         : 0U;
  const auto detail = call.nid == kThreadManTryAllocateFplNid
                          ? "allocated a bounded fixed-pool block"
                          : "allocated a bounded fixed-pool block without waiting";
  return complete(state, 0U, detail);
}

NativeServiceResult NativeServices::free_fpl(cpu::CpuState& state) {
  auto* pool = find_fpl(state.read_gpr(4U));
  if (pool == nullptr)
    return complete(state, kSceErrorKernelUnknownFpl,
                    "FPL free referenced an unknown UID");

  const auto block_address = state.read_gpr(5U);
  if (block_address < pool->backing_address) {
    return complete(state, kSceErrorKernelIllegalMemblock,
                    "FPL free rejected a pointer before the pool extent");
  }
  const auto offset = block_address - pool->backing_address;
  if (pool->block_stride == 0U || offset % pool->block_stride != 0U) {
    return complete(state, kSceErrorKernelIllegalMemblock,
                    "FPL free rejected a non-block-aligned pointer");
  }
  const auto index = offset / pool->block_stride;
  if (index >= pool->block_count || pool->used[index] == 0U) {
    return complete(state, kSceErrorKernelIllegalMemblock,
                    "FPL free rejected an unowned or already-free block");
  }
  pool->used[index] = 0U;
  return complete(state, 0U, "freed a bounded fixed-pool block");
}

NativeServiceResult NativeServices::delete_fpl(cpu::CpuState& state) {
  const auto uid = state.read_gpr(4U);
  auto pool = std::find_if(
      fpls_.begin(), fpls_.end(),
      [uid](const FixedPool& candidate) { return candidate.uid == uid; });
  if (pool == fpls_.end())
    return complete(state, kSceErrorKernelUnknownFpl,
                    "FPL delete referenced an unknown UID");

  allocations_.erase(
      std::remove_if(allocations_.begin(), allocations_.end(),
                     [uid](const Allocation& allocation) {
                       return allocation.fpl_backing && allocation.uid == uid;
                     }),
      allocations_.end());
  fpls_.erase(pool);
  return complete(state, 0U, "deleted a bounded fixed-pool object");
}

std::uint32_t NativeServices::total_free_bytes() const noexcept {
  if (heap_end_ <= heap_begin_) return 0U;
  std::uint32_t used = 0U;
  for (const auto& allocation : allocations_) used += allocation.size;
  return (heap_end_ - heap_begin_) - used;
}

std::uint32_t NativeServices::max_free_bytes() const noexcept {
  if (heap_end_ <= heap_begin_) return 0U;
  std::uint32_t maximum = 0U;

  // Evaluate each possible gap start without relying on allocation insertion
  // order (high and fixed allocations can precede an earlier low allocation).
  for (std::size_t i = 0U; i <= allocations_.size(); ++i) {
    const auto candidate_start =
        i == 0U ? heap_begin_ : allocations_[i - 1U].address +
                                      allocations_[i - 1U].size;
    std::uint32_t next_start = heap_end_;
    for (const auto& allocation : allocations_) {
      if (allocation.address >= candidate_start &&
          allocation.address < next_start) {
        next_start = allocation.address;
      }
    }
    if (next_start >= candidate_start)
      maximum = std::max(maximum, next_start - candidate_start);
  }
  return maximum;
}

NativeServiceResult NativeServices::dispatch(const NativeServiceCall& call,
                                             cpu::CpuState& state,
                                             cpu::Memory& memory) {
  if (!recognized(call)) return unsupported();
  if (!valid_call_boundary(state)) return invalid_caller();

  if (call.library == "ThreadManForKernel" &&
      state.effective_privilege() != cpu::PrivilegeMode::Kernel) {
    return invalid_caller();
  }
  if (call.library == "ThreadManForUser" ||
      call.library == "ThreadManForKernel") {
    const auto low = static_cast<std::uint32_t>(time_us_);
    const auto high = static_cast<std::uint32_t>(time_us_ >> 32U);
    switch (call.nid) {
      case kThreadManGetSystemTimeNid:
        return get_system_time(state, memory);
      case kThreadManGetSystemTimeWideNid:
        return complete_wide(state, low, high,
                             "returned the process-relative system clock");
      case kThreadManGetSystemTimeLowNid:
        return complete(state, low, "returned the low system-clock word");
      case kThreadManCreateFplNid:
        return create_fpl(state, memory);
      case kThreadManDeleteFplNid:
        return delete_fpl(state);
      case kThreadManAllocateFplNid:
        return allocate_fpl(call, state, memory, true);
      case kThreadManAllocateFplCbNid:
        return allocate_fpl(call, state, memory, true);
      case kThreadManTryAllocateFplNid:
        return allocate_fpl(call, state, memory, false);
      case kThreadManFreeFplNid:
        return free_fpl(state);
      default:
        return unsupported();
    }
  }

  std::uint32_t result = 0U;
  switch (call.nid) {
    case kSysMemAllocPartitionMemoryForUserNid:
      result = allocate(call, state, memory);
      break;
    case kSysMemGetBlockHeadAddrForUserNid: {
      const auto* allocation = find(state.read_gpr(4U));
      // sceKernelGetBlockHeadAddrForUser returns NULL for an unknown or
      // already-freed UID; the free service reports UNKNOWN_UID instead.
      result = allocation == nullptr ? 0U : allocation->address;
      break;
    }
    case kSysMemFreePartitionMemoryForUserNid: {
      const auto uid = state.read_gpr(4U);
      const auto found = std::find_if(
          allocations_.begin(), allocations_.end(),
          [uid](const Allocation& allocation) {
            return !allocation.fpl_backing && allocation.uid == uid;
          });
      if (found == allocations_.end()) {
        result = kSceErrorKernelUnknownUid;
      } else {
        allocations_.erase(found);
      }
      break;
    }
    case kSysMemPartitionMaxFreeMemSizeForUserNid:
      result = max_free_bytes();
      break;
    case kSysMemPartitionTotalFreeMemSizeForUserNid:
      result = total_free_bytes();
      break;
    case kSysMemTotalMemSizeNid:
      result = kPsp01gPrimaryUserPartitionSize;
      break;
    default:
      return unsupported();
  }

  const auto detail = result >= 0x80000000U
                          ? std::string(error_detail(result))
                          : (call.nid == kSysMemAllocPartitionMemoryForUserNid
                                 ? std::string("allocated user memory block")
                                 : std::string("native service completed"));
  return complete(state, result, detail);
}

}  // namespace psprecomp::runtime
