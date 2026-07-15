#pragma once

#include "prx_linker.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <list>
#include <optional>
#include <string_view>
#include <vector>

namespace psprecomp::baremetal {

constexpr std::size_t kResidentLibraryHashBuckets = 128U;

[[nodiscard]] std::size_t resident_library_hash(std::string_view name) noexcept;

struct SyscallCountSamples {
  std::uint32_t padding{};
  std::uint32_t rotation{};
};

enum class ResidentRegistrationStatus : std::uint8_t {
  registered,
  not_needed,
  already_exists,
  illegal_permission,
  syscall_table_full,
};

class ResidentRegistry;

class ResidentRegistration {
 private:
  friend class ResidentRegistry;

  const ResidentRegistry* owner_{};
  std::uint64_t token_{};
};

struct ResidentRegistrationResult {
  ResidentRegistrationStatus status{ResidentRegistrationStatus::already_exists};
  std::optional<ResidentRegistration> registration;
};

// LoadCore-compatible resident hash buckets. The registry owns syscall
// reservations and stable copies of ExportLibrary objects, but not the guest
// syscall table, which must outlive it. Bucket traversal is newest-head-first
// and includes hash collisions so the existing linker performs the same
// name/version filtering as firmware. Linking is synchronous so no pointer view
// can survive a registry mutation. Persistent client attachment and the weak
// unlinked queue are not modeled yet, so unregister represents the no-client
// removal path rather than full sceKernelReleaseLibrary behavior.
class ResidentRegistry {
 public:
  explicit ResidentRegistry(GuestSyscallTable* syscall_table = nullptr)
      : syscall_table_(syscall_table) {}
  ~ResidentRegistry();

  ResidentRegistry(const ResidentRegistry&) = delete;
  ResidentRegistry& operator=(const ResidentRegistry&) = delete;
  ResidentRegistry(ResidentRegistry&&) = delete;
  ResidentRegistry& operator=(ResidentRegistry&&) = delete;

  [[nodiscard]] ResidentRegistrationResult register_library(
      const ExportLibrary& library, LibraryPrivilege privilege,
      std::optional<SyscallCountSamples> count_samples = std::nullopt);
  [[nodiscard]] bool unregister(
      const ResidentRegistration& registration) noexcept;
  [[nodiscard]] bool owns(
      const ResidentRegistration& registration) const noexcept;
  [[nodiscard]] FunctionLinkReport link_imports(
      LoadedPrx& importer, std::size_t import_index,
      LibraryPrivilege importer_privilege) const;
  [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }

 private:
  struct Entry {
    ExportLibrary library;
    LibraryPrivilege privilege{LibraryPrivilege::kernel};
    std::optional<GuestSyscallAllocation> syscall_allocation;
    std::size_t bucket{};
    Entry* next{};
    std::uint64_t token{};
  };

  [[nodiscard]] Entry* find_live(
      const ResidentRegistration& registration) noexcept;
  [[nodiscard]] const Entry* find_live(
      const ResidentRegistration& registration) const noexcept;
  void release_syscall(Entry& entry) noexcept;
  [[nodiscard]] std::vector<ResidentLibrary> lookup_bucket(
      std::string_view name) const;

  GuestSyscallTable* syscall_table_{};
  std::array<Entry*, kResidentLibraryHashBuckets> buckets_{};
  std::list<Entry> entries_;
  std::uint64_t next_token_{1U};
};

}  // namespace psprecomp::baremetal
