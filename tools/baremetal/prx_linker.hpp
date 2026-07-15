#pragma once

#include "prx_loader.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace psprecomp::baremetal {

constexpr std::uint16_t kLibraryAutoExport = 0x0001U;
constexpr std::uint16_t kLibraryWeakExport = 0x0002U;
constexpr std::uint16_t kLibraryNoLinkExport = 0x0004U;
constexpr std::uint16_t kLibraryWeakImport = 0x0008U;
constexpr std::uint16_t kLibrarySyscallExport = 0x4000U;
constexpr std::uint16_t kLibrarySystem = 0x8000U;

constexpr std::uint32_t kJumpRegisterReturnAddress = 0x03e00008U;
constexpr std::uint32_t kSyscallNotLinked = 0x0000054cU;
constexpr std::size_t kGuestSyscallTableEntries = 4096U;

struct LoadCoreBootSeedInputs {
  std::uint32_t reboot_a3{};
  std::uint32_t reboot_count{};
};

// Locked reboot preserves its entry a3, adds one live COP0 Count sample with
// 32-bit wrap, and passes the result to LoadCore through SysMemThreadConfig.
// The caller must supply both upstream values; this helper does not invent a
// cold-boot IPL value or a Count clock.
[[nodiscard]] constexpr std::uint32_t loadcore_boot_random(
    const LoadCoreBootSeedInputs inputs) noexcept {
  return inputs.reboot_a3 + inputs.reboot_count;
}

[[nodiscard]] constexpr std::uint32_t loadcore_syscall_seed(
    const LoadCoreBootSeedInputs inputs) noexcept {
  return 0x2000U + (loadcore_boot_random(inputs) & 0x01ffU);
}

class LoadCoreCountSource {
 public:
  virtual ~LoadCoreCountSource() = default;
  // Architectural Count reads cannot fail. Implementations must not reenter
  // the consuming table or registry; both reject such mutation defensively.
  [[nodiscard]] virtual std::uint32_t read_count() noexcept = 0;
};

enum class LibraryPrivilege : std::uint8_t {
  kernel,
  user,
};

class GuestSyscallTable;

// One live LoadCore reservation. The public layout facts are useful to the
// resident registry and executable-specification tests; the private token
// prevents a released or fabricated reservation from authorizing a link.
class GuestSyscallAllocation {
 public:
  [[nodiscard]] std::uint32_t relative_start() const noexcept {
    return relative_start_;
  }
  [[nodiscard]] std::uint32_t reserved_entries() const noexcept {
    return reserved_entries_;
  }
  [[nodiscard]] std::uint32_t extra_entries() const noexcept {
    return extra_entries_;
  }
  [[nodiscard]] std::uint32_t rotation() const noexcept { return rotation_; }
  [[nodiscard]] const std::vector<std::uint32_t>& function_indices() const
      noexcept {
    return function_indices_;
  }

 private:
  friend class GuestSyscallTable;

  std::uint32_t relative_start_{};
  std::uint32_t reserved_entries_{};
  std::uint32_t extra_entries_{};
  std::uint32_t rotation_{};
  std::vector<std::uint32_t> function_indices_;
  std::vector<std::uint32_t> masked_function_targets_;
  const GuestSyscallTable* owner_{};
  std::uint64_t token_{};
};

// Stateful model of LoadCore's 4096-entry guest syscall table. Runtime callers
// provide one live Count source; deterministic tooling may provide the two
// samples explicitly. The first read chooses 1..4 padding slots and the second
// rotates function placement. Allocation is first-fit and release coalesces
// adjacent free ranges without clearing their old table contents.
class GuestSyscallTable {
 public:
  // Explicit seeds are for restored state and isolated executable specs.
  GuestSyscallTable(std::uint32_t logical_seed,
                    std::uint32_t undefined_target,
                    std::uint32_t poison_target);
  // Boot orchestration must preserve both upstream seed producers.
  GuestSyscallTable(LoadCoreBootSeedInputs boot_inputs,
                    std::uint32_t undefined_target,
                    std::uint32_t poison_target);

  GuestSyscallTable(const GuestSyscallTable&) = delete;
  GuestSyscallTable& operator=(const GuestSyscallTable&) = delete;
  GuestSyscallTable(GuestSyscallTable&&) = delete;
  GuestSyscallTable& operator=(GuestSyscallTable&&) = delete;

  [[nodiscard]] std::optional<GuestSyscallAllocation> allocate(
      const std::vector<std::uint32_t>& function_targets,
      std::uint32_t padding_count_sample,
      std::uint32_t rotation_count_sample);
  [[nodiscard]] std::optional<GuestSyscallAllocation> allocate(
      const std::vector<std::uint32_t>& function_targets,
      LoadCoreCountSource& count_source);
  [[nodiscard]] bool release(const GuestSyscallAllocation& allocation);

  [[nodiscard]] std::uint32_t logical_seed() const noexcept {
    return logical_seed_;
  }
  [[nodiscard]] std::uint32_t byte_seed() const noexcept {
    return logical_seed_ << 2U;
  }
  [[nodiscard]] std::uint32_t target(std::uint32_t logical_index) const;
  [[nodiscard]] bool owns(const GuestSyscallAllocation& allocation) const
      noexcept;
  [[nodiscard]] bool owns_function(
      const GuestSyscallAllocation& allocation,
      std::size_t function_position,
      std::uint32_t expected_target) const noexcept;
  void unmask_function(const GuestSyscallAllocation& allocation,
                       std::size_t function_position);

 private:
  struct Range {
    std::uint32_t start{};
    std::uint32_t count{};
    bool in_use{};
    std::uint64_t token{};
  };

  [[nodiscard]] const Range* find_live(
      const GuestSyscallAllocation& allocation) const noexcept;
  [[nodiscard]] std::optional<GuestSyscallAllocation> allocate_impl(
      const std::vector<std::uint32_t>& function_targets,
      std::uint32_t padding_count_sample,
      std::uint32_t rotation_count_sample,
      LoadCoreCountSource* live_count_source);

  std::uint32_t logical_seed_{};
  std::uint32_t poison_target_{};
  std::vector<std::uint32_t> slots_;
  std::vector<Range> ranges_;
  std::uint64_t next_token_{1U};
  bool allocation_active_{};
};

// A syscall-export resident library references a live reservation in the
// guest table. The linker consumes and unmasks that guest assignment; it never
// invents host HLE handlers or a substitute NID table.
struct ResidentLibrary {
  const ExportLibrary* library{};
  LibraryPrivilege privilege{LibraryPrivilege::kernel};
  GuestSyscallTable* syscall_table{};
  const GuestSyscallAllocation* syscall_allocation{};
};

enum class FunctionLinkStatus : std::uint8_t {
  linked,
  weak_unresolved,
  library_not_found,
  export_cannot_be_linked,
  kernel_direct_export_to_user,
  kernel_syscall_export_to_kernel,
  user_export_to_kernel,
};

struct FunctionLinkReport {
  FunctionLinkStatus status{FunctionLinkStatus::library_not_found};
  std::optional<std::size_t> resident_index;
  std::size_t direct_stubs{};
  std::size_t syscall_stubs{};
  std::size_t unresolved_stubs{};
  // Function binding deliberately does not interpret variable relocation
  // lists. A later variable-link pass must consume these entries.
  std::size_t pending_variable_stubs{};
};

enum class VariableRelocationMode : std::uint8_t {
  link,
  unlink,
};

enum class VariableRelocationStatus : std::uint8_t {
  no_variables,
  skipped_syscall_export,
  applied,
  insufficient_resident_variables,
  null_variable_table,
  missing_variable_nid,
  illegal_user_relocation_stream,
};

struct VariableRelocationReport {
  VariableRelocationStatus status{VariableRelocationStatus::no_variables};
  std::size_t variable_stubs{};
  std::size_t target_writes{};
};

class PreparedVariableRelocations {
 public:
  [[nodiscard]] VariableRelocationStatus status() const noexcept {
    return report_.status;
  }
  [[nodiscard]] const VariableRelocationReport& report() const noexcept {
    return report_;
  }

 private:
  friend PreparedVariableRelocations prepare_variable_relocations(
      LoadedPrx&, std::size_t, const ResidentLibrary&, LibraryPrivilege,
      VariableRelocationMode);
  friend VariableRelocationReport apply_prepared_variable_relocations(
      LoadedPrx&, const PreparedVariableRelocations&);

  enum class OperationKind : std::uint8_t {
    word32,
    low16,
    high16_group,
  };
  struct Operation {
    OperationKind kind{OperationKind::word32};
    std::vector<std::uint32_t> targets;
    std::uint32_t following_target{};
    std::uint32_t exported_value{};
  };

  VariableRelocationMode mode_{VariableRelocationMode::link};
  VariableRelocationReport report_;
  std::vector<Operation> operations_;
};

[[nodiscard]] std::uint32_t encode_direct_jump(std::uint32_t target) noexcept;
[[nodiscard]] std::uint32_t encode_syscall(std::uint32_t index) noexcept;

// CopyLibStub rejects parsed user import records whose durable table pointers
// enter the signed kernel half before it allocates or mutates a client.
void validate_import_record_privilege(const ImportLibrary& imports,
                                      LibraryPrivilege importer_privilege);

// Firmware-internal client lifecycle primitives. Registration retry and weak
// version migration select a resident first and then bind without repeating
// normal name/version/NOLINK/privilege selection. Call preflight for every
// client in a multi-client transaction before invoking a mutating primitive.
void preflight_function_imports(LoadedPrx& importer, std::size_t import_index,
                                const ResidentLibrary& resident);
[[nodiscard]] FunctionLinkReport bind_function_imports_to_resident(
    LoadedPrx& importer, std::size_t import_index,
    const ResidentLibrary& resident);
// Requires a successful preflight for this exact importer/import/resident and
// no intervening mutation. Used to make multi-client registration commits
// non-throwing after every rejection has been checked.
[[nodiscard]] FunctionLinkReport
bind_preflighted_function_imports_to_resident(
    LoadedPrx& importer, std::size_t import_index,
    const ResidentLibrary& resident) noexcept;
void mark_function_imports_unresolved(LoadedPrx& importer,
                                      std::size_t import_index);
void unlink_function_imports(LoadedPrx& importer, std::size_t import_index);

// LoadCore variable relocation is a soft sub-operation of function-client
// binding: count/NID/user-stream failures attach the client without variable
// writes. Structural host-image failures throw during preparation before any
// mutation. Applying an exact prepared plan performs no allocations; callers
// must keep the preflighted LoadedPrx segment topology stable through commit.
[[nodiscard]] PreparedVariableRelocations prepare_variable_relocations(
    LoadedPrx& importer, std::size_t import_index,
    const ResidentLibrary& resident, LibraryPrivilege importer_privilege,
    VariableRelocationMode mode);
[[nodiscard]] VariableRelocationReport apply_prepared_variable_relocations(
    LoadedPrx& importer,
    const PreparedVariableRelocations& prepared);

// Performs LoadCore's normal resident selection without touching guest stubs.
// The returned resident index is therefore suitable for exact resident-local
// duplicate-client checks before a durable client is allocated.
[[nodiscard]] FunctionLinkReport select_function_resident(
    const ImportLibrary& imports, LibraryPrivilege importer_privilege,
    const std::vector<ResidentLibrary>& registered_residents);

// Mirrors LoadCore's internally consistent resident-library selection and
// function-stub writes for one import table. Residents are supplied in exact
// LoadCore lookup order: newest hash-bucket head first, not chronological
// registration order. AUTO_EXPORT controls ModuleMgr registration; LoadCore
// clears it in the copied resident control block before lookup (one public
// decompilation misses that normalization and appears to invert the test).
// Fatal selection failures do not mutate the image. Accepted weak unresolved
// imports become SYSCALL_NOT_LINKED/NOP. Direct links preserve
// the existing delay-slot word, matching firmware rather than its comment.
//
// Syscall-export residents must carry one live guest allocation with one index
// per exported function. Variable relocation lists are reported but not
// applied.
[[nodiscard]] FunctionLinkReport link_function_imports(
    LoadedPrx& importer, std::size_t import_index,
    LibraryPrivilege importer_privilege,
    const std::vector<ResidentLibrary>& registered_residents);

}  // namespace psprecomp::baremetal
