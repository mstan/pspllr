#pragma once

#include "address_map.hpp"
#include "interpreter.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace psprecomp::memory {

constexpr std::uint32_t kMainRamPhysicalBase = 0x08000000U;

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
  MachineMemory(MachineMemory&&) noexcept;
  MachineMemory& operator=(MachineMemory&&) noexcept;

  bool fetch_u32(const cpu::CpuState& state, std::uint32_t address,
                 std::uint32_t& value, cpu::MemoryFault& fault) override;
  bool load(const cpu::CpuState& state, std::uint32_t address,
            std::uint32_t size, std::uint32_t& value,
            cpu::MemoryFault& fault) override;
  bool store(const cpu::CpuState& state, std::uint32_t address,
             std::uint32_t value, std::uint32_t size,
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

  bool device_read(std::uint32_t physical_address, std::uint32_t size,
                   std::uint32_t& value, cpu::MemoryFault& fault) const;
  bool device_write(std::uint32_t physical_address, std::uint32_t value,
                    std::uint32_t size, cpu::MemoryFault& fault);
  bool device_write_bytes(std::uint32_t physical_address,
                          const std::vector<std::uint8_t>& bytes,
                          cpu::MemoryFault& fault);

  [[nodiscard]] const std::vector<std::uint8_t>& physical_ram() const noexcept;
  std::uint64_t drain_and_snapshot();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace psprecomp::memory
