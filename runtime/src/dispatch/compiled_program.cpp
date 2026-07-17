#include "compiled_program.hpp"

#include <algorithm>
#include <cstring>
#include <tuple>
#include <utility>

namespace psprecomp::dispatch {
namespace {

const char* error_name(const ManifestImportErrorKind kind) noexcept {
  switch (kind) {
    case ManifestImportErrorKind::AbiMismatch:
      return "compiled program manifest ABI mismatch";
    case ManifestImportErrorKind::MalformedProgram:
      return "malformed compiled program manifest";
    case ManifestImportErrorKind::MalformedArtifact:
      return "malformed compiled artifact manifest";
    case ManifestImportErrorKind::MalformedEntry:
      return "malformed compiled manifest entry";
    case ManifestImportErrorKind::InconsistentArtifact:
      return "inconsistent compiled artifact manifest";
    case ManifestImportErrorKind::RegistryMismatch:
      return "compiled manifest does not exactly match the registry";
  }
  return "unknown compiled manifest import error";
}

bool text_present(const char* const text) noexcept {
  return text != nullptr && text[0] != '\0';
}

bool block_text_valid(const PspCompiledBlockV1& block) noexcept {
  return block.module != nullptr && block.segment != nullptr &&
         block.edge != nullptr && block.post_relocation_digest != nullptr &&
         block.last_executable_writer != nullptr;
}

bool same_text(const char* const left, const char* const right) noexcept {
  return std::strcmp(left, right) == 0;
}

bool same_identity(const PspCompiledBlockV1& left,
                   const PspCompiledBlockV1& right) noexcept {
  return left.profile == right.profile &&
         left.instruction_visibility_epoch ==
             right.instruction_visibility_epoch &&
         same_text(left.module, right.module) &&
         same_text(left.segment, right.segment) &&
         same_text(left.edge, right.edge) &&
         same_text(left.post_relocation_digest,
                   right.post_relocation_digest) &&
         same_text(left.last_executable_writer,
                   right.last_executable_writer);
}

cpu::CoreId core_from_profile(const std::uint32_t profile) {
  switch (profile) {
    case PSPRECOMP_COMPILED_PROFILE_MAIN:
      return cpu::CoreId::Main;
    case PSPRECOMP_COMPILED_PROFILE_MEDIA_ENGINE:
      return cpu::CoreId::MediaEngine;
    default:
      throw ManifestImportError(ManifestImportErrorKind::MalformedArtifact);
  }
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

bool same_artifact(const CompiledArtifactSpec& left,
                   const CompiledArtifactSpec& right) noexcept {
  if (left.artifact_id != right.artifact_id || left.core != right.core ||
      !same_provenance(left.provenance, right.provenance) ||
      left.code_spans.size() != right.code_spans.size() ||
      left.entries.size() != right.entries.size()) {
    return false;
  }
  for (std::size_t index = 0U; index < left.code_spans.size(); ++index) {
    if (left.code_spans[index].begin != right.code_spans[index].begin ||
        left.code_spans[index].end != right.code_spans[index].end) {
      return false;
    }
  }
  for (std::size_t index = 0U; index < left.entries.size(); ++index) {
    const auto& left_entry = left.entries[index];
    const auto& right_entry = right.entries[index];
    if (std::tie(left_entry.implementation_id, left_entry.pc,
                 left_entry.next_pc, left_entry.delay_slot_owner_pc,
                 left_entry.in_delay_slot) !=
        std::tie(right_entry.implementation_id, right_entry.pc,
                 right_entry.next_pc, right_entry.delay_slot_owner_pc,
                 right_entry.in_delay_slot)) {
      return false;
    }
  }
  return true;
}

}  // namespace

ManifestImportError::ManifestImportError(const ManifestImportErrorKind kind)
    : std::invalid_argument(error_name(kind)), kind_(kind) {}

ManifestImportErrorKind ManifestImportError::kind() const noexcept {
  return kind_;
}

std::vector<CompiledArtifactSpec> import_compiled_program_manifest(
    const PspCompiledProgramManifestV1& manifest) {
  if (manifest.abi_version != PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION ||
      manifest.struct_size != sizeof(PspCompiledProgramManifestV1)) {
    throw ManifestImportError(ManifestImportErrorKind::AbiMismatch);
  }
  if (manifest.reserved != 0U || manifest.artifact_count == 0U ||
      manifest.artifacts == nullptr) {
    throw ManifestImportError(ManifestImportErrorKind::MalformedProgram);
  }

  std::vector<CompiledArtifactSpec> specs;
  specs.reserve(manifest.artifact_count);
  for (std::uint32_t artifact_index = 0U;
       artifact_index < manifest.artifact_count; ++artifact_index) {
    const auto& input = manifest.artifacts[artifact_index];
    if (!text_present(input.artifact_id) || input.reserved != 0U ||
        input.span_count == 0U || input.spans == nullptr ||
        input.entry_count == 0U || input.entries == nullptr) {
      throw ManifestImportError(ManifestImportErrorKind::MalformedArtifact);
    }

    CompiledArtifactSpec output;
    output.artifact_id = input.artifact_id;
    output.core = core_from_profile(input.profile);
    output.code_spans.reserve(input.span_count);
    for (std::uint32_t span_index = 0U; span_index < input.span_count;
         ++span_index) {
      output.code_spans.push_back(
          {input.spans[span_index].begin, input.spans[span_index].end});
    }

    output.entries.reserve(input.entry_count);
    const PspCompiledBlockV1* identity = nullptr;
    for (std::uint32_t entry_index = 0U; entry_index < input.entry_count;
         ++entry_index) {
      const auto& entry = input.entries[entry_index];
      if (entry.implementation_id == 0U || entry.reserved != 0U ||
          entry.block == nullptr) {
        throw ManifestImportError(ManifestImportErrorKind::MalformedEntry);
      }
      const auto& block = *entry.block;
      if (block.abi_version != PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION ||
          block.struct_size != sizeof(PspCompiledBlockV1) ||
          block.reserved != 0U || block.profile != input.profile ||
          block.entry_in_delay_slot > 1U || !block_text_valid(block)) {
        throw ManifestImportError(ManifestImportErrorKind::MalformedEntry);
      }
      if (identity != nullptr && !same_identity(*identity, block)) {
        throw ManifestImportError(
            ManifestImportErrorKind::InconsistentArtifact);
      }
      identity = &block;
      output.entries.push_back(
          {entry.implementation_id, block.entry_pc, block.entry_next_pc,
           block.entry_delay_slot_owner_pc,
           block.entry_in_delay_slot != 0U});
    }

    output.provenance = {
        identity->module,
        identity->segment,
        identity->edge,
        identity->post_relocation_digest,
        identity->last_executable_writer,
        identity->instruction_visibility_epoch,
    };
    specs.push_back(std::move(output));
  }
  return specs;
}

CompiledProgramBinding::CompiledProgramBinding(
    const CompiledBlockRegistry& registry,
    const PspCompiledProgramManifestV1& manifest) {
  CompiledBlockRegistry generated_registry(
      import_compiled_program_manifest(manifest));
  if (registry.artifact_count() != generated_registry.artifact_count() ||
      registry.entry_count() != generated_registry.entry_count()) {
    throw ManifestImportError(ManifestImportErrorKind::RegistryMismatch);
  }
  for (std::size_t index = 0U; index < registry.artifact_count(); ++index) {
    const auto* const registered = registry.artifact_at(index);
    const auto* const generated = generated_registry.artifact_at(index);
    if (registered == nullptr || generated == nullptr ||
        !same_artifact(*registered, *generated)) {
      throw ManifestImportError(ManifestImportErrorKind::RegistryMismatch);
    }
    for (const auto& entry : registered->entries) {
      implementation_ids_.push_back(entry.implementation_id);
    }
  }
  std::sort(implementation_ids_.begin(), implementation_ids_.end());
}

std::size_t CompiledProgramBinding::implementation_count() const noexcept {
  return implementation_ids_.size();
}

bool CompiledProgramBinding::contains(
    const CompiledImplementationId id) const noexcept {
  return std::binary_search(implementation_ids_.begin(),
                            implementation_ids_.end(), id);
}

}  // namespace psprecomp::dispatch
