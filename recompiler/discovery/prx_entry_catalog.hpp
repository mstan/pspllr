#pragma once

#include "prx_loader.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace psprecomp::recompiler::discovery {

enum class PrxEntryCore : std::uint8_t {
  Main,
  MediaEngine,
};

enum class PrxEntryProfile : std::uint8_t {
  Main,
  MediaEngine,
};

enum class PrxEntrySource : std::uint8_t {
  ModuleEntry,
  ExportFunction,
};

struct PrxEntryOrigin final {
  PrxEntrySource source{PrxEntrySource::ModuleEntry};
  std::string module_name;
  std::optional<std::string> library_name;
  std::optional<std::uint32_t> nid;
  std::uint16_t library_version{};
  std::uint16_t library_attributes{};
};

struct PrxEntrySegmentEvidence final {
  std::uint32_t runtime_address{};
  std::uint32_t memory_size{};
  std::uint32_t file_size{};
  std::uint32_t flags{};
  std::optional<std::size_t> program_header_index;
};

struct PrxEntry final {
  std::uint32_t pc{};
  PrxEntryCore core{PrxEntryCore::Main};
  PrxEntryProfile profile{PrxEntryProfile::Main};
  PrxEntrySegmentEvidence segment;
  std::vector<PrxEntryOrigin> origins;
};

enum class PrxEntryCatalogStatus : std::uint8_t {
  Success,
  InvalidRequest,
  InvalidImage,
};

struct PrxEntryCatalog final {
  PrxEntryCatalogStatus status{PrxEntryCatalogStatus::InvalidRequest};
  std::vector<PrxEntry> entries;
  std::string diagnostic;

  [[nodiscard]] bool succeeded() const noexcept {
    return status == PrxEntryCatalogStatus::Success;
  }
};

// Produces evidence only. It does not discover control flow, emit code, or
// register compiled entries. Every accepted PC is a non-sentinel module entry
// or export function address backed by one complete aligned instruction in
// exactly one executable, file-backed PT_LOAD.
[[nodiscard]] PrxEntryCatalog catalog_prx_entries(
    const baremetal::LoadedPrx& loaded, PrxEntryCore core,
    PrxEntryProfile profile);

}  // namespace psprecomp::recompiler::discovery
