#pragma once

#include "address_map.hpp"
#include "interpreter.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace psprecomp::memory {

constexpr std::uint32_t kMainRamPhysicalBase = 0x08000000U;
constexpr std::uint32_t kVramPhysicalBase = 0x04000000U;
constexpr std::uint32_t kVramSizeBytes = 2U * 1024U * 1024U;
constexpr std::uint32_t kVramLinearMirrorPhysicalBase = 0x04400000U;

struct CacheGeometry final {
  std::size_t line_size{64U};
  std::size_t set_count{128U};
  std::size_t way_count{2U};
};

struct CacheProfile final {
  CacheGeometry main_cpu{};
  CacheGeometry media_engine{};
  bool media_engine_geometry_pinned{};
};

enum class CacheOperation : std::uint8_t {
  DataWriteback,
  DataInvalidate,
  DataWritebackInvalidate,
  InstructionInvalidate,
};

enum class CpuReadKind : std::uint8_t { Data, Instruction };

class MachineMemory final : public cpu::Memory {
 public:
  explicit MachineMemory(machine::MachineProfile profile,
                         CacheProfile cache_profile = {});
  ~MachineMemory() override;

  MachineMemory(const MachineMemory&) = delete;
  MachineMemory& operator=(const MachineMemory&) = delete;
  MachineMemory(MachineMemory&&) = delete;
  MachineMemory& operator=(MachineMemory&&) = delete;

  [[nodiscard]] std::optional<std::uint32_t> cached_main_ram_span_offset(
      const cpu::CpuState& state, std::uint32_t address,
      std::uint32_t size) const noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus begin_dispatch(
      const void* owner, std::uint64_t invocation_generation,
      const cpu::CpuState& state,
      cpu::MemoryDispatchToken& token) noexcept override;
  [[nodiscard]] bool dispatch_active(
      const void* owner, const cpu::MemoryDispatchToken& token,
      const cpu::CpuState& state) const noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus release_dispatch(
      const void* owner,
      const cpu::MemoryDispatchToken& token) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus acquire_cached_store_lease(
      const cpu::MemoryDispatchToken& token, const cpu::CpuState& state,
      std::uint32_t address, std::uint32_t size,
      cpu::CachedStoreLease& lease) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus commit_cached_store_lease(
      const cpu::MemoryDispatchToken& token,
      const cpu::CachedStoreLease& lease,
      std::uint32_t value) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus capture_compiled_fetch(
      const void* owner, const cpu::MemoryDispatchToken& token,
      const cpu::CpuState& state, std::uint32_t address,
      cpu::CapturedFetchTicket& ticket, bool& fetched,
      std::uint32_t& value, cpu::MemoryFault& fault) override;
  [[nodiscard]] cpu::MemoryCapabilityStatus accept_captured_fetch(
      const void* owner, const cpu::MemoryDispatchToken& token,
      const cpu::CapturedFetchTicket& ticket, const cpu::CpuState& state,
      std::uint32_t address,
      cpu::CapturedFetchOutcome& outcome) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus abandon_captured_fetch(
      const void* owner,
      const cpu::CapturedFetchTicket& ticket) noexcept override;
  [[nodiscard]] cpu::MemoryCapabilityStatus dispatch_barrier(
      cpu::MemoryBarrierReason reason) noexcept override;
  bool fetch_u32(const cpu::CpuState& state, std::uint32_t address,
                 std::uint32_t& value, cpu::MemoryFault& fault) override;
  bool load(const cpu::CpuState& state, std::uint32_t address,
            std::uint32_t size, std::uint32_t& value,
            cpu::MemoryFault& fault) override;
  bool store(const cpu::CpuState& state, std::uint32_t address,
             std::uint32_t value, std::uint32_t size,
             cpu::MemoryFault& fault) override;
  bool load_u32x4(const cpu::CpuState& state, std::uint32_t address,
                  std::array<std::uint32_t, 4>& values,
                  cpu::MemoryFault& fault) override;
  bool store_u32x4(const cpu::CpuState& state, std::uint32_t address,
                   const std::array<std::uint32_t, 4>& values,
                   cpu::MemoryFault& fault) override;

  bool cpu_read(const cpu::CpuState& state, CpuReadKind kind,
                std::uint32_t virtual_address, std::uint32_t size,
                std::uint32_t& value, cpu::MemoryFault& fault);
  bool cpu_write(const cpu::CpuState& state, std::uint32_t virtual_address,
                 std::uint32_t value, std::uint32_t size,
                 cpu::MemoryFault& fault);
  bool cache_operation(const cpu::CpuState& state, CacheOperation operation,
                       std::uint32_t virtual_address, std::uint32_t size,
                       cpu::MemoryFault& fault);
  bool cache_all(const cpu::CpuState& state, CacheOperation operation,
                 cpu::MemoryFault& fault);

  // Installs an already-relocated image before it becomes executable. The
  // address is translated as kernel virtual memory and the copy is atomic with
  // respect to range validation. Callers must attach before CPU access.
  bool claim_installation(const void* owner) noexcept;
  void abandon_installation(const void* owner) noexcept;
  bool seal_installation(const void* owner) noexcept;
  bool install_bytes(const void* owner, std::uint32_t virtual_address,
                     const std::vector<std::uint8_t>& bytes,
                     cpu::MemoryFault& fault);
  bool resolve_install_range(const void* owner,
                             std::uint32_t virtual_address, std::size_t size,
                             std::uint32_t& physical_address,
                             cpu::MemoryFault& fault) const;

  bool device_read(std::uint32_t physical_address, std::uint32_t size,
                   std::uint32_t& value, cpu::MemoryFault& fault) const;
  bool device_write(std::uint32_t physical_address, std::uint32_t value,
                    std::uint32_t size, cpu::MemoryFault& fault);
  bool device_write_bytes(std::uint32_t physical_address,
                          const std::vector<std::uint8_t>& bytes,
                          cpu::MemoryFault& fault);

  [[nodiscard]] const std::vector<std::uint8_t>& physical_ram() const noexcept;
  [[nodiscard]] const std::vector<std::uint8_t>& physical_vram() const noexcept;
  std::uint64_t drain_and_snapshot();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace psprecomp::memory
