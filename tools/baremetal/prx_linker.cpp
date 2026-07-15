#include "prx_linker.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>

namespace psprecomp::baremetal {
namespace {

constexpr std::uint32_t kNop = 0U;

[[noreturn]] void fail(const std::string& message) { throw FormatError(message); }

void require(bool condition, const std::string& message) {
  if (!condition) {
    fail(message);
  }
}

class ActiveFlag final {
 public:
  explicit ActiveFlag(bool& active) noexcept : active_(active) {
    active_ = true;
  }
  ~ActiveFlag() { active_ = false; }

  ActiveFlag(const ActiveFlag&) = delete;
  ActiveFlag& operator=(const ActiveFlag&) = delete;

 private:
  bool& active_;
};

std::uint32_t checked_stub_address(std::uint32_t base, std::size_t index) {
  require(index <= std::numeric_limits<std::uint32_t>::max() / 8U,
          "function stub index overflows 32-bit address space");
  const auto offset = static_cast<std::uint32_t>(index * 8U);
  require(offset <= std::numeric_limits<std::uint32_t>::max() - base,
          "function stub address overflows 32-bit address space");
  const auto address = base + offset;
  require(address <= std::numeric_limits<std::uint32_t>::max() - 7U,
          "function stub extent wraps 32-bit address space");
  return address;
}

LoadedSegment& find_segment(LoadedPrx& image, std::uint32_t address,
                            std::size_t size) {
  for (auto& segment : image.segments) {
    if (address < segment.runtime_address) {
      continue;
    }
    const auto offset = static_cast<std::uint64_t>(address - segment.runtime_address);
    if (offset <= segment.size() && size <= segment.size() - offset) {
      return segment;
    }
  }
  fail("function stub write is outside the importer image");
}

const LoadedSegment& find_segment(const LoadedPrx& image,
                                  std::uint32_t address,
                                  std::size_t size) {
  for (const auto& segment : image.segments) {
    if (address < segment.runtime_address) {
      continue;
    }
    const auto offset =
        static_cast<std::uint64_t>(address - segment.runtime_address);
    if (offset <= segment.size() && size <= segment.size() - offset) {
      return segment;
    }
  }
  fail("variable relocation access is outside the importer image");
}

std::uint32_t read_u32(const LoadedPrx& image, std::uint32_t address) {
  const auto& segment = find_segment(image, address, 4U);
  if (image.memory != nullptr) {
    return image.memory->read_u32(address);
  }
  const auto offset =
      static_cast<std::size_t>(address - segment.runtime_address);
  return static_cast<std::uint32_t>(segment.bytes[offset]) |
         (static_cast<std::uint32_t>(segment.bytes[offset + 1U]) << 8U) |
         (static_cast<std::uint32_t>(segment.bytes[offset + 2U]) << 16U) |
         (static_cast<std::uint32_t>(segment.bytes[offset + 3U]) << 24U);
}

void write_u32(LoadedPrx& image, std::uint32_t address, std::uint32_t value) {
  auto& segment = find_segment(image, address, 4U);
  if (image.memory != nullptr) {
    image.memory->write_u32(address, value);
    return;
  }
  const auto offset = static_cast<std::size_t>(address - segment.runtime_address);
  segment.bytes[offset] = static_cast<std::uint8_t>(value);
  segment.bytes[offset + 1U] = static_cast<std::uint8_t>(value >> 8U);
  segment.bytes[offset + 2U] = static_cast<std::uint8_t>(value >> 16U);
  segment.bytes[offset + 3U] = static_cast<std::uint8_t>(value >> 24U);
}

void validate_resident(const ResidentLibrary& resident) {
  require(resident.library != nullptr, "registered resident library is null");
  const auto& library = *resident.library;
  require(library.function_nids.size() == library.function_addresses.size(),
          "resident function NID and address counts differ");
  require(library.variable_nids.size() == library.variable_addresses.size(),
          "resident variable NID and address counts differ");
  const bool syscall = (library.attributes & kLibrarySyscallExport) != 0U;
  require(!syscall || (resident.syscall_table != nullptr &&
                       resident.syscall_allocation != nullptr),
          "syscall resident lacks a guest table allocation");
  require(syscall || (resident.syscall_table == nullptr &&
                      resident.syscall_allocation == nullptr),
          "direct resident unexpectedly carries a syscall allocation");
  if (syscall) {
    require(resident.syscall_allocation->function_indices().size() ==
                library.function_nids.size(),
            "syscall allocation function count differs from resident exports");
    require(resident.syscall_table->owns(*resident.syscall_allocation),
            "syscall resident allocation is not live in its guest table");
    for (std::size_t i = 0; i < library.function_nids.size(); ++i) {
      require(resident.syscall_table->owns_function(
                  *resident.syscall_allocation, i,
                  library.function_addresses[i]),
              "syscall allocation is not bound to the resident function target");
    }
  }
}

FunctionLinkStatus privilege_failure(const ResidentLibrary& resident,
                                     LibraryPrivilege importer_privilege) {
  const bool syscall =
      (resident.library->attributes & kLibrarySyscallExport) != 0U;
  if (resident.privilege == LibraryPrivilege::kernel) {
    if (importer_privilege == LibraryPrivilege::user && !syscall) {
      return FunctionLinkStatus::kernel_direct_export_to_user;
    }
    if (importer_privilege == LibraryPrivilege::kernel && syscall) {
      return FunctionLinkStatus::kernel_syscall_export_to_kernel;
    }
  } else if (importer_privilege == LibraryPrivilege::kernel) {
    return FunctionLinkStatus::user_export_to_kernel;
  }
  return FunctionLinkStatus::linked;
}

void preflight_stubs(LoadedPrx& importer, const ImportLibrary& imports) {
  for (std::size_t i = 0; i < imports.function_nids.size(); ++i) {
    static_cast<void>(find_segment(importer,
                                   checked_stub_address(imports.function_stubs, i),
                                   8U));
  }
}

void mark_unresolved(LoadedPrx& importer, const ImportLibrary& imports,
                     FunctionLinkReport& report) {
  for (std::size_t i = 0; i < imports.function_nids.size(); ++i) {
    const auto stub = checked_stub_address(imports.function_stubs, i);
    write_u32(importer, stub, kSyscallNotLinked);
    write_u32(importer, stub + 4U, kNop);
    ++report.unresolved_stubs;
  }
}

void bind_selected(LoadedPrx& importer, const ImportLibrary& imports,
                   const ResidentLibrary& resident,
                   FunctionLinkReport& report) {
  const auto& exports = *resident.library;
  const bool syscall = (exports.attributes & kLibrarySyscallExport) != 0U;
  for (std::size_t i = 0; i < imports.function_nids.size(); ++i) {
    const auto found = std::find(exports.function_nids.begin(),
                                 exports.function_nids.end(),
                                 imports.function_nids[i]);
    const auto stub = checked_stub_address(imports.function_stubs, i);
    if (found == exports.function_nids.end()) {
      write_u32(importer, stub, kSyscallNotLinked);
      write_u32(importer, stub + 4U, kNop);
      ++report.unresolved_stubs;
      continue;
    }
    const auto position =
        static_cast<std::size_t>(std::distance(exports.function_nids.begin(), found));
    if (!syscall) {
      write_u32(importer, stub,
                encode_direct_jump(exports.function_addresses[position]));
      ++report.direct_stubs;
      continue;
    }
    resident.syscall_table->unmask_function(*resident.syscall_allocation,
                                             position);
    write_u32(importer, stub, kJumpRegisterReturnAddress);
    write_u32(importer, stub + 4U,
              encode_syscall(
                  resident.syscall_allocation->function_indices()[position]));
    ++report.syscall_stubs;
  }
}

}  // namespace

std::uint32_t encode_direct_jump(std::uint32_t target) noexcept {
  return 0x08000000U | ((target >> 2U) & 0x03ffffffU);
}

std::uint32_t encode_syscall(std::uint32_t index) noexcept {
  return ((index << 6U) | 0x0000000cU) & 0x03ffffffU;
}

void validate_import_record_privilege(
    const ImportLibrary& imports, LibraryPrivilege importer_privilege) {
  if (importer_privilege != LibraryPrivilege::user ||
      imports.entry_length_words == 0U) {
    return;
  }
  const auto user_address = [](std::uint32_t address) {
    return static_cast<std::int32_t>(address) >= 0;
  };
  require(user_address(imports.runtime_address) &&
              user_address(imports.name_address) &&
              user_address(imports.nid_table_address) &&
              user_address(imports.function_stubs) &&
              user_address(imports.variable_stubs),
          "user import record contains a kernel table pointer");
}

void preflight_function_imports(LoadedPrx& importer, std::size_t import_index,
                                const ResidentLibrary& resident) {
  require(import_index < importer.imports.size(),
          "import library index is out of range");
  preflight_stubs(importer, importer.imports[import_index]);
  validate_resident(resident);
}

FunctionLinkReport bind_function_imports_to_resident(
    LoadedPrx& importer, std::size_t import_index,
    const ResidentLibrary& resident) {
  preflight_function_imports(importer, import_index, resident);
  return bind_preflighted_function_imports_to_resident(
      importer, import_index, resident);
}

FunctionLinkReport bind_preflighted_function_imports_to_resident(
    LoadedPrx& importer, std::size_t import_index,
    const ResidentLibrary& resident) noexcept {
  FunctionLinkReport report;
  report.status = FunctionLinkStatus::linked;
  report.pending_variable_stubs =
      importer.imports[import_index].variable_nids.size();
  bind_selected(importer, importer.imports[import_index], resident, report);
  return report;
}

void mark_function_imports_unresolved(LoadedPrx& importer,
                                      std::size_t import_index) {
  require(import_index < importer.imports.size(),
          "import library index is out of range");
  const auto& imports = importer.imports[import_index];
  preflight_stubs(importer, imports);
  FunctionLinkReport report;
  mark_unresolved(importer, imports, report);
}

void unlink_function_imports(LoadedPrx& importer, std::size_t import_index) {
  require(import_index < importer.imports.size(),
          "import library index is out of range");
  const auto& imports = importer.imports[import_index];
  preflight_stubs(importer, imports);
  for (std::size_t i = 0; i < imports.function_nids.size(); ++i) {
    const auto stub = checked_stub_address(imports.function_stubs, i);
    write_u32(importer, stub, kJumpRegisterReturnAddress);
    write_u32(importer, stub + 4U, kNop);
  }
}

PreparedVariableRelocations prepare_variable_relocations(
    LoadedPrx& importer, std::size_t import_index,
    const ResidentLibrary& resident, LibraryPrivilege importer_privilege,
    VariableRelocationMode mode) {
  require(import_index < importer.imports.size(),
          "import library index is out of range");
  validate_resident(resident);
  const auto& imports = importer.imports[import_index];
  require(imports.variable_nids.size() ==
              imports.variable_relocation_addresses.size(),
          "variable import NID and relocation-stream counts differ");

  PreparedVariableRelocations prepared;
  prepared.mode_ = mode;
  prepared.report_.variable_stubs = imports.variable_nids.size();
  if (imports.variable_nids.empty()) {
    return prepared;
  }

  const bool syscall =
      (resident.library->attributes & kLibrarySyscallExport) != 0U;
  if (mode == VariableRelocationMode::link && syscall) {
    prepared.report_.status =
        VariableRelocationStatus::skipped_syscall_export;
    return prepared;
  }

  const auto& exports = *resident.library;
  if (exports.variable_nids.size() < imports.variable_nids.size()) {
    prepared.report_.status =
        VariableRelocationStatus::insufficient_resident_variables;
    return prepared;
  }
  if (imports.entry_length_words != 0U && imports.variable_stubs == 0U) {
    prepared.report_.status = VariableRelocationStatus::null_variable_table;
    return prepared;
  }

  std::vector<std::uint32_t> exported_values;
  exported_values.reserve(imports.variable_nids.size());
  for (std::size_t i = 0; i < imports.variable_nids.size(); ++i) {
    const auto found = std::find(exports.variable_nids.begin(),
                                 exports.variable_nids.end(),
                                 imports.variable_nids[i]);
    if (found == exports.variable_nids.end()) {
      prepared.report_.status = VariableRelocationStatus::missing_variable_nid;
      return prepared;
    }
    if (importer_privilege == LibraryPrivilege::user &&
        static_cast<std::int32_t>(
            imports.variable_relocation_addresses[i]) < 0) {
      prepared.report_.status =
          VariableRelocationStatus::illegal_user_relocation_stream;
      return prepared;
    }
    const auto position = static_cast<std::size_t>(
        std::distance(exports.variable_nids.begin(), found));
    exported_values.push_back(exports.variable_addresses[position]);
  }

  constexpr std::uint32_t kTypeShift = 26U;
  constexpr std::uint32_t kOffsetMask = 0x03ffffffU;
  constexpr std::uint32_t kRegionMask = 0xf0000000U;
  constexpr std::uint32_t kRel32 = 2U;
  constexpr std::uint32_t kRelHi16 = 5U;
  constexpr std::uint32_t kRelLo16 = 6U;

  for (std::size_t variable = 0; variable < imports.variable_nids.size();
       ++variable) {
    const auto stream = imports.variable_relocation_addresses[variable];
    std::vector<std::uint32_t> descriptors;
    for (std::size_t index = 0;; ++index) {
      require(index <= std::numeric_limits<std::uint32_t>::max() / 4U,
              "variable relocation stream address overflows");
      const auto offset = static_cast<std::uint32_t>(index * 4U);
      require(offset <= std::numeric_limits<std::uint32_t>::max() - stream,
              "variable relocation stream extent wraps");
      const auto descriptor = read_u32(importer, stream + offset);
      descriptors.push_back(descriptor);
      if (descriptor == 0U) {
        break;
      }
    }

    const auto target_of = [stream](std::uint32_t descriptor) {
      return (stream & kRegionMask) |
             ((descriptor & kOffsetMask) << 2U);
    };
    for (std::size_t index = 0; descriptors[index] != 0U;) {
      const auto descriptor = descriptors[index];
      const auto type = descriptor >> kTypeShift;
      if (type == kRel32 || type == kRelLo16) {
        const auto target = target_of(descriptor);
        static_cast<void>(find_segment(importer, target, 4U));
        PreparedVariableRelocations::Operation operation;
        operation.kind =
            type == kRel32
                ? PreparedVariableRelocations::OperationKind::word32
                : PreparedVariableRelocations::OperationKind::low16;
        operation.targets.push_back(target);
        operation.exported_value = exported_values[variable];
        prepared.operations_.push_back(std::move(operation));
        ++prepared.report_.target_writes;
        ++index;
        continue;
      }
      if (type == kRelHi16) {
        std::size_t count = 1U;
        while (descriptors[index + count] != 0U &&
               (descriptors[index + count] >> kTypeShift) == kRelHi16) {
          ++count;
        }
        PreparedVariableRelocations::Operation operation;
        operation.kind =
            PreparedVariableRelocations::OperationKind::high16_group;
        operation.exported_value = exported_values[variable];
        operation.targets.reserve(count);
        for (std::size_t member = 0; member < count; ++member) {
          const auto target = target_of(descriptors[index + member]);
          static_cast<void>(find_segment(importer, target, 4U));
          operation.targets.push_back(target);
        }
        operation.following_target = target_of(descriptors[index + count]);
        static_cast<void>(
            find_segment(importer, operation.following_target, 4U));
        prepared.report_.target_writes += count;
        prepared.operations_.push_back(std::move(operation));
        index += count;
        continue;
      }
      ++index;
    }
  }
  prepared.report_.status = VariableRelocationStatus::applied;
  return prepared;
}

VariableRelocationReport apply_prepared_variable_relocations(
    LoadedPrx& importer,
    const PreparedVariableRelocations& prepared) {
  if (prepared.report_.status != VariableRelocationStatus::applied) {
    return prepared.report_;
  }
  const bool link = prepared.mode_ == VariableRelocationMode::link;
  for (const auto& operation : prepared.operations_) {
    if (operation.kind ==
        PreparedVariableRelocations::OperationKind::word32) {
      const auto old = read_u32(importer, operation.targets.front());
      write_u32(importer, operation.targets.front(),
                link ? old + operation.exported_value
                     : old - operation.exported_value);
      continue;
    }
    if (operation.kind ==
        PreparedVariableRelocations::OperationKind::low16) {
      const auto old = read_u32(importer, operation.targets.front());
      const auto low = static_cast<std::uint32_t>(static_cast<std::int32_t>(
          static_cast<std::int16_t>(old & 0xffffU)));
      const auto value = link ? low + operation.exported_value
                              : low - operation.exported_value;
      write_u32(importer, operation.targets.front(),
                (old & 0xffff0000U) | (value & 0xffffU));
      continue;
    }

    const auto first = read_u32(importer, operation.targets.front());
    const auto following = read_u32(importer, operation.following_target);
    const auto low = static_cast<std::uint32_t>(static_cast<std::int32_t>(
        static_cast<std::int16_t>(following & 0xffffU)));
    const auto addend = (first << 16U) + low;
    const auto value = link ? addend + operation.exported_value
                            : addend - operation.exported_value;
    const auto high = (((value >> 15U) + 1U) >> 1U) & 0xffffU;
    for (const auto target : operation.targets) {
      const auto old = read_u32(importer, target);
      write_u32(importer, target, (old & 0xffff0000U) | high);
    }
  }
  return prepared.report_;
}

GuestSyscallTable::GuestSyscallTable(std::uint32_t logical_seed,
                                     std::uint32_t undefined_target,
                                     std::uint32_t poison_target)
    : logical_seed_(logical_seed),
      poison_target_(poison_target),
      slots_(kGuestSyscallTableEntries, undefined_target),
      ranges_{{0U, static_cast<std::uint32_t>(kGuestSyscallTableEntries),
               false, 0U}} {
  constexpr std::uint32_t kLargestSyscallCode = 0x000fffffU;
  require(logical_seed <=
              kLargestSyscallCode -
                  static_cast<std::uint32_t>(kGuestSyscallTableEntries - 1U),
          "guest syscall seed exceeds the 20-bit syscall code space");
}

GuestSyscallTable::GuestSyscallTable(
    const LoadCoreBootSeedInputs boot_inputs,
    const std::uint32_t undefined_target,
    const std::uint32_t poison_target)
    : GuestSyscallTable(loadcore_syscall_seed(boot_inputs), undefined_target,
                        poison_target) {}

std::optional<GuestSyscallAllocation> GuestSyscallTable::allocate(
    const std::vector<std::uint32_t>& function_targets,
    const std::uint32_t padding_count_sample,
    const std::uint32_t rotation_count_sample) {
  require(!allocation_active_, "guest syscall allocator was reentered");
  const ActiveFlag active(allocation_active_);
  return allocate_impl(function_targets, padding_count_sample,
                       rotation_count_sample, nullptr);
}

std::optional<GuestSyscallAllocation> GuestSyscallTable::allocate(
    const std::vector<std::uint32_t>& function_targets,
    LoadCoreCountSource& count_source) {
  require(!allocation_active_, "guest syscall allocator was reentered");
  const ActiveFlag active(allocation_active_);
  require(function_targets.size() <=
              std::numeric_limits<std::uint32_t>::max() - 4U,
          "guest syscall function count exceeds its 32-bit extent");
  const auto padding_count_sample = count_source.read_count();
  return allocate_impl(function_targets, padding_count_sample, 0U,
                       &count_source);
}

std::optional<GuestSyscallAllocation> GuestSyscallTable::allocate_impl(
    const std::vector<std::uint32_t>& function_targets,
    const std::uint32_t padding_count_sample,
    const std::uint32_t rotation_count_sample,
    LoadCoreCountSource* const live_count_source) {
  const auto extra = (padding_count_sample & 3U) + 1U;
  require(function_targets.size() <=
              std::numeric_limits<std::uint32_t>::max() - extra,
          "guest syscall reservation exceeds its 32-bit extent");
  const auto reserved =
      static_cast<std::uint32_t>(function_targets.size()) + extra;

  auto found = std::find_if(ranges_.begin(), ranges_.end(),
                            [reserved](const Range& range) {
                              return !range.in_use && range.count >= reserved;
                            });
  const auto rotation_sample = live_count_source != nullptr
                                   ? live_count_source->read_count()
                                   : rotation_count_sample;
  if (found == ranges_.end()) {
    return std::nullopt;
  }
  require(next_token_ != 0U, "guest syscall allocation token space exhausted");

  const auto range_index =
      static_cast<std::size_t>(std::distance(ranges_.begin(), found));
  const auto start = found->start;
  const auto remainder = found->count - reserved;
  const auto token = next_token_;

  GuestSyscallAllocation allocation;
  allocation.relative_start_ = start;
  allocation.reserved_entries_ = reserved;
  allocation.extra_entries_ = extra;
  allocation.rotation_ = function_targets.empty()
                             ? 0U
                             : rotation_sample %
                                   static_cast<std::uint32_t>(
                                       function_targets.size());
  allocation.owner_ = this;
  allocation.token_ = token;
  allocation.function_indices_.reserve(function_targets.size());
  allocation.masked_function_targets_.reserve(function_targets.size());

  // Finish every potentially allocating host operation before changing guest
  // allocator or table state, so allocation failure cannot leave a split or
  // partially populated reservation behind.
  if (remainder != 0U) {
    ranges_.insert(ranges_.begin() +
                       static_cast<std::ptrdiff_t>(range_index + 1U),
                   Range{start + reserved, remainder, false, 0U});
  }
  ranges_[range_index].count = reserved;
  ranges_[range_index].in_use = true;
  ranges_[range_index].token = token;
  ++next_token_;

  for (std::uint32_t i = 0; i < reserved; ++i) {
    const auto relative_slot = (allocation.rotation_ + i) % reserved;
    const auto slot = start + relative_slot;
    if (i < function_targets.size()) {
      slots_[slot] = function_targets[i] & 0x7fffffffU;
      allocation.function_indices_.push_back(logical_seed_ + slot);
      allocation.masked_function_targets_.push_back(slots_[slot]);
    } else {
      slots_[slot] = poison_target_;
    }
  }
  return allocation;
}

const GuestSyscallTable::Range* GuestSyscallTable::find_live(
    const GuestSyscallAllocation& allocation) const noexcept {
  const auto found = std::find_if(
      ranges_.begin(), ranges_.end(), [&allocation](const Range& range) {
        return range.in_use && range.token == allocation.token_ &&
               range.start == allocation.relative_start_ &&
               range.count == allocation.reserved_entries_;
      });
  return found == ranges_.end() ? nullptr : &*found;
}

bool GuestSyscallTable::owns(
    const GuestSyscallAllocation& allocation) const noexcept {
  if (allocation.owner_ != this || allocation.token_ == 0U ||
      find_live(allocation) == nullptr ||
      allocation.extra_entries_ < 1U || allocation.extra_entries_ > 4U ||
      allocation.function_indices_.size() + allocation.extra_entries_ !=
          allocation.reserved_entries_ ||
      allocation.masked_function_targets_.size() !=
          allocation.function_indices_.size()) {
    return false;
  }
  for (std::size_t i = 0; i < allocation.function_indices_.size(); ++i) {
    const auto expected =
        logical_seed_ + allocation.relative_start_ +
        (allocation.rotation_ + static_cast<std::uint32_t>(i)) %
            allocation.reserved_entries_;
    if (allocation.function_indices_[i] != expected) {
      return false;
    }
  }
  return true;
}

bool GuestSyscallTable::owns_function(
    const GuestSyscallAllocation& allocation,
    std::size_t function_position,
    std::uint32_t expected_target) const noexcept {
  if (!owns(allocation) ||
      function_position >= allocation.function_indices_.size() ||
      allocation.masked_function_targets_[function_position] !=
          (expected_target & 0x7fffffffU)) {
    return false;
  }
  const auto relative =
      allocation.function_indices_[function_position] - logical_seed_;
  return (slots_[relative] & 0x7fffffffU) ==
         allocation.masked_function_targets_[function_position];
}

std::uint32_t GuestSyscallTable::target(std::uint32_t logical_index) const {
  require(logical_index >= logical_seed_,
          "guest syscall index precedes the table seed");
  const auto relative = logical_index - logical_seed_;
  require(relative < slots_.size(),
          "guest syscall index exceeds the table extent");
  return slots_[relative];
}

void GuestSyscallTable::unmask_function(
    const GuestSyscallAllocation& allocation,
    std::size_t function_position) {
  require(!allocation_active_,
          "guest syscall table mutation reentered live Count sampling");
  require(function_position < allocation.masked_function_targets_.size() &&
              owns_function(
                  allocation, function_position,
                  allocation.masked_function_targets_[function_position]),
          "cannot unmask a function outside a live syscall allocation");
  const auto logical_index = allocation.function_indices_[function_position];
  const auto relative = logical_index - logical_seed_;
  if ((slots_[relative] & 0x80000000U) == 0U) {
    slots_[relative] |= 0x80000000U;
  }
}

bool GuestSyscallTable::release(
    const GuestSyscallAllocation& allocation) {
  require(!allocation_active_,
          "guest syscall table mutation reentered live Count sampling");
  if (!owns(allocation)) {
    return false;
  }
  auto found = std::find_if(ranges_.begin(), ranges_.end(),
                            [&allocation](const Range& range) {
                              return range.in_use &&
                                     range.token == allocation.token_;
                            });
  auto index = static_cast<std::size_t>(std::distance(ranges_.begin(), found));
  found->in_use = false;
  found->token = 0U;

  if (index != 0U && !ranges_[index - 1U].in_use) {
    ranges_[index - 1U].count += ranges_[index].count;
    ranges_.erase(ranges_.begin() + static_cast<std::ptrdiff_t>(index));
    --index;
  }
  if (index + 1U < ranges_.size() && !ranges_[index + 1U].in_use) {
    ranges_[index].count += ranges_[index + 1U].count;
    ranges_.erase(ranges_.begin() + static_cast<std::ptrdiff_t>(index + 1U));
  }
  return true;
}

FunctionLinkReport select_function_resident(
    const ImportLibrary& imports,
    LibraryPrivilege importer_privilege,
    const std::vector<ResidentLibrary>& registered_residents) {
  FunctionLinkReport report;
  report.pending_variable_stubs = imports.variable_nids.size();
  for (const auto& resident : registered_residents) {
    validate_resident(resident);
  }

  for (std::size_t resident_index = 0;
       resident_index < registered_residents.size(); ++resident_index) {
    const auto& resident = registered_residents[resident_index];
    const auto& exports = *resident.library;
    if (!exports.name.has_value() || *exports.name != imports.name ||
        exports.version < imports.version) {
      continue;
    }

    report.status = FunctionLinkStatus::export_cannot_be_linked;
    if ((exports.attributes & kLibraryNoLinkExport) != 0U) {
      continue;
    }

    report.status = privilege_failure(resident, importer_privilege);
    if (report.status != FunctionLinkStatus::linked) {
      continue;
    }

    report.resident_index = resident_index;
    return report;
  }

  if ((imports.attributes & kLibraryWeakImport) != 0U &&
      report.status != FunctionLinkStatus::export_cannot_be_linked) {
    report.status = FunctionLinkStatus::weak_unresolved;
  }
  return report;
}

FunctionLinkReport link_function_imports(
    LoadedPrx& importer, std::size_t import_index,
    LibraryPrivilege importer_privilege,
    const std::vector<ResidentLibrary>& registered_residents) {
  require(import_index < importer.imports.size(),
          "import library index is out of range");
  const auto& imports = importer.imports[import_index];
  validate_import_record_privilege(imports, importer_privilege);
  preflight_stubs(importer, imports);

  auto report = select_function_resident(imports, importer_privilege,
                                         registered_residents);
  if (report.status == FunctionLinkStatus::linked) {
    require(report.resident_index.has_value() &&
                *report.resident_index < registered_residents.size(),
            "linked import selection lacks a resident");
    bind_selected(importer, imports,
                  registered_residents[*report.resident_index], report);
  } else if (report.status == FunctionLinkStatus::weak_unresolved) {
    mark_unresolved(importer, imports, report);
  }
  return report;
}

}  // namespace psprecomp::baremetal
