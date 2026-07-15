#pragma once

#include "prx_linker.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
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

enum class FunctionClientRegistrationStatus : std::uint8_t {
  linked,
  weak_queued,
  already_tracked,
  rejected,
};

enum class ResidentReleaseStatus : std::uint8_t {
  released,
  in_use,
  not_found,
};

// Exact LoadCore callback slots, before the boot-time static implementations
// are replaced by their runtime/dynamic implementations. A runtime adapter is
// responsible for lowering these semantic calls to its cache/translation
// state; the registry itself neither owns nor separately mirrors guest memory.
enum class LoadCoreCacheUpdateKind : std::uint8_t {
  all,
  data_all,
  range,
  data_range,
};

struct LoadCoreCacheUpdate {
  LoadCoreCacheUpdateKind kind{LoadCoreCacheUpdateKind::all};
  std::uint32_t address{};
  std::uint32_t size{};
};

class LoadCoreCacheUpdateSink {
 public:
  virtual ~LoadCoreCacheUpdateSink() = default;

  // Firmware's callback slots return void. Implementations must therefore be
  // nonthrowing semantic adapters, not fallible observers or diagnostics, and
  // must not reenter the registry while an update is in progress.
  virtual void update(LoadCoreCacheUpdate event) noexcept = 0;
  // Runtime sinks that lower callbacks against an authoritative LoadedPrx
  // memory expose that exact owner. Offline semantic recorders return null.
  [[nodiscard]] virtual const LoadedPrxMemory* memory_owner() const noexcept {
    return nullptr;
  }
};

class ResidentRegistry;

class ResidentRegistration {
 private:
  friend class ResidentRegistry;

  const ResidentRegistry* owner_{};
  std::uint64_t token_{};
};

class FunctionClientRegistration {
 private:
  friend class ResidentRegistry;

  const ResidentRegistry* owner_{};
  std::uint64_t token_{};
};

struct ResidentRegistrationResult {
  ResidentRegistrationStatus status{ResidentRegistrationStatus::already_exists};
  std::optional<ResidentRegistration> registration;
};

struct FunctionClientRegistrationResult {
  FunctionClientRegistrationStatus status{
      FunctionClientRegistrationStatus::rejected};
  FunctionLinkReport report;
  std::optional<FunctionClientRegistration> registration;
  VariableRelocationReport variable_report;
};

// LoadCore-compatible resident hash buckets. The registry owns syscall
// reservations and stable copies of ExportLibrary objects, but not the guest
// syscall table, which must outlive it. Bucket traversal is newest-head-first
// and includes hash collisions so the existing linker performs the same
// name/version filtering as firmware. Linking is synchronous so no pointer view
// can survive a registry mutation. Durable function clients use shared importer
// ownership plus immutable import-metadata snapshots, exact guest entry-table
// identity, intrusive resident/weak-queue chains, and generation-tagged
// handles. Cache callback invocations are synchronous and the optional sink is
// owned by the registry. An optional owned Count source is sampled only after
// syscall admission; explicit samples remain an offline/restored-state
// override. Variable mutations use preflighted LoadCore programs
// and target the importer's authoritative LoadedPrx memory, whether offline
// vectors or an attached runtime MachineMemory adapter.
class ResidentRegistry {
 public:
  explicit ResidentRegistry(
      GuestSyscallTable* syscall_table = nullptr,
      std::shared_ptr<LoadCoreCacheUpdateSink> cache_updates = {},
      std::shared_ptr<LoadCoreCountSource> count_source = {})
      : syscall_table_(syscall_table),
        cache_updates_(std::move(cache_updates)),
        count_source_(std::move(count_source)) {}
  ~ResidentRegistry();

  ResidentRegistry(const ResidentRegistry&) = delete;
  ResidentRegistry& operator=(const ResidentRegistry&) = delete;
  ResidentRegistry(ResidentRegistry&&) = delete;
  ResidentRegistry& operator=(ResidentRegistry&&) = delete;

  [[nodiscard]] ResidentRegistrationResult register_library(
      const ExportLibrary& library, LibraryPrivilege privilege,
      std::optional<SyscallCountSamples> count_samples = std::nullopt);
  // Convenience alias for release()==released. Like firmware release, a false
  // result may already have detached every weak client before finding a strong
  // client and reporting in-use.
  [[nodiscard]] bool unregister(
      const ResidentRegistration& registration);
  [[nodiscard]] bool owns(
      const ResidentRegistration& registration) const noexcept;
  [[nodiscard]] bool can_release(
      const ResidentRegistration& registration) const noexcept;
  [[nodiscard]] ResidentReleaseStatus release(
      const ResidentRegistration& registration);

  [[nodiscard]] FunctionClientRegistrationResult link_client(
      std::shared_ptr<LoadedPrx> importer, std::size_t import_index,
      LibraryPrivilege importer_privilege);
  [[nodiscard]] bool unlink_client(
      const FunctionClientRegistration& registration);
  [[nodiscard]] bool owns(
      const FunctionClientRegistration& registration) const noexcept;
  [[nodiscard]] FunctionLinkReport link_imports(
      LoadedPrx& importer, std::size_t import_index,
      LibraryPrivilege importer_privilege) const;
  [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }
  [[nodiscard]] std::size_t client_count() const noexcept {
    return clients_.size();
  }
  [[nodiscard]] std::size_t queued_client_count() const noexcept;
  [[nodiscard]] std::size_t orphaned_client_count() const noexcept;

 private:
  struct Client;

  struct Entry {
    ExportLibrary library;
    LibraryPrivilege privilege{LibraryPrivilege::kernel};
    std::optional<GuestSyscallAllocation> syscall_allocation;
    std::size_t bucket{};
    Entry* next{};
    Client* clients_head{};
    std::uint64_t token{};
  };

  struct Client {
    std::shared_ptr<LoadedPrx> importer;
    std::size_t import_index{};
    std::uint32_t entry_identity{};
    ImportLibrary import_snapshot;
    LibraryPrivilege privilege{LibraryPrivilege::kernel};
    std::string name;
    bool weak{};
    // Firmware preserves this bit during upgrade migration, but real 6.61 has
    // no ordinary producer for it. Normal registration therefore leaves it
    // false; a future restored-state path may populate it.
    bool exclusive{};
    Entry* resident{};
    bool queued{};
    Client* next{};
    std::uint64_t token{};
    FunctionLinkReport last_report;
    VariableRelocationReport last_variable_report;
  };

  [[nodiscard]] Entry* find_live(
      const ResidentRegistration& registration) noexcept;
  [[nodiscard]] const Entry* find_live(
      const ResidentRegistration& registration) const noexcept;
  [[nodiscard]] Client* find_live(
      const FunctionClientRegistration& registration) noexcept;
  [[nodiscard]] const Client* find_live(
      const FunctionClientRegistration& registration) const noexcept;
  void release_syscall(Entry& entry) noexcept;
  void validate_client(const Client& client) const;
  void validate_memory_binding(const LoadedPrx& importer) const;
  void detach_client(Client& client) noexcept;
  void attach_client(Client& client, Entry& resident) noexcept;
  void queue_client(Client& client) noexcept;
  void emit_cache_update(const ImportLibrary& imports,
                         LoadCoreCacheUpdateKind kind) const noexcept;
  void reject_callback_reentry() const;
  [[nodiscard]] std::vector<ResidentLibrary> lookup_bucket(
      std::string_view name) const;

  GuestSyscallTable* syscall_table_{};
  std::shared_ptr<LoadCoreCacheUpdateSink> cache_updates_;
  std::shared_ptr<LoadCoreCountSource> count_source_;
  std::array<Entry*, kResidentLibraryHashBuckets> buckets_{};
  std::list<Entry> entries_;
  std::list<Client> clients_;
  Client* unlinked_head_{};
  std::uint64_t next_resident_token_{1U};
  std::uint64_t next_client_token_{1U};
  mutable bool cache_update_active_{};
  mutable bool count_read_active_{};
};

}  // namespace psprecomp::baremetal
