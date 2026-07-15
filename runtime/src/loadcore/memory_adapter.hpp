#pragma once

#include "machine_memory.hpp"
#include "prx_registry.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace psprecomp::loadcore {

enum class CacheImplementation : std::uint8_t {
  static_boot,
  dynamic,
};

// Bridges LoadCore's offline image model to the authoritative runtime memory.
// Attach transfers segment ownership into MachineMemory; subsequent linker
// reads/writes use the main CPU's kernel cached view and therefore participate
// in the functional D-cache model.
class MemoryAdapter final
    : public baremetal::LoadedPrxMemory,
      public baremetal::LoadCoreCacheUpdateSink,
      public std::enable_shared_from_this<MemoryAdapter> {
 public:
  static std::shared_ptr<MemoryAdapter> create(
      std::shared_ptr<memory::MachineMemory> memory,
      CacheImplementation cache_implementation =
          CacheImplementation::dynamic);
  ~MemoryAdapter() override;

  void attach(baremetal::LoadedPrx& image);
  void seal();

  [[nodiscard]] std::uint32_t read_u32(std::uint32_t address) override;
  void write_u32(std::uint32_t address, std::uint32_t value) override;
  void update(baremetal::LoadCoreCacheUpdate event) noexcept override;
  [[nodiscard]] const baremetal::LoadedPrxMemory* memory_owner()
      const noexcept override {
    return this;
  }

  [[nodiscard]] bool callback_faulted() const noexcept {
    return callback_faulted_;
  }
  [[nodiscard]] bool sealed() const noexcept { return sealed_; }

 private:
  explicit MemoryAdapter(
      std::shared_ptr<memory::MachineMemory> memory,
      CacheImplementation cache_implementation);
  [[nodiscard]] bool cache_range(memory::CacheOperation operation,
                                 std::uint32_t address,
                                 std::uint32_t size) noexcept;
  [[nodiscard]] bool cache_all(memory::CacheOperation operation) noexcept;

  std::shared_ptr<memory::MachineMemory> memory_;
  cpu::CpuState main_;
  CacheImplementation cache_implementation_;
  struct PhysicalRange {
    std::uint32_t address{};
    std::uint32_t size{};
  };
  std::vector<PhysicalRange> installed_ranges_;
  bool sealed_{};
  bool callback_faulted_{};
};

}  // namespace psprecomp::loadcore
