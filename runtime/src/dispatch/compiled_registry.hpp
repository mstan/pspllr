#pragma once

#include "cpu_state.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace psprecomp::dispatch {

using CompiledImplementationId = std::uint32_t;

struct GuestCodeSpan final {
  std::uint32_t begin{};
  std::uint32_t end{};
};

struct CompiledEntrySpec final {
  CompiledImplementationId implementation_id{};
  std::uint32_t pc{};
  std::uint32_t next_pc{};
  std::uint32_t delay_slot_owner_pc{};
  bool in_delay_slot{};
};

// Entries in one artifact are explicit aliases of the same generated body and
// may therefore enter overlapping guest code. Distinct artifacts may not own
// overlapping code for the same profile and exact provenance identity.
struct CompiledArtifactSpec final {
  std::string artifact_id;
  cpu::CoreId core{cpu::CoreId::Main};
  cpu::ExecutionProvenance provenance;
  std::vector<GuestCodeSpan> code_spans;
  std::vector<CompiledEntrySpec> entries;
};

enum class RegistryBuildErrorKind : std::uint8_t {
  InvalidArtifactId,
  DuplicateArtifactId,
  InvalidCore,
  MissingCodeSpan,
  InvalidCodeSpan,
  OverlappingCodeSpan,
  MissingEntry,
  InvalidImplementationId,
  DuplicateImplementationId,
  InvalidEntryFrontier,
  EntryOutsideArtifact,
  DuplicateRoute,
  OverlappingArtifact,
};

class RegistryBuildError final : public std::invalid_argument {
 public:
  RegistryBuildError(RegistryBuildErrorKind kind, std::string artifact_id,
                     CompiledImplementationId implementation_id = 0U);

  [[nodiscard]] RegistryBuildErrorKind kind() const noexcept;
  [[nodiscard]] const std::string& artifact_id() const noexcept;
  [[nodiscard]] CompiledImplementationId implementation_id() const noexcept;

 private:
  RegistryBuildErrorKind kind_;
  std::string artifact_id_;
  CompiledImplementationId implementation_id_{};
};

enum class CompiledSelectionStatus : std::uint8_t {
  Found,
  NoEntry,
  InvalidCpuState,
  ProfileMismatch,
  ProvenanceMismatch,
  DelayFrontierMismatch,
  Ambiguous,
};

struct CompiledSelection final {
  CompiledSelectionStatus status{CompiledSelectionStatus::NoEntry};
  CompiledImplementationId implementation_id{};

  [[nodiscard]] bool found() const noexcept {
    return status == CompiledSelectionStatus::Found;
  }
};

// Construction deep-copies and deterministically sorts all supplied data, then
// validates the complete registry atomically. Selection is allocation-free and
// consults only the authoritative CpuState; generated function addresses are
// never stored in this type.
class CompiledBlockRegistry final {
 public:
  explicit CompiledBlockRegistry(
      std::vector<CompiledArtifactSpec> artifacts);

  CompiledBlockRegistry(const CompiledBlockRegistry&) = delete;
  CompiledBlockRegistry& operator=(const CompiledBlockRegistry&) = delete;
  CompiledBlockRegistry(CompiledBlockRegistry&&) = delete;
  CompiledBlockRegistry& operator=(CompiledBlockRegistry&&) = delete;

  [[nodiscard]] CompiledSelection select(
      const cpu::CpuState& state) const noexcept;

  [[nodiscard]] std::size_t artifact_count() const noexcept;
  [[nodiscard]] std::size_t entry_count() const noexcept;
  [[nodiscard]] const CompiledArtifactSpec* artifact_at(
      std::size_t index) const noexcept;

 private:
  struct Route final {
    std::size_t artifact_index{};
    CompiledEntrySpec entry;
  };

  std::vector<CompiledArtifactSpec> artifacts_;
  std::vector<Route> routes_;
};

}  // namespace psprecomp::dispatch
