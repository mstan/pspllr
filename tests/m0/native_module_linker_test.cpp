#include "module_linker.hpp"

#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace pb = psprecomp::baremetal;
namespace pruntime = psprecomp::runtime;

constexpr std::uint32_t kCallerBase = 0x08802000U;
constexpr std::uint32_t kRelocationStream = kCallerBase + 0x40U;
constexpr std::uint32_t kDataNid = 0x12345678U;
constexpr std::uint32_t kProviderDataAddress = 0x08801234U;
constexpr std::uint32_t kFunctionNid = 0x87654321U;
constexpr std::uint32_t kFunctionTarget = 0x08801234U;

void check(const bool condition, const std::string& message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void put32(std::vector<std::uint8_t>& bytes, const std::size_t offset,
           const std::uint32_t value) {
  check(offset + 4U <= bytes.size(), "test word write escaped the segment");
  bytes[offset] = static_cast<std::uint8_t>(value);
  bytes[offset + 1U] = static_cast<std::uint8_t>(value >> 8U);
  bytes[offset + 2U] = static_cast<std::uint8_t>(value >> 16U);
  bytes[offset + 3U] = static_cast<std::uint8_t>(value >> 24U);
}

std::uint32_t get32(const std::vector<std::uint8_t>& bytes,
                    const std::size_t offset) {
  check(offset + 4U <= bytes.size(), "test word read escaped the segment");
  return static_cast<std::uint32_t>(bytes[offset]) |
         (static_cast<std::uint32_t>(bytes[offset + 1U]) << 8U) |
         (static_cast<std::uint32_t>(bytes[offset + 2U]) << 16U) |
         (static_cast<std::uint32_t>(bytes[offset + 3U]) << 24U);
}

std::uint32_t variable_descriptor(const std::uint32_t target) {
  // The existing LoadCore variable linker encodes the relocation kind in the
  // top six bits and the target word offset in the low 26 bits.
  return (2U << 26U) | ((target >> 2U) & 0x03ffffffU);
}

pb::LoadedPrx make_provider(const std::string& name = "DataProvider",
                            const std::uint16_t version = 0x0100U,
                            const std::uint32_t data_address =
                                kProviderDataAddress) {
  pb::LoadedPrx provider;
  pb::ExportLibrary exports;
  exports.name = name;
  exports.version = version;
  exports.variable_nids = {kDataNid};
  exports.variable_addresses = {data_address};
  const auto data_segment = data_address & 0xffffff00U;
  provider.segments.push_back(
      pb::LoadedSegment{data_segment, std::vector<std::uint8_t>(0x100U),
                        0U, 0U, 0U, std::nullopt});
  provider.exports.push_back(std::move(exports));
  return provider;
}

pb::LoadedPrx make_caller(const std::uint32_t nid = kDataNid,
                          const std::uint16_t version = 0x0100U,
                          const std::uint32_t target = kCallerBase) {
  pb::LoadedPrx caller;
  caller.segments.push_back(
      pb::LoadedSegment{kCallerBase, std::vector<std::uint8_t>(0x100U),
                        0U, 0U, 0U, std::nullopt});
  put32(caller.segments[0].bytes, 0U, 0x10U);
  put32(caller.segments[0].bytes, 0x40U, variable_descriptor(target));
  put32(caller.segments[0].bytes, 0x44U, 0U);

  pb::ImportLibrary imports;
  imports.name = "DataProvider";
  imports.version = version;
  imports.variable_nids = {nid};
  imports.variable_relocation_addresses = {kRelocationStream};
  caller.imports.push_back(std::move(imports));
  return caller;
}

pruntime::NativeModuleInput module(const char* identity, pb::LoadedPrx& image,
                                   const pb::LibraryPrivilege privilege =
                                       pb::LibraryPrivilege::user) {
  return {identity, &image, privilege};
}

void test_data_relocation_and_target_identity() {
  auto provider = make_provider();
  auto caller = make_caller();
  pruntime::NativeModuleLinker linker;
  const auto result = linker.link(
      {module("provider-data", provider), module("caller-data", caller)});
  check(result.committed && result.errors.empty() && result.unresolved.empty(),
        "valid data relocation did not commit cleanly");
  check(result.resolved.size() == 1U && result.resolved[0].location.variable &&
            result.resolved[0].provider_identity == "provider-data" &&
            result.resolved[0].target_address == kProviderDataAddress,
        "data relocation omitted its provider target identity");
  check(get32(caller.segments[0].bytes, 0U) ==
            0x10U + kProviderDataAddress,
        "data relocation did not apply the exported value");
}

void test_function_binding_uses_real_export_target() {
  pb::LoadedPrx provider;
  pb::ExportLibrary exports;
  exports.name = "FunctionProvider";
  exports.version = 0x0100U;
  exports.function_nids = {kFunctionNid};
  exports.function_addresses = {kFunctionTarget};
  provider.segments.push_back(
      pb::LoadedSegment{kFunctionTarget & 0xffffff00U,
                        std::vector<std::uint8_t>(0x100U), 0U, 0x100U,
                        pb::kElfProgramFlagExecutable,
                        std::nullopt});
  provider.exports.push_back(std::move(exports));

  constexpr std::uint32_t kStub = 0x08804020U;
  pb::LoadedPrx caller;
  caller.segments.push_back(
      pb::LoadedSegment{kStub, std::vector<std::uint8_t>(8U),
                        0U, 0U, 0U, std::nullopt});
  put32(caller.segments[0].bytes, 0U, 0xaaaaaaaaU);
  put32(caller.segments[0].bytes, 4U, 0xbbbbbbbbU);
  pb::ImportLibrary imports;
  imports.name = "FunctionProvider";
  imports.version = 0x0100U;
  imports.function_nids = {kFunctionNid};
  imports.function_stubs = kStub;
  caller.imports.push_back(std::move(imports));

  pruntime::NativeModuleLinker linker;
  const auto result = linker.link(
      {module("provider-function", provider), module("caller-function", caller)});
  check(result.committed && result.errors.empty() && result.resolved.size() == 1U &&
            !result.resolved[0].location.variable &&
            result.resolved[0].target_address == kFunctionTarget,
        "function import did not resolve to the provider export");
  check(get32(caller.segments[0].bytes, 0U) ==
                pb::encode_direct_jump(kFunctionTarget) &&
            get32(caller.segments[0].bytes, 4U) == 0xbbbbbbbbU,
        "function linker did not preserve the real delay-slot contract");
}

void test_data_link_commits_with_late_function_trap() {
  auto provider = make_provider();
  auto caller = make_caller();
  caller.imports[0].function_nids = {0xdeadbeefU};
  caller.imports[0].function_stubs = kCallerBase + 0x80U;
  put32(caller.segments[0].bytes, 0x80U, 0xaaaaaaaaU);
  put32(caller.segments[0].bytes, 0x84U, 0xbbbbbbbbU);

  pruntime::NativeModuleLinker linker;
  const auto result = linker.link(
      {module("provider-mixed", provider), module("caller-mixed", caller)});
  check(result.committed && result.errors.empty() &&
            result.resolved.size() == 1U &&
            result.resolved[0].location.variable &&
            result.unresolved.size() == 1U &&
            result.unresolved[0].nid == 0xdeadbeefU,
        "available data was blocked by a missing function import");
  check(get32(caller.segments[0].bytes, 0U) ==
            0x10U + kProviderDataAddress,
        "available data was not linked before the late function trap");
}

void test_missing_function_provider_is_deferred() {
  constexpr std::uint32_t kStubBase = 0x08805000U;
  pb::LoadedPrx caller;
  caller.segments.push_back(
      pb::LoadedSegment{kStubBase, std::vector<std::uint8_t>(8U),
                        0U, 0U, 0U, std::nullopt});
  put32(caller.segments[0].bytes, 0U, 0xaaaaaaaaU);
  put32(caller.segments[0].bytes, 4U, 0xbbbbbbbbU);
  pb::ImportLibrary imports;
  imports.name = "FutureProvider";
  imports.version = 0x0100U;
  imports.function_nids = {0xf00dbabeU};
  imports.function_stubs = kStubBase;
  caller.imports.push_back(std::move(imports));
  const auto before = caller.segments[0].bytes;

  pruntime::NativeModuleLinker linker;
  const auto result = linker.link({module("caller-future", caller)});
  check(result.committed && result.errors.empty() &&
            result.unresolved.size() == 1U &&
            result.unresolved[0].kind ==
                pruntime::ModuleLinkUnresolvedKind::missing_provider,
        "missing function provider blocked staged linking");
  check(caller.segments[0].bytes == before,
        "missing function provider changed the unresolved stub");
}

void test_wrong_nid_and_version_reject_without_mutation() {
  auto provider = make_provider();
  auto wrong_nid = make_caller(kDataNid + 1U);
  const auto nid_before = wrong_nid.segments[0].bytes;
  auto wrong_version = make_caller(kDataNid, 0x0200U);
  const auto version_before = wrong_version.segments[0].bytes;
  pruntime::NativeModuleLinker linker;

  const auto nid_result = linker.link(
      {module("provider-nid", provider), module("caller-nid", wrong_nid)});
  check(!nid_result.committed && !nid_result.errors.empty() &&
            nid_result.errors[0].kind == pruntime::ModuleLinkErrorKind::missing_nid,
        "wrong variable NID was accepted");
  check(wrong_nid.segments[0].bytes == nid_before,
        "wrong variable NID partially mutated the caller");

  const auto version_result = linker.link(
      {module("provider-version", provider),
       module("caller-version", wrong_version)});
  check(!version_result.committed && !version_result.errors.empty() &&
            version_result.errors[0].kind ==
                pruntime::ModuleLinkErrorKind::version_mismatch,
        "newer required version was accepted from an older provider");
  check(wrong_version.segments[0].bytes == version_before,
        "version mismatch partially mutated the caller");
}

void test_unmapped_provider_targets_are_rejected() {
  auto data_provider = make_provider();
  data_provider.exports[0].variable_addresses = {0x09000000U};
  data_provider.segments.clear();
  auto data_caller = make_caller();
  const auto data_before = data_caller.segments[0].bytes;

  pruntime::NativeModuleLinker linker;
  const auto data_result = linker.link(
      {module("unmapped-data-provider", data_provider),
       module("unmapped-data-caller", data_caller)});
  check(!data_result.committed && !data_result.errors.empty() &&
            data_result.errors[0].kind ==
                pruntime::ModuleLinkErrorKind::unmapped_target,
        "unmapped data export target was accepted");
  check(data_caller.segments[0].bytes == data_before,
        "unmapped data target partially mutated the caller");

  pb::LoadedPrx function_provider;
  pb::ExportLibrary function_exports;
  function_exports.name = "UnmappedFunctionProvider";
  function_exports.version = 0x0100U;
  function_exports.function_nids = {kFunctionNid};
  function_exports.function_addresses = {0x09000000U};
  function_provider.exports.push_back(std::move(function_exports));
  constexpr std::uint32_t kFunctionStub = 0x08806000U;
  pb::LoadedPrx function_caller;
  function_caller.segments.push_back(
      pb::LoadedSegment{kFunctionStub, std::vector<std::uint8_t>(8U),
                        0U, 0U, 0U, std::nullopt});
  put32(function_caller.segments[0].bytes, 0U, 0xaaaaaaaaU);
  put32(function_caller.segments[0].bytes, 4U, 0xbbbbbbbbU);
  pb::ImportLibrary function_imports;
  function_imports.name = "UnmappedFunctionProvider";
  function_imports.version = 0x0100U;
  function_imports.function_nids = {kFunctionNid};
  function_imports.function_stubs = kFunctionStub;
  function_caller.imports.push_back(std::move(function_imports));
  const auto function_before = function_caller.segments[0].bytes;

  const auto function_result = linker.link(
      {module("unmapped-function-provider", function_provider),
       module("unmapped-function-caller", function_caller)});
  check(!function_result.committed && !function_result.errors.empty() &&
            function_result.errors[0].kind ==
                pruntime::ModuleLinkErrorKind::unmapped_target,
        "unmapped function export target was accepted");
  check(function_caller.segments[0].bytes == function_before,
        "unmapped function target partially mutated the caller");
}

void test_privilege_conflict_rejects_without_mutation() {
  auto provider = make_provider();
  provider.exports[0].function_nids = {kFunctionNid};
  provider.exports[0].function_addresses = {kFunctionTarget};
  auto caller = make_caller();
  caller.imports[0].variable_nids.clear();
  caller.imports[0].variable_relocation_addresses.clear();
  caller.imports[0].function_nids = {kFunctionNid};
  caller.imports[0].function_stubs = kCallerBase;
  put32(caller.segments[0].bytes, 0U, 0xaaaaaaaaU);
  put32(caller.segments[0].bytes, 4U, 0xbbbbbbbbU);
  const auto before = caller.segments[0].bytes;

  pruntime::NativeModuleLinker linker;
  const auto result = linker.link(
      {module("kernel-provider", provider, pb::LibraryPrivilege::kernel),
       module("user-caller", caller, pb::LibraryPrivilege::user)});
  check(!result.committed && !result.errors.empty() &&
            result.errors[0].kind ==
                pruntime::ModuleLinkErrorKind::privilege_conflict,
        "kernel direct export to user was accepted");
  check(caller.segments[0].bytes == before,
        "privilege conflict partially mutated the caller");
}

void test_invalid_relocation_is_atomic_and_ambiguity_is_rejected() {
  auto provider = make_provider();
  auto valid = make_caller();
  const auto valid_before = valid.segments[0].bytes;
  auto malformed = make_caller(kDataNid, 0x0100U, kCallerBase + 0x1000U);
  const auto malformed_before = malformed.segments[0].bytes;
  pruntime::NativeModuleLinker linker;
  const auto malformed_result = linker.link(
      {module("provider-malformed", provider), module("caller-valid", valid),
       module("caller-malformed", malformed)});
  check(!malformed_result.committed && !malformed_result.errors.empty() &&
            malformed_result.errors[0].kind ==
                pruntime::ModuleLinkErrorKind::invalid_relocation,
        "out-of-image variable relocation was accepted");
  check(malformed.segments[0].bytes == malformed_before,
        "invalid relocation partially mutated the caller");
  check(valid.segments[0].bytes == valid_before,
        "valid earlier import committed before a later relocation rejection");

  auto second_provider =
      make_provider("DataProvider", 0x0100U, 0x08801334U);
  auto ambiguous = make_caller();
  const auto ambiguous_before = ambiguous.segments[0].bytes;
  const auto ambiguous_result = linker.link(
      {module("provider-a", provider), module("provider-b", second_provider),
       module("caller-ambiguous", ambiguous)});
  check(!ambiguous_result.committed && !ambiguous_result.errors.empty() &&
            ambiguous_result.errors[0].kind ==
                pruntime::ModuleLinkErrorKind::ambiguous_provider,
        "ambiguous providers were silently selected");
  check(ambiguous.segments[0].bytes == ambiguous_before,
        "ambiguous provider selection mutated the caller");
}

void test_sysmem_host_import_remains_for_native_services() {
  constexpr std::uint32_t kStubBase = 0x08803000U;
  pb::LoadedPrx caller;
  caller.segments.push_back(
      pb::LoadedSegment{kStubBase, std::vector<std::uint8_t>(0x20U),
                        0U, 0U, 0U, std::nullopt});
  put32(caller.segments[0].bytes, 0U, 0xaaaaaaaaU);
  put32(caller.segments[0].bytes, 4U, 0xbbbbbbbbU);
  pb::ImportLibrary imports;
  imports.name = "SysMemUserForUser";
  imports.function_nids = {0x237dbd4fU};
  imports.function_stubs = kStubBase;
  caller.imports.push_back(std::move(imports));
  const auto before = caller.segments[0].bytes;

  pruntime::NativeModuleLinker linker;
  const auto result = linker.link({module("caller-sysmem", caller)});
  check(result.committed && result.errors.empty() && result.resolved.empty() &&
            result.unresolved.size() == 1U &&
            result.unresolved[0].kind ==
                pruntime::ModuleLinkUnresolvedKind::host_service,
        "SysMem host import was not reported as unresolved");
  check(caller.segments[0].bytes == before,
        "SysMem host import was mutated before NativeServices dispatch");
}

void test_sysmem_variable_import_is_not_a_host_service() {
  auto caller = make_caller();
  caller.imports[0].name = "SysMemUserForUser";
  const auto before = caller.segments[0].bytes;

  pruntime::NativeModuleLinker linker;
  const auto result = linker.link({module("caller-sysmem-data", caller)});
  check(!result.committed && !result.errors.empty() &&
            result.errors[0].kind ==
                pruntime::ModuleLinkErrorKind::missing_provider &&
            result.unresolved.size() == 1U &&
            result.unresolved[0].kind ==
                pruntime::ModuleLinkUnresolvedKind::missing_provider,
        "SysMem variable import was incorrectly deferred to NativeServices");
  check(caller.segments[0].bytes == before,
        "missing SysMem variable provider mutated the caller");
}

}  // namespace

int main() {
  try {
    test_data_relocation_and_target_identity();
    test_function_binding_uses_real_export_target();
    test_data_link_commits_with_late_function_trap();
    test_missing_function_provider_is_deferred();
    test_wrong_nid_and_version_reject_without_mutation();
    test_unmapped_provider_targets_are_rejected();
    test_privilege_conflict_rejects_without_mutation();
    test_invalid_relocation_is_atomic_and_ambiguity_is_rejected();
    test_sysmem_host_import_remains_for_native_services();
    test_sysmem_variable_import_is_not_a_host_service();
  } catch (const std::exception& error) {
    std::cerr << "native module linker test failed: " << error.what() << '\n';
    return 1;
  }
  std::cout << "native module linker tests passed\n";
  return 0;
}
