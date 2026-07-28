#include "rooted_block_planner.hpp"

#include "prx_image_identity.hpp"

#include <algorithm>
#include <cstddef>
#include <iomanip>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace psprecomp::recompiler::discovery {
namespace {

RootedMainBlockPlan reject(const RootedBlockPlanStatus status,
                           std::string diagnostic,
                           CEmitDiagnostic grammar = {}) {
  RootedMainBlockPlan result;
  result.status = status;
  result.grammar_diagnostic = std::move(grammar);
  result.diagnostic = std::move(diagnostic);
  return result;
}

bool same_segment(const baremetal::LoadedSegment& loaded,
                  const PrxEntrySegmentEvidence& evidence) {
  return loaded.runtime_address == evidence.runtime_address &&
         loaded.size() == evidence.memory_size &&
         loaded.file_size == evidence.file_size &&
         loaded.flags == evidence.flags &&
         loaded.program_header_index == evidence.program_header_index;
}

bool same_origin(const PrxEntryOrigin& left, const PrxEntryOrigin& right) {
  return left.source == right.source &&
         left.module_name == right.module_name &&
         left.library_name == right.library_name && left.nid == right.nid &&
         left.library_version == right.library_version &&
         left.library_attributes == right.library_attributes;
}

bool same_entry(const PrxEntry& left, const PrxEntry& right) {
  if (left.pc != right.pc || left.core != right.core ||
      left.profile != right.profile ||
      left.segment.runtime_address != right.segment.runtime_address ||
      left.segment.memory_size != right.segment.memory_size ||
      left.segment.file_size != right.segment.file_size ||
      left.segment.flags != right.segment.flags ||
      left.segment.program_header_index !=
          right.segment.program_header_index ||
      left.origins.size() != right.origins.size()) {
    return false;
  }
  for (std::size_t index = 0U; index < left.origins.size(); ++index) {
    if (!same_origin(left.origins[index], right.origins[index])) return false;
  }
  return true;
}

bool same_catalog(const PrxEntryCatalog& left,
                  const PrxEntryCatalog& right) {
  if (left.status != right.status ||
      left.entries.size() != right.entries.size()) {
    return false;
  }
  for (std::size_t index = 0U; index < left.entries.size(); ++index) {
    if (!same_entry(left.entries[index], right.entries[index])) return false;
  }
  return true;
}

bool same_segment_evidence(const PrxEntrySegmentEvidence& left,
                           const PrxEntrySegmentEvidence& right) {
  return left.runtime_address == right.runtime_address &&
         left.memory_size == right.memory_size &&
         left.file_size == right.file_size &&
         left.flags == right.flags &&
         left.program_header_index == right.program_header_index;
}

bool same_identity(const CBlockIdentity& left,
                   const CBlockIdentity& right) {
  return left.symbol_stem == right.symbol_stem &&
         left.module == right.module &&
         left.segment == right.segment && left.edge == right.edge &&
         left.post_relocation_digest == right.post_relocation_digest &&
         left.last_executable_writer == right.last_executable_writer &&
         left.instruction_visibility_epoch ==
             right.instruction_visibility_epoch;
}

bool same_request(const CMainBlockRequest& left,
                  const CMainBlockRequest& right) {
  return left.words == right.words && left.base_pc == right.base_pc &&
         same_identity(left.identity, right.identity) &&
         left.entry_in_delay_slot == right.entry_in_delay_slot &&
         left.entry_delay_slot_owner_pc ==
             right.entry_delay_slot_owner_pc;
}

bool same_terminal(const CMainTerminalEvidence& left,
                   const CMainTerminalEvidence& right) {
  return left.kind == right.kind &&
         left.terminal_pc == right.terminal_pc &&
         left.raw_word == right.raw_word &&
         left.delay_pc == right.delay_pc &&
         left.direct_target_pc == right.direct_target_pc &&
         left.fallthrough_pc == right.fallthrough_pc &&
         left.link_continuation_pc == right.link_continuation_pc &&
         left.target_register == right.target_register &&
         left.link_register == right.link_register;
}

bool same_optional_terminal(
    const std::optional<CMainTerminalEvidence>& left,
    const std::optional<CMainTerminalEvidence>& right) {
  return left.has_value() == right.has_value() &&
         (!left.has_value() || same_terminal(*left, *right));
}

bool same_queue_candidate(const RootedQueueCandidate& left,
                          const RootedQueueCandidate& right) {
  return left.pc == right.pc &&
         left.source_terminal_pc == right.source_terminal_pc &&
         same_segment_evidence(left.segment, right.segment) &&
         left.origins == right.origins &&
         left.parent_edge_provenance ==
             right.parent_edge_provenance &&
         left.post_relocation_digest ==
             right.post_relocation_digest &&
         left.last_executable_writer ==
             right.last_executable_writer &&
         left.instruction_visibility_epoch ==
             right.instruction_visibility_epoch;
}

bool same_unresolved_edge(const RootedUnresolvedEdge& left,
                          const RootedUnresolvedEdge& right) {
  return left.kind == right.kind &&
         left.resolution == right.resolution &&
         left.source_terminal_pc == right.source_terminal_pc &&
         left.target_pc == right.target_pc &&
         left.target_register == right.target_register &&
         left.link_register == right.link_register &&
         left.parent_edge_provenance ==
             right.parent_edge_provenance &&
         left.post_relocation_digest ==
             right.post_relocation_digest &&
         left.last_executable_writer ==
             right.last_executable_writer &&
         left.instruction_visibility_epoch ==
             right.instruction_visibility_epoch;
}

bool same_diagnostic(const CEmitDiagnostic& left,
                     const CEmitDiagnostic& right) {
  return left.status == right.status && left.pc == right.pc &&
         left.raw_word == right.raw_word &&
         left.message == right.message;
}

bool same_rooted_plan(const RootedMainBlockPlan& left,
                      const RootedMainBlockPlan& right) {
  if (left.status != right.status ||
      !same_request(left.request, right.request) ||
      !same_optional_terminal(left.terminal, right.terminal) ||
      left.queue_candidates.size() != right.queue_candidates.size() ||
      left.unresolved_edges.size() != right.unresolved_edges.size() ||
      !same_diagnostic(left.grammar_diagnostic,
                       right.grammar_diagnostic) ||
      left.diagnostic != right.diagnostic) {
    return false;
  }
  for (std::size_t index = 0U;
       index < left.queue_candidates.size(); ++index) {
    if (!same_queue_candidate(left.queue_candidates[index],
                              right.queue_candidates[index])) {
      return false;
    }
  }
  for (std::size_t index = 0U;
       index < left.unresolved_edges.size(); ++index) {
    if (!same_unresolved_edge(left.unresolved_edges[index],
                              right.unresolved_edges[index])) {
      return false;
    }
  }
  return true;
}

bool same_child_plan(const RootedChildBlockPlan& left,
                     const RootedChildBlockPlan& right) {
  if (left.status != right.status ||
      left.existing_pc != right.existing_pc ||
      !same_request(left.request, right.request) ||
      !same_optional_terminal(left.terminal, right.terminal) ||
      left.queue_candidates.size() != right.queue_candidates.size() ||
      left.unresolved_edges.size() != right.unresolved_edges.size() ||
      !same_diagnostic(left.grammar_diagnostic,
                       right.grammar_diagnostic) ||
      left.diagnostic != right.diagnostic) {
    return false;
  }
  for (std::size_t index = 0U;
       index < left.queue_candidates.size(); ++index) {
    if (!same_queue_candidate(left.queue_candidates[index],
                              right.queue_candidates[index])) {
      return false;
    }
  }
  for (std::size_t index = 0U;
       index < left.unresolved_edges.size(); ++index) {
    if (!same_unresolved_edge(left.unresolved_edges[index],
                              right.unresolved_edges[index])) {
      return false;
    }
  }
  return true;
}

bool same_alias_group_plan(const RootedAliasGroupPlan& left,
                           const RootedAliasGroupPlan& right) {
  if (left.status != right.status ||
      !same_request(left.shared_request, right.shared_request) ||
      !same_optional_terminal(left.terminal, right.terminal) ||
      left.queue_candidates.size() != right.queue_candidates.size() ||
      left.unresolved_edges.size() != right.unresolved_edges.size() ||
      left.entries.size() != right.entries.size() ||
      !same_diagnostic(left.grammar_diagnostic,
                       right.grammar_diagnostic) ||
      left.diagnostic != right.diagnostic) {
    return false;
  }
  for (std::size_t index = 0U;
       index < left.queue_candidates.size(); ++index) {
    if (!same_queue_candidate(left.queue_candidates[index],
                              right.queue_candidates[index])) {
      return false;
    }
  }
  for (std::size_t index = 0U;
       index < left.unresolved_edges.size(); ++index) {
    if (!same_unresolved_edge(left.unresolved_edges[index],
                              right.unresolved_edges[index])) {
      return false;
    }
  }
  for (std::size_t index = 0U; index < left.entries.size(); ++index) {
    if (!same_queue_candidate(left.entries[index].candidate,
                              right.entries[index].candidate) ||
        !same_identity(left.entries[index].identity,
                       right.entries[index].identity) ||
        left.entries[index].word_offset !=
            right.entries[index].word_offset) {
      return false;
    }
  }
  return true;
}

PrxRootIdentityResult reject_root_identity(std::string diagnostic) {
  PrxRootIdentityResult result;
  result.diagnostic = std::move(diagnostic);
  return result;
}

std::string fixed_hex(const std::uint64_t value, const int width) {
  std::ostringstream output;
  output << std::hex << std::nouppercase << std::setfill('0')
         << std::setw(width) << value;
  return output.str();
}

std::optional<std::string> encoded_bytes(const std::string& value) {
  if (value.size() >
      static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max())) {
    return std::nullopt;
  }
  std::string result = fixed_hex(
      static_cast<std::uint32_t>(value.size()), 8);
  result.push_back(':');
  if (value.size() >
      (std::numeric_limits<std::size_t>::max() - result.size()) / 2U) {
    return std::nullopt;
  }
  result.reserve(result.size() + value.size() * 2U);
  static constexpr char kHex[] = "0123456789abcdef";
  for (const unsigned char byte : value) {
    result.push_back(kHex[byte >> 4U]);
    result.push_back(kHex[byte & 0x0fU]);
  }
  return result;
}

std::optional<std::string> encoded_segment_identity(
    const PrxEntrySegmentEvidence& segment) {
  if (!segment.program_header_index.has_value()) {
    return std::nullopt;
  }
  if constexpr (std::numeric_limits<std::size_t>::digits >
                std::numeric_limits<std::uint64_t>::digits) {
    if (*segment.program_header_index >
        std::numeric_limits<std::uint64_t>::max()) {
      return std::nullopt;
    }
  }
  return "prx-ptload-v1:ph=" +
         fixed_hex(
             static_cast<std::uint64_t>(
                 *segment.program_header_index),
             16) +
         ";va=" + fixed_hex(segment.runtime_address, 8) +
         ";ms=" + fixed_hex(segment.memory_size, 8) +
         ";fs=" + fixed_hex(segment.file_size, 8) +
         ";fl=" + fixed_hex(segment.flags, 8);
}

bool valid_root_origin(const PrxEntryOrigin& origin) {
  switch (origin.source) {
    case PrxEntrySource::ModuleEntry:
      return !origin.library_name.has_value() && !origin.nid.has_value() &&
             origin.library_version == 0U &&
             origin.library_attributes == 0U;
    case PrxEntrySource::ExportFunction:
      return origin.nid.has_value();
  }
  return false;
}

auto root_origin_key(const PrxEntryOrigin& origin) {
  return std::tie(origin.source, origin.library_name, origin.nid,
                  origin.library_version, origin.library_attributes,
                  origin.module_name);
}

bool root_origins_equal(const PrxEntryOrigin& left,
                        const PrxEntryOrigin& right) {
  return root_origin_key(left) == root_origin_key(right);
}

PrxEntrySegmentEvidence segment_evidence(
    const baremetal::LoadedSegment& segment) {
  PrxEntrySegmentEvidence evidence;
  evidence.runtime_address = segment.runtime_address;
  evidence.memory_size = static_cast<std::uint32_t>(segment.size());
  evidence.file_size = segment.file_size;
  evidence.flags = segment.flags;
  evidence.program_header_index = segment.program_header_index;
  return evidence;
}

enum class StaticTargetStatus : std::uint8_t {
  Queueable,
  OutsideLoadedImage,
  NonExecutable,
  NotFileBacked,
};

StaticTargetStatus classify_static_target(
    const baremetal::LoadedPrx& loaded, const std::uint32_t target_pc,
    const baremetal::LoadedSegment*& containing) {
  containing = nullptr;
  const auto instruction_end =
      static_cast<std::uint64_t>(target_pc) + 4U;
  for (const auto& segment : loaded.segments) {
    const auto memory_end =
        static_cast<std::uint64_t>(segment.runtime_address) +
        static_cast<std::uint64_t>(segment.size());
    if (target_pc < segment.runtime_address ||
        instruction_end > memory_end) {
      continue;
    }
    containing = &segment;
    break;
  }
  if (containing == nullptr) {
    return StaticTargetStatus::OutsideLoadedImage;
  }
  if ((containing->flags & baremetal::kElfProgramFlagExecutable) == 0U) {
    return StaticTargetStatus::NonExecutable;
  }
  const auto file_end =
      static_cast<std::uint64_t>(containing->runtime_address) +
      containing->file_size;
  if (instruction_end > file_end) {
    return StaticTargetStatus::NotFileBacked;
  }
  return StaticTargetStatus::Queueable;
}

void add_static_edge(
    const baremetal::LoadedPrx& loaded, const RootedEdgeKind kind,
    const std::uint32_t source_terminal_pc, const std::uint32_t target_pc,
    const CBlockIdentity& identity,
    std::map<std::uint32_t, RootedQueueCandidate>& queue,
    std::vector<RootedUnresolvedEdge>& unresolved) {
  const baremetal::LoadedSegment* containing = nullptr;
  const auto resolution =
      classify_static_target(loaded, target_pc, containing);
  if (containing != nullptr &&
      resolution == StaticTargetStatus::Queueable) {
    auto [position, inserted] =
        queue.try_emplace(target_pc);
    auto& candidate = position->second;
    if (inserted) {
      candidate.pc = target_pc;
      candidate.source_terminal_pc = source_terminal_pc;
      candidate.segment = segment_evidence(*containing);
      candidate.parent_edge_provenance = identity.edge;
      candidate.post_relocation_digest =
          identity.post_relocation_digest;
      candidate.last_executable_writer =
          identity.last_executable_writer;
      candidate.instruction_visibility_epoch =
          identity.instruction_visibility_epoch;
    }
    if (std::find(candidate.origins.begin(), candidate.origins.end(), kind) ==
        candidate.origins.end()) {
      candidate.origins.push_back(kind);
      std::sort(candidate.origins.begin(), candidate.origins.end());
    }
    return;
  }

  RootedUnresolvedEdge edge;
  edge.kind = kind;
  switch (resolution) {
    case StaticTargetStatus::OutsideLoadedImage:
      edge.resolution = RootedEdgeResolution::OutsideLoadedImage;
      break;
    case StaticTargetStatus::NonExecutable:
      edge.resolution = RootedEdgeResolution::NonExecutable;
      break;
    case StaticTargetStatus::NotFileBacked:
      edge.resolution = RootedEdgeResolution::NotFileBacked;
      break;
    case StaticTargetStatus::Queueable:
      return;
  }
  edge.source_terminal_pc = source_terminal_pc;
  edge.target_pc = target_pc;
  edge.parent_edge_provenance = identity.edge;
  edge.post_relocation_digest = identity.post_relocation_digest;
  edge.last_executable_writer = identity.last_executable_writer;
  edge.instruction_visibility_epoch =
      identity.instruction_visibility_epoch;
  unresolved.push_back(std::move(edge));
}

void add_dynamic_edge(
    const RootedEdgeKind kind, const CMainTerminalEvidence& terminal,
    const CBlockIdentity& identity,
    std::vector<RootedUnresolvedEdge>& unresolved) {
  RootedUnresolvedEdge edge;
  edge.kind = kind;
  edge.resolution = RootedEdgeResolution::DynamicTarget;
  edge.source_terminal_pc = terminal.terminal_pc;
  edge.target_register = terminal.target_register;
  edge.link_register = terminal.link_register;
  edge.parent_edge_provenance = identity.edge;
  edge.post_relocation_digest = identity.post_relocation_digest;
  edge.last_executable_writer = identity.last_executable_writer;
  edge.instruction_visibility_epoch =
      identity.instruction_visibility_epoch;
  unresolved.push_back(std::move(edge));
}

void classify_frontier(
    const baremetal::LoadedPrx& loaded,
    const CMainTerminalEvidence& terminal, const CBlockIdentity& identity,
    std::vector<RootedQueueCandidate>& candidates,
    std::vector<RootedUnresolvedEdge>& unresolved) {
  std::map<std::uint32_t, RootedQueueCandidate> queue;
  switch (terminal.kind) {
    case CMainTerminalKind::Jump:
      add_static_edge(loaded, RootedEdgeKind::JumpTarget,
                      terminal.terminal_pc, *terminal.direct_target_pc,
                      identity, queue, unresolved);
      break;
    case CMainTerminalKind::Call:
      add_static_edge(loaded, RootedEdgeKind::CallTarget,
                      terminal.terminal_pc, *terminal.direct_target_pc,
                      identity, queue, unresolved);
      add_static_edge(loaded, RootedEdgeKind::CallContinuation,
                      terminal.terminal_pc, *terminal.link_continuation_pc,
                      identity, queue, unresolved);
      break;
    case CMainTerminalKind::JumpRegister:
      add_dynamic_edge(RootedEdgeKind::IndirectJumpTarget, terminal, identity,
                       unresolved);
      break;
    case CMainTerminalKind::CallRegister:
      add_dynamic_edge(RootedEdgeKind::IndirectCallTarget, terminal, identity,
                       unresolved);
      if (terminal.link_continuation_pc.has_value()) {
        add_static_edge(loaded, RootedEdgeKind::CallContinuation,
                        terminal.terminal_pc,
                        *terminal.link_continuation_pc, identity, queue,
                        unresolved);
      }
      break;
    case CMainTerminalKind::BranchEqual:
    case CMainTerminalKind::BranchNotEqual:
      add_static_edge(loaded, RootedEdgeKind::BranchTaken,
                      terminal.terminal_pc, *terminal.direct_target_pc,
                      identity, queue, unresolved);
      add_static_edge(loaded, RootedEdgeKind::BranchFallthrough,
                      terminal.terminal_pc, *terminal.fallthrough_pc,
                      identity, queue, unresolved);
      break;
    case CMainTerminalKind::BranchEqualLikely:
    case CMainTerminalKind::BranchNotEqualLikely:
      add_static_edge(loaded, RootedEdgeKind::LikelyBranchTaken,
                      terminal.terminal_pc, *terminal.direct_target_pc,
                      identity, queue, unresolved);
      add_static_edge(loaded, RootedEdgeKind::LikelyBranchAnnulFallthrough,
                      terminal.terminal_pc, *terminal.fallthrough_pc,
                      identity, queue, unresolved);
      break;
  }
  candidates.reserve(queue.size());
  for (auto& [pc, candidate] : queue) {
    (void)pc;
    candidates.push_back(std::move(candidate));
  }
  std::sort(unresolved.begin(), unresolved.end(),
            [](const RootedUnresolvedEdge& left,
               const RootedUnresolvedEdge& right) {
              return std::tie(left.kind, left.target_pc,
                              left.target_register, left.link_register,
                              left.resolution) <
                     std::tie(right.kind, right.target_pc,
                              right.target_register, right.link_register,
                              right.resolution);
            });
}

}  // namespace

PrxRootIdentityResult canonical_prx_root_identity(const PrxEntry& entry) {
  const bool valid_core =
      entry.core == PrxEntryCore::Main ||
      entry.core == PrxEntryCore::MediaEngine;
  const bool valid_profile =
      entry.profile == PrxEntryProfile::Main ||
      entry.profile == PrxEntryProfile::MediaEngine;
  if (!valid_core || !valid_profile ||
      (entry.core == PrxEntryCore::Main) !=
          (entry.profile == PrxEntryProfile::Main)) {
    return reject_root_identity(
        "root identity core and execution profile are invalid");
  }
  if ((entry.pc & 3U) != 0U ||
      !entry.segment.program_header_index.has_value() ||
      entry.segment.file_size > entry.segment.memory_size ||
      (entry.segment.flags & baremetal::kElfProgramFlagExecutable) == 0U) {
    return reject_root_identity(
        "root identity segment evidence is incomplete or invalid");
  }
  const auto instruction_end =
      static_cast<std::uint64_t>(entry.pc) + 4U;
  const auto memory_end =
      static_cast<std::uint64_t>(entry.segment.runtime_address) +
      entry.segment.memory_size;
  const auto file_end =
      static_cast<std::uint64_t>(entry.segment.runtime_address) +
      entry.segment.file_size;
  if (instruction_end > (std::uint64_t{1} << 32U) ||
      memory_end > (std::uint64_t{1} << 32U) ||
      file_end > (std::uint64_t{1} << 32U) ||
      entry.pc < entry.segment.runtime_address ||
      instruction_end > memory_end || instruction_end > file_end) {
    return reject_root_identity(
        "root identity PC lacks complete executable file evidence");
  }
  if (entry.origins.empty() ||
      entry.origins.size() >
          static_cast<std::size_t>(
              std::numeric_limits<std::uint32_t>::max())) {
    return reject_root_identity(
        "root identity requires a bounded origin set");
  }

  std::vector<PrxEntryOrigin> origins = entry.origins;
  for (const auto& origin : origins) {
    if (!valid_root_origin(origin)) {
      return reject_root_identity(
          "root identity contains malformed origin evidence");
    }
  }
  std::sort(origins.begin(), origins.end(),
            [](const PrxEntryOrigin& left,
               const PrxEntryOrigin& right) {
              return root_origin_key(left) < root_origin_key(right);
            });
  origins.erase(
      std::unique(origins.begin(), origins.end(), root_origins_equal),
      origins.end());
  const auto& module_name = origins.front().module_name;
  for (const auto& origin : origins) {
    if (origin.module_name != module_name) {
      return reject_root_identity(
          "root identity origins disagree on module name");
    }
  }

  const auto module_bytes = encoded_bytes(module_name);
  if (!module_bytes.has_value()) {
    return reject_root_identity(
        "root identity module name exceeds the v1 encoding");
  }
  const auto encoded_segment =
      encoded_segment_identity(entry.segment);
  if (!encoded_segment.has_value()) {
    return reject_root_identity(
        "root identity program-header index exceeds the v1 encoding");
  }

  CanonicalPrxRootIdentity identity;
  identity.module = "prx-module-v1:name=" + *module_bytes;
  identity.segment = *encoded_segment;

  identity.edge =
      "prx-root-v1:core=" +
      fixed_hex(static_cast<std::uint8_t>(entry.core), 2) +
      ";profile=" +
      fixed_hex(static_cast<std::uint8_t>(entry.profile), 2) +
      ";pc=" + fixed_hex(entry.pc, 8) +
      ";count=" +
      fixed_hex(static_cast<std::uint32_t>(origins.size()), 8);
  for (const auto& origin : origins) {
    const auto origin_module = encoded_bytes(origin.module_name);
    if (!origin_module.has_value()) {
      return reject_root_identity(
          "root identity origin module exceeds the v1 encoding");
    }
    identity.edge += ";o=src=" +
                     fixed_hex(
                         static_cast<std::uint8_t>(origin.source), 2) +
                     ",mod=" + *origin_module + ",lib=";
    if (origin.library_name.has_value()) {
      const auto library = encoded_bytes(*origin.library_name);
      if (!library.has_value()) {
        return reject_root_identity(
            "root identity library name exceeds the v1 encoding");
      }
      identity.edge += "s" + *library;
    } else {
      identity.edge += "n";
    }
    identity.edge += ",nid=";
    if (origin.nid.has_value()) {
      identity.edge += "y" + fixed_hex(*origin.nid, 8);
    } else {
      identity.edge += "n";
    }
    identity.edge +=
        ",ver=" + fixed_hex(origin.library_version, 4) +
        ",attr=" + fixed_hex(origin.library_attributes, 4);
  }

  PrxRootIdentityResult result;
  result.status = PrxRootIdentityStatus::Success;
  result.identity = std::move(identity);
  result.diagnostic = "canonical PRX root identity derived";
  return result;
}

RootedMainBlockPlan plan_rooted_main_block(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const std::uint32_t entry_pc, CBlockIdentity identity) {
  const auto authoritative = catalog_prx_entries(
      loaded, PrxEntryCore::Main, PrxEntryProfile::Main);
  if (!catalog.succeeded() || !authoritative.succeeded() ||
      !same_catalog(catalog, authoritative)) {
    return reject(RootedBlockPlanStatus::InvalidAuthority,
                  "rooted planning requires the exact authoritative catalog");
  }
  const PrxEntry* entry = nullptr;
  for (const auto& candidate : catalog.entries) {
    if (candidate.pc != entry_pc) continue;
    if (entry != nullptr) {
      return reject(RootedBlockPlanStatus::InvalidAuthority,
                    "entry catalog contains duplicate authority for the PC");
    }
    entry = &candidate;
  }
  if (entry == nullptr || entry->core != PrxEntryCore::Main ||
      entry->profile != PrxEntryProfile::Main) {
    return reject(RootedBlockPlanStatus::InvalidAuthority,
                  "requested PC lacks exact Main entry authority");
  }

  const baremetal::LoadedSegment* segment = nullptr;
  for (const auto& candidate : loaded.segments) {
    if (!same_segment(candidate, entry->segment)) continue;
    if (segment != nullptr) {
      return reject(RootedBlockPlanStatus::InvalidAuthority,
                    "entry evidence matches multiple loaded segments");
    }
    segment = &candidate;
  }
  if (segment == nullptr ||
      (segment->flags & baremetal::kElfProgramFlagExecutable) == 0U) {
    return reject(RootedBlockPlanStatus::InvalidAuthority,
                  "catalog segment evidence does not match executable image");
  }
  if (loaded.memory != nullptr) {
    return reject(
        RootedBlockPlanStatus::InvalidAuthority,
        "rooted planning requires non-destructive offline segment bytes");
  }
  if (entry_pc < segment->runtime_address) {
    return reject(RootedBlockPlanStatus::InvalidAuthority,
                  "entry precedes its cataloged segment");
  }
  const auto offset = entry_pc - segment->runtime_address;
  if ((offset & 3U) != 0U || offset >= segment->file_size) {
    return reject(RootedBlockPlanStatus::InvalidAuthority,
                  "entry is outside its aligned file-backed extent");
  }
  const auto available_words = std::min<std::size_t>(
      (segment->file_size - offset) / 4U, 128U);
  if (available_words == 0U) {
    return reject(RootedBlockPlanStatus::InvalidBlock,
                  "entry has no complete file-backed instruction window");
  }

  if (segment->attached_size != 0U ||
      segment->bytes.size() < segment->file_size) {
    return reject(RootedBlockPlanStatus::InvalidAuthority,
                  "offline segment storage is inconsistent");
  }
  const auto canonical_root = canonical_prx_root_identity(*entry);
  if (!canonical_root.succeeded()) {
    return reject(RootedBlockPlanStatus::InvalidAuthority,
                  canonical_root.diagnostic);
  }
  const auto bind_identity_field =
      [](std::string& field, const std::string& canonical) {
        if (field.empty()) {
          field = canonical;
          return true;
        }
        return field == canonical;
      };
  if (!bind_identity_field(identity.module,
                           canonical_root.identity.module)) {
    return reject(RootedBlockPlanStatus::InvalidRequest,
                  "caller module identity does not match the root");
  }
  if (!bind_identity_field(identity.segment,
                           canonical_root.identity.segment)) {
    return reject(RootedBlockPlanStatus::InvalidRequest,
                  "caller segment identity does not match the root");
  }
  if (!bind_identity_field(identity.edge, canonical_root.identity.edge)) {
    return reject(RootedBlockPlanStatus::InvalidRequest,
                  "caller edge identity does not match the root");
  }
  const auto image_identity =
      baremetal::relocated_prx_image_identity(loaded);
  if (!image_identity.succeeded()) {
    return reject(RootedBlockPlanStatus::InvalidAuthority,
                  image_identity.diagnostic);
  }
  if (identity.post_relocation_digest.empty()) {
    identity.post_relocation_digest = image_identity.digest;
  } else if (identity.post_relocation_digest != image_identity.digest) {
    return reject(RootedBlockPlanStatus::InvalidRequest,
                  "caller relocated-image digest does not match the image");
  }

  CMainBlockRequest available;
  available.base_pc = entry_pc;
  available.identity = std::move(identity);
  available.words.reserve(available_words);

  CEmitDiagnostic last_diagnostic;
  for (std::size_t index = 0U; index < available_words; ++index) {
    const auto at = static_cast<std::size_t>(offset) + index * 4U;
    available.words.push_back(
        static_cast<std::uint32_t>(segment->bytes[at]) |
        (static_cast<std::uint32_t>(segment->bytes[at + 1U]) << 8U) |
        (static_cast<std::uint32_t>(segment->bytes[at + 2U]) << 16U) |
        (static_cast<std::uint32_t>(segment->bytes[at + 3U]) << 24U));

    auto prefix = plan_main_block_prefix(available);
    last_diagnostic = prefix.validation.diagnostic;
    if (prefix.succeeded()) {
      if (!prefix.terminal.has_value()) {
        return reject(
            RootedBlockPlanStatus::InvalidBlock,
            "shared Main planner returned no terminal transfer evidence",
            std::move(prefix.validation.diagnostic));
      }
      RootedMainBlockPlan result;
      result.status = RootedBlockPlanStatus::Success;
      result.terminal = std::move(prefix.terminal);
      classify_frontier(loaded, *result.terminal, prefix.request.identity,
                        result.queue_candidates, result.unresolved_edges);
      result.request = std::move(prefix.request);
      result.grammar_diagnostic = std::move(prefix.validation.diagnostic);
      result.diagnostic = "authoritative rooted Main block planned";
      return result;
    }
    if (!prefix.needs_more_words) {
      const auto status =
          prefix.validation.status == CEmitStatus::InvalidRequest
              ? RootedBlockPlanStatus::InvalidRequest
              : RootedBlockPlanStatus::InvalidBlock;
      return reject(status,
                    "entry window is not one supported terminal Main block",
                    std::move(prefix.validation.diagnostic));
    }
  }
  return reject(RootedBlockPlanStatus::InvalidBlock,
                "entry window ends before one supported terminal Main block",
                std::move(last_diagnostic));
}

namespace {

RootedChildBlockPlan reject_child(
    const RootedChildBlockPlanStatus status, std::string diagnostic,
    CEmitDiagnostic grammar = {},
    const std::optional<std::uint32_t> existing_pc = std::nullopt) {
  RootedChildBlockPlan result;
  result.status = status;
  result.existing_pc = existing_pc;
  result.grammar_diagnostic = std::move(grammar);
  result.diagnostic = std::move(diagnostic);
  return result;
}

struct AuthoritativeParentView final {
  const CMainBlockRequest& request;
  const std::optional<CMainTerminalEvidence>& terminal;
  const std::vector<RootedQueueCandidate>& queue_candidates;
};

struct OccupiedBlockSpan final {
  std::uint64_t begin{};
  std::uint64_t end{};
};

RootedChildBlockPlan plan_authoritative_child(
    const baremetal::LoadedPrx& loaded,
    const AuthoritativeParentView parent,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem,
    const std::vector<OccupiedBlockSpan>& occupied_spans,
    const std::vector<std::string_view>& forbidden_symbols) {
  std::size_t candidate_matches = 0U;
  const RootedQueueCandidate* candidate = nullptr;
  for (const auto& authoritative_candidate : parent.queue_candidates) {
    if (!same_queue_candidate(supplied_candidate,
                              authoritative_candidate)) {
      continue;
    }
    ++candidate_matches;
    candidate = &authoritative_candidate;
  }
  if (candidate_matches != 1U || candidate == nullptr) {
    return reject_child(
        RootedChildBlockPlanStatus::InvalidCandidate,
        "supplied child is not one exact authoritative queue candidate");
  }
  if (!valid_c_symbol_stem(child_symbol_stem) ||
      std::find(forbidden_symbols.begin(), forbidden_symbols.end(),
                std::string_view(child_symbol_stem)) !=
          forbidden_symbols.end()) {
    return reject_child(
        RootedChildBlockPlanStatus::InvalidRequest,
        "child symbol stem is invalid or reuses an ancestor symbol");
  }

  const auto child_begin = static_cast<std::uint64_t>(candidate->pc);
  for (const auto& occupied : occupied_spans) {
    if (child_begin == occupied.begin) {
      return reject_child(
          RootedChildBlockPlanStatus::ExistingParent,
          "candidate is an already planned ancestor entry", {},
          candidate->pc);
    }
    if (child_begin > occupied.begin && child_begin < occupied.end) {
      return reject_child(
          RootedChildBlockPlanStatus::OverlapsParent,
          "candidate enters an ancestor block and requires alias handling");
    }
  }

  const baremetal::LoadedSegment* segment = nullptr;
  for (const auto& loaded_segment : loaded.segments) {
    if (!same_segment(loaded_segment, candidate->segment)) continue;
    if (segment != nullptr) {
      return reject_child(
          RootedChildBlockPlanStatus::InvalidCandidate,
          "candidate segment evidence matches multiple loaded segments");
    }
    segment = &loaded_segment;
  }
  if (segment == nullptr ||
      (segment->flags & baremetal::kElfProgramFlagExecutable) == 0U ||
      candidate->pc < segment->runtime_address) {
    return reject_child(
        RootedChildBlockPlanStatus::InvalidCandidate,
        "candidate segment evidence no longer names executable image bytes");
  }
  const auto offset = candidate->pc - segment->runtime_address;
  if ((offset & 3U) != 0U || offset > segment->file_size ||
      segment->file_size - offset < 4U ||
      segment->attached_size != 0U ||
      segment->bytes.size() < segment->file_size) {
    return reject_child(
        RootedChildBlockPlanStatus::InvalidCandidate,
        "candidate lacks consistent offline file-backed storage");
  }
  const auto available_words = std::min<std::size_t>(
      (segment->file_size - offset) / 4U, 128U);
  if (available_words == 0U) {
    return reject_child(
        RootedChildBlockPlanStatus::InvalidCandidate,
        "candidate has no complete instruction window");
  }

  const auto child_segment =
      encoded_segment_identity(candidate->segment);
  const auto encoded_parent_edge =
      encoded_bytes(parent.request.identity.edge);
  const auto encoded_parent_segment =
      encoded_bytes(parent.request.identity.segment);
  if (!child_segment.has_value() ||
      !encoded_parent_edge.has_value() ||
      !encoded_parent_segment.has_value() ||
      candidate->origins.empty() ||
      candidate->origins.size() >
          static_cast<std::size_t>(
              std::numeric_limits<std::uint32_t>::max()) ||
      !parent.terminal.has_value()) {
    return reject_child(
        RootedChildBlockPlanStatus::InvalidCandidate,
        "candidate identity evidence exceeds the child v1 encoding");
  }

  CBlockIdentity child_identity;
  child_identity.symbol_stem = std::move(child_symbol_stem);
  child_identity.module = parent.request.identity.module;
  child_identity.segment = *child_segment;
  child_identity.edge =
      "prx-child-v1:parent=" + *encoded_parent_edge +
      ";pseg=" + *encoded_parent_segment +
      ";entry=" + fixed_hex(parent.request.base_pc, 8) +
      ";from=" + fixed_hex(candidate->source_terminal_pc, 8) +
      ";word=" + fixed_hex(parent.terminal->raw_word, 8) +
      ";to=" + fixed_hex(candidate->pc, 8) +
      ";count=" +
      fixed_hex(static_cast<std::uint32_t>(candidate->origins.size()), 8);
  for (const auto origin : candidate->origins) {
    child_identity.edge +=
        ";k=" + fixed_hex(static_cast<std::uint8_t>(origin), 2);
  }
  child_identity.post_relocation_digest =
      candidate->post_relocation_digest;
  child_identity.last_executable_writer =
      candidate->last_executable_writer;
  child_identity.instruction_visibility_epoch =
      candidate->instruction_visibility_epoch;

  CMainBlockRequest available;
  available.base_pc = candidate->pc;
  available.identity = std::move(child_identity);
  available.words.reserve(available_words);

  CEmitDiagnostic last_diagnostic;
  for (std::size_t index = 0U; index < available_words; ++index) {
    const auto at =
        static_cast<std::size_t>(offset) + index * 4U;
    available.words.push_back(
        static_cast<std::uint32_t>(segment->bytes[at]) |
        (static_cast<std::uint32_t>(segment->bytes[at + 1U])
         << 8U) |
        (static_cast<std::uint32_t>(segment->bytes[at + 2U])
         << 16U) |
        (static_cast<std::uint32_t>(segment->bytes[at + 3U])
         << 24U));

    auto prefix = plan_main_block_prefix(available);
    last_diagnostic = prefix.validation.diagnostic;
    if (prefix.succeeded()) {
      if (!prefix.terminal.has_value()) {
        return reject_child(
            RootedChildBlockPlanStatus::InvalidBlock,
            "shared Main planner returned no child terminal evidence",
            std::move(prefix.validation.diagnostic));
      }
      const auto child_end =
          child_begin +
          static_cast<std::uint64_t>(prefix.request.words.size()) *
              4U;
      for (const auto& occupied : occupied_spans) {
        if (child_begin < occupied.end && occupied.begin < child_end) {
          return reject_child(
              RootedChildBlockPlanStatus::OverlapsParent,
              "completed child overlaps an ancestor and requires alias "
              "handling");
        }
      }

      RootedChildBlockPlan result;
      result.status = RootedChildBlockPlanStatus::Success;
      result.terminal = std::move(prefix.terminal);
      classify_frontier(loaded, *result.terminal,
                        prefix.request.identity,
                        result.queue_candidates,
                        result.unresolved_edges);
      result.request = std::move(prefix.request);
      result.grammar_diagnostic =
          std::move(prefix.validation.diagnostic);
      result.diagnostic =
          "one authoritative rooted child block planned";
      return result;
    }
    if (!prefix.needs_more_words) {
      const auto status =
          prefix.validation.status == CEmitStatus::InvalidRequest
              ? RootedChildBlockPlanStatus::InvalidRequest
              : RootedChildBlockPlanStatus::InvalidBlock;
      return reject_child(
          status,
          "candidate window is not one supported terminal Main block",
          std::move(prefix.validation.diagnostic));
    }
  }
  return reject_child(
      RootedChildBlockPlanStatus::InvalidBlock,
      "candidate window ends before one supported terminal Main block",
      std::move(last_diagnostic));
}

RootedChildBlockPlan plan_one_authoritative_child_with_alias_guard(
    const baremetal::LoadedPrx& loaded,
    const AuthoritativeParentView parent,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem,
    const std::vector<OccupiedBlockSpan>& occupied_spans,
    const std::vector<std::string_view>& forbidden_symbols) {
  auto child = plan_authoritative_child(
      loaded, parent, supplied_candidate, std::move(child_symbol_stem),
      occupied_spans, forbidden_symbols);
  if (!child.succeeded()) return child;

  const auto child_begin =
      static_cast<std::uint64_t>(child.request.base_pc);
  const auto child_end =
      child_begin +
      static_cast<std::uint64_t>(child.request.words.size()) * 4U;
  for (const auto& sibling : parent.queue_candidates) {
    if (same_queue_candidate(sibling, supplied_candidate)) continue;
    const auto sibling_begin =
        static_cast<std::uint64_t>(sibling.pc);
    if (sibling_begin > child_begin && sibling_begin < child_end) {
      return reject_child(
          RootedChildBlockPlanStatus::RequiresAliasGroup,
          "candidate contains a sibling entry and requires grouped aliases");
    }
    if (sibling_begin >= child_begin) continue;

    auto probe_symbol = "alias_probe_" + fixed_hex(sibling.pc, 8);
    while (std::find(forbidden_symbols.begin(), forbidden_symbols.end(),
                     std::string_view(probe_symbol)) !=
           forbidden_symbols.end()) {
      probe_symbol += "_internal";
    }
    const auto sibling_plan = plan_authoritative_child(
        loaded, parent, sibling, std::move(probe_symbol),
        occupied_spans, forbidden_symbols);
    if (!sibling_plan.succeeded()) {
      if (sibling_plan.status ==
              RootedChildBlockPlanStatus::ExistingParent ||
          sibling_plan.status ==
              RootedChildBlockPlanStatus::OverlapsParent) {
        continue;
      }
      return reject_child(
          RootedChildBlockPlanStatus::RequiresAliasGroup,
          "earlier sibling natural span is unresolved; later ownership "
          "requires grouped alias proof",
          sibling_plan.grammar_diagnostic);
    }
    const auto sibling_end =
        sibling_begin +
        static_cast<std::uint64_t>(
            sibling_plan.request.words.size()) *
            4U;
    if (child_begin > sibling_begin && child_begin < sibling_end) {
      return reject_child(
          RootedChildBlockPlanStatus::RequiresAliasGroup,
          "candidate is interior to a sibling host and requires grouped "
          "aliases");
    }
  }
  return child;
}

}  // namespace

RootedChildBlockPlan plan_one_rooted_child_block(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedMainBlockPlan& supplied_parent,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem) {
  if (!supplied_parent.succeeded()) {
    return reject_child(
        RootedChildBlockPlanStatus::InvalidParent,
        "one-child planning requires a successful parent plan");
  }
  const auto authoritative_parent = plan_rooted_main_block(
      loaded, catalog, supplied_parent.request.base_pc,
      supplied_parent.request.identity);
  if (!authoritative_parent.succeeded() ||
      !same_rooted_plan(supplied_parent, authoritative_parent)) {
    return reject_child(
        RootedChildBlockPlanStatus::InvalidParent,
        "supplied parent is not the exact authoritative replan");
  }

  const auto parent_begin =
      static_cast<std::uint64_t>(authoritative_parent.request.base_pc);
  const auto parent_end =
      parent_begin +
      static_cast<std::uint64_t>(
          authoritative_parent.request.words.size()) *
          4U;
  const AuthoritativeParentView parent_view{
      authoritative_parent.request, authoritative_parent.terminal,
      authoritative_parent.queue_candidates};
  const std::vector<OccupiedBlockSpan> occupied{{parent_begin, parent_end}};
  const std::vector<std::string_view> forbidden{
      authoritative_parent.request.identity.symbol_stem};
  return plan_one_authoritative_child_with_alias_guard(
      loaded, parent_view, supplied_candidate,
      std::move(child_symbol_stem), occupied, forbidden);
}

namespace {

RootedAliasGroupPlan reject_alias_group(
    const RootedAliasGroupPlanStatus status, std::string diagnostic,
    CEmitDiagnostic grammar = {}) {
  RootedAliasGroupPlan result;
  result.status = status;
  result.grammar_diagnostic = std::move(grammar);
  result.diagnostic = std::move(diagnostic);
  return result;
}

bool same_frontier_geometry(
    const std::vector<RootedQueueCandidate>& left_queue,
    const std::vector<RootedUnresolvedEdge>& left_unresolved,
    const std::vector<RootedQueueCandidate>& right_queue,
    const std::vector<RootedUnresolvedEdge>& right_unresolved) {
  if (left_queue.size() != right_queue.size() ||
      left_unresolved.size() != right_unresolved.size()) {
    return false;
  }
  for (std::size_t index = 0U; index < left_queue.size(); ++index) {
    const auto& left = left_queue[index];
    const auto& right = right_queue[index];
    if (left.pc != right.pc ||
        left.source_terminal_pc != right.source_terminal_pc ||
        !same_segment_evidence(left.segment, right.segment) ||
        left.origins != right.origins) {
      return false;
    }
  }
  for (std::size_t index = 0U; index < left_unresolved.size(); ++index) {
    const auto& left = left_unresolved[index];
    const auto& right = right_unresolved[index];
    if (left.kind != right.kind ||
        left.resolution != right.resolution ||
        left.source_terminal_pc != right.source_terminal_pc ||
        left.target_pc != right.target_pc ||
        left.target_register != right.target_register ||
        left.link_register != right.link_register) {
      return false;
    }
  }
  return true;
}

}  // namespace

namespace {

RootedAliasGroupPlan plan_two_alias_group_from_authoritative_parent(
    const baremetal::LoadedPrx& loaded,
    const AuthoritativeParentView authoritative_parent,
    const std::vector<OccupiedBlockSpan>& ancestors,
    const std::vector<std::string_view>& ancestor_symbols,
    std::string group_symbol_stem,
    std::vector<RootedAliasSymbolBinding> entry_symbols) {
  if (authoritative_parent.queue_candidates.size() != 2U) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidRequest,
        "bounded alias-group planning requires exactly two static siblings");
  }

  std::sort(entry_symbols.begin(), entry_symbols.end(),
            [](const RootedAliasSymbolBinding& left,
               const RootedAliasSymbolBinding& right) {
              return std::tie(left.pc, left.symbol_stem) <
                     std::tie(right.pc, right.symbol_stem);
            });
  if (!valid_c_symbol_stem(group_symbol_stem) ||
      entry_symbols.size() != 2U ||
      entry_symbols[0].pc !=
          authoritative_parent.queue_candidates[0].pc ||
      entry_symbols[1].pc !=
          authoritative_parent.queue_candidates[1].pc ||
      entry_symbols[0].pc == entry_symbols[1].pc ||
      !valid_c_symbol_stem(entry_symbols[0].symbol_stem) ||
      !valid_c_symbol_stem(entry_symbols[1].symbol_stem) ||
      entry_symbols[0].symbol_stem == entry_symbols[1].symbol_stem ||
      entry_symbols[0].symbol_stem == group_symbol_stem ||
      entry_symbols[1].symbol_stem == group_symbol_stem ||
      std::find(ancestor_symbols.begin(), ancestor_symbols.end(),
                std::string_view(group_symbol_stem)) !=
          ancestor_symbols.end() ||
      std::find(ancestor_symbols.begin(), ancestor_symbols.end(),
                std::string_view(entry_symbols[0].symbol_stem)) !=
          ancestor_symbols.end() ||
      std::find(ancestor_symbols.begin(), ancestor_symbols.end(),
                std::string_view(entry_symbols[1].symbol_stem)) !=
          ancestor_symbols.end()) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidRequest,
        "alias-group symbols must exactly and uniquely bind both sibling PCs");
  }

  auto forbidden_symbols = ancestor_symbols;
  forbidden_symbols.push_back(group_symbol_stem);
  const auto host = plan_authoritative_child(
      loaded,
      {authoritative_parent.request, authoritative_parent.terminal,
       authoritative_parent.queue_candidates},
      authoritative_parent.queue_candidates[0],
      entry_symbols[0].symbol_stem, ancestors, forbidden_symbols);
  if (!host.succeeded()) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidHost,
        "lower sibling is not one supported natural alias host",
        host.grammar_diagnostic);
  }
  const auto alias = plan_authoritative_child(
      loaded,
      {authoritative_parent.request, authoritative_parent.terminal,
       authoritative_parent.queue_candidates},
      authoritative_parent.queue_candidates[1],
      entry_symbols[1].symbol_stem, ancestors, forbidden_symbols);
  if (!alias.succeeded()) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidAlias,
        "higher sibling is not one supported natural alias entry",
        alias.grammar_diagnostic);
  }

  const auto host_begin =
      static_cast<std::uint64_t>(host.request.base_pc);
  const auto host_end =
      host_begin +
      static_cast<std::uint64_t>(host.request.words.size()) * 4U;
  const auto alias_begin =
      static_cast<std::uint64_t>(alias.request.base_pc);
  const auto alias_end =
      alias_begin +
      static_cast<std::uint64_t>(alias.request.words.size()) * 4U;
  if (alias_begin <= host_begin || alias_begin >= host_end) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidAlias,
        "higher sibling is not a strict interior host entry");
  }
  if (alias_end != host_end) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::RequiresHostExpansion,
        "interior sibling is not an exact suffix of the natural host");
  }
  const auto alias_word_offset =
      static_cast<std::size_t>((alias_begin - host_begin) / 4U);
  if (alias_word_offset >= host.request.words.size() ||
      alias.request.words.size() !=
          host.request.words.size() - alias_word_offset ||
      !std::equal(alias.request.words.begin(), alias.request.words.end(),
                  host.request.words.begin() +
                      static_cast<std::ptrdiff_t>(alias_word_offset)) ||
      !same_optional_terminal(host.terminal, alias.terminal) ||
      !same_frontier_geometry(
          host.queue_candidates, host.unresolved_edges,
          alias.queue_candidates, alias.unresolved_edges)) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidAlias,
        "interior sibling does not share the exact host tail and frontier");
  }

  const auto host_segment = encoded_segment_identity(
      authoritative_parent.queue_candidates[0].segment);
  const auto alias_segment = encoded_segment_identity(
      authoritative_parent.queue_candidates[1].segment);
  const auto encoded_parent_edge =
      encoded_bytes(authoritative_parent.request.identity.edge);
  const auto encoded_parent_segment =
      encoded_bytes(authoritative_parent.request.identity.segment);
  if (!host_segment.has_value() || host_segment != alias_segment ||
      !encoded_parent_edge.has_value() ||
      !encoded_parent_segment.has_value() ||
      !authoritative_parent.terminal.has_value()) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidAlias,
        "alias-group identity evidence is inconsistent");
  }

  CBlockIdentity group_identity;
  group_identity.symbol_stem = std::move(group_symbol_stem);
  group_identity.module = authoritative_parent.request.identity.module;
  group_identity.segment = *host_segment;
  group_identity.edge =
      "prx-alias-group-v1:parent=" + *encoded_parent_edge +
      ";pseg=" + *encoded_parent_segment +
      ";entry=" +
      fixed_hex(authoritative_parent.request.base_pc, 8) +
      ";from=" +
      fixed_hex(authoritative_parent.terminal->terminal_pc, 8) +
      ";word=" +
      fixed_hex(authoritative_parent.terminal->raw_word, 8) +
      ";begin=" + fixed_hex(host.request.base_pc, 8) +
      ";end=" +
      fixed_hex(static_cast<std::uint32_t>(host_end), 8) +
      ";count=00000002";
  for (const auto& candidate :
       authoritative_parent.queue_candidates) {
    group_identity.edge +=
        ";e=pc=" + fixed_hex(candidate.pc, 8) +
        ",from=" + fixed_hex(candidate.source_terminal_pc, 8) +
        ",count=" +
        fixed_hex(static_cast<std::uint32_t>(candidate.origins.size()), 8);
    for (const auto origin : candidate.origins) {
      group_identity.edge +=
          ",k=" + fixed_hex(static_cast<std::uint8_t>(origin), 2);
    }
  }
  group_identity.post_relocation_digest =
      authoritative_parent.queue_candidates[0]
          .post_relocation_digest;
  group_identity.last_executable_writer =
      authoritative_parent.queue_candidates[0]
          .last_executable_writer;
  group_identity.instruction_visibility_epoch =
      authoritative_parent.queue_candidates[0]
          .instruction_visibility_epoch;

  CMainBlockRequest shared_request = host.request;
  shared_request.identity = group_identity;
  const auto shared_prefix = plan_main_block_prefix(shared_request);
  if (!shared_prefix.succeeded() ||
      shared_prefix.request.words != shared_request.words ||
      !same_optional_terminal(shared_prefix.terminal, host.terminal)) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidHost,
        "canonical alias-group identity changed the natural host plan",
        shared_prefix.validation.diagnostic);
  }
  CMainBlockRequest alias_request = shared_request;
  alias_request.base_pc = alias.request.base_pc;
  alias_request.words = alias.request.words;
  const auto alias_prefix = plan_main_block_prefix(alias_request);
  if (!alias_prefix.succeeded() ||
      alias_prefix.request.words != alias_request.words ||
      !same_optional_terminal(alias_prefix.terminal,
                              shared_prefix.terminal)) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidAlias,
        "canonical alias-group identity changed the interior entry plan",
        alias_prefix.validation.diagnostic);
  }

  RootedAliasGroupPlan result;
  result.status = RootedAliasGroupPlanStatus::Success;
  result.shared_request = std::move(shared_request);
  result.terminal = shared_prefix.terminal;
  classify_frontier(loaded, *result.terminal,
                    result.shared_request.identity,
                    result.queue_candidates,
                    result.unresolved_edges);
  const auto encoded_group_edge =
      encoded_bytes(result.shared_request.identity.edge);
  if (!encoded_group_edge.has_value()) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidAlias,
        "canonical alias-group edge exceeds the entry v1 encoding");
  }
  result.entries.reserve(2U);
  for (std::size_t index = 0U; index < 2U; ++index) {
    RootedAliasEntryPlan entry;
    entry.candidate =
        authoritative_parent.queue_candidates[index];
    entry.identity.symbol_stem =
        std::move(entry_symbols[index].symbol_stem);
    entry.identity.module = result.shared_request.identity.module;
    entry.identity.segment = result.shared_request.identity.segment;
    entry.identity.edge =
        "prx-alias-entry-v1:group=" + *encoded_group_edge +
        ";pc=" + fixed_hex(entry.candidate.pc, 8);
    entry.identity.post_relocation_digest =
        result.shared_request.identity.post_relocation_digest;
    entry.identity.last_executable_writer =
        result.shared_request.identity.last_executable_writer;
    entry.identity.instruction_visibility_epoch =
        result.shared_request.identity.instruction_visibility_epoch;
    entry.word_offset =
        (entry.candidate.pc - result.shared_request.base_pc) / 4U;
    result.entries.push_back(std::move(entry));
  }
  result.grammar_diagnostic =
      shared_prefix.validation.diagnostic;
  result.diagnostic =
      "one authoritative two-entry grouped alias cohort planned";
  return result;
}

}  // namespace

RootedAliasGroupPlan plan_two_rooted_alias_group(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedMainBlockPlan& supplied_parent,
    std::string group_symbol_stem,
    std::vector<RootedAliasSymbolBinding> entry_symbols) {
  if (!supplied_parent.succeeded()) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidRoot,
        "root alias-group planning requires a successful parent plan");
  }
  const auto authoritative_parent = plan_rooted_main_block(
      loaded, catalog, supplied_parent.request.base_pc,
      supplied_parent.request.identity);
  if (!authoritative_parent.succeeded() ||
      !same_rooted_plan(supplied_parent, authoritative_parent)) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidRoot,
        "supplied alias-group parent is not the exact authoritative root");
  }

  const auto parent_begin =
      static_cast<std::uint64_t>(authoritative_parent.request.base_pc);
  const auto parent_end =
      parent_begin +
      static_cast<std::uint64_t>(
          authoritative_parent.request.words.size()) *
          4U;
  const std::vector<OccupiedBlockSpan> ancestors{
      {parent_begin, parent_end}};
  const std::vector<std::string_view> ancestor_symbols{
      authoritative_parent.request.identity.symbol_stem};
  return plan_two_alias_group_from_authoritative_parent(
      loaded,
      {authoritative_parent.request, authoritative_parent.terminal,
       authoritative_parent.queue_candidates},
      ancestors, ancestor_symbols, std::move(group_symbol_stem),
      std::move(entry_symbols));
}

RootedAliasGroupPlan plan_two_rooted_child_alias_group(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedMainBlockPlan& supplied_root,
    const RootedQueueCandidate& supplied_parent_candidate,
    const RootedChildBlockPlan& supplied_parent,
    std::string group_symbol_stem,
    std::vector<RootedAliasSymbolBinding> entry_symbols) {
  if (!supplied_root.succeeded()) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidRoot,
        "alias-group planning requires a successful authoritative root");
  }
  const auto authoritative_root = plan_rooted_main_block(
      loaded, catalog, supplied_root.request.base_pc,
      supplied_root.request.identity);
  if (!authoritative_root.succeeded() ||
      !same_rooted_plan(supplied_root, authoritative_root)) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidRoot,
        "supplied alias-group root is not the exact authoritative replan");
  }

  std::size_t parent_candidate_matches = 0U;
  for (const auto& candidate : authoritative_root.queue_candidates) {
    if (same_queue_candidate(candidate, supplied_parent_candidate)) {
      ++parent_candidate_matches;
    }
  }
  if (parent_candidate_matches != 1U) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidParentCandidate,
        "supplied parent is not one exact root queue candidate");
  }
  if (!supplied_parent.succeeded()) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidParent,
        "alias-group planning requires a successful child parent");
  }
  const auto authoritative_parent = plan_one_rooted_child_block(
      loaded, catalog, authoritative_root, supplied_parent_candidate,
      supplied_parent.request.identity.symbol_stem);
  if (!authoritative_parent.succeeded() ||
      !same_child_plan(supplied_parent, authoritative_parent)) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidParent,
        "supplied alias-group parent is not the exact authoritative child");
  }

  const auto root_begin =
      static_cast<std::uint64_t>(authoritative_root.request.base_pc);
  const auto root_end =
      root_begin +
      static_cast<std::uint64_t>(
          authoritative_root.request.words.size()) *
          4U;
  const auto parent_begin =
      static_cast<std::uint64_t>(authoritative_parent.request.base_pc);
  const auto parent_end =
      parent_begin +
      static_cast<std::uint64_t>(
          authoritative_parent.request.words.size()) *
          4U;
  const std::vector<OccupiedBlockSpan> ancestors{
      {root_begin, root_end}, {parent_begin, parent_end}};
  const std::vector<std::string_view> ancestor_symbols{
      authoritative_root.request.identity.symbol_stem,
      authoritative_parent.request.identity.symbol_stem};
  return plan_two_alias_group_from_authoritative_parent(
      loaded,
      {authoritative_parent.request, authoritative_parent.terminal,
       authoritative_parent.queue_candidates},
      ancestors, ancestor_symbols, std::move(group_symbol_stem),
      std::move(entry_symbols));
}

RootedChildBlockPlan plan_one_rooted_alias_group_child_block(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedMainBlockPlan& supplied_root,
    const RootedQueueCandidate& supplied_parent_candidate,
    const RootedChildBlockPlan& supplied_parent,
    const RootedAliasGroupPlan& supplied_group,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem) {
  if (!supplied_group.succeeded() ||
      supplied_group.entries.size() != 2U) {
    return reject_child(
        RootedChildBlockPlanStatus::InvalidParent,
        "group-child planning requires one successful exact alias group");
  }
  std::vector<RootedAliasSymbolBinding> entry_symbols;
  entry_symbols.reserve(supplied_group.entries.size());
  for (const auto& entry : supplied_group.entries) {
    entry_symbols.push_back(
        {entry.candidate.pc, entry.identity.symbol_stem});
  }
  const auto authoritative_group =
      plan_two_rooted_child_alias_group(
          loaded, catalog, supplied_root, supplied_parent_candidate,
          supplied_parent,
          supplied_group.shared_request.identity.symbol_stem,
          std::move(entry_symbols));
  if (!authoritative_group.succeeded() ||
      !same_alias_group_plan(supplied_group, authoritative_group)) {
    return reject_child(
        RootedChildBlockPlanStatus::InvalidParent,
        "supplied alias group is not the exact authoritative replan");
  }

  const auto root_begin =
      static_cast<std::uint64_t>(supplied_root.request.base_pc);
  const auto root_end =
      root_begin +
      static_cast<std::uint64_t>(supplied_root.request.words.size()) *
          4U;
  const auto parent_begin =
      static_cast<std::uint64_t>(supplied_parent.request.base_pc);
  const auto parent_end =
      parent_begin +
      static_cast<std::uint64_t>(supplied_parent.request.words.size()) *
          4U;
  const auto group_begin = static_cast<std::uint64_t>(
      authoritative_group.shared_request.base_pc);
  const auto group_end =
      group_begin +
      static_cast<std::uint64_t>(
          authoritative_group.shared_request.words.size()) *
          4U;
  const std::vector<OccupiedBlockSpan> occupied{
      {root_begin, root_end},
      {parent_begin, parent_end},
      {group_begin, group_end}};
  const std::vector<std::string_view> forbidden{
      supplied_root.request.identity.symbol_stem,
      supplied_parent.request.identity.symbol_stem,
      authoritative_group.shared_request.identity.symbol_stem,
      authoritative_group.entries[0].identity.symbol_stem,
      authoritative_group.entries[1].identity.symbol_stem};
  return plan_one_authoritative_child_with_alias_guard(
      loaded,
      {authoritative_group.shared_request, authoritative_group.terminal,
       authoritative_group.queue_candidates},
      supplied_candidate, std::move(child_symbol_stem), occupied,
      forbidden);
}

RootedAliasGroupPlan plan_two_rooted_nested_alias_group(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedMainBlockPlan& supplied_root,
    const RootedQueueCandidate& supplied_parent_candidate,
    const RootedChildBlockPlan& supplied_parent,
    const RootedAliasGroupPlan& supplied_parent_group,
    std::string group_symbol_stem,
    std::vector<RootedAliasSymbolBinding> entry_symbols) {
  if (!supplied_parent_group.succeeded() ||
      supplied_parent_group.entries.size() != 2U) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidParent,
        "nested alias planning requires one successful exact parent group");
  }
  std::vector<RootedAliasSymbolBinding> parent_entry_symbols;
  parent_entry_symbols.reserve(supplied_parent_group.entries.size());
  for (const auto& entry : supplied_parent_group.entries) {
    parent_entry_symbols.push_back(
        {entry.candidate.pc, entry.identity.symbol_stem});
  }
  const auto authoritative_parent_group =
      plan_two_rooted_child_alias_group(
          loaded, catalog, supplied_root, supplied_parent_candidate,
          supplied_parent,
          supplied_parent_group.shared_request.identity.symbol_stem,
          std::move(parent_entry_symbols));
  if (!authoritative_parent_group.succeeded() ||
      !same_alias_group_plan(supplied_parent_group,
                             authoritative_parent_group)) {
    return reject_alias_group(
        RootedAliasGroupPlanStatus::InvalidParent,
        "supplied parent alias group is not the exact authoritative replan");
  }

  const auto root_begin =
      static_cast<std::uint64_t>(supplied_root.request.base_pc);
  const auto root_end =
      root_begin +
      static_cast<std::uint64_t>(supplied_root.request.words.size()) *
          4U;
  const auto parent_begin =
      static_cast<std::uint64_t>(supplied_parent.request.base_pc);
  const auto parent_end =
      parent_begin +
      static_cast<std::uint64_t>(supplied_parent.request.words.size()) *
          4U;
  const auto parent_group_begin = static_cast<std::uint64_t>(
      authoritative_parent_group.shared_request.base_pc);
  const auto parent_group_end =
      parent_group_begin +
      static_cast<std::uint64_t>(
          authoritative_parent_group.shared_request.words.size()) *
          4U;
  const std::vector<OccupiedBlockSpan> ancestors{
      {root_begin, root_end},
      {parent_begin, parent_end},
      {parent_group_begin, parent_group_end}};
  const std::vector<std::string_view> ancestor_symbols{
      supplied_root.request.identity.symbol_stem,
      supplied_parent.request.identity.symbol_stem,
      authoritative_parent_group.shared_request.identity.symbol_stem,
      authoritative_parent_group.entries[0].identity.symbol_stem,
      authoritative_parent_group.entries[1].identity.symbol_stem};
  return plan_two_alias_group_from_authoritative_parent(
      loaded,
      {authoritative_parent_group.shared_request,
       authoritative_parent_group.terminal,
       authoritative_parent_group.queue_candidates},
      ancestors, ancestor_symbols, std::move(group_symbol_stem),
      std::move(entry_symbols));
}

}  // namespace psprecomp::recompiler::discovery
