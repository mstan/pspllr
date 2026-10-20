#pragma once

#include "../cpu/interpreter.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace psprecomp::runtime {

inline constexpr std::uint32_t kSysMemAllocPartitionMemoryForUserNid =
    0x237dbd4fU;
inline constexpr std::uint32_t kSysMemGetBlockHeadAddrForUserNid =
    0x9d9a5ba1U;
inline constexpr std::uint32_t kSysMemPartitionMaxFreeMemSizeForUserNid =
    0xa291f107U;
inline constexpr std::uint32_t kSysMemFreePartitionMemoryForUserNid =
    0xb6d61d02U;
inline constexpr std::uint32_t kSysMemPartitionTotalFreeMemSizeForUserNid =
    0xf919f628U;
inline constexpr std::uint32_t kSysMemTotalMemSizeNid = 0xacbd88caU;

// PSPSDK src/user/ThreadManForUser.S, src/kernel/ThreadManForKernel.S, and
// uOFW include/threadman_kernel.h.  These are the three read-only system-time
// entry points used by the native service boundary.  Their unit is
// microseconds, as documented by pspthreadman.h's SceKernelSysClock API.
inline constexpr std::uint32_t kThreadManGetSystemTimeNid = 0xdb738f35U;
inline constexpr std::uint32_t kThreadManGetSystemTimeWideNid = 0x82bc5777U;
inline constexpr std::uint32_t kThreadManGetSystemTimeLowNid = 0x369ed59dU;

// PSPSDK src/user/ThreadManForUser.S and include/pspthreadman.h.  The
// bounded family covers pools that use the primary user partition and the
// nonblocking allocation forms.
inline constexpr std::uint32_t kThreadManCreateFplNid = 0xc07bb470U;
inline constexpr std::uint32_t kThreadManDeleteFplNid = 0xed1410e0U;
inline constexpr std::uint32_t kThreadManAllocateFplNid = 0xd979e9bfU;
inline constexpr std::uint32_t kThreadManAllocateFplCbNid = 0xe7282cb6U;
inline constexpr std::uint32_t kThreadManTryAllocateFplNid = 0x623ae665U;
inline constexpr std::uint32_t kThreadManFreeFplNid = 0xf6414a71U;

inline constexpr std::uint32_t kKernelPrimaryUserPartition = 2U;
inline constexpr std::uint32_t kSysMemBlockLow = 0U;
inline constexpr std::uint32_t kSysMemBlockHigh = 1U;
inline constexpr std::uint32_t kSysMemBlockAddr = 2U;
inline constexpr std::uint32_t kSysMemBlockLowAligned = 3U;
inline constexpr std::uint32_t kSysMemBlockHighAligned = 4U;

// uOFW common/memory.h: SCE_USERSPACE_ADDR_KU0 and SCE_USERSPACE_SIZE.
inline constexpr std::uint32_t kPsp01gPrimaryUserBase = 0x08800000U;
inline constexpr std::uint32_t kPsp01gPrimaryUserEnd = 0x0a000000U;
// uOFW kd/sysmem/partition.c: sceKernelTotalMemSize maps partition 2 and
// returns its fixed size. The locked PSP-01g model maps that partition to the
// complete primary-user KU0 span, independently of the configured allocator.
inline constexpr std::uint32_t kPsp01gPrimaryUserPartitionSize =
    kPsp01gPrimaryUserEnd - kPsp01gPrimaryUserBase;

inline constexpr std::uint32_t kSceErrorKernelError = 0x80020001U;
inline constexpr std::uint32_t kSceErrorKernelUnknownUid = 0x800200cbU;
inline constexpr std::uint32_t kSceErrorKernelIllegalArgument = 0x800200d2U;
inline constexpr std::uint32_t kSceErrorKernelIllegalAddr = 0x800200d3U;
inline constexpr std::uint32_t kSceErrorKernelIllegalPartitionId =
    0x800200d6U;
inline constexpr std::uint32_t kSceErrorKernelIllegalMemblockAllocType =
    0x800200d8U;
inline constexpr std::uint32_t kSceErrorKernelFailedAllocMemblock =
    0x800200d9U;
inline constexpr std::uint32_t kSceErrorKernelIllegalAlignmentSize =
    0x800200e4U;
inline constexpr std::uint32_t kSceErrorKernelNoMemory = 0x80020190U;
inline constexpr std::uint32_t kSceErrorKernelUnknownFpl = 0x8002019dU;
inline constexpr std::uint32_t kSceErrorKernelIllegalMemblock = 0x800201b6U;
inline constexpr std::uint32_t kSceErrorKernelIllegalMemblockSize =
    0x800201b7U;

struct NativeServiceCall final {
  std::string library;
  std::uint32_t nid{};
};

enum class NativeServiceStatus : std::uint8_t {
  Unsupported,
  InvalidCaller,
  Completed,
};

struct NativeServiceResult final {
  NativeServiceStatus status{NativeServiceStatus::Unsupported};
  std::uint32_t return_value{};
  std::string detail;
};

// Host-side implementation of bounded SysMemUserForUser, ThreadMan
// fixed-pool, and deterministic system-clock ABIs. The heap is an explicitly
// supplied user-visible range; this class never allocates from or reports
// addresses outside that range.
class NativeServices final {
 public:
  NativeServices(std::uint32_t user_heap_begin,
                 std::uint32_t user_heap_size) noexcept;

  [[nodiscard]] NativeServiceResult dispatch(const NativeServiceCall& call,
                                              cpu::CpuState& state,
                                              cpu::Memory& memory);

  [[nodiscard]] std::uint32_t total_free_bytes() const noexcept;
  [[nodiscard]] std::uint32_t max_free_bytes() const noexcept;

  // The native runtime owns a deterministic process-relative epoch.  The
  // interpreter/guest scheduler advances it explicitly; this class never
  // consults host wall time or sleeps.
  void advance_time_us(std::uint64_t delta) noexcept;

 private:
  struct Allocation final {
    std::uint32_t address{};
    std::uint32_t size{};
    std::uint32_t uid{};
    std::string name;
    bool fpl_backing{};
  };

  struct FixedPool final {
    std::uint32_t uid{};
    std::uint32_t backing_address{};
    std::uint32_t backing_size{};
    std::uint32_t block_size{};
    std::uint32_t block_stride{};
    std::uint32_t block_count{};
    std::uint32_t next_index{};
    std::string name;
    std::vector<std::uint8_t> used;
  };

  [[nodiscard]] bool recognized(const NativeServiceCall& call) const noexcept;
  [[nodiscard]] bool valid_call_boundary(const cpu::CpuState& state) const
      noexcept;
  [[nodiscard]] NativeServiceResult complete(cpu::CpuState& state,
                                              std::uint32_t return_value,
                                              std::string detail) const;
  [[nodiscard]] NativeServiceResult complete_wide(
      cpu::CpuState& state, std::uint32_t low, std::uint32_t high,
      std::string detail) const;
  [[nodiscard]] NativeServiceResult get_system_time(cpu::CpuState& state,
                                                    cpu::Memory& memory);
  [[nodiscard]] NativeServiceResult create_fpl(cpu::CpuState& state,
                                               cpu::Memory& memory);
  [[nodiscard]] NativeServiceResult allocate_fpl(const NativeServiceCall& call,
                                                 cpu::CpuState& state,
                                                 cpu::Memory& memory,
                                                 bool blocking);
  [[nodiscard]] NativeServiceResult free_fpl(cpu::CpuState& state);
  [[nodiscard]] NativeServiceResult delete_fpl(cpu::CpuState& state);
  [[nodiscard]] NativeServiceResult invalid_caller() const;
  [[nodiscard]] NativeServiceResult unsupported() const;
  [[nodiscard]] std::uint32_t allocate(const NativeServiceCall& call,
                                        cpu::CpuState& state,
                                        cpu::Memory& memory);
  [[nodiscard]] bool read_name(const cpu::CpuState& state, cpu::Memory& memory,
                               std::uint32_t address,
                               std::string& name) const noexcept;
  [[nodiscard]] bool range_free(std::uint32_t address,
                                std::uint32_t size) const noexcept;
  [[nodiscard]] bool select_address(std::uint32_t type,
                                    std::uint32_t size,
                                    std::uint32_t requested_address,
                                    std::uint32_t& address) const noexcept;
  [[nodiscard]] const Allocation* find(std::uint32_t uid) const noexcept;
  [[nodiscard]] FixedPool* find_fpl(std::uint32_t uid) noexcept;
  [[nodiscard]] bool valid_user_word_pointer(std::uint32_t address) const
      noexcept;
  [[nodiscard]] std::uint32_t aligned_heap_begin() const noexcept {
    return heap_begin_;
  }
  [[nodiscard]] std::uint32_t aligned_heap_end() const noexcept {
    return heap_end_;
  }

  std::uint32_t heap_begin_{};
  std::uint32_t heap_end_{};
  std::uint64_t next_uid_{1U};
  std::uint64_t time_us_{};
  std::vector<Allocation> allocations_;
  std::vector<FixedPool> fpls_;
};

}  // namespace psprecomp::runtime
