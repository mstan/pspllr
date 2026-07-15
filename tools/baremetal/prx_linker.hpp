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

enum class LibraryPrivilege : std::uint8_t {
  kernel,
  user,
};

// A syscall-export resident library receives these indices from guest
// LoadCore's syscall-table allocator. This linker consumes the assignments; it
// never invents host HLE handlers or a substitute NID table.
struct ResidentLibrary {
  const ExportLibrary* library{};
  LibraryPrivilege privilege{LibraryPrivilege::kernel};
  std::vector<std::uint32_t> syscall_indices;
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

[[nodiscard]] std::uint32_t encode_direct_jump(std::uint32_t target) noexcept;
[[nodiscard]] std::uint32_t encode_syscall(std::uint32_t index) noexcept;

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
// Syscall-export residents must carry one preallocated guest syscall index per
// exported function. Variable relocation lists are reported but not applied.
[[nodiscard]] FunctionLinkReport link_function_imports(
    LoadedPrx& importer, std::size_t import_index,
    LibraryPrivilege importer_privilege,
    const std::vector<ResidentLibrary>& registered_residents);

}  // namespace psprecomp::baremetal
