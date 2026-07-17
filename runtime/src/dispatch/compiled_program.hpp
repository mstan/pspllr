#pragma once

#include "compiled_program.h"
#include "compiled_registry.hpp"

#include <cstdint>
#include <stdexcept>
#include <vector>

namespace psprecomp::dispatch {

enum class ManifestImportErrorKind : std::uint8_t {
  AbiMismatch,
  MalformedProgram,
  MalformedArtifact,
  MalformedEntry,
  InconsistentArtifact,
  RegistryMismatch,
};

class ManifestImportError final : public std::invalid_argument {
 public:
  explicit ManifestImportError(ManifestImportErrorKind kind);

  [[nodiscard]] ManifestImportErrorKind kind() const noexcept;

 private:
  ManifestImportErrorKind kind_;
};

// Copies a versioned generated manifest into registry-owned specifications.
// The manifest is data-only: this importer never receives or stores a host
// callable. Each entry is derived from the same immutable block descriptor
// that generated code passes to psprecomp_compiled_enter.
[[nodiscard]] std::vector<CompiledArtifactSpec>
import_compiled_program_manifest(const PspCompiledProgramManifestV1& manifest);

// Seals a generated manifest to an already-validated selection registry. The
// complete artifact/ID/key set must match exactly before construction
// succeeds. This object retains only opaque integer IDs, never block pointers
// or generated host callables.
class CompiledProgramBinding final {
 public:
  CompiledProgramBinding(const CompiledBlockRegistry& registry,
                         const PspCompiledProgramManifestV1& manifest);

  [[nodiscard]] std::size_t implementation_count() const noexcept;
  [[nodiscard]] bool contains(CompiledImplementationId id) const noexcept;

 private:
  std::vector<CompiledImplementationId> implementation_ids_;
};

}  // namespace psprecomp::dispatch
