#include "compiled_successors.hpp"

#include <algorithm>
#include <limits>
#include <string>
#include <tuple>
#include <utility>

namespace psprecomp::dispatch {
namespace {

const char* error_name(
    const SuccessorManifestImportErrorKind kind) noexcept {
  switch (kind) {
    case SuccessorManifestImportErrorKind::AbiMismatch:
      return "compiled successor manifest ABI mismatch";
    case SuccessorManifestImportErrorKind::MalformedManifest:
      return "malformed compiled successor manifest";
    case SuccessorManifestImportErrorKind::MalformedEntry:
      return "malformed compiled successor manifest entry";
    case SuccessorManifestImportErrorKind::NoncanonicalBindings:
      return "compiled successor manifest bindings are noncanonical";
  }
  return "unknown compiled successor manifest import error";
}

const char* error_name(const SuccessorBuildErrorKind kind) noexcept {
  switch (kind) {
    case SuccessorBuildErrorKind::MissingSource:
      return "compiled successor source is absent from the registry";
    case SuccessorBuildErrorKind::MissingTarget:
      return "compiled successor target is absent from the registry";
    case SuccessorBuildErrorKind::CrossCore:
      return "compiled successor crosses CPU profiles";
    case SuccessorBuildErrorKind::ArtifactMismatch:
      return "compiled successor crosses immutable artifact evidence";
    case SuccessorBuildErrorKind::DuplicateBinding:
      return "compiled successor duplicates one source exit frontier";
  }
  return "unknown compiled successor build error";
}

bool same_provenance(const cpu::ExecutionProvenance& left,
                     const cpu::ExecutionProvenance& right) noexcept {
  return left.module == right.module && left.segment == right.segment &&
         left.edge == right.edge &&
         left.post_relocation_digest == right.post_relocation_digest &&
         left.last_executable_writer == right.last_executable_writer &&
         left.instruction_visibility_epoch ==
             right.instruction_visibility_epoch;
}

bool same_artifact_generation(
    const cpu::ExecutionProvenance& left,
    const cpu::ExecutionProvenance& right) noexcept {
  return left.module == right.module &&
         left.post_relocation_digest == right.post_relocation_digest &&
         left.last_executable_writer == right.last_executable_writer &&
         left.instruction_visibility_epoch ==
             right.instruction_visibility_epoch;
}

bool same_frontier(const CompiledEntrySpec& entry,
                   const cpu::CpuState& state) noexcept {
  return entry.pc == state.pc && entry.next_pc == state.next_pc &&
         entry.delay_slot_owner_pc == state.delay_slot_owner_pc &&
         entry.in_delay_slot == state.in_delay_slot;
}

bool coherent_frontier(const cpu::CpuState& state) noexcept {
  if ((state.pc & 3U) != 0U) return false;
  if (!state.in_delay_slot) {
    return state.pc <= std::numeric_limits<std::uint32_t>::max() - 4U &&
           state.next_pc == state.pc + 4U &&
           state.delay_slot_owner_pc == 0U;
  }
  return (state.delay_slot_owner_pc & 3U) == 0U &&
         state.delay_slot_owner_pc <=
             std::numeric_limits<std::uint32_t>::max() - 4U &&
         state.pc == state.delay_slot_owner_pc + 4U;
}

struct ImplementationView final {
  const CompiledArtifactSpec* artifact{};
  const CompiledEntrySpec* entry{};
};

ImplementationView find_implementation(
    const CompiledBlockRegistry& registry,
    const CompiledImplementationId implementation_id) noexcept {
  for (std::size_t artifact_index = 0U;
       artifact_index < registry.artifact_count(); ++artifact_index) {
    const auto* artifact = registry.artifact_at(artifact_index);
    if (artifact == nullptr) continue;
    for (const auto& entry : artifact->entries) {
      if (entry.implementation_id == implementation_id) {
        return {artifact, &entry};
      }
    }
  }
  return {};
}

}  // namespace

SuccessorManifestImportError::SuccessorManifestImportError(
    const SuccessorManifestImportErrorKind kind)
    : std::invalid_argument(error_name(kind)), kind_(kind) {}

SuccessorManifestImportErrorKind
SuccessorManifestImportError::kind() const noexcept {
  return kind_;
}

std::vector<CompiledSuccessorSpec>
import_compiled_successor_manifest(
    const PspCompiledSuccessorManifestV1& manifest) {
  if (manifest.abi_version !=
          PSPRECOMP_COMPILED_SUCCESSOR_ABI_VERSION ||
      manifest.struct_size != sizeof(PspCompiledSuccessorManifestV1)) {
    throw SuccessorManifestImportError(
        SuccessorManifestImportErrorKind::AbiMismatch);
  }
  if (manifest.reserved != 0U ||
      (manifest.binding_count == 0U) != (manifest.bindings == nullptr)) {
    throw SuccessorManifestImportError(
        SuccessorManifestImportErrorKind::MalformedManifest);
  }

  std::vector<CompiledSuccessorSpec> bindings;
  bindings.reserve(manifest.binding_count);
  for (std::uint32_t index = 0U; index < manifest.binding_count; ++index) {
    const auto& binding = manifest.bindings[index];
    if (binding.source_implementation_id == 0U ||
        binding.target_implementation_id == 0U ||
        binding.reserved0 != 0U || binding.reserved1 != 0U) {
      throw SuccessorManifestImportError(
          SuccessorManifestImportErrorKind::MalformedEntry);
    }
    if (index != 0U) {
      const auto& prior = manifest.bindings[index - 1U];
      if (std::tie(prior.source_implementation_id,
                   prior.target_implementation_id) >=
          std::tie(binding.source_implementation_id,
                   binding.target_implementation_id)) {
        throw SuccessorManifestImportError(
            SuccessorManifestImportErrorKind::NoncanonicalBindings);
      }
    }
    bindings.push_back(
        {binding.source_implementation_id,
         binding.target_implementation_id});
  }
  return bindings;
}

SuccessorBuildError::SuccessorBuildError(
    const SuccessorBuildErrorKind kind,
    const CompiledImplementationId source,
    const CompiledImplementationId target)
    : std::invalid_argument(std::string(error_name(kind)) +
                            ": " + std::to_string(source) + " -> " +
                            std::to_string(target)),
      kind_(kind),
      source_(source),
      target_(target) {}

SuccessorBuildErrorKind SuccessorBuildError::kind() const noexcept {
  return kind_;
}

CompiledImplementationId SuccessorBuildError::source() const noexcept {
  return source_;
}

CompiledImplementationId SuccessorBuildError::target() const noexcept {
  return target_;
}

CompiledSuccessorBindings::CompiledSuccessorBindings(
    const CompiledBlockRegistry& registry,
    std::vector<CompiledSuccessorSpec> bindings) {
  bindings_.reserve(bindings.size());
  for (const auto& supplied : bindings) {
    const auto source =
        find_implementation(registry, supplied.source_implementation_id);
    if (source.artifact == nullptr || source.entry == nullptr) {
      throw SuccessorBuildError(
          SuccessorBuildErrorKind::MissingSource,
          supplied.source_implementation_id,
          supplied.target_implementation_id);
    }
    const auto target =
        find_implementation(registry, supplied.target_implementation_id);
    if (target.artifact == nullptr || target.entry == nullptr) {
      throw SuccessorBuildError(
          SuccessorBuildErrorKind::MissingTarget,
          supplied.source_implementation_id,
          supplied.target_implementation_id);
    }
    if (source.artifact->core != target.artifact->core) {
      throw SuccessorBuildError(
          SuccessorBuildErrorKind::CrossCore,
          supplied.source_implementation_id,
          supplied.target_implementation_id);
    }
    if (!same_artifact_generation(source.artifact->provenance,
                                  target.artifact->provenance)) {
      throw SuccessorBuildError(
          SuccessorBuildErrorKind::ArtifactMismatch,
          supplied.source_implementation_id,
          supplied.target_implementation_id);
    }
    bindings_.push_back(
        {supplied.source_implementation_id, *target.entry,
         source.artifact->core, source.artifact->provenance,
         target.artifact->provenance});
  }

  std::sort(
      bindings_.begin(), bindings_.end(),
      [](const Binding& left, const Binding& right) {
        return std::tie(
                   left.source_implementation_id, left.target_entry.pc,
                   left.target_entry.in_delay_slot,
                   left.target_entry.next_pc,
                   left.target_entry.delay_slot_owner_pc) <
               std::tie(
                   right.source_implementation_id, right.target_entry.pc,
                   right.target_entry.in_delay_slot,
                   right.target_entry.next_pc,
                   right.target_entry.delay_slot_owner_pc);
      });
  for (std::size_t index = 1U; index < bindings_.size(); ++index) {
    const auto& left = bindings_[index - 1U];
    const auto& right = bindings_[index];
    if (left.source_implementation_id ==
            right.source_implementation_id &&
        left.target_entry.pc == right.target_entry.pc &&
        left.target_entry.next_pc == right.target_entry.next_pc &&
        left.target_entry.delay_slot_owner_pc ==
            right.target_entry.delay_slot_owner_pc &&
        left.target_entry.in_delay_slot ==
            right.target_entry.in_delay_slot) {
      throw SuccessorBuildError(
          SuccessorBuildErrorKind::DuplicateBinding,
          right.source_implementation_id,
          right.target_entry.implementation_id);
    }
  }
}

CompiledSuccessorStatus CompiledSuccessorBindings::bind(
    const CompiledImplementationId source_implementation_id,
    cpu::CpuState& state) const noexcept {
  if (!state.runnable || state.gpr[0] != 0U ||
      !state.effective_privilege().has_value() ||
      !coherent_frontier(state)) {
    return CompiledSuccessorStatus::InvalidCpuState;
  }

  for (const auto& binding : bindings_) {
    if (binding.source_implementation_id != source_implementation_id) {
      continue;
    }
    if (binding.core != state.core) {
      return CompiledSuccessorStatus::InvalidCpuState;
    }
    if (!same_provenance(binding.source_provenance, state.provenance)) {
      return CompiledSuccessorStatus::SourceProvenanceMismatch;
    }
    if (!same_frontier(binding.target_entry, state)) continue;
    state.provenance = binding.target_provenance;
    return CompiledSuccessorStatus::Bound;
  }
  return CompiledSuccessorStatus::NoBinding;
}

std::size_t CompiledSuccessorBindings::binding_count() const noexcept {
  return bindings_.size();
}

}  // namespace psprecomp::dispatch
