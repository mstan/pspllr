#pragma once

#include "../../../tools/baremetal/prx_linker.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace psprecomp::runtime {

// A staged module is already loaded and relocated. The linker borrows the
// image; it does not own, execute, or initialize it. An attached LoadedPrx
// keeps using its authoritative LoadedPrxMemory during the commit.
struct NativeModuleInput final {
  std::string identity;
  baremetal::LoadedPrx* image{};
  baremetal::LibraryPrivilege privilege{baremetal::LibraryPrivilege::user};
};

// Explicit host function imports extend the built-in SysMemUserForUser host
// boundary. Host functions are intentionally left in their original guest
// stubs so the NativeServices dispatcher can handle them later. Data imports
// always require a real guest export and relocation target.
struct NativeHostImport final {
  std::string library;
  std::uint32_t nid{};
};

struct ModuleLinkLocation final {
  std::size_t module_index{};
  std::size_t import_index{};
  std::size_t symbol_index{};
  bool variable{};
};

enum class ModuleLinkUnresolvedKind : std::uint8_t {
  host_service,
  missing_provider,
};

enum class ModuleLinkErrorKind : std::uint8_t {
  invalid_input,
  ambiguous_provider,
  missing_provider,
  missing_nid,
  version_mismatch,
  privilege_conflict,
  invalid_relocation,
  unsupported_syscall_export,
  unmapped_target,
};

struct ModuleLinkResolved final {
  ModuleLinkLocation location;
  std::string library;
  std::uint32_t nid{};
  std::string provider_identity;
  std::uint16_t provider_version{};
  std::string target_owner_identity;
  std::uint32_t target_address{};
};

struct ModuleLinkUnresolved final {
  ModuleLinkLocation location;
  std::string library;
  std::uint32_t nid{};
  ModuleLinkUnresolvedKind kind{ModuleLinkUnresolvedKind::missing_provider};
  std::string detail;
};

struct ModuleLinkError final {
  ModuleLinkLocation location;
  std::string library;
  std::uint32_t nid{};
  ModuleLinkErrorKind kind{ModuleLinkErrorKind::invalid_input};
  std::string detail;
};

struct NativeModuleLinkResult final {
  bool committed{};
  std::vector<ModuleLinkResolved> resolved;
  std::vector<ModuleLinkUnresolved> unresolved;
  std::vector<ModuleLinkError> errors;
};

class NativeModuleLinker final {
 public:
  // Resolves all non-host imports against the supplied loaded modules and
  // commits function-stub and variable relocations only after every required
  // import has passed structural, version, privilege, and relocation
  // preflight. Missing function imports remain reported unresolved so the
  // staged caller can trap them later; missing variable imports reject the
  // batch. Validation failures leave offline image bytes untouched. A caller
  // using an attached memory backend owns any write-failure rollback policy.
  [[nodiscard]] NativeModuleLinkResult link(
      const std::vector<NativeModuleInput>& modules,
      const std::vector<NativeHostImport>& host_imports = {}) const;
};

}  // namespace psprecomp::runtime
