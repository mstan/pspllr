#include "memory_adapter.hpp"

#include <limits>
#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>

namespace psprecomp::loadcore {
namespace {

[[noreturn]] void fail(const std::string& message) {
  throw std::runtime_error(message);
}

}  // namespace

MemoryAdapter::MemoryAdapter(
    std::shared_ptr<memory::MachineMemory> memory,
    const CacheImplementation cache_implementation)
    : memory_(std::move(memory)),
      main_(cpu::CoreId::Main),
      cache_implementation_(cache_implementation) {
  if (memory_ == nullptr) {
    fail("LoadCore memory adapter received a null machine memory");
  }
  if (!memory_->claim_installation(this)) {
    fail("MachineMemory is already live or has an installation owner");
  }
  main_.set_base_privilege(cpu::PrivilegeMode::Kernel);
}

std::shared_ptr<MemoryAdapter> MemoryAdapter::create(
    std::shared_ptr<memory::MachineMemory> memory,
    const CacheImplementation cache_implementation) {
  return std::shared_ptr<MemoryAdapter>(
      new MemoryAdapter(std::move(memory), cache_implementation));
}

MemoryAdapter::~MemoryAdapter() {
  if (memory_ != nullptr && !sealed_) {
    memory_->abandon_installation(this);
  }
}

void MemoryAdapter::seal() {
  if (sealed_ || !memory_->seal_installation(this)) {
    fail("LoadCore installation context cannot be sealed");
  }
  sealed_ = true;
}

void MemoryAdapter::attach(baremetal::LoadedPrx& image) {
  if (sealed_) {
    fail("LoadCore installation context is already sealed");
  }
  if (image.memory != nullptr) {
    fail("loaded PRX already has authoritative guest memory");
  }
  const auto self = shared_from_this();
  cpu::MemoryFault fault;
  std::vector<PhysicalRange> pending;
  pending.reserve(image.segments.size());
  for (const auto& segment : image.segments) {
    if (segment.attached_size != 0U) {
      fail("loaded PRX segment was detached without its memory owner");
    }
    if (segment.bytes.empty()) {
      fail("loaded PRX segment has an empty runtime extent");
    }
    std::uint32_t physical_address = 0U;
    if (!memory_->resolve_install_range(
            this, segment.runtime_address, segment.bytes.size(),
            physical_address, fault)) {
      fail("loaded PRX segment cannot enter runtime memory: " +
           fault.message);
    }
    if (segment.bytes.size() >
        std::numeric_limits<std::uint32_t>::max()) {
      fail("loaded PRX segment exceeds its 32-bit extent");
    }
    const PhysicalRange candidate{
        physical_address,
        static_cast<std::uint32_t>(segment.bytes.size())};
    const auto overlaps = [&candidate](const PhysicalRange& existing) {
      const auto candidate_end =
          static_cast<std::uint64_t>(candidate.address) + candidate.size;
      const auto existing_end =
          static_cast<std::uint64_t>(existing.address) + existing.size;
      return candidate.address < existing_end &&
             existing.address < candidate_end;
    };
    if (std::any_of(installed_ranges_.begin(), installed_ranges_.end(),
                    overlaps) ||
        std::any_of(pending.begin(), pending.end(), overlaps)) {
      fail("loaded PRX physical segment overlaps an installed image");
    }
    pending.push_back(candidate);
  }
  installed_ranges_.reserve(installed_ranges_.size() + pending.size());
  for (const auto& segment : image.segments) {
    if (!memory_->install_bytes(this, segment.runtime_address, segment.bytes,
                                fault)) {
      fail("preflighted PRX segment installation failed: " + fault.message);
    }
  }
  image.memory = self;
  for (auto& segment : image.segments) {
    segment.attached_size = static_cast<std::uint32_t>(segment.bytes.size());
    std::vector<std::uint8_t>().swap(segment.bytes);
  }
  installed_ranges_.insert(installed_ranges_.end(), pending.begin(),
                           pending.end());
}

std::uint32_t MemoryAdapter::read_u32(const std::uint32_t address) {
  if (!sealed_ || callback_faulted_) {
    fail("LoadCore runtime memory is not in a dispatchable state");
  }
  cpu::MemoryFault fault;
  std::uint32_t value = 0U;
  if (!memory_->cpu_read(main_, memory::CpuReadKind::Data, address, 4U,
                         value, fault)) {
    fail("LoadCore runtime read failed: " + fault.message);
  }
  return value;
}

void MemoryAdapter::write_u32(const std::uint32_t address,
                              const std::uint32_t value) {
  if (!sealed_ || callback_faulted_) {
    fail("LoadCore runtime memory is not in a dispatchable state");
  }
  cpu::MemoryFault fault;
  if (!memory_->cpu_write(main_, address, value, 4U, fault)) {
    fail("LoadCore runtime write failed: " + fault.message);
  }
}

bool MemoryAdapter::cache_range(const memory::CacheOperation operation,
                                const std::uint32_t address,
                                const std::uint32_t size) noexcept {
  if (size == 0U) return true;
  try {
    cpu::MemoryFault fault;
    return memory_->cache_operation(main_, operation, address, size, fault);
  } catch (...) {
    return false;
  }
}

bool MemoryAdapter::cache_all(
    const memory::CacheOperation operation) noexcept {
  try {
    cpu::MemoryFault fault;
    return memory_->cache_all(main_, operation, fault);
  } catch (...) {
    return false;
  }
}

void MemoryAdapter::update(
    const baremetal::LoadCoreCacheUpdate event) noexcept {
  if (!sealed_ || callback_faulted_) {
    callback_faulted_ = true;
    memory_->latch_cache_callback_fault();
    return;
  }
  bool success = true;
  switch (event.kind) {
    case baremetal::LoadCoreCacheUpdateKind::all:
      success = cache_all(memory::CacheOperation::InstructionInvalidate) &&
                cache_all(memory::CacheOperation::DataWritebackInvalidate);
      break;
    case baremetal::LoadCoreCacheUpdateKind::data_all:
      success =
          cache_all(memory::CacheOperation::DataWritebackInvalidate);
      break;
    case baremetal::LoadCoreCacheUpdateKind::range:
      if (cache_implementation_ == CacheImplementation::static_boot) {
        success = cache_all(memory::CacheOperation::InstructionInvalidate) &&
                  cache_all(
                      memory::CacheOperation::DataWritebackInvalidate);
      } else {
        success = cache_range(memory::CacheOperation::InstructionInvalidate,
                              event.address, event.size) &&
                  cache_range(
                      memory::CacheOperation::DataWritebackInvalidate,
                      event.address, event.size);
      }
      break;
    case baremetal::LoadCoreCacheUpdateKind::data_range:
      success = cache_implementation_ == CacheImplementation::static_boot
                    ? cache_all(
                          memory::CacheOperation::DataWritebackInvalidate)
                    : cache_range(
                          memory::CacheOperation::DataWritebackInvalidate,
                          event.address, event.size);
      break;
  }
  callback_faulted_ = callback_faulted_ || !success;
  if (callback_faulted_) memory_->latch_cache_callback_fault();
}

}  // namespace psprecomp::loadcore
