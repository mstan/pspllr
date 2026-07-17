#include "compiled_registry.hpp"

#include <algorithm>
#include <limits>
#include <set>
#include <tuple>
#include <utility>

namespace psprecomp::dispatch {
namespace {

const char* error_name(const RegistryBuildErrorKind kind) noexcept {
  switch (kind) {
    case RegistryBuildErrorKind::InvalidArtifactId:
      return "invalid artifact id";
    case RegistryBuildErrorKind::DuplicateArtifactId:
      return "duplicate artifact id";
    case RegistryBuildErrorKind::InvalidCore:
      return "invalid core";
    case RegistryBuildErrorKind::MissingCodeSpan:
      return "missing code span";
    case RegistryBuildErrorKind::InvalidCodeSpan:
      return "invalid code span";
    case RegistryBuildErrorKind::OverlappingCodeSpan:
      return "overlapping code span within artifact";
    case RegistryBuildErrorKind::MissingEntry:
      return "missing entry";
    case RegistryBuildErrorKind::InvalidImplementationId:
      return "invalid implementation id";
    case RegistryBuildErrorKind::DuplicateImplementationId:
      return "duplicate implementation id";
    case RegistryBuildErrorKind::InvalidEntryFrontier:
      return "invalid entry frontier";
    case RegistryBuildErrorKind::EntryOutsideArtifact:
      return "entry outside artifact";
    case RegistryBuildErrorKind::DuplicateRoute:
      return "duplicate compiled route";
    case RegistryBuildErrorKind::OverlappingArtifact:
      return "overlapping compiled artifacts";
  }
  return "unknown registry build error";
}

bool valid_core(const cpu::CoreId core) noexcept {
  return core == cpu::CoreId::Main || core == cpu::CoreId::MediaEngine;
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

bool coherent_frontier(const CompiledEntrySpec& entry) noexcept {
  if ((entry.pc & 3U) != 0U) return false;
  if (!entry.in_delay_slot) {
    return entry.pc <= std::numeric_limits<std::uint32_t>::max() - 4U &&
           entry.next_pc == entry.pc + 4U &&
           entry.delay_slot_owner_pc == 0U;
  }
  return (entry.delay_slot_owner_pc & 3U) == 0U &&
         entry.delay_slot_owner_pc <=
             std::numeric_limits<std::uint32_t>::max() - 4U &&
         entry.pc == entry.delay_slot_owner_pc + 4U;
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

bool contains_instruction(const CompiledArtifactSpec& artifact,
                          const std::uint32_t pc) noexcept {
  for (const auto& span : artifact.code_spans) {
    if (pc >= span.begin && pc < span.end && span.end - pc >= 4U) {
      return true;
    }
  }
  return false;
}

bool same_frontier(const CompiledEntrySpec& left,
                   const CompiledEntrySpec& right) noexcept {
  return left.pc == right.pc && left.next_pc == right.next_pc &&
         left.delay_slot_owner_pc == right.delay_slot_owner_pc &&
         left.in_delay_slot == right.in_delay_slot;
}

bool same_frontier(const CompiledEntrySpec& entry,
                   const cpu::CpuState& state) noexcept {
  return entry.pc == state.pc && entry.next_pc == state.next_pc &&
         entry.delay_slot_owner_pc == state.delay_slot_owner_pc &&
         entry.in_delay_slot == state.in_delay_slot;
}

bool spans_overlap(const GuestCodeSpan& left,
                   const GuestCodeSpan& right) noexcept {
  return left.begin < right.end && right.begin < left.end;
}

}  // namespace

RegistryBuildError::RegistryBuildError(
    const RegistryBuildErrorKind kind, std::string artifact_id,
    const CompiledImplementationId implementation_id)
    : std::invalid_argument(std::string(error_name(kind)) +
                            (artifact_id.empty() ? std::string{}
                                                 : ": " + artifact_id)),
      kind_(kind),
      artifact_id_(std::move(artifact_id)),
      implementation_id_(implementation_id) {}

RegistryBuildErrorKind RegistryBuildError::kind() const noexcept {
  return kind_;
}

const std::string& RegistryBuildError::artifact_id() const noexcept {
  return artifact_id_;
}

CompiledImplementationId RegistryBuildError::implementation_id()
    const noexcept {
  return implementation_id_;
}

CompiledBlockRegistry::CompiledBlockRegistry(
    std::vector<CompiledArtifactSpec> artifacts)
    : artifacts_(std::move(artifacts)) {
  for (auto& artifact : artifacts_) {
    std::sort(artifact.code_spans.begin(), artifact.code_spans.end(),
              [](const GuestCodeSpan& left, const GuestCodeSpan& right) {
                return std::tie(left.begin, left.end) <
                       std::tie(right.begin, right.end);
              });
    std::sort(artifact.entries.begin(), artifact.entries.end(),
              [](const CompiledEntrySpec& left,
                 const CompiledEntrySpec& right) {
                return std::tie(left.pc, left.in_delay_slot, left.next_pc,
                                left.delay_slot_owner_pc,
                                left.implementation_id) <
                       std::tie(right.pc, right.in_delay_slot, right.next_pc,
                                right.delay_slot_owner_pc,
                                right.implementation_id);
              });
  }
  std::sort(artifacts_.begin(), artifacts_.end(),
            [](const CompiledArtifactSpec& left,
               const CompiledArtifactSpec& right) {
              return left.artifact_id < right.artifact_id;
            });

  std::set<std::string> artifact_ids;
  std::set<CompiledImplementationId> implementation_ids;
  for (std::size_t artifact_index = 0U;
       artifact_index < artifacts_.size(); ++artifact_index) {
    const auto& artifact = artifacts_[artifact_index];
    if (artifact.artifact_id.empty()) {
      throw RegistryBuildError(RegistryBuildErrorKind::InvalidArtifactId, {});
    }
    if (!artifact_ids.insert(artifact.artifact_id).second) {
      throw RegistryBuildError(RegistryBuildErrorKind::DuplicateArtifactId,
                               artifact.artifact_id);
    }
    if (!valid_core(artifact.core)) {
      throw RegistryBuildError(RegistryBuildErrorKind::InvalidCore,
                               artifact.artifact_id);
    }
    if (artifact.code_spans.empty()) {
      throw RegistryBuildError(RegistryBuildErrorKind::MissingCodeSpan,
                               artifact.artifact_id);
    }
    for (std::size_t index = 0U; index < artifact.code_spans.size(); ++index) {
      const auto& span = artifact.code_spans[index];
      if ((span.begin & 3U) != 0U || (span.end & 3U) != 0U ||
          span.begin >= span.end) {
        throw RegistryBuildError(RegistryBuildErrorKind::InvalidCodeSpan,
                                 artifact.artifact_id);
      }
      if (index != 0U &&
          spans_overlap(artifact.code_spans[index - 1U], span)) {
        throw RegistryBuildError(RegistryBuildErrorKind::OverlappingCodeSpan,
                                 artifact.artifact_id);
      }
    }
    if (artifact.entries.empty()) {
      throw RegistryBuildError(RegistryBuildErrorKind::MissingEntry,
                               artifact.artifact_id);
    }
    for (const auto& entry : artifact.entries) {
      if (entry.implementation_id == 0U) {
        throw RegistryBuildError(
            RegistryBuildErrorKind::InvalidImplementationId,
            artifact.artifact_id, entry.implementation_id);
      }
      if (!implementation_ids.insert(entry.implementation_id).second) {
        throw RegistryBuildError(
            RegistryBuildErrorKind::DuplicateImplementationId,
            artifact.artifact_id, entry.implementation_id);
      }
      if (!coherent_frontier(entry)) {
        throw RegistryBuildError(RegistryBuildErrorKind::InvalidEntryFrontier,
                                 artifact.artifact_id,
                                 entry.implementation_id);
      }
      if (!contains_instruction(artifact, entry.pc)) {
        throw RegistryBuildError(RegistryBuildErrorKind::EntryOutsideArtifact,
                                 artifact.artifact_id,
                                 entry.implementation_id);
      }
      routes_.push_back({artifact_index, entry});
    }
  }

  for (std::size_t left_index = 0U; left_index < routes_.size(); ++left_index) {
    const auto& left_route = routes_[left_index];
    const auto& left_artifact = artifacts_[left_route.artifact_index];
    for (std::size_t right_index = left_index + 1U;
         right_index < routes_.size(); ++right_index) {
      const auto& right_route = routes_[right_index];
      const auto& right_artifact = artifacts_[right_route.artifact_index];
      if (left_artifact.core == right_artifact.core &&
          same_provenance(left_artifact.provenance,
                          right_artifact.provenance) &&
          same_frontier(left_route.entry, right_route.entry)) {
        throw RegistryBuildError(RegistryBuildErrorKind::DuplicateRoute,
                                 right_artifact.artifact_id,
                                 right_route.entry.implementation_id);
      }
    }
  }

  for (std::size_t left_index = 0U; left_index < artifacts_.size();
       ++left_index) {
    const auto& left = artifacts_[left_index];
    for (std::size_t right_index = left_index + 1U;
         right_index < artifacts_.size(); ++right_index) {
      const auto& right = artifacts_[right_index];
      if (left.core != right.core ||
          !same_provenance(left.provenance, right.provenance)) {
        continue;
      }
      for (const auto& left_span : left.code_spans) {
        for (const auto& right_span : right.code_spans) {
          if (spans_overlap(left_span, right_span)) {
            throw RegistryBuildError(
                RegistryBuildErrorKind::OverlappingArtifact,
                right.artifact_id);
          }
        }
      }
    }
  }
}

CompiledSelection CompiledBlockRegistry::select(
    const cpu::CpuState& state) const noexcept {
  if (!valid_core(state.core) || !state.runnable || state.gpr[0] != 0U ||
      !state.effective_privilege().has_value() || !coherent_frontier(state)) {
    return {CompiledSelectionStatus::InvalidCpuState, 0U};
  }

  bool has_pc = false;
  bool has_profile = false;
  bool has_provenance = false;
  CompiledImplementationId selected = 0U;
  for (const auto& route : routes_) {
    if (route.entry.pc != state.pc) continue;
    has_pc = true;
    const auto& artifact = artifacts_[route.artifact_index];
    if (artifact.core != state.core) continue;
    has_profile = true;
    if (!same_provenance(artifact.provenance, state.provenance)) continue;
    has_provenance = true;
    if (!same_frontier(route.entry, state)) continue;
    if (selected != 0U) {
      return {CompiledSelectionStatus::Ambiguous, 0U};
    }
    selected = route.entry.implementation_id;
  }

  if (selected != 0U) {
    return {CompiledSelectionStatus::Found, selected};
  }
  if (!has_pc) return {CompiledSelectionStatus::NoEntry, 0U};
  if (!has_profile) {
    return {CompiledSelectionStatus::ProfileMismatch, 0U};
  }
  if (!has_provenance) {
    return {CompiledSelectionStatus::ProvenanceMismatch, 0U};
  }
  return {CompiledSelectionStatus::DelayFrontierMismatch, 0U};
}

std::size_t CompiledBlockRegistry::artifact_count() const noexcept {
  return artifacts_.size();
}

std::size_t CompiledBlockRegistry::entry_count() const noexcept {
  return routes_.size();
}

const CompiledArtifactSpec* CompiledBlockRegistry::artifact_at(
    const std::size_t index) const noexcept {
  return index < artifacts_.size() ? &artifacts_[index] : nullptr;
}

}  // namespace psprecomp::dispatch
