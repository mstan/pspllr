#include "prx_registry.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace psprecomp::baremetal {
namespace {

[[noreturn]] void fail(const std::string& message) { throw FormatError(message); }

void require(bool condition, const std::string& message) {
  if (!condition) {
    fail(message);
  }
}

void validate_library(const ExportLibrary& library) {
  require(library.name.has_value(),
          "resident registry cannot hash a nameless export library");
  require(library.function_nids.size() == library.function_addresses.size(),
          "resident function NID and address counts differ");
  require(library.variable_nids.size() == library.variable_addresses.size(),
          "resident variable NID and address counts differ");
}

}  // namespace

std::size_t resident_library_hash(std::string_view name) noexcept {
  auto hash = static_cast<std::uint32_t>(name.size());
  for (const char character : name) {
    hash = (hash << 5U) | (hash >> 27U);
    const auto byte = static_cast<std::uint8_t>(character);
    hash ^= byte < 0x80U ? static_cast<std::uint32_t>(byte)
                         : 0xffffff00U | static_cast<std::uint32_t>(byte);
  }
  hash ^= (hash >> 8U) ^ (hash >> 16U) ^ (hash >> 24U);
  return hash & (kResidentLibraryHashBuckets - 1U);
}

ResidentRegistry::~ResidentRegistry() {
  for (auto& entry : entries_) {
    release_syscall(entry);
  }
}

ResidentRegistrationResult ResidentRegistry::register_library(
    const ExportLibrary& library, LibraryPrivilege privilege,
    std::optional<SyscallCountSamples> count_samples) {
  validate_library(library);
  const bool syscall = (library.attributes & kLibrarySyscallExport) != 0U;
  if (privilege == LibraryPrivilege::user && syscall) {
    return {ResidentRegistrationStatus::illegal_permission, std::nullopt};
  }
  require(syscall || !count_samples.has_value(),
          "direct resident registration unexpectedly has Count samples");

  const auto bucket = resident_library_hash(*library.name);
  for (auto* current = buckets_[bucket]; current != nullptr;
       current = current->next) {
    if (current->library.name != library.name) {
      continue;
    }
    if (current->privilege != privilege ||
        (current->library.attributes & kLibraryWeakExport) == 0U) {
      return {ResidentRegistrationStatus::already_exists, std::nullopt};
    }
    if (library.version <= current->library.version) {
      return {ResidentRegistrationStatus::not_needed, std::nullopt};
    }
  }

  require(!syscall || count_samples.has_value(),
          "syscall resident registration lacks two Count samples");
  require(!syscall || syscall_table_ != nullptr,
          "syscall resident registration lacks a guest syscall table");
  require(next_token_ != 0U, "resident registration token space exhausted");

  auto normalized_library = library;
  normalized_library.attributes = static_cast<std::uint16_t>(
      normalized_library.attributes &
      static_cast<std::uint16_t>(~kLibraryAutoExport));

  std::optional<GuestSyscallAllocation> syscall_allocation;
  if (syscall) {
    syscall_allocation = syscall_table_->allocate(
        library.function_addresses, count_samples->padding,
        count_samples->rotation);
    if (!syscall_allocation.has_value()) {
      return {ResidentRegistrationStatus::syscall_table_full, std::nullopt};
    }
  }

  const auto token = next_token_;
  try {
    entries_.push_front(Entry{std::move(normalized_library), privilege,
                              syscall_allocation, bucket, buckets_[bucket],
                              token});
  } catch (...) {
    if (syscall_allocation.has_value()) {
      static_cast<void>(syscall_table_->release(*syscall_allocation));
    }
    throw;
  }
  buckets_[bucket] = &entries_.front();
  ++next_token_;

  ResidentRegistration registration;
  registration.owner_ = this;
  registration.token_ = token;
  return {ResidentRegistrationStatus::registered, registration};
}

const ResidentRegistry::Entry* ResidentRegistry::find_live(
    const ResidentRegistration& registration) const noexcept {
  if (registration.owner_ != this || registration.token_ == 0U) {
    return nullptr;
  }
  const auto found = std::find_if(
      entries_.begin(), entries_.end(),
      [&registration](const Entry& entry) {
        return entry.token == registration.token_;
      });
  return found == entries_.end() ? nullptr : &*found;
}

ResidentRegistry::Entry* ResidentRegistry::find_live(
    const ResidentRegistration& registration) noexcept {
  return const_cast<Entry*>(
      static_cast<const ResidentRegistry&>(*this).find_live(registration));
}

bool ResidentRegistry::owns(
    const ResidentRegistration& registration) const noexcept {
  return find_live(registration) != nullptr;
}

void ResidentRegistry::release_syscall(Entry& entry) noexcept {
  if (entry.syscall_allocation.has_value()) {
    static_cast<void>(syscall_table_->release(*entry.syscall_allocation));
    entry.syscall_allocation.reset();
  }
}

bool ResidentRegistry::unregister(
    const ResidentRegistration& registration) noexcept {
  auto* entry = find_live(registration);
  if (entry == nullptr) {
    return false;
  }

  auto** slot = &buckets_[entry->bucket];
  while (*slot != entry) {
    slot = &(*slot)->next;
  }
  *slot = entry->next;
  release_syscall(*entry);
  const auto found = std::find_if(entries_.begin(), entries_.end(),
                                  [entry](const Entry& candidate) {
                                    return &candidate == entry;
                                  });
  entries_.erase(found);
  return true;
}

std::vector<ResidentLibrary> ResidentRegistry::lookup_bucket(
    std::string_view name) const {
  std::vector<ResidentLibrary> result;
  for (auto* entry = buckets_[resident_library_hash(name)]; entry != nullptr;
       entry = entry->next) {
    result.push_back(ResidentLibrary{
        &entry->library, entry->privilege,
        entry->syscall_allocation.has_value() ? syscall_table_ : nullptr,
        entry->syscall_allocation.has_value() ? &*entry->syscall_allocation
                                             : nullptr});
  }
  return result;
}

FunctionLinkReport ResidentRegistry::link_imports(
    LoadedPrx& importer, std::size_t import_index,
    LibraryPrivilege importer_privilege) const {
  require(import_index < importer.imports.size(),
          "import library index is out of range");
  return link_function_imports(
      importer, import_index, importer_privilege,
      lookup_bucket(importer.imports[import_index].name));
}

}  // namespace psprecomp::baremetal
