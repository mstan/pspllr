#pragma once

#include "mmio_device.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace psprecomp::memory {

enum class BootMemoryProtectionProfile : std::uint8_t {
  Unsupported,
  MainKernelCf01g,
};

enum class BootMemoryStartupProfile : std::uint8_t {
  Unsupported,
  NoExtendedPartitions01g,
};

// Bounded initial 01g RAM configuration. SysMem MemoryProtectInit reads this
// register and preserves its upper bits while selecting mode 1 for model 0.
// Changing modes requires a corresponding bus-map implementation; it must not
// silently resize or alias the locked 32 MiB physical backing.
class BootMemoryController final : public MmioDevice {
 public:
  explicit BootMemoryController(
      std::uint32_t initial_configuration,
      BootMemoryProtectionProfile protection_profile =
          BootMemoryProtectionProfile::Unsupported,
      BootMemoryStartupProfile startup_profile =
          BootMemoryStartupProfile::Unsupported)
      : configuration_(initial_configuration),
        protection_profile_(protection_profile),
        startup_profile_(startup_profile) {
    if ((configuration_ & 3U) != 1U) {
      throw std::invalid_argument("boot RAM controller requires explicit 01g mode 1");
    }
    if (protection_profile_ == BootMemoryProtectionProfile::MainKernelCf01g) {
      protection_words_.fill(0xccccccccU);
      protection_valid_.fill(true);
    } else if (protection_profile_ !=
               BootMemoryProtectionProfile::Unsupported) {
      throw std::invalid_argument("unsupported boot RAM protection profile");
    }
    if (startup_profile_ ==
        BootMemoryStartupProfile::NoExtendedPartitions01g) {
      if (protection_profile_ != BootMemoryProtectionProfile::MainKernelCf01g) {
        throw std::invalid_argument("boot startup profile requires the 01g C/F protection profile");
      }
      startup_words_ = kStartupInitialWords;
      startup_valid_ = {true, true, true, true, true, true, false};
    } else if (startup_profile_ != BootMemoryStartupProfile::Unsupported) {
      throw std::invalid_argument("unsupported boot RAM startup profile");
    }
  }

  bool read(const cpu::CpuState& state, std::uint32_t address,
            std::uint32_t size, std::uint32_t& value,
            cpu::MemoryFault& fault) override {
    if (is_configuration_register(address)) {
      if (!register_access(address, size, fault)) return false;
      value = configuration_;
      return true;
    }
    std::size_t protection_index = 0U;
    if (protection_register_index(address, size, protection_index)) {
      if (protection_profile_ !=
          BootMemoryProtectionProfile::MainKernelCf01g) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "unimplemented boot peripheral register or width"};
        return false;
      }
      if (state.core != cpu::CoreId::Main ||
          state.effective_privilege() != cpu::PrivilegeMode::Kernel ||
          !protection_valid_[protection_index]) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "DDR protection register read is qualified only for valid Main kernel state"};
        return false;
      }
      value = protection_words_[protection_index];
      fault = {};
      return true;
    }
    std::size_t startup_index = 0U;
    if (startup_register_index(address, size, startup_index)) {
      if (startup_profile_ !=
          BootMemoryStartupProfile::NoExtendedPartitions01g) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "unimplemented boot peripheral register or width"};
        return false;
      }
      if (!main_kernel_state(state) || !startup_valid_[startup_index]) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "startup memory-controller register read is qualified only for valid Main kernel state"};
        return false;
      }
      value = startup_words_[startup_index];
      fault = {};
      return true;
    }
    fault = {cpu::MemoryFaultKind::BusError, address,
             "unimplemented boot peripheral register or width"};
    return false;
  }

  bool write(const cpu::CpuState& state, std::uint32_t address,
             std::uint32_t size, std::uint32_t value,
             cpu::MemoryFault& fault) override {
    if (is_configuration_register(address)) {
      if (!register_access(address, size, fault)) return false;
      if (value != configuration_) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "RAM configuration transition has no qualified bus mapping"};
        return false;
      }
      // Reasserting the configured mode leaves the backing and caches intact.
      return true;
    }
    std::size_t protection_index = 0U;
    if (protection_register_index(address, size, protection_index)) {
      if (protection_profile_ != BootMemoryProtectionProfile::MainKernelCf01g) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "unimplemented boot peripheral register or width"};
        return false;
      }
      if (!main_kernel_state(state)) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "DDR protection programming is qualified only for Main kernel code"};
        return false;
      }
      if (state.ll_valid) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "DDR protection programming with a live LL reservation is unqualified"};
        return false;
      }
      if (!all_nibbles_kernel_read_write(value)) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "DDR protection programming admits only C/F kernel-RW nibbles"};
        return false;
      }
      protection_words_[protection_index] = value;
      protection_valid_[protection_index] = true;
      fault = {};
      return true;
    }
    std::size_t startup_index = 0U;
    if (startup_register_index(address, size, startup_index)) {
      if (startup_profile_ !=
          BootMemoryStartupProfile::NoExtendedPartitions01g) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "unimplemented boot peripheral register or width"};
        return false;
      }
      if (!main_kernel_state(state)) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "startup memory-controller programming is qualified only for Main kernel code"};
        return false;
      }
      if (state.ll_valid) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "startup memory-controller programming with a live LL reservation is unqualified"};
        return false;
      }
      const auto expected_value = startup_expected_value(startup_index);
      if (value != expected_value) {
        fault = {cpu::MemoryFaultKind::BusError, address,
                 "startup memory-controller profile admits only its qualified initialization or reassertion"};
        return false;
      }
      startup_words_[startup_index] = value;
      startup_valid_[startup_index] = true;
      fault = {};
      return true;
    }
    fault = {cpu::MemoryFaultKind::BusError, address,
             "unimplemented boot peripheral register or width"};
    return false;
  }

  [[nodiscard]] bool qualify_main_ram_cpu_access(
      const cpu::CpuState& state, std::uint32_t physical_address,
      std::uint32_t size, MainRamAccessKind kind,
      cpu::MemoryFault& fault) const override {
    if (protection_profile_ == BootMemoryProtectionProfile::Unsupported) {
      fault = {};
      return true;
    }
    if (size == 0U || span_wraps(physical_address, size)) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "DDR protection access span is invalid"};
      return false;
    }
    if (!overlaps_protected_span(physical_address, size)) {
      fault = {};
      return true;
    }
    if (state.core != cpu::CoreId::Main ||
        state.effective_privilege() != cpu::PrivilegeMode::Kernel) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "DDR protection profile is qualified only for Main kernel CPU access"};
      return false;
    }
    const auto required_bits = required_kernel_bits(kind);
    if (required_bits == 0U) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "DDR protection profile does not qualify this access perspective"};
      return false;
    }
    return slots_allow(physical_address, size, required_bits, fault);
  }

  [[nodiscard]] bool qualify_main_ram_device_access(
      std::uint32_t physical_address, std::uint32_t size,
      DeviceBusMaster master, cpu::MemoryFault& fault) const override {
    if (protection_profile_ == BootMemoryProtectionProfile::Unsupported) {
      fault = {};
      return true;
    }
    if (span_wraps(physical_address, size)) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "DDR protection access span is invalid"};
      return false;
    }
    if (!overlaps_protected_span(physical_address, size)) {
      fault = {};
      return true;
    }
    if (master != DeviceBusMaster::Kirk) {
      fault = {cpu::MemoryFaultKind::BusError, physical_address,
               "DDR protection profile does not qualify generic device DMA in covered RAM"};
      return false;
    }
    return slots_allow(physical_address, size, 0xcU, fault);
  }

  [[nodiscard]] BootMemoryProtectionProfile protection_profile()
      const noexcept {
    return protection_profile_;
  }

  [[nodiscard]] const std::array<std::uint32_t, 4>&
  current_protection_words() const noexcept {
    return protection_words_;
  }

  [[nodiscard]] const std::array<bool, 4>& protection_validity()
      const noexcept {
    return protection_valid_;
  }

  [[nodiscard]] BootMemoryStartupProfile startup_profile() const noexcept {
    return startup_profile_;
  }

  [[nodiscard]] const std::array<std::uint32_t, 7>&
  current_startup_words() const noexcept {
    return startup_words_;
  }

  [[nodiscard]] const std::array<bool, 7>& startup_validity() const noexcept {
    return startup_valid_;
  }

  [[nodiscard]] std::vector<std::uint8_t> checkpoint() const override {
    std::vector<std::uint8_t> bytes{'P', 'S', 'P', 'R', 'A', 'M', 1U};
    append_u32(bytes, configuration_);
    if (protection_profile_ != BootMemoryProtectionProfile::Unsupported) {
      bytes.insert(bytes.end(), {'P', 'R', 'O', 'T'});
      bytes.push_back(1U);
      bytes.push_back(static_cast<std::uint8_t>(protection_profile_));
      for (const auto word : protection_words_) append_u32(bytes, word);
      for (const auto valid : protection_valid_) {
        bytes.push_back(valid ? 1U : 0U);
      }
    }
    if (startup_profile_ != BootMemoryStartupProfile::Unsupported) {
      bytes.insert(bytes.end(), {'S', 'T', 'A', 'R', 'T'});
      bytes.push_back(1U);
      bytes.push_back(static_cast<std::uint8_t>(startup_profile_));
      for (const auto word : startup_words_) append_u32(bytes, word);
      for (const auto valid : startup_valid_) {
        bytes.push_back(valid ? 1U : 0U);
      }
    }
    return bytes;
  }

 private:
  static constexpr std::uint32_t kConfigurationAddress = 0x1c100040U;
  static constexpr std::uint32_t kProtectionAddress = 0x1c000000U;
  static constexpr std::uint32_t kStartupAddress = 0x1c000030U;
  static constexpr std::size_t kStartupRegisterCount = 7U;
  static constexpr std::size_t kStartupExtendedPartitionIndex = 6U;
  static constexpr std::uint32_t kProtectedRamBegin = 0x08000000U;
  static constexpr std::uint32_t kProtectedRamSize = 0x00800000U;
  static constexpr std::uint32_t kProtectedRamEnd =
      kProtectedRamBegin + kProtectedRamSize;
  static constexpr std::uint32_t kProtectionSlotSize = 0x00040000U;

  static bool is_configuration_register(const std::uint32_t address) noexcept {
    return address == kConfigurationAddress;
  }

  static bool protection_register_index(
      const std::uint32_t address, const std::uint32_t size,
      std::size_t& index) noexcept {
    if (size != 4U || address < kProtectionAddress ||
        address >= kProtectionAddress + 16U ||
        ((address - kProtectionAddress) & 3U) != 0U) {
      return false;
    }
    index = static_cast<std::size_t>((address - kProtectionAddress) / 4U);
    return true;
  }

  static bool startup_register_index(
      const std::uint32_t address, const std::uint32_t size,
      std::size_t& index) noexcept {
    if (size != 4U || address < kStartupAddress ||
        address > kStartupAddress + 0x18U ||
        ((address - kStartupAddress) & 3U) != 0U) {
      return false;
    }
    index = static_cast<std::size_t>((address - kStartupAddress) / 4U);
    return index < kStartupRegisterCount;
  }

  static bool main_kernel_state(const cpu::CpuState& state) noexcept {
    return state.core == cpu::CoreId::Main &&
           state.effective_privilege() == cpu::PrivilegeMode::Kernel;
  }

  static std::uint32_t startup_expected_value(
      const std::size_t index) noexcept {
    return index == kStartupExtendedPartitionIndex ? 1U
                                                   : kStartupInitialWords[index];
  }

  static bool register_access(std::uint32_t address, std::uint32_t size,
                              cpu::MemoryFault& fault) {
    if (address != kConfigurationAddress || size != 4U) {
      fault = {cpu::MemoryFaultKind::BusError, address,
               "unimplemented boot peripheral register or width"};
      return false;
    }
    fault = {};
    return true;
  }

  static bool span_wraps(const std::uint32_t physical_address,
                         const std::uint32_t size) noexcept {
    return size == 0U ||
           static_cast<std::uint64_t>(physical_address) + size - 1U >
               std::numeric_limits<std::uint32_t>::max();
  }

  static bool overlaps_protected_span(const std::uint32_t physical_address,
                                      const std::uint32_t size) noexcept {
    if (size == 0U || span_wraps(physical_address, size)) return false;
    const auto begin = static_cast<std::uint64_t>(physical_address);
    const auto end = begin + size;
    return begin < kProtectedRamEnd && end > kProtectedRamBegin;
  }

  static bool all_nibbles_kernel_read_write(
      const std::uint32_t value) noexcept {
    for (unsigned shift = 0U; shift < 32U; shift += 4U) {
      const auto nibble = (value >> shift) & 0xfU;
      if (nibble != 0xcU && nibble != 0xfU) return false;
    }
    return true;
  }

  static std::uint8_t required_kernel_bits(
      const MainRamAccessKind kind) noexcept {
    switch (kind) {
      case MainRamAccessKind::CpuInstructionFetch:
      case MainRamAccessKind::CpuDataRead:
        return 0x4U;
      case MainRamAccessKind::CpuDataWrite:
        return 0x8U;
      case MainRamAccessKind::CpuCacheOperation:
        return 0xcU;
      default:
        return 0U;
    }
  }

  bool slots_allow(const std::uint32_t physical_address,
                   const std::uint32_t size,
                   const std::uint8_t required_bits,
                   cpu::MemoryFault& fault) const {
    const auto begin = std::max<std::uint64_t>(physical_address,
                                               kProtectedRamBegin);
    const auto end = std::min<std::uint64_t>(
        static_cast<std::uint64_t>(physical_address) + size,
        kProtectedRamEnd);
    const auto first_slot = static_cast<std::size_t>(
        (begin - kProtectedRamBegin) / kProtectionSlotSize);
    const auto last_slot = static_cast<std::size_t>(
        (end - 1U - kProtectedRamBegin) / kProtectionSlotSize);
    for (std::size_t slot = first_slot; slot <= last_slot; ++slot) {
      const auto word_index = slot / 8U;
      const auto shift = static_cast<unsigned>((slot % 8U) * 4U);
      const auto nibble =
          static_cast<std::uint8_t>((protection_words_[word_index] >> shift) &
                                    0xfU);
      if (!protection_valid_[word_index] ||
          (nibble & required_bits) != required_bits) {
        fault = {cpu::MemoryFaultKind::BusError, physical_address,
                 "DDR protection profile rejects the covered Main RAM access"};
        return false;
      }
    }
    fault = {};
    return true;
  }

  static void append_u32(std::vector<std::uint8_t>& bytes,
                         std::uint32_t value) {
    for (unsigned shift = 0U; shift < 32U; shift += 8U) {
      bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    }
  }

  static constexpr std::array<std::uint32_t, kStartupRegisterCount>
      kStartupInitialWords{0U, 0U, 0U, 0U, 0U, 0x01ff009fU, 0U};

  std::uint32_t configuration_;
  BootMemoryProtectionProfile protection_profile_;
  BootMemoryStartupProfile startup_profile_;
  std::array<std::uint32_t, 4> protection_words_{};
  std::array<bool, 4> protection_valid_{};
  std::array<std::uint32_t, kStartupRegisterCount> startup_words_{};
  std::array<bool, kStartupRegisterCount> startup_valid_{};
};

}  // namespace psprecomp::memory
