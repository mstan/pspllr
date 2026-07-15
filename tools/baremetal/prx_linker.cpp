#include "prx_linker.hpp"

#include <algorithm>
#include <limits>
#include <string>

namespace psprecomp::baremetal {
namespace {

constexpr std::uint32_t kNop = 0U;

[[noreturn]] void fail(const std::string& message) { throw FormatError(message); }

void require(bool condition, const std::string& message) {
  if (!condition) {
    fail(message);
  }
}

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
    if (offset <= segment.bytes.size() && size <= segment.bytes.size() - offset) {
      return segment;
    }
  }
  fail("function stub write is outside the importer image");
}

void write_u32(LoadedPrx& image, std::uint32_t address, std::uint32_t value) {
  auto& segment = find_segment(image, address, 4U);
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
  require(!syscall ||
              resident.syscall_indices.size() == library.function_nids.size(),
          "syscall resident lacks an allocated index for every function");
  require(syscall || resident.syscall_indices.empty(),
          "direct resident unexpectedly carries syscall indices");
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

}  // namespace

std::uint32_t encode_direct_jump(std::uint32_t target) noexcept {
  return 0x08000000U | ((target >> 2U) & 0x03ffffffU);
}

std::uint32_t encode_syscall(std::uint32_t index) noexcept {
  return ((index << 6U) | 0x0000000cU) & 0x03ffffffU;
}

FunctionLinkReport link_function_imports(
    LoadedPrx& importer, std::size_t import_index,
    LibraryPrivilege importer_privilege,
    const std::vector<ResidentLibrary>& registered_residents) {
  require(import_index < importer.imports.size(),
          "import library index is out of range");
  const auto& imports = importer.imports[import_index];
  preflight_stubs(importer, imports);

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
      write_u32(importer, stub, kJumpRegisterReturnAddress);
      write_u32(importer, stub + 4U,
                encode_syscall(resident.syscall_indices[position]));
      ++report.syscall_stubs;
    }
    report.resident_index = resident_index;
    return report;
  }

  if ((imports.attributes & kLibraryWeakImport) != 0U &&
      report.status != FunctionLinkStatus::export_cannot_be_linked) {
    mark_unresolved(importer, imports, report);
    report.status = FunctionLinkStatus::weak_unresolved;
  }
  return report;
}

}  // namespace psprecomp::baremetal
