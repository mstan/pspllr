#pragma once

#include "compiled_program.h"
#include "compiled_registry.hpp"

#include <cstdint>
#include <stdexcept>
#include <vector>

namespace psprecomp::dispatch {

struct CompiledSuccessorSpec final {
  CompiledImplementationId source_implementation_id{};
  CompiledImplementationId target_implementation_id{};
};

enum class SuccessorManifestImportErrorKind : std::uint8_t {
  AbiMismatch,
  MalformedManifest,
  MalformedEntry,
  NoncanonicalBindings,
};

class SuccessorManifestImportError final : public std::invalid_argument {
 public:
  explicit SuccessorManifestImportError(
      SuccessorManifestImportErrorKind kind);

  [[nodiscard]] SuccessorManifestImportErrorKind kind() const noexcept;

 private:
  SuccessorManifestImportErrorKind kind_;
};

// Deep-copies a versioned, data-only generated successor manifest. Empty
// manifests are canonical only with a null binding pointer; nonempty manifests
// require nonzero IDs, zero reserved fields, and strict source/target order.
[[nodiscard]] std::vector<CompiledSuccessorSpec>
import_compiled_successor_manifest(
    const PspCompiledSuccessorManifestV1& manifest);

enum class SuccessorBuildErrorKind : std::uint8_t {
  MissingSource,
  MissingTarget,
  CrossCore,
  ArtifactMismatch,
  DuplicateBinding,
};

class SuccessorBuildError final : public std::invalid_argument {
 public:
  SuccessorBuildError(SuccessorBuildErrorKind kind,
                      CompiledImplementationId source,
                      CompiledImplementationId target);

  [[nodiscard]] SuccessorBuildErrorKind kind() const noexcept;
  [[nodiscard]] CompiledImplementationId source() const noexcept;
  [[nodiscard]] CompiledImplementationId target() const noexcept;

 private:
  SuccessorBuildErrorKind kind_;
  CompiledImplementationId source_{};
  CompiledImplementationId target_{};
};

enum class CompiledSuccessorStatus : std::uint8_t {
  Bound,
  NoBinding,
  InvalidCpuState,
  SourceProvenanceMismatch,
};

// Seals static successor edges to one immutable registry. A successful bind
// recognizes the exact source implementation and resulting target entry
// frontier, then replaces only CpuState::provenance with the registry-owned
// target artifact identity. No PC, register, timing, or control-frontier state
// is changed. Missing exits are safe fallback misses and never mutate state.
class CompiledSuccessorBindings final {
 public:
  CompiledSuccessorBindings(
      const CompiledBlockRegistry& registry,
      std::vector<CompiledSuccessorSpec> bindings);

  CompiledSuccessorBindings(const CompiledSuccessorBindings&) = delete;
  CompiledSuccessorBindings& operator=(const CompiledSuccessorBindings&) =
      delete;
  CompiledSuccessorBindings(CompiledSuccessorBindings&&) = delete;
  CompiledSuccessorBindings& operator=(CompiledSuccessorBindings&&) = delete;

  [[nodiscard]] CompiledSuccessorStatus bind(
      CompiledImplementationId source_implementation_id,
      cpu::CpuState& state) const noexcept;
  [[nodiscard]] std::size_t binding_count() const noexcept;

 private:
  struct Binding final {
    CompiledImplementationId source_implementation_id{};
    CompiledEntrySpec target_entry;
    cpu::CoreId core{cpu::CoreId::Main};
    cpu::ExecutionProvenance source_provenance;
    cpu::ExecutionProvenance target_provenance;
  };

  std::vector<Binding> bindings_;
};

}  // namespace psprecomp::dispatch
