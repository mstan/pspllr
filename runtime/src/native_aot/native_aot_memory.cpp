#include "native_aot_memory.hpp"

#include <cstring>

namespace psprecomp::native_aot {
namespace {

void reject(cpu::MemoryFault& fault, const std::uint32_t address,
            const char* message) noexcept {
  fault = {cpu::MemoryFaultKind::AddressError, address, message};
}

}  // namespace

NativeAotMemory::NativeAotMemory(const std::uint32_t size_bytes)
    : size_bytes_(size_bytes), bytes_(size_bytes) {}

bool NativeAotMemory::initialize(const std::uint32_t address,
                                 const std::uint8_t* data,
                                 const std::uint32_t size,
                                 cpu::MemoryFault& fault) noexcept {
  std::uint32_t offset{};
  if (data == nullptr && size != 0U) {
    reject(fault, address, "null guest image segment");
    return false;
  }
  if (!resolve(address, size, offset, fault)) return false;
  std::memcpy(bytes_.data() + offset, data, size);
  return true;
}

bool NativeAotMemory::resolve(const std::uint32_t address,
                              const std::uint32_t size,
                              std::uint32_t& offset,
                              cpu::MemoryFault& fault) const noexcept {
  if (size == 0U) {
    reject(fault, address, "zero-length guest memory access");
    return false;
  }
  const auto segment = address & 0xe0000000U;
  if (segment != 0x00000000U && segment != 0x80000000U &&
      segment != 0xa0000000U) {
    reject(fault, address, "guest address uses an unsupported MIPS segment");
    return false;
  }
  const auto physical = canonical(address);
  if (physical < kPhysicalBase) {
    reject(fault, address, "guest address is below main RAM");
    return false;
  }
  const auto candidate = static_cast<std::uint64_t>(physical - kPhysicalBase);
  if (candidate > size_bytes_ || static_cast<std::uint64_t>(size) >
                                  static_cast<std::uint64_t>(size_bytes_) - candidate) {
    reject(fault, address, "guest memory access is outside main RAM");
    return false;
  }
  offset = static_cast<std::uint32_t>(candidate);
  return true;
}

std::uint32_t NativeAotMemory::read32(const std::uint8_t* bytes) noexcept {
  return static_cast<std::uint32_t>(bytes[0]) |
         (static_cast<std::uint32_t>(bytes[1]) << 8U) |
         (static_cast<std::uint32_t>(bytes[2]) << 16U) |
         (static_cast<std::uint32_t>(bytes[3]) << 24U);
}

void NativeAotMemory::write16(std::uint8_t* bytes,
                              const std::uint16_t value) noexcept {
  bytes[0] = static_cast<std::uint8_t>(value);
  bytes[1] = static_cast<std::uint8_t>(value >> 8U);
}

void NativeAotMemory::write32(std::uint8_t* bytes,
                              const std::uint32_t value) noexcept {
  bytes[0] = static_cast<std::uint8_t>(value);
  bytes[1] = static_cast<std::uint8_t>(value >> 8U);
  bytes[2] = static_cast<std::uint8_t>(value >> 16U);
  bytes[3] = static_cast<std::uint8_t>(value >> 24U);
}

bool NativeAotMemory::fetch_u32(const cpu::CpuState& state,
                                const std::uint32_t address,
                                std::uint32_t& value,
                                cpu::MemoryFault& fault) {
  return load(state, address, 4U, value, fault);
}

bool NativeAotMemory::load(const cpu::CpuState& state,
                           const std::uint32_t address,
                           const std::uint32_t size,
                           std::uint32_t& value,
                           cpu::MemoryFault& fault) {
  (void)state;
  std::uint32_t offset{};
  if (size != 1U && size != 2U && size != 4U) {
    reject(fault, address, "unsupported scalar load width");
    return false;
  }
  if ((size == 2U && (address & 1U) != 0U) ||
      (size == 4U && (address & 3U) != 0U)) {
    reject(fault, address, "unaligned scalar load");
    return false;
  }
  if (!resolve(address, size, offset, fault) || size > 4U) {
    if (size > 4U) reject(fault, address, "guest scalar load exceeds four bytes");
    return false;
  }
  value = 0U;
  for (std::uint32_t index = 0U; index < size; ++index) {
    value |= static_cast<std::uint32_t>(bytes_[offset + index]) << (index * 8U);
  }
  return true;
}

bool NativeAotMemory::store(const cpu::CpuState& state,
                            const std::uint32_t address,
                            const std::uint32_t value,
                            const std::uint32_t size,
                            cpu::MemoryFault& fault) {
  (void)state;
  std::uint32_t offset{};
  if (size != 1U && size != 2U && size != 4U) {
    reject(fault, address, "unsupported scalar store width");
    return false;
  }
  if ((size == 2U && (address & 1U) != 0U) ||
      (size == 4U && (address & 3U) != 0U)) {
    reject(fault, address, "unaligned scalar store");
    return false;
  }
  if (!resolve(address, size, offset, fault) || size > 4U) {
    if (size > 4U) reject(fault, address, "guest scalar store exceeds four bytes");
    return false;
  }
  for (std::uint32_t index = 0U; index < size; ++index) {
    bytes_[offset + index] =
        static_cast<std::uint8_t>(value >> (index * 8U));
  }
  return true;
}

bool NativeAotMemory::load_u32x4(
    const cpu::CpuState& state, const std::uint32_t address,
    std::array<std::uint32_t, 4>& values, cpu::MemoryFault& fault) {
  std::uint32_t offset{};
  if (!resolve(address, 16U, offset, fault)) return false;
  for (std::uint32_t index = 0U; index < 4U; ++index) {
    values[index] = read32(bytes_.data() + offset + index * 4U);
  }
  (void)state;
  return true;
}

bool NativeAotMemory::store_u32x4(
    const cpu::CpuState& state, const std::uint32_t address,
    const std::array<std::uint32_t, 4>& values, cpu::MemoryFault& fault) {
  std::uint32_t offset{};
  if (!resolve(address, 16U, offset, fault)) return false;
  for (std::uint32_t index = 0U; index < 4U; ++index) {
    write32(bytes_.data() + offset + index * 4U, values[index]);
  }
  (void)state;
  return true;
}

}  // namespace psprecomp::native_aot
