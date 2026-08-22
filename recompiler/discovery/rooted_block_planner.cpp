#include "rooted_block_planner.hpp"

#include "prx_image_identity.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iomanip>
#include <iterator>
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

bool same_existing_alias_plan(
    const RootedExistingAliasEntryPlan& left,
    const RootedExistingAliasEntryPlan& right) {
  return left.transaction_node_id == right.transaction_node_id &&
         left.source_node_id == right.source_node_id &&
         left.owner_node_id == right.owner_node_id &&
         same_queue_candidate(left.candidate, right.candidate) &&
         same_identity(left.identity, right.identity) &&
         left.word_offset == right.word_offset;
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

std::string edge_reference(const std::string& edge) {
  static constexpr char kDomain[] =
      "psprecomp.prx-edge-reference.v2";
  crypto::Sha256 digest;
  digest.update(
      reinterpret_cast<const std::uint8_t*>(kDomain),
      sizeof(kDomain));
  const auto size = static_cast<std::uint64_t>(edge.size());
  const std::array<std::uint8_t, 8U> encoded_size{{
      static_cast<std::uint8_t>(size),
      static_cast<std::uint8_t>(size >> 8U),
      static_cast<std::uint8_t>(size >> 16U),
      static_cast<std::uint8_t>(size >> 24U),
      static_cast<std::uint8_t>(size >> 32U),
      static_cast<std::uint8_t>(size >> 40U),
      static_cast<std::uint8_t>(size >> 48U),
      static_cast<std::uint8_t>(size >> 56U),
  }};
  digest.update(encoded_size.data(), encoded_size.size());
  digest.update(
      reinterpret_cast<const std::uint8_t*>(edge.data()),
      edge.size());
  return "sha256:" + digest.finish().lower_hex();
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
    case CMainTerminalKind::BranchNegative:
    case CMainTerminalKind::BranchNonNegative:
    case CMainTerminalKind::BranchNegativeLink:
    case CMainTerminalKind::BranchNonNegativeLink:
    case CMainTerminalKind::BranchPositive:
    case CMainTerminalKind::BranchLessEqualZero:
    case CMainTerminalKind::BranchEqual:
    case CMainTerminalKind::BranchNotEqual:
    case CMainTerminalKind::BranchFpuFalse:
    case CMainTerminalKind::BranchFpuTrue:
      add_static_edge(loaded, RootedEdgeKind::BranchTaken,
                      terminal.terminal_pc, *terminal.direct_target_pc,
                      identity, queue, unresolved);
      add_static_edge(loaded, RootedEdgeKind::BranchFallthrough,
                      terminal.terminal_pc, *terminal.fallthrough_pc,
                      identity, queue, unresolved);
      break;
    case CMainTerminalKind::BranchEqualLikely:
    case CMainTerminalKind::BranchNotEqualLikely:
    case CMainTerminalKind::BranchPositiveLikely:
    case CMainTerminalKind::BranchLessEqualZeroLikely:
    case CMainTerminalKind::BranchNegativeLikely:
    case CMainTerminalKind::BranchNonNegativeLikely:
    case CMainTerminalKind::BranchNegativeLinkLikely:
    case CMainTerminalKind::BranchNonNegativeLinkLikely:
    case CMainTerminalKind::BranchFpuFalseLikely:
    case CMainTerminalKind::BranchFpuTrueLikely:
      add_static_edge(loaded, RootedEdgeKind::LikelyBranchTaken,
                      terminal.terminal_pc, *terminal.direct_target_pc,
                      identity, queue, unresolved);
      add_static_edge(loaded, RootedEdgeKind::LikelyBranchAnnulFallthrough,
                      terminal.terminal_pc, *terminal.fallthrough_pc,
                      identity, queue, unresolved);
      break;
    case CMainTerminalKind::Syscall:
    case CMainTerminalKind::Breakpoint:
      // Control leaves through a guest exception vector, which is not a
      // statically known successor, so these contribute no edge.
      break;
    case CMainTerminalKind::Barrier:
      // A barrier terminal does have a statically known successor: SYNC is
      // architecturally linear and its block simply ends at it.
      add_static_edge(loaded, RootedEdgeKind::BarrierFallthrough,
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
      (segment->file_size - offset) / 4U, 256U);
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
  for (std::size_t index = 0U; index < available_words; ++index) {
    const auto at = static_cast<std::size_t>(offset) + index * 4U;
    available.words.push_back(
        static_cast<std::uint32_t>(segment->bytes[at]) |
        (static_cast<std::uint32_t>(segment->bytes[at + 1U]) << 8U) |
        (static_cast<std::uint32_t>(segment->bytes[at + 2U]) << 16U) |
        (static_cast<std::uint32_t>(segment->bytes[at + 3U]) << 24U));
  }
  auto prefix = plan_main_block_prefix(available);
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
  if (prefix.needs_more_words) {
    return reject(
        RootedBlockPlanStatus::InvalidBlock,
        "entry window ends before one supported terminal Main block",
        std::move(prefix.validation.diagnostic));
  }
  const auto status =
      prefix.validation.status == CEmitStatus::InvalidRequest
          ? RootedBlockPlanStatus::InvalidRequest
          : RootedBlockPlanStatus::InvalidBlock;
  return reject(status,
                "entry window is not one supported terminal Main block",
                std::move(prefix.validation.diagnostic));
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
      (segment->file_size - offset) / 4U, 256U);
  if (available_words == 0U) {
    return reject_child(
        RootedChildBlockPlanStatus::InvalidCandidate,
        "candidate has no complete instruction window");
  }

  const auto child_segment =
      encoded_segment_identity(candidate->segment);
  const auto parent_edge_reference =
      edge_reference(parent.request.identity.edge);
  const auto encoded_parent_segment =
      encoded_bytes(parent.request.identity.segment);
  if (!child_segment.has_value() ||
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
      "prx-child-v2:parent=" + parent_edge_reference +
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
  }
  auto prefix = plan_main_block_prefix(available);
  if (prefix.succeeded()) {
    if (!prefix.terminal.has_value()) {
      return reject_child(
          RootedChildBlockPlanStatus::InvalidBlock,
          "shared Main planner returned no child terminal evidence",
          std::move(prefix.validation.diagnostic));
    }
    const auto child_end =
        child_begin +
        static_cast<std::uint64_t>(prefix.request.words.size()) * 4U;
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
    classify_frontier(loaded, *result.terminal, prefix.request.identity,
                      result.queue_candidates, result.unresolved_edges);
    result.request = std::move(prefix.request);
    result.grammar_diagnostic = std::move(prefix.validation.diagnostic);
    result.diagnostic = "one authoritative rooted child block planned";
    return result;
  }
  if (prefix.needs_more_words) {
    return reject_child(
        RootedChildBlockPlanStatus::InvalidBlock,
        "candidate window ends before one supported terminal Main block",
        std::move(prefix.validation.diagnostic));
  }
  const auto status =
      prefix.validation.status == CEmitStatus::InvalidRequest
          ? RootedChildBlockPlanStatus::InvalidRequest
          : RootedChildBlockPlanStatus::InvalidBlock;
  return reject_child(
      status, "candidate window is not one supported terminal Main block",
      std::move(prefix.validation.diagnostic));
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
  const auto parent_edge_reference =
      edge_reference(authoritative_parent.request.identity.edge);
  const auto encoded_parent_segment =
      encoded_bytes(authoritative_parent.request.identity.segment);
  if (!host_segment.has_value() || host_segment != alias_segment ||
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
      "prx-alias-group-v2:parent=" + parent_edge_reference +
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
  const auto group_edge_reference =
      edge_reference(result.shared_request.identity.edge);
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
        "prx-alias-entry-v2:group=" + group_edge_reference +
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

namespace {

constexpr const char* kDiscoveryGraphDiagnostic =
    "authoritative rooted discovery graph planned";

RootedDiscoveryGraphPlan reject_discovery_graph(
    const RootedDiscoveryGraphStatus status, std::string diagnostic) {
  RootedDiscoveryGraphPlan result;
  result.status = status;
  result.diagnostic = std::move(diagnostic);
  return result;
}

struct GraphOwnedSpan final {
  std::uint64_t begin{};
  std::uint64_t end{};
  std::uint32_t owner_node_id{};
  std::vector<std::uint32_t> declared_entries;
};

struct GraphReplayState final {
  RootedDiscoveryGraphPlan graph;
  std::vector<GraphOwnedSpan> spans;
  std::vector<std::string> symbols;
  std::vector<std::vector<bool>> consumed_candidates;
};

struct GraphParentPointers final {
  const CMainBlockRequest* request{};
  const std::optional<CMainTerminalEvidence>* terminal{};
  const std::vector<RootedQueueCandidate>* queue_candidates{};
  const std::vector<RootedUnresolvedEdge>* unresolved_edges{};
};

GraphParentPointers graph_parent(
    const RootedDiscoveryGraphPlan& graph,
    const std::uint32_t node_id) {
  if (node_id == 0U) {
    return {&graph.root.request, &graph.root.terminal,
            &graph.root.queue_candidates,
            &graph.root.unresolved_edges};
  }
  if (node_id > graph.nodes.size()) return {};
  const auto& stored = graph.nodes[node_id - 1U].plan;
  if (const auto* child =
          std::get_if<RootedChildBlockPlan>(&stored)) {
    return {&child->request, &child->terminal,
            &child->queue_candidates, &child->unresolved_edges};
  }
  const auto* group = std::get_if<RootedAliasGroupPlan>(&stored);
  if (group == nullptr) return {};
  return {&group->shared_request, &group->terminal,
          &group->queue_candidates, &group->unresolved_edges};
}

GraphParentPointers effective_graph_parent(
    const RootedDiscoveryGraphPlan& graph,
    const std::uint32_t node_id) {
  auto result = graph_parent(graph, node_id);
  for (const auto& expansion : graph.owner_expansions) {
    if (expansion.owner_node_id != node_id) continue;
    result = {&expansion.shared_plan.request,
              &expansion.shared_plan.terminal,
              &expansion.shared_plan.queue_candidates,
              &expansion.shared_plan.unresolved_edges};
  }
  return result;
}

std::vector<std::string_view> graph_symbol_views(
    const std::vector<std::string>& symbols) {
  std::vector<std::string_view> result;
  result.reserve(symbols.size());
  for (const auto& symbol : symbols) result.push_back(symbol);
  return result;
}

std::vector<OccupiedBlockSpan> graph_occupied_spans(
    const std::vector<GraphOwnedSpan>& spans) {
  std::vector<OccupiedBlockSpan> result;
  result.reserve(spans.size());
  for (const auto& span : spans) {
    result.push_back({span.begin, span.end});
  }
  return result;
}

bool graph_node_is_ancestor(
    const RootedDiscoveryGraphPlan& graph,
    const std::uint32_t possible_ancestor,
    std::uint32_t parent_node_id) {
  if (possible_ancestor == 0U) return true;
  while (parent_node_id != 0U) {
    if (parent_node_id == possible_ancestor) return true;
    if (parent_node_id > graph.nodes.size()) return false;
    parent_node_id =
        graph.nodes[parent_node_id - 1U].parent_node_id;
  }
  return false;
}

bool declared_entry(const GraphOwnedSpan& span,
                    const std::uint32_t pc) {
  return std::find(span.declared_entries.begin(),
                   span.declared_entries.end(),
                   pc) != span.declared_entries.end();
}

const std::vector<RootedQueueCandidate>* graph_queue(
    const RootedDiscoveryGraphPlan& graph,
    const std::uint32_t node_id) {
  const auto parent = graph_parent(graph, node_id);
  return parent.queue_candidates;
}

std::optional<std::size_t> exact_candidate_index(
    const std::vector<RootedQueueCandidate>& candidates,
    const RootedQueueCandidate& supplied) {
  std::optional<std::size_t> match;
  for (std::size_t index = 0U; index < candidates.size();
       ++index) {
    if (!same_queue_candidate(candidates[index], supplied)) continue;
    if (match.has_value()) return std::nullopt;
    match = index;
  }
  return match;
}

struct GraphNodeGeometry final {
  std::uint64_t begin{};
  std::uint64_t end{};
  std::vector<std::uint32_t> declared_entries;
  const std::vector<RootedQueueCandidate>* queue_candidates{};
};

GraphNodeGeometry graph_node_geometry(
    const RootedDiscoveryNodePlan& plan) {
  GraphNodeGeometry result;
  if (const auto* child =
          std::get_if<RootedChildBlockPlan>(&plan)) {
    result.begin = child->request.base_pc;
    result.end =
        result.begin +
        static_cast<std::uint64_t>(child->request.words.size()) *
            4U;
    result.declared_entries.push_back(child->request.base_pc);
    result.queue_candidates = &child->queue_candidates;
    return result;
  }
  const auto& group = std::get<RootedAliasGroupPlan>(plan);
  result.begin = group.shared_request.base_pc;
  result.end =
      result.begin +
      static_cast<std::uint64_t>(
          group.shared_request.words.size()) *
          4U;
  result.declared_entries.reserve(group.entries.size());
  for (const auto& entry : group.entries) {
    result.declared_entries.push_back(entry.candidate.pc);
  }
  result.queue_candidates = &group.queue_candidates;
  return result;
}

struct GraphAliasExemption final {
  std::uint32_t owner_node_id{};
  std::uint32_t pc{};
};

bool graph_alias_exempted(
    const std::vector<GraphAliasExemption>& exemptions,
    const std::uint32_t owner_node_id, const std::uint32_t pc) {
  return std::find_if(
             exemptions.begin(), exemptions.end(),
             [owner_node_id, pc](const GraphAliasExemption& exemption) {
               return exemption.owner_node_id == owner_node_id &&
                      exemption.pc == pc;
             }) != exemptions.end();
}

bool add_graph_node(
    GraphReplayState& state, const std::uint32_t parent_node_id,
    RootedDiscoveryNodePlan plan,
    const std::vector<GraphAliasExemption>& alias_exemptions,
    std::string& diagnostic,
    const std::optional<RootedBorrowedDelayPlan>& borrowed_delay =
        std::nullopt) {
  if (state.graph.nodes.size() >=
      static_cast<std::size_t>(
          std::numeric_limits<std::uint32_t>::max())) {
    diagnostic = "discovery graph exhausted stable node IDs";
    return false;
  }
  if (parent_node_id >=
      static_cast<std::uint64_t>(state.graph.nodes.size()) + 1U) {
    diagnostic = "discovery node parent is not topologically earlier";
    return false;
  }
  const auto parent = graph_parent(state.graph, parent_node_id);
  if (parent.queue_candidates == nullptr ||
      parent_node_id >= state.consumed_candidates.size()) {
    diagnostic = "discovery node parent has no replayed frontier";
    return false;
  }

  auto next_consumed = state.consumed_candidates;
  if (const auto* child =
          std::get_if<RootedChildBlockPlan>(&plan)) {
    std::optional<std::size_t> match;
    for (std::size_t index = 0U;
         index < parent.queue_candidates->size(); ++index) {
      if ((*parent.queue_candidates)[index].pc !=
          child->request.base_pc) {
        continue;
      }
      if (match.has_value()) {
        diagnostic =
            "child base PC is not a unique parent frontier member";
        return false;
      }
      match = index;
    }
    if (!match.has_value() ||
        next_consumed[parent_node_id][*match]) {
      diagnostic =
          "child does not consume one exact pending parent candidate";
      return false;
    }
    next_consumed[parent_node_id][*match] = true;
  } else {
    const auto& group = std::get<RootedAliasGroupPlan>(plan);
    if (group.entries.size() !=
            parent.queue_candidates->size() ||
        group.entries.size() != 2U) {
      diagnostic =
          "alias group does not consume the complete two-entry frontier";
      return false;
    }
    for (std::size_t index = 0U;
         index < parent.queue_candidates->size(); ++index) {
      if (next_consumed[parent_node_id][index] ||
          !same_queue_candidate(
              group.entries[index].candidate,
              (*parent.queue_candidates)[index])) {
        diagnostic =
            "alias group does not consume exact pending parent candidates";
        return false;
      }
      next_consumed[parent_node_id][index] = true;
    }
  }

  auto geometry = graph_node_geometry(plan);
  const auto new_node_id = static_cast<std::uint32_t>(
      state.graph.nodes.size() + 1U);
  if (borrowed_delay.has_value()) {
    const auto* child = std::get_if<RootedChildBlockPlan>(&plan);
    const GraphOwnedSpan* delay_owner = nullptr;
    for (const auto& span : state.spans) {
      if (span.owner_node_id != borrowed_delay->owner_node_id) continue;
      if (delay_owner != nullptr) {
        diagnostic = "borrowed-delay owner span is not unique";
        return false;
      }
      delay_owner = &span;
    }
    if (child == nullptr || !child->terminal.has_value() ||
        borrowed_delay->transaction_node_id != new_node_id ||
        borrowed_delay->owner_node_id >= new_node_id ||
        borrowed_delay->delay_pc != child->terminal->delay_pc ||
        delay_owner == nullptr ||
        delay_owner->begin != borrowed_delay->delay_pc ||
        !declared_entry(*delay_owner, borrowed_delay->delay_pc) ||
        geometry.end !=
            static_cast<std::uint64_t>(borrowed_delay->delay_pc) + 4U) {
      diagnostic =
          "borrowed delay is not the final word and declared owner entry";
      return false;
    }
    geometry.end = borrowed_delay->delay_pc;
  }
  if (geometry.begin >= geometry.end ||
      geometry.queue_candidates == nullptr) {
    diagnostic = "discovery node has no nonempty ownership span";
    return false;
  }
  for (const auto& occupied : state.spans) {
    if (geometry.begin < occupied.end &&
        occupied.begin < geometry.end) {
      diagnostic =
          "discovery node ownership overlaps an existing graph span";
      return false;
    }
  }

  for (const auto& exemption : alias_exemptions) {
    if (exemption.owner_node_id != new_node_id) continue;
    if (exemption.pc <= geometry.begin ||
        exemption.pc >= geometry.end) {
      diagnostic =
          "new-owner alias exemption is outside the ownership interior";
      return false;
    }
    geometry.declared_entries.push_back(exemption.pc);
  }
  for (const auto& candidate : *geometry.queue_candidates) {
    if (candidate.pc <= geometry.begin ||
        candidate.pc >= geometry.end ||
        std::find(geometry.declared_entries.begin(),
                  geometry.declared_entries.end(),
                  candidate.pc) !=
            geometry.declared_entries.end()) {
      continue;
    }
    if (!graph_alias_exempted(
            alias_exemptions, new_node_id, candidate.pc)) {
      diagnostic =
          "new frontier enters its own undeclared ownership interior";
      return false;
    }
    geometry.declared_entries.push_back(candidate.pc);
  }
  std::sort(geometry.declared_entries.begin(),
            geometry.declared_entries.end());
  geometry.declared_entries.erase(
      std::unique(geometry.declared_entries.begin(),
                  geometry.declared_entries.end()),
      geometry.declared_entries.end());

  for (const auto& candidate : *geometry.queue_candidates) {
    for (const auto& occupied : state.spans) {
      if (candidate.pc <= occupied.begin ||
          candidate.pc >= occupied.end ||
          declared_entry(occupied, candidate.pc)) {
        continue;
      }
      if (!graph_node_is_ancestor(
              state.graph, occupied.owner_node_id,
              parent_node_id) &&
          !graph_alias_exempted(
              alias_exemptions, occupied.owner_node_id,
              candidate.pc)) {
        diagnostic =
            "new frontier enters an undeclared interior owned by a "
            "non-ancestor graph node";
        return false;
      }
    }
  }

  for (std::uint32_t owner_node_id = 0U;
       owner_node_id < state.consumed_candidates.size();
       ++owner_node_id) {
    const auto* queue = graph_queue(state.graph, owner_node_id);
    if (queue == nullptr ||
        queue->size() != next_consumed[owner_node_id].size()) {
      diagnostic = "replayed pending frontier cardinality is inconsistent";
      return false;
    }
    for (std::size_t index = 0U; index < queue->size(); ++index) {
      if (next_consumed[owner_node_id][index]) continue;
      const auto pc = (*queue)[index].pc;
      if (pc <= geometry.begin || pc >= geometry.end ||
          std::find(geometry.declared_entries.begin(),
                    geometry.declared_entries.end(),
                    pc) != geometry.declared_entries.end()) {
        continue;
      }
      diagnostic =
          "new ownership span captures an undeclared pending entry from "
          "another graph frontier";
      return false;
    }
  }

  const auto new_frontier_size =
      geometry.queue_candidates->size();
  state.spans.push_back(
      {geometry.begin, geometry.end, new_node_id,
       geometry.declared_entries});
  if (const auto* child =
          std::get_if<RootedChildBlockPlan>(&plan)) {
    state.symbols.push_back(child->request.identity.symbol_stem);
  } else {
    const auto& group = std::get<RootedAliasGroupPlan>(plan);
    state.symbols.push_back(
        group.shared_request.identity.symbol_stem);
    for (const auto& entry : group.entries) {
      state.symbols.push_back(entry.identity.symbol_stem);
    }
  }
  state.graph.nodes.push_back(
      {parent_node_id, std::move(plan)});
  if (borrowed_delay.has_value()) {
    state.graph.borrowed_delays.push_back(*borrowed_delay);
  }
  next_consumed.push_back(std::vector<bool>(
      new_frontier_size, false));
  state.consumed_candidates = std::move(next_consumed);
  return true;
}

bool plan_existing_aliases_for_child(
    const baremetal::LoadedPrx& loaded,
    const GraphReplayState& state,
    const RootedChildBlockPlan& child,
    std::vector<RootedExistingAliasSymbolBinding> bindings,
    std::vector<RootedExistingAliasEntryPlan>& plans,
    std::string& diagnostic) {
  if (state.graph.nodes.size() >=
      static_cast<std::size_t>(
          std::numeric_limits<std::uint32_t>::max())) {
    diagnostic = "discovery graph exhausted stable node IDs";
    return false;
  }
  struct Collision final {
    std::uint32_t owner_node_id{};
    std::uint64_t owner_begin{};
    std::uint64_t owner_end{};
    bool owner_is_source{};
    const RootedQueueCandidate* candidate{};
  };
  const auto source_node_id = static_cast<std::uint32_t>(
      state.graph.nodes.size() + 1U);
  const auto source_begin =
      static_cast<std::uint64_t>(child.request.base_pc);
  const auto source_end =
      source_begin +
      static_cast<std::uint64_t>(child.request.words.size()) * 4U;
  std::vector<Collision> collisions;
  for (const auto& candidate : child.queue_candidates) {
    for (const auto& occupied : state.spans) {
      if (candidate.pc <= occupied.begin ||
          candidate.pc >= occupied.end ||
          declared_entry(occupied, candidate.pc)) {
        continue;
      }
      collisions.push_back(
          {occupied.owner_node_id, occupied.begin, occupied.end,
           false, &candidate});
    }
    if (candidate.pc > source_begin &&
        candidate.pc < source_end) {
      collisions.push_back(
          {source_node_id, source_begin, source_end, true,
           &candidate});
    }
  }
  std::sort(collisions.begin(), collisions.end(),
            [](const Collision& left, const Collision& right) {
              return std::tie(left.owner_node_id,
                              left.candidate->pc) <
                     std::tie(right.owner_node_id,
                              right.candidate->pc);
            });
  std::sort(
      bindings.begin(), bindings.end(),
      [](const RootedExistingAliasSymbolBinding& left,
         const RootedExistingAliasSymbolBinding& right) {
        return std::tie(left.owner_node_id, left.pc,
                        left.symbol_stem) <
               std::tie(right.owner_node_id, right.pc,
                        right.symbol_stem);
      });
  if (bindings.size() != collisions.size()) {
    diagnostic =
        "existing-alias transaction must bind every new "
        "interior edge exactly once (expected " +
        std::to_string(collisions.size()) + ", supplied " +
        std::to_string(bindings.size()) + ")";
    for (const auto& collision : collisions) {
      diagnostic +=
          "; owner=" + std::to_string(collision.owner_node_id) +
          ",pc=0x" + fixed_hex(collision.candidate->pc, 8);
    }
    return false;
  }

  plans.clear();
  plans.reserve(collisions.size());
  std::vector<std::string_view> transaction_symbols;
  transaction_symbols.reserve(bindings.size());
  for (std::size_t index = 0U; index < collisions.size();
       ++index) {
    const auto& collision = collisions[index];
    const auto& binding = bindings[index];
    if (binding.owner_node_id !=
            collision.owner_node_id ||
        binding.pc != collision.candidate->pc ||
        !valid_c_symbol_stem(binding.symbol_stem) ||
        std::find(state.symbols.begin(), state.symbols.end(),
                  binding.symbol_stem) != state.symbols.end() ||
        binding.symbol_stem ==
            child.request.identity.symbol_stem ||
        std::find(transaction_symbols.begin(),
                  transaction_symbols.end(),
                  std::string_view(binding.symbol_stem)) !=
            transaction_symbols.end()) {
      diagnostic =
          "existing-alias symbols must uniquely bind the exact "
          "interior collisions";
      return false;
    }
    transaction_symbols.push_back(binding.symbol_stem);

    const auto owner =
        collision.owner_is_source
            ? GraphParentPointers{
                  &child.request, &child.terminal,
                  &child.queue_candidates, &child.unresolved_edges}
            : effective_graph_parent(state.graph, binding.owner_node_id);
    const auto candidate_segment =
        encoded_segment_identity(collision.candidate->segment);
    const auto owner_edge_reference =
        owner.request == nullptr
            ? std::optional<std::string>{}
            : std::optional<std::string>{
                  edge_reference(owner.request->identity.edge)};
    const auto source_edge_reference =
        edge_reference(child.request.identity.edge);
    if (owner.request == nullptr ||
        owner.terminal == nullptr ||
        owner.queue_candidates == nullptr ||
        owner.unresolved_edges == nullptr ||
        !candidate_segment.has_value() ||
        !owner_edge_reference.has_value() ||
        owner.request->identity.module !=
            child.request.identity.module ||
        owner.request->identity.segment != *candidate_segment ||
        owner.request->identity.post_relocation_digest !=
            collision.candidate->post_relocation_digest ||
        owner.request->identity.last_executable_writer !=
            collision.candidate->last_executable_writer ||
        owner.request->identity.instruction_visibility_epoch !=
            collision.candidate->instruction_visibility_epoch ||
        collision.candidate->origins.empty() ||
        collision.candidate->origins.size() >
            static_cast<std::size_t>(
                std::numeric_limits<std::uint32_t>::max())) {
      diagnostic =
          "existing-alias collision does not share exact owner "
          "artifact evidence";
      return false;
    }

    std::vector<OccupiedBlockSpan> natural_occupied;
    natural_occupied.reserve(state.spans.size());
    for (const auto& span : state.spans) {
      if (span.owner_node_id == binding.owner_node_id) continue;
      natural_occupied.push_back({span.begin, span.end});
    }
    if (!collision.owner_is_source) {
      natural_occupied.push_back({source_begin, source_end});
    }
    auto natural_forbidden = graph_symbol_views(state.symbols);
    natural_forbidden.push_back(
        child.request.identity.symbol_stem);
    const AuthoritativeParentView source_parent{
        child.request, child.terminal, child.queue_candidates};
    const auto natural_alias = plan_authoritative_child(
        loaded, source_parent,
        *collision.candidate, binding.symbol_stem,
        natural_occupied, natural_forbidden);
    if (!natural_alias.succeeded()) {
      diagnostic =
          "existing-alias candidate has no supported natural block: " +
          natural_alias.grammar_diagnostic.message;
      return false;
    }
    const auto alias_offset = static_cast<std::size_t>(
        (collision.candidate->pc - collision.owner_begin) / 4U);
    if (alias_offset >= owner.request->words.size() ||
        natural_alias.request.words.size() !=
            owner.request->words.size() - alias_offset ||
        !std::equal(
            natural_alias.request.words.begin(),
            natural_alias.request.words.end(),
            owner.request->words.begin() +
                static_cast<std::ptrdiff_t>(alias_offset)) ||
        !same_optional_terminal(
            natural_alias.terminal, *owner.terminal) ||
        !same_frontier_geometry(
            natural_alias.queue_candidates,
            natural_alias.unresolved_edges,
            *owner.queue_candidates,
            *owner.unresolved_edges)) {
      diagnostic =
          "existing-alias candidate is not an exact natural suffix of "
          "its owner";
      return false;
    }

    RootedExistingAliasEntryPlan plan;
    plan.transaction_node_id = source_node_id;
    plan.source_node_id = source_node_id;
    plan.owner_node_id = binding.owner_node_id;
    plan.candidate = *collision.candidate;
    plan.identity.symbol_stem = binding.symbol_stem;
    plan.identity.module = owner.request->identity.module;
    plan.identity.segment = owner.request->identity.segment;
    plan.identity.edge =
        "prx-existing-alias-v2:owner=" + *owner_edge_reference +
        ";source=" + source_edge_reference +
        ";obegin=" +
        fixed_hex(collision.owner_begin, 8) +
        ";oend=" + fixed_hex(collision.owner_end, 8) +
        ";from=" +
        fixed_hex(collision.candidate->source_terminal_pc, 8) +
        ";pc=" + fixed_hex(collision.candidate->pc, 8) +
        ";count=" +
        fixed_hex(
            static_cast<std::uint32_t>(
                collision.candidate->origins.size()),
            8);
    for (const auto origin : collision.candidate->origins) {
      plan.identity.edge +=
          ";k=" +
          fixed_hex(static_cast<std::uint8_t>(origin), 2);
    }
    plan.identity.post_relocation_digest =
        collision.candidate->post_relocation_digest;
    plan.identity.last_executable_writer =
        collision.candidate->last_executable_writer;
    plan.identity.instruction_visibility_epoch =
        collision.candidate->instruction_visibility_epoch;
    plan.word_offset = static_cast<std::uint32_t>(
        (collision.candidate->pc - collision.owner_begin) /
        4U);
    plans.push_back(std::move(plan));
  }
  return true;
}

bool plan_incoming_aliases_for_child(
    const baremetal::LoadedPrx& loaded,
    const GraphReplayState& state,
    const RootedChildBlockPlan& child,
    std::vector<RootedIncomingAliasSymbolBinding> bindings,
    std::vector<RootedExistingAliasEntryPlan>& plans,
    std::string& diagnostic) {
  if (state.graph.nodes.size() >=
      static_cast<std::size_t>(
          std::numeric_limits<std::uint32_t>::max())) {
    diagnostic = "discovery graph exhausted stable node IDs";
    return false;
  }
  struct Collision final {
    std::uint32_t source_node_id{};
    const RootedQueueCandidate* candidate{};
  };
  const auto new_owner_node_id = static_cast<std::uint32_t>(
      state.graph.nodes.size() + 1U);
  const auto owner_begin =
      static_cast<std::uint64_t>(child.request.base_pc);
  const auto owner_end =
      owner_begin +
      static_cast<std::uint64_t>(child.request.words.size()) * 4U;
  std::vector<Collision> collisions;
  for (std::size_t source = 0U;
       source < state.consumed_candidates.size(); ++source) {
    const auto* queue = graph_queue(
        state.graph, static_cast<std::uint32_t>(source));
    if (queue == nullptr ||
        queue->size() !=
            state.consumed_candidates[source].size()) {
      diagnostic =
          "incoming-alias replay has inconsistent frontier accounting";
      return false;
    }
    for (std::size_t index = 0U; index < queue->size(); ++index) {
      if (state.consumed_candidates[source][index]) continue;
      const auto& candidate = (*queue)[index];
      if (candidate.pc <= owner_begin ||
          candidate.pc >= owner_end) {
        continue;
      }
      collisions.push_back(
          {static_cast<std::uint32_t>(source), &candidate});
    }
  }
  std::sort(
      collisions.begin(), collisions.end(),
      [](const Collision& left, const Collision& right) {
        return std::tie(left.source_node_id, left.candidate->pc) <
               std::tie(right.source_node_id, right.candidate->pc);
      });
  std::sort(
      bindings.begin(), bindings.end(),
      [](const RootedIncomingAliasSymbolBinding& left,
         const RootedIncomingAliasSymbolBinding& right) {
        return std::tie(left.source_node_id, left.pc,
                        left.symbol_stem) <
               std::tie(right.source_node_id, right.pc,
                        right.symbol_stem);
      });
  if (bindings.size() != collisions.size()) {
    diagnostic =
        "incoming-alias transaction must bind every captured pending "
        "entry exactly once (expected " +
        std::to_string(collisions.size()) + ", supplied " +
        std::to_string(bindings.size()) + ")";
    for (const auto& collision : collisions) {
      diagnostic +=
          "; source=" + std::to_string(collision.source_node_id) +
          ",pc=0x" + fixed_hex(collision.candidate->pc, 8);
    }
    return false;
  }

  plans.clear();
  plans.reserve(collisions.size());
  auto forbidden = graph_symbol_views(state.symbols);
  forbidden.push_back(child.request.identity.symbol_stem);
  std::vector<std::string_view> transaction_symbols;
  transaction_symbols.reserve(bindings.size());
  const auto owner_edge_reference =
      edge_reference(child.request.identity.edge);
  for (std::size_t index = 0U; index < collisions.size(); ++index) {
    const auto& collision = collisions[index];
    const auto& binding = bindings[index];
    const auto source =
        graph_parent(state.graph, collision.source_node_id);
    const auto candidate_segment =
        encoded_segment_identity(collision.candidate->segment);
    const auto source_edge_reference =
        source.request == nullptr
            ? std::optional<std::string>{}
            : std::optional<std::string>{
                  edge_reference(source.request->identity.edge)};
    if (binding.source_node_id != collision.source_node_id ||
        binding.pc != collision.candidate->pc ||
        !valid_c_symbol_stem(binding.symbol_stem) ||
        std::find(state.symbols.begin(), state.symbols.end(),
                  binding.symbol_stem) != state.symbols.end() ||
        binding.symbol_stem ==
            child.request.identity.symbol_stem ||
        std::find(transaction_symbols.begin(),
                  transaction_symbols.end(),
                  std::string_view(binding.symbol_stem)) !=
            transaction_symbols.end() ||
        source.request == nullptr || source.terminal == nullptr ||
        source.queue_candidates == nullptr ||
        source.unresolved_edges == nullptr ||
        !candidate_segment.has_value() ||
        !source_edge_reference.has_value() ||
        child.request.identity.module !=
            source.request->identity.module ||
        child.request.identity.segment != *candidate_segment ||
        child.request.identity.post_relocation_digest !=
            collision.candidate->post_relocation_digest ||
        child.request.identity.last_executable_writer !=
            collision.candidate->last_executable_writer ||
        child.request.identity.instruction_visibility_epoch !=
            collision.candidate->instruction_visibility_epoch ||
        collision.candidate->origins.empty()) {
      diagnostic =
          "incoming-alias binding or immutable artifact evidence is "
          "invalid";
      return false;
    }
    transaction_symbols.push_back(binding.symbol_stem);

    const AuthoritativeParentView source_parent{
        *source.request, *source.terminal,
        *source.queue_candidates};
    const auto natural_alias = plan_authoritative_child(
        loaded, source_parent, *collision.candidate,
        binding.symbol_stem, graph_occupied_spans(state.spans),
        forbidden);
    const auto alias_offset = static_cast<std::size_t>(
        (collision.candidate->pc - owner_begin) / 4U);
    if (!natural_alias.succeeded() ||
        alias_offset >= child.request.words.size() ||
        natural_alias.request.words.size() !=
            child.request.words.size() - alias_offset ||
        !std::equal(
            natural_alias.request.words.begin(),
            natural_alias.request.words.end(),
            child.request.words.begin() +
                static_cast<std::ptrdiff_t>(alias_offset)) ||
        !same_optional_terminal(
            natural_alias.terminal, child.terminal) ||
        !same_frontier_geometry(
            natural_alias.queue_candidates,
            natural_alias.unresolved_edges,
            child.queue_candidates,
            child.unresolved_edges)) {
      diagnostic =
          "incoming-alias candidate is not an exact natural suffix of "
          "the new owner";
      return false;
    }

    RootedExistingAliasEntryPlan plan;
    plan.transaction_node_id = new_owner_node_id;
    plan.source_node_id = collision.source_node_id;
    plan.owner_node_id = new_owner_node_id;
    plan.candidate = *collision.candidate;
    plan.identity.symbol_stem = binding.symbol_stem;
    plan.identity.module = child.request.identity.module;
    plan.identity.segment = child.request.identity.segment;
    plan.identity.edge =
        "prx-existing-alias-v2:owner=" + owner_edge_reference +
        ";source=" + *source_edge_reference +
        ";obegin=" + fixed_hex(owner_begin, 8) +
        ";oend=" + fixed_hex(owner_end, 8) +
        ";from=" +
        fixed_hex(collision.candidate->source_terminal_pc, 8) +
        ";pc=" + fixed_hex(collision.candidate->pc, 8) +
        ";count=" +
        fixed_hex(
            static_cast<std::uint32_t>(
                collision.candidate->origins.size()),
            8);
    for (const auto origin : collision.candidate->origins) {
      plan.identity.edge +=
          ";k=" +
          fixed_hex(static_cast<std::uint8_t>(origin), 2);
    }
    plan.identity.post_relocation_digest =
        collision.candidate->post_relocation_digest;
    plan.identity.last_executable_writer =
        collision.candidate->last_executable_writer;
    plan.identity.instruction_visibility_epoch =
        collision.candidate->instruction_visibility_epoch;
    plan.word_offset = static_cast<std::uint32_t>(
        (collision.candidate->pc - owner_begin) / 4U);
    plans.push_back(std::move(plan));
  }
  return true;
}

std::vector<GraphAliasExemption> alias_exemptions(
    const std::vector<RootedExistingAliasEntryPlan>& plans) {
  std::vector<GraphAliasExemption> result;
  result.reserve(plans.size());
  for (const auto& plan : plans) {
    result.push_back({plan.owner_node_id, plan.candidate.pc});
  }
  return result;
}

bool apply_existing_alias_plans(
    GraphReplayState& state,
    const std::vector<RootedExistingAliasEntryPlan>& plans,
    std::string& diagnostic) {
  for (const auto& plan : plans) {
    if (plan.transaction_node_id == 0U ||
        plan.transaction_node_id != state.graph.nodes.size() ||
        plan.source_node_id > state.graph.nodes.size() ||
        plan.owner_node_id > state.graph.nodes.size() ||
        (plan.source_node_id != plan.transaction_node_id &&
         plan.owner_node_id != plan.transaction_node_id) ||
        plan.source_node_id >=
            state.consumed_candidates.size()) {
      diagnostic =
          "existing-alias plan does not name its replayed transaction, "
          "source, and owner nodes";
      return false;
    }
    const auto* source_queue =
        graph_queue(state.graph, plan.source_node_id);
    if (source_queue == nullptr) {
      diagnostic = "existing-alias source has no replayed frontier";
      return false;
    }
    const auto candidate_index =
        exact_candidate_index(*source_queue, plan.candidate);
    if (!candidate_index.has_value() ||
        state.consumed_candidates[plan.source_node_id]
                                 [*candidate_index]) {
      diagnostic =
          "existing-alias plan does not consume one exact pending edge";
      return false;
    }

    GraphOwnedSpan* owner_span = nullptr;
    for (auto& span : state.spans) {
      if (span.owner_node_id != plan.owner_node_id) continue;
      if (owner_span != nullptr) {
        diagnostic = "existing-alias owner span is not unique";
        return false;
      }
      owner_span = &span;
    }
    const bool predeclared_transaction_entry =
        owner_span != nullptr &&
        plan.owner_node_id == plan.transaction_node_id &&
        declared_entry(*owner_span, plan.candidate.pc);
    if (owner_span == nullptr ||
        plan.candidate.pc <= owner_span->begin ||
        plan.candidate.pc >= owner_span->end ||
        (declared_entry(*owner_span, plan.candidate.pc) &&
         !predeclared_transaction_entry) ||
        plan.word_offset !=
            (plan.candidate.pc - owner_span->begin) / 4U ||
        std::find(state.symbols.begin(), state.symbols.end(),
                  plan.identity.symbol_stem) !=
            state.symbols.end()) {
      diagnostic =
          "existing-alias plan is not one new exact interior owner entry";
      return false;
    }
    state.consumed_candidates[plan.source_node_id]
                             [*candidate_index] = true;
    if (!predeclared_transaction_entry) {
      owner_span->declared_entries.push_back(plan.candidate.pc);
      std::sort(owner_span->declared_entries.begin(),
                owner_span->declared_entries.end());
    }
    state.symbols.push_back(plan.identity.symbol_stem);
    state.graph.existing_aliases.push_back(plan);
  }
  return true;
}

bool apply_existing_entry_resolution(
    GraphReplayState& state,
    const RootedExistingEntryResolution& resolution,
    std::string& diagnostic) {
  if (resolution.source_node_id >=
          state.consumed_candidates.size() ||
      resolution.owner_node_id >=
          state.consumed_candidates.size()) {
    diagnostic =
        "existing-entry resolution names a nonexistent source or owner";
    return false;
  }
  const auto source =
      graph_parent(state.graph, resolution.source_node_id);
  const auto owner =
      graph_parent(state.graph, resolution.owner_node_id);
  if (source.request == nullptr ||
      source.queue_candidates == nullptr ||
      owner.request == nullptr) {
    diagnostic =
        "existing-entry resolution has no replayed source or owner "
        "authority";
    return false;
  }
  const auto candidate_index =
      exact_candidate_index(*source.queue_candidates,
                            resolution.candidate);
  if (!candidate_index.has_value() ||
      state.consumed_candidates[resolution.source_node_id]
                               [*candidate_index]) {
    diagnostic =
        "existing-entry resolution does not consume one exact pending "
        "candidate";
    return false;
  }

  const GraphOwnedSpan* owner_span = nullptr;
  for (const auto& span : state.spans) {
    if (span.owner_node_id != resolution.owner_node_id) continue;
    if (owner_span != nullptr) {
      diagnostic = "existing-entry owner span is not unique";
      return false;
    }
    owner_span = &span;
  }
  const auto candidate_segment =
      encoded_segment_identity(resolution.candidate.segment);
  if (owner_span == nullptr ||
      !declared_entry(*owner_span, resolution.candidate.pc) ||
      !candidate_segment.has_value() ||
      source.request->identity.module !=
          owner.request->identity.module ||
      owner.request->identity.segment != *candidate_segment ||
      owner.request->identity.post_relocation_digest !=
          resolution.candidate.post_relocation_digest ||
      owner.request->identity.last_executable_writer !=
          resolution.candidate.last_executable_writer ||
      owner.request->identity.instruction_visibility_epoch !=
          resolution.candidate.instruction_visibility_epoch ||
      resolution.candidate.origins.empty()) {
    diagnostic =
        "existing-entry resolution does not converge on one declared "
        "entry with exact artifact evidence";
    return false;
  }

  state.consumed_candidates[resolution.source_node_id]
                           [*candidate_index] = true;
  state.graph.existing_entry_resolutions.push_back(resolution);
  return true;
}

bool plan_and_apply_owner_expansion(
    const baremetal::LoadedPrx& loaded, GraphReplayState& state,
    const std::uint32_t source_node_id,
    const std::uint32_t owner_node_id,
    const RootedQueueCandidate& candidate,
    std::string expanded_host_symbol_stem,
    std::vector<RootedOwnerExpansionAliasBinding> alias_bindings,
    const RootedOwnerExpansionPlan* supplied,
    std::string& diagnostic) {
  if (source_node_id >= state.consumed_candidates.size() ||
      owner_node_id >= state.consumed_candidates.size()) {
    diagnostic =
        "owner expansion names a nonexistent source or owner";
    return false;
  }
  const auto source = graph_parent(state.graph, source_node_id);
  auto owner = graph_parent(state.graph, owner_node_id);
  for (const auto& expansion : state.graph.owner_expansions) {
    if (expansion.owner_node_id != owner_node_id) continue;
    owner = {&expansion.shared_plan.request,
             &expansion.shared_plan.terminal,
             &expansion.shared_plan.queue_candidates,
             &expansion.shared_plan.unresolved_edges};
  }
  if (source.request == nullptr ||
      source.terminal == nullptr ||
      source.queue_candidates == nullptr ||
      owner.request == nullptr ||
      owner.terminal == nullptr ||
      owner.queue_candidates == nullptr ||
      owner.unresolved_edges == nullptr) {
    diagnostic =
        "owner expansion has no replayed source or owner authority";
    return false;
  }
  const auto candidate_index =
      exact_candidate_index(*source.queue_candidates, candidate);
  if (!candidate_index.has_value() ||
      state.consumed_candidates[source_node_id][*candidate_index]) {
    diagnostic =
        "owner expansion does not consume one exact pending source "
        "candidate";
    return false;
  }

  GraphOwnedSpan* owner_span = nullptr;
  for (auto& span : state.spans) {
    if (span.owner_node_id != owner_node_id) continue;
    if (owner_span != nullptr) {
      diagnostic = "owner expansion owner span is not unique";
      return false;
    }
    owner_span = &span;
  }
  if (owner_span == nullptr ||
      candidate.pc >= owner_span->begin) {
    diagnostic =
        "owner expansion candidate is not strictly before its owner";
    return false;
  }

  std::vector<OccupiedBlockSpan> occupied;
  occupied.reserve(state.spans.size() - 1U);
  for (const auto& span : state.spans) {
    if (span.owner_node_id == owner_node_id) continue;
    occupied.push_back({span.begin, span.end});
  }
  const auto forbidden = graph_symbol_views(state.symbols);
  const AuthoritativeParentView source_parent{
      *source.request, *source.terminal, *source.queue_candidates};
  auto natural = plan_authoritative_child(
      loaded, source_parent, candidate,
      std::move(expanded_host_symbol_stem), occupied, forbidden);
  if (!natural.succeeded()) {
    diagnostic =
        "owner expansion candidate has no supported natural host: " +
        natural.grammar_diagnostic.message;
    return false;
  }
  const auto owner_offset =
      static_cast<std::size_t>(
          (owner_span->begin - candidate.pc) / 4U);
  const auto natural_end =
      static_cast<std::uint64_t>(natural.request.base_pc) +
      static_cast<std::uint64_t>(natural.request.words.size()) * 4U;
  if (((owner_span->begin - candidate.pc) & 3U) != 0U ||
      natural.request.base_pc != candidate.pc ||
      natural_end != owner_span->end ||
      owner_offset >= natural.request.words.size() ||
      owner.request->words.size() !=
          natural.request.words.size() - owner_offset ||
      !std::equal(
          owner.request->words.begin(), owner.request->words.end(),
          natural.request.words.begin() +
              static_cast<std::ptrdiff_t>(owner_offset)) ||
      !same_optional_terminal(natural.terminal, *owner.terminal) ||
      !same_frontier_geometry(
          natural.queue_candidates, natural.unresolved_edges,
          *owner.queue_candidates, *owner.unresolved_edges)) {
    diagnostic =
        "owner expansion candidate is not an exact natural prefix of "
        "the existing owner (natural=0x" +
        fixed_hex(natural.request.base_pc, 8) + "-0x" +
        fixed_hex(static_cast<std::uint32_t>(natural_end), 8) +
        ", owner-span=0x" + fixed_hex(owner_span->begin, 8) +
        "-0x" + fixed_hex(owner_span->end, 8) +
        ", owner-request=0x" +
        fixed_hex(owner.request->base_pc, 8) + ", owner-offset=" +
        std::to_string(owner_offset) + ")";
      return false;
  }

  std::sort(
      alias_bindings.begin(), alias_bindings.end(),
      [](const RootedOwnerExpansionAliasBinding& left,
         const RootedOwnerExpansionAliasBinding& right) {
        return std::tie(left.source_node_id, left.pc,
                        left.symbol_stem) <
               std::tie(right.source_node_id, right.pc,
                        right.symbol_stem);
      });
  std::vector<RootedExistingAliasEntryPlan>
      authoritative_aliases;
  authoritative_aliases.reserve(alias_bindings.size());
  std::vector<std::pair<std::uint32_t, std::size_t>>
      alias_candidate_indices;
  alias_candidate_indices.reserve(alias_bindings.size());
  for (const auto& binding : alias_bindings) {
    if (binding.source_node_id >=
            state.consumed_candidates.size() ||
        !valid_c_symbol_stem(binding.symbol_stem) ||
        std::find(state.symbols.begin(), state.symbols.end(),
                  binding.symbol_stem) != state.symbols.end() ||
        binding.symbol_stem ==
            natural.request.identity.symbol_stem ||
        std::find_if(
            authoritative_aliases.begin(),
            authoritative_aliases.end(),
            [&binding](const RootedExistingAliasEntryPlan& alias) {
              return alias.source_node_id ==
                         binding.source_node_id &&
                     alias.candidate.pc == binding.pc;
            }) != authoritative_aliases.end()) {
      diagnostic =
          "owner expansion alias binding is invalid or duplicated";
      return false;
    }
    const auto alias_source =
        graph_parent(state.graph, binding.source_node_id);
    if (alias_source.request == nullptr ||
        alias_source.terminal == nullptr ||
        alias_source.queue_candidates == nullptr) {
      diagnostic =
          "owner expansion alias source has no replayed frontier";
      return false;
    }
    const RootedQueueCandidate* alias_candidate = nullptr;
    std::size_t alias_candidate_index = 0U;
    for (std::size_t index = 0U;
         index < alias_source.queue_candidates->size(); ++index) {
      if ((*alias_source.queue_candidates)[index].pc != binding.pc) {
        continue;
      }
      if (alias_candidate != nullptr) {
        diagnostic =
            "owner expansion alias PC is not a unique source candidate";
        return false;
      }
      alias_candidate =
          &(*alias_source.queue_candidates)[index];
      alias_candidate_index = index;
    }
    if (alias_candidate == nullptr ||
        state.consumed_candidates[binding.source_node_id]
                                 [alias_candidate_index] ||
        binding.pc <= candidate.pc ||
        binding.pc >= owner_span->begin) {
      diagnostic =
          "owner expansion alias is not one pending prefix-interior "
          "candidate";
      return false;
    }
    auto alias_forbidden = graph_symbol_views(state.symbols);
    alias_forbidden.push_back(
        natural.request.identity.symbol_stem);
    for (const auto& prior : authoritative_aliases) {
      alias_forbidden.push_back(prior.identity.symbol_stem);
    }
    const AuthoritativeParentView alias_parent{
        *alias_source.request, *alias_source.terminal,
        *alias_source.queue_candidates};
    const auto natural_alias = plan_authoritative_child(
        loaded, alias_parent, *alias_candidate,
        binding.symbol_stem, occupied, alias_forbidden);
    const auto alias_offset = static_cast<std::size_t>(
        (binding.pc - candidate.pc) / 4U);
    if (!natural_alias.succeeded() ||
        ((binding.pc - candidate.pc) & 3U) != 0U ||
        alias_offset >= natural.request.words.size() ||
        natural_alias.request.words.size() !=
            natural.request.words.size() - alias_offset ||
        !std::equal(
            natural_alias.request.words.begin(),
            natural_alias.request.words.end(),
            natural.request.words.begin() +
                static_cast<std::ptrdiff_t>(alias_offset)) ||
        !same_optional_terminal(
            natural_alias.terminal, natural.terminal) ||
        !same_frontier_geometry(
            natural_alias.queue_candidates,
            natural_alias.unresolved_edges,
            natural.queue_candidates,
            natural.unresolved_edges)) {
      diagnostic =
          "owner expansion alias is not an exact natural suffix of the "
          "expanded host";
      return false;
    }
    RootedExistingAliasEntryPlan alias;
    alias.source_node_id = binding.source_node_id;
    alias.owner_node_id = owner_node_id;
    alias.candidate = *alias_candidate;
    alias.identity = natural_alias.request.identity;
    alias.word_offset =
        static_cast<std::uint32_t>(alias_offset);
    authoritative_aliases.push_back(std::move(alias));
    alias_candidate_indices.push_back(
        {binding.source_node_id, alias_candidate_index});
  }

  for (std::uint32_t node_id = 0U;
       node_id < state.consumed_candidates.size(); ++node_id) {
    const auto* queue = graph_queue(state.graph, node_id);
    if (queue == nullptr) continue;
    for (std::size_t index = 0U; index < queue->size(); ++index) {
      if (state.consumed_candidates[node_id][index] ||
          (node_id == source_node_id &&
           index == *candidate_index)) {
        continue;
      }
      const auto pc = (*queue)[index].pc;
      const bool declared_by_expansion =
          std::find_if(
              authoritative_aliases.begin(),
              authoritative_aliases.end(),
              [pc](const RootedExistingAliasEntryPlan& alias) {
                return alias.candidate.pc == pc;
              }) != authoritative_aliases.end();
      if (pc > candidate.pc && pc < owner_span->begin &&
          !declared_by_expansion) {
        diagnostic =
            "owner expansion prefix captures another pending interior "
            "entry";
        return false;
      }
    }
  }

  RootedOwnerExpansionPlan authoritative;
  authoritative.transaction_node_count =
      static_cast<std::uint32_t>(state.graph.nodes.size());
  authoritative.source_node_id = source_node_id;
  authoritative.owner_node_id = owner_node_id;
  authoritative.candidate = candidate;
  authoritative.shared_plan = std::move(natural);
  authoritative.owner_word_offset =
      static_cast<std::uint32_t>(owner_offset);
  authoritative.interior_aliases =
      authoritative_aliases;
  if (supplied != nullptr &&
      (supplied->transaction_node_count !=
           authoritative.transaction_node_count ||
       supplied->source_node_id !=
           authoritative.source_node_id ||
       supplied->owner_node_id !=
           authoritative.owner_node_id ||
       !same_queue_candidate(
           supplied->candidate, authoritative.candidate) ||
       supplied->owner_word_offset !=
           authoritative.owner_word_offset ||
       supplied->interior_aliases.size() !=
           authoritative.interior_aliases.size() ||
       !same_child_plan(
           supplied->shared_plan, authoritative.shared_plan))) {
    diagnostic =
        "stored owner expansion is not the exact authoritative replan";
    return false;
  }
  if (supplied != nullptr) {
    for (std::size_t index = 0U;
         index < authoritative.interior_aliases.size(); ++index) {
      if (!same_existing_alias_plan(
              supplied->interior_aliases[index],
              authoritative.interior_aliases[index])) {
        diagnostic =
            "stored owner expansion alias is not the exact "
            "authoritative replan";
        return false;
      }
    }
  }

  state.consumed_candidates[source_node_id][*candidate_index] = true;
  for (const auto& [alias_source_node_id, alias_index] :
       alias_candidate_indices) {
    state.consumed_candidates[alias_source_node_id][alias_index] = true;
  }
  owner_span->begin = candidate.pc;
  owner_span->declared_entries.push_back(candidate.pc);
  for (const auto& alias : authoritative.interior_aliases) {
    owner_span->declared_entries.push_back(alias.candidate.pc);
    state.symbols.push_back(alias.identity.symbol_stem);
  }
  std::sort(owner_span->declared_entries.begin(),
            owner_span->declared_entries.end());
  owner_span->declared_entries.erase(
      std::unique(owner_span->declared_entries.begin(),
                  owner_span->declared_entries.end()),
      owner_span->declared_entries.end());
  state.symbols.push_back(
      authoritative.shared_plan.request.identity.symbol_stem);
  state.graph.owner_expansions.push_back(
      std::move(authoritative));
  return true;
}

bool plan_and_apply_deferred_alias(
    const baremetal::LoadedPrx& loaded, GraphReplayState& state,
    const RootedDeferredAliasBinding& binding,
    const RootedExistingAliasEntryPlan* supplied,
    std::string& diagnostic) {
  if (binding.source_node_id >= state.consumed_candidates.size() ||
      binding.owner_node_id >= state.consumed_candidates.size() ||
      !valid_c_symbol_stem(binding.symbol_stem) ||
      std::find(state.symbols.begin(), state.symbols.end(),
                binding.symbol_stem) != state.symbols.end()) {
    diagnostic =
        "deferred interior alias binding is invalid or duplicated";
    return false;
  }
  const auto source =
      graph_parent(state.graph, binding.source_node_id);
  auto owner = graph_parent(state.graph, binding.owner_node_id);
  if (source.request == nullptr || source.terminal == nullptr ||
      source.queue_candidates == nullptr ||
      owner.request == nullptr || owner.terminal == nullptr ||
      owner.queue_candidates == nullptr ||
      owner.unresolved_edges == nullptr) {
    diagnostic =
        "deferred interior alias lacks source or owner authority";
    return false;
  }
  for (const auto& expansion : state.graph.owner_expansions) {
    if (expansion.owner_node_id != binding.owner_node_id) continue;
    owner = {&expansion.shared_plan.request,
             &expansion.shared_plan.terminal,
             &expansion.shared_plan.queue_candidates,
             &expansion.shared_plan.unresolved_edges};
  }
  const RootedQueueCandidate* candidate = nullptr;
  std::size_t candidate_index = 0U;
  for (std::size_t index = 0U;
       index < source.queue_candidates->size(); ++index) {
    if ((*source.queue_candidates)[index].pc != binding.pc) continue;
    if (candidate != nullptr) {
      diagnostic =
          "deferred interior alias PC is not a unique source candidate";
      return false;
    }
    candidate = &(*source.queue_candidates)[index];
    candidate_index = index;
  }
  GraphOwnedSpan* owner_span = nullptr;
  for (auto& span : state.spans) {
    if (span.owner_node_id != binding.owner_node_id) continue;
    if (owner_span != nullptr) {
      diagnostic = "deferred interior alias owner span is not unique";
      return false;
    }
    owner_span = &span;
  }
  if (candidate == nullptr ||
      state.consumed_candidates[binding.source_node_id][candidate_index] ||
      owner_span == nullptr || binding.pc <= owner_span->begin ||
      binding.pc >= owner_span->end ||
      declared_entry(*owner_span, binding.pc)) {
    diagnostic =
        "deferred interior alias is not one pending strict interior edge";
    return false;
  }
  const auto candidate_segment =
      encoded_segment_identity(candidate->segment);
  if (!candidate_segment.has_value() ||
      source.request->identity.module != owner.request->identity.module ||
      owner.request->identity.segment != *candidate_segment ||
      owner.request->identity.post_relocation_digest !=
          candidate->post_relocation_digest ||
      owner.request->identity.last_executable_writer !=
          candidate->last_executable_writer ||
      owner.request->identity.instruction_visibility_epoch !=
          candidate->instruction_visibility_epoch ||
      candidate->origins.empty()) {
    diagnostic =
        "deferred interior alias does not share exact owner artifact "
        "evidence";
    return false;
  }

  std::vector<OccupiedBlockSpan> occupied;
  occupied.reserve(state.spans.size() - 1U);
  for (const auto& span : state.spans) {
    if (span.owner_node_id == binding.owner_node_id) continue;
    occupied.push_back({span.begin, span.end});
  }
  const AuthoritativeParentView source_parent{
      *source.request, *source.terminal, *source.queue_candidates};
  auto natural_alias = plan_authoritative_child(
      loaded, source_parent, *candidate, binding.symbol_stem,
      occupied, graph_symbol_views(state.symbols));
  const auto alias_offset =
      static_cast<std::size_t>((binding.pc - owner_span->begin) / 4U);
  if (!natural_alias.succeeded() ||
      ((binding.pc - owner_span->begin) & 3U) != 0U ||
      alias_offset >= owner.request->words.size() ||
      natural_alias.request.words.size() !=
          owner.request->words.size() - alias_offset ||
      !std::equal(
          natural_alias.request.words.begin(),
          natural_alias.request.words.end(),
          owner.request->words.begin() +
              static_cast<std::ptrdiff_t>(alias_offset)) ||
      !same_optional_terminal(
          natural_alias.terminal, *owner.terminal) ||
      !same_frontier_geometry(
          natural_alias.queue_candidates,
          natural_alias.unresolved_edges,
          *owner.queue_candidates, *owner.unresolved_edges)) {
    diagnostic =
        "deferred interior alias is not an exact natural suffix of its "
        "effective owner";
    return false;
  }

  RootedExistingAliasEntryPlan authoritative;
  authoritative.transaction_node_id = 0U;
  authoritative.source_node_id = binding.source_node_id;
  authoritative.owner_node_id = binding.owner_node_id;
  authoritative.candidate = *candidate;
  authoritative.identity = natural_alias.request.identity;
  authoritative.identity.edge =
      "prx-deferred-alias-v1:owner=" +
      edge_reference(owner.request->identity.edge) +
      ";source=" + edge_reference(source.request->identity.edge) +
      ";pc=" + fixed_hex(binding.pc, 8);
  authoritative.word_offset =
      static_cast<std::uint32_t>(alias_offset);
  if (supplied != nullptr &&
      !same_existing_alias_plan(*supplied, authoritative)) {
    diagnostic =
        "stored deferred interior alias is not the exact authoritative "
        "replan";
    return false;
  }
  state.consumed_candidates[binding.source_node_id][candidate_index] = true;
  owner_span->declared_entries.push_back(binding.pc);
  std::sort(owner_span->declared_entries.begin(),
            owner_span->declared_entries.end());
  state.symbols.push_back(authoritative.identity.symbol_stem);
  state.graph.existing_aliases.push_back(std::move(authoritative));
  return true;
}

std::optional<GraphReplayState> replay_discovery_graph(
    const baremetal::LoadedPrx& loaded,
    const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::string& diagnostic) {
  if (!supplied_graph.succeeded() ||
      !supplied_graph.root.succeeded()) {
    diagnostic =
        "discovery replay requires one successful supplied graph";
    return std::nullopt;
  }
  const auto authoritative_root = plan_rooted_main_block(
      loaded, catalog, supplied_graph.root.request.base_pc,
      supplied_graph.root.request.identity);
  if (!authoritative_root.succeeded() ||
      !same_rooted_plan(supplied_graph.root,
                        authoritative_root)) {
    diagnostic =
        "discovery graph root is not the exact authoritative replan";
    return std::nullopt;
  }

  GraphReplayState state;
  state.graph.status = RootedDiscoveryGraphStatus::Success;
  state.graph.root = authoritative_root;
  state.graph.diagnostic = kDiscoveryGraphDiagnostic;
  const auto root_begin =
      static_cast<std::uint64_t>(
          authoritative_root.request.base_pc);
  state.spans.push_back(
      {root_begin,
       root_begin +
           static_cast<std::uint64_t>(
               authoritative_root.request.words.size()) *
               4U,
       0U,
       {authoritative_root.request.base_pc}});
  state.symbols.push_back(
      authoritative_root.request.identity.symbol_stem);
  state.consumed_candidates.push_back(std::vector<bool>(
      authoritative_root.queue_candidates.size(), false));

  std::size_t replayed_alias_count = 0U;
  std::size_t replayed_borrowed_delay_count = 0U;
  std::size_t replayed_expansion_count = 0U;
  const auto apply_expansions_at =
      [&](const std::uint32_t node_count) -> bool {
        while (replayed_expansion_count <
               supplied_graph.owner_expansions.size()) {
          const auto& expansion =
              supplied_graph
                  .owner_expansions[replayed_expansion_count];
          if (expansion.transaction_node_count > node_count) break;
          if (expansion.transaction_node_count != node_count) {
            diagnostic =
                "owner expansions are not in exact transaction order";
            return false;
          }
          std::vector<RootedOwnerExpansionAliasBinding>
              alias_bindings;
          alias_bindings.reserve(
              expansion.interior_aliases.size());
          for (const auto& alias : expansion.interior_aliases) {
            alias_bindings.push_back(
                {alias.source_node_id, alias.candidate.pc,
                 alias.identity.symbol_stem});
          }
          if (!plan_and_apply_owner_expansion(
                  loaded, state, expansion.source_node_id,
                  expansion.owner_node_id, expansion.candidate,
                  expansion.shared_plan.request.identity.symbol_stem,
                  std::move(alias_bindings), &expansion,
                  diagnostic)) {
            return false;
          }
          ++replayed_expansion_count;
        }
        return true;
      };
  if (!apply_expansions_at(0U)) return std::nullopt;
  for (std::size_t node_index = 0U;
       node_index < supplied_graph.nodes.size(); ++node_index) {
    const auto& supplied_node = supplied_graph.nodes[node_index];
    const auto node_id =
        static_cast<std::uint32_t>(node_index + 1U);
    if (supplied_node.parent_node_id >= node_id) {
      diagnostic =
          "discovery graph node is not in topological parent order";
      return std::nullopt;
    }
    const auto parent =
        graph_parent(state.graph, supplied_node.parent_node_id);
    if (parent.request == nullptr || parent.terminal == nullptr ||
        parent.queue_candidates == nullptr) {
      diagnostic = "discovery graph node names an invalid parent";
      return std::nullopt;
    }
    const RootedBorrowedDelayPlan* supplied_borrowed_delay = nullptr;
    for (const auto& borrowed : supplied_graph.borrowed_delays) {
      if (borrowed.transaction_node_id != node_id) continue;
      if (supplied_borrowed_delay != nullptr) {
        diagnostic =
            "discovery node has multiple borrowed-delay transactions";
        return std::nullopt;
      }
      supplied_borrowed_delay = &borrowed;
    }
    if (supplied_borrowed_delay != nullptr) {
      ++replayed_borrowed_delay_count;
    }
    auto occupied = graph_occupied_spans(state.spans);
    if (supplied_borrowed_delay != nullptr) {
      const auto owner = std::find_if(
          state.spans.begin(), state.spans.end(),
          [&](const GraphOwnedSpan& span) {
            return span.owner_node_id ==
                   supplied_borrowed_delay->owner_node_id;
          });
      if (owner == state.spans.end()) {
        diagnostic = "borrowed-delay owner is absent during replay";
        return std::nullopt;
      }
      occupied.erase(
          std::remove_if(
              occupied.begin(), occupied.end(),
              [&](const OccupiedBlockSpan& span) {
                return span.begin == owner->begin &&
                       span.end == owner->end;
              }),
          occupied.end());
    }
    const auto forbidden = graph_symbol_views(state.symbols);

    RootedDiscoveryNodePlan authoritative_plan;
    std::vector<RootedExistingAliasEntryPlan>
        authoritative_alias_plans;
    std::vector<const RootedExistingAliasEntryPlan*>
        supplied_alias_plans;
    for (const auto& alias : supplied_graph.existing_aliases) {
      if (alias.transaction_node_id == node_id) {
        supplied_alias_plans.push_back(&alias);
      }
    }
    replayed_alias_count += supplied_alias_plans.size();
    if (const auto* supplied_child =
            std::get_if<RootedChildBlockPlan>(
                &supplied_node.plan)) {
      if (!supplied_child->succeeded()) {
        diagnostic =
            "discovery graph stores an unsuccessful child plan";
        return std::nullopt;
      }
      const RootedQueueCandidate* candidate = nullptr;
      for (const auto& possible : *parent.queue_candidates) {
        if (possible.pc != supplied_child->request.base_pc) continue;
        if (candidate != nullptr) {
          diagnostic =
              "stored child base PC is not a unique parent candidate";
          return std::nullopt;
        }
        candidate = &possible;
      }
      if (candidate == nullptr) {
        diagnostic =
            "stored child base PC is absent from its parent frontier";
        return std::nullopt;
      }
      auto replanned =
          plan_one_authoritative_child_with_alias_guard(
              loaded,
              {*parent.request, *parent.terminal,
               *parent.queue_candidates},
              *candidate,
              supplied_child->request.identity.symbol_stem,
              occupied, forbidden);
      if (!replanned.succeeded() ||
          !same_child_plan(*supplied_child, replanned)) {
        diagnostic =
            "stored child is not the exact graph-wide authoritative "
            "replan";
        return std::nullopt;
      }
      std::vector<RootedExistingAliasSymbolBinding> outgoing_bindings;
      std::vector<RootedIncomingAliasSymbolBinding> incoming_bindings;
      for (const auto* alias : supplied_alias_plans) {
        if (alias->source_node_id == node_id) {
          outgoing_bindings.push_back(
              {alias->owner_node_id, alias->candidate.pc,
               alias->identity.symbol_stem});
        } else if (alias->owner_node_id == node_id) {
          incoming_bindings.push_back(
              {alias->source_node_id, alias->candidate.pc,
               alias->identity.symbol_stem});
        } else {
          diagnostic =
              "stored existing alias is outside its transaction node";
          return std::nullopt;
        }
      }
      std::vector<RootedExistingAliasEntryPlan> outgoing_plans;
      std::vector<RootedExistingAliasEntryPlan> incoming_plans;
      if (!plan_existing_aliases_for_child(
              loaded, state, replanned,
              std::move(outgoing_bindings), outgoing_plans,
              diagnostic) ||
          !plan_incoming_aliases_for_child(
              loaded, state, replanned,
              std::move(incoming_bindings), incoming_plans,
              diagnostic)) {
        if (diagnostic.empty()) {
          diagnostic =
              "stored existing aliases did not replay exactly";
        }
        diagnostic =
            "stored node " + std::to_string(node_id) +
            " existing-alias replay failed: " + diagnostic;
        return std::nullopt;
      }
      authoritative_alias_plans = std::move(outgoing_plans);
      authoritative_alias_plans.insert(
          authoritative_alias_plans.end(),
          std::make_move_iterator(incoming_plans.begin()),
          std::make_move_iterator(incoming_plans.end()));
      if (authoritative_alias_plans.size() !=
          supplied_alias_plans.size()) {
        diagnostic =
            "stored existing-alias transaction count changed";
        return std::nullopt;
      }
      for (const auto* supplied_alias : supplied_alias_plans) {
        const auto found = std::find_if(
            authoritative_alias_plans.begin(),
            authoritative_alias_plans.end(),
            [&](const RootedExistingAliasEntryPlan& authoritative) {
              return same_existing_alias_plan(
                  *supplied_alias, authoritative);
            });
        if (found == authoritative_alias_plans.end()) {
          diagnostic =
              "stored existing alias is not the exact authoritative "
              "replan";
          return std::nullopt;
        }
      }
      authoritative_plan = std::move(replanned);
    } else {
      const auto& supplied_group =
          std::get<RootedAliasGroupPlan>(supplied_node.plan);
      if (!supplied_group.succeeded()) {
        diagnostic =
            "discovery graph stores an unsuccessful alias group";
        return std::nullopt;
      }
      if (supplied_borrowed_delay != nullptr) {
        diagnostic =
            "alias group cannot borrow an architectural delay word";
        return std::nullopt;
      }
      std::vector<RootedAliasSymbolBinding> bindings;
      bindings.reserve(supplied_group.entries.size());
      for (const auto& entry : supplied_group.entries) {
        bindings.push_back(
            {entry.candidate.pc, entry.identity.symbol_stem});
      }
      auto replanned =
          plan_two_alias_group_from_authoritative_parent(
              loaded,
              {*parent.request, *parent.terminal,
               *parent.queue_candidates},
              occupied, forbidden,
              supplied_group.shared_request.identity.symbol_stem,
              std::move(bindings));
      if (!replanned.succeeded() ||
          !same_alias_group_plan(supplied_group, replanned)) {
        diagnostic =
            "stored alias group is not the exact graph-wide "
            "authoritative replan";
        return std::nullopt;
      }
      RootedChildBlockPlan shared_host;
      shared_host.status = RootedChildBlockPlanStatus::Success;
      shared_host.request = replanned.shared_request;
      shared_host.terminal = replanned.terminal;
      shared_host.queue_candidates = replanned.queue_candidates;
      shared_host.unresolved_edges = replanned.unresolved_edges;
      GraphReplayState alias_state = state;
      alias_state.consumed_candidates[supplied_node.parent_node_id][0] = true;
      alias_state.consumed_candidates[supplied_node.parent_node_id][1] = true;
      std::vector<RootedExistingAliasSymbolBinding> outgoing_bindings;
      std::vector<RootedIncomingAliasSymbolBinding> incoming_bindings;
      for (const auto* alias : supplied_alias_plans) {
        if (alias->source_node_id == node_id) {
          outgoing_bindings.push_back({alias->owner_node_id, alias->candidate.pc,
                                       alias->identity.symbol_stem});
        } else if (alias->owner_node_id == node_id) {
          incoming_bindings.push_back({alias->source_node_id, alias->candidate.pc,
                                       alias->identity.symbol_stem});
        } else {
          diagnostic = "stored existing alias is outside its group transaction node";
          return std::nullopt;
        }
      }
      std::vector<RootedExistingAliasEntryPlan> outgoing_plans;
      std::vector<RootedExistingAliasEntryPlan> incoming_plans;
      if (!plan_existing_aliases_for_child(
              loaded, state, shared_host, std::move(outgoing_bindings),
              outgoing_plans, diagnostic) ||
          !plan_incoming_aliases_for_child(
              loaded, alias_state, shared_host, std::move(incoming_bindings),
              incoming_plans, diagnostic)) {
        diagnostic = "stored alias group existing-alias replay failed: " + diagnostic;
        return std::nullopt;
      }
      authoritative_alias_plans = std::move(outgoing_plans);
      authoritative_alias_plans.insert(authoritative_alias_plans.end(),
          std::make_move_iterator(incoming_plans.begin()),
          std::make_move_iterator(incoming_plans.end()));
      std::vector<std::string_view> replay_symbols;
      replay_symbols.reserve(authoritative_alias_plans.size() +
                             replanned.entries.size());
      for (const auto& entry : replanned.entries) {
        replay_symbols.push_back(entry.identity.symbol_stem);
      }
      for (const auto& alias : authoritative_alias_plans) {
        replay_symbols.push_back(alias.identity.symbol_stem);
      }
      std::sort(replay_symbols.begin(), replay_symbols.end());
      if (std::adjacent_find(replay_symbols.begin(), replay_symbols.end()) !=
          replay_symbols.end()) {
        diagnostic = "stored alias group reuses an entry or alias symbol";
        return std::nullopt;
      }
      if (authoritative_alias_plans.size() != supplied_alias_plans.size()) {
        diagnostic = "stored alias-group transaction count changed";
        return std::nullopt;
      }
      for (const auto* supplied_alias : supplied_alias_plans) {
        if (std::find_if(authoritative_alias_plans.begin(), authoritative_alias_plans.end(),
              [&](const RootedExistingAliasEntryPlan& authoritative) {
                return same_existing_alias_plan(*supplied_alias, authoritative);
              }) == authoritative_alias_plans.end()) {
          diagnostic = "stored alias group is not the exact authoritative alias replan";
          return std::nullopt;
        }
      }
      authoritative_plan = std::move(replanned);
    }
    const auto exemptions =
        alias_exemptions(authoritative_alias_plans);
    if (!add_graph_node(
            state, supplied_node.parent_node_id,
            std::move(authoritative_plan), exemptions,
            diagnostic,
            supplied_borrowed_delay == nullptr
                ? std::optional<RootedBorrowedDelayPlan>{}
                : std::optional<RootedBorrowedDelayPlan>{
                      *supplied_borrowed_delay}) ||
        !apply_existing_alias_plans(
            state, authoritative_alias_plans, diagnostic)) {
      return std::nullopt;
    }
    if (!apply_expansions_at(node_id)) return std::nullopt;
  }
  const auto supplied_node_alias_count =
      static_cast<std::size_t>(std::count_if(
          supplied_graph.existing_aliases.begin(),
          supplied_graph.existing_aliases.end(),
          [](const RootedExistingAliasEntryPlan& alias) {
            return alias.transaction_node_id != 0U;
          }));
  if (replayed_alias_count != supplied_node_alias_count) {
    diagnostic =
        "discovery graph stores an alias outside its source-node "
        "transaction";
    return std::nullopt;
  }
  if (replayed_borrowed_delay_count !=
      supplied_graph.borrowed_delays.size()) {
    diagnostic =
        "discovery graph stores a borrowed delay outside its node "
        "transaction";
    return std::nullopt;
  }
  if (replayed_expansion_count !=
      supplied_graph.owner_expansions.size()) {
    diagnostic =
        "owner expansion transaction names an absent future node";
    return std::nullopt;
  }
  for (const auto& alias : supplied_graph.existing_aliases) {
    if (alias.transaction_node_id != 0U) continue;
    const RootedDeferredAliasBinding binding{
        alias.source_node_id, alias.owner_node_id,
        alias.candidate.pc, alias.identity.symbol_stem};
    if (!plan_and_apply_deferred_alias(
            loaded, state, binding, &alias, diagnostic)) {
      return std::nullopt;
    }
  }
  for (const auto& resolution :
       supplied_graph.existing_entry_resolutions) {
    if (!apply_existing_entry_resolution(
            state, resolution, diagnostic)) {
      return std::nullopt;
    }
  }
  return state;
}

RootedDiscoveryGraphStatus child_graph_rejection_status(
    const RootedChildBlockPlanStatus status) {
  switch (status) {
    case RootedChildBlockPlanStatus::InvalidRequest:
      return RootedDiscoveryGraphStatus::InvalidRequest;
    case RootedChildBlockPlanStatus::InvalidCandidate:
      return RootedDiscoveryGraphStatus::InvalidCandidate;
    case RootedChildBlockPlanStatus::ExistingParent:
    case RootedChildBlockPlanStatus::OverlapsParent:
    case RootedChildBlockPlanStatus::RequiresAliasGroup:
      return RootedDiscoveryGraphStatus::OwnershipConflict;
    case RootedChildBlockPlanStatus::InvalidParent:
    case RootedChildBlockPlanStatus::InvalidBlock:
    case RootedChildBlockPlanStatus::Success:
      return RootedDiscoveryGraphStatus::InvalidGraph;
  }
  return RootedDiscoveryGraphStatus::InvalidGraph;
}

RootedDiscoveryGraphStatus alias_graph_rejection_status(
    const RootedAliasGroupPlanStatus status) {
  switch (status) {
    case RootedAliasGroupPlanStatus::InvalidRequest:
      return RootedDiscoveryGraphStatus::InvalidRequest;
    case RootedAliasGroupPlanStatus::InvalidRoot:
    case RootedAliasGroupPlanStatus::InvalidParentCandidate:
    case RootedAliasGroupPlanStatus::InvalidParent:
      return RootedDiscoveryGraphStatus::InvalidGraph;
    case RootedAliasGroupPlanStatus::InvalidHost:
    case RootedAliasGroupPlanStatus::InvalidAlias:
    case RootedAliasGroupPlanStatus::RequiresHostExpansion:
      return RootedDiscoveryGraphStatus::OwnershipConflict;
    case RootedAliasGroupPlanStatus::Success:
      return RootedDiscoveryGraphStatus::InvalidGraph;
  }
  return RootedDiscoveryGraphStatus::InvalidGraph;
}

bool valid_worklist_symbol_prefix(const std::string& symbol_prefix) {
  return valid_c_symbol_stem(symbol_prefix) && symbol_prefix.size() <= 80U;
}

// The following apply_* functions hold the exact graph-mutating logic that
// each append/resolve/expand transaction below performs, factored to operate
// directly on an already-replayed, live GraphReplayState instead of forcing
// every caller to pay for a fresh whole-graph replay first. Each public
// wrapper still replays once and then calls the matching apply_* function, so
// the wrapper's observable behavior is unchanged. The incremental worklist
// step function later in this file calls these same apply_* functions
// directly against a persisted live state, attempting each transaction on a
// scratch copy and committing only the winning copy, so replay never repeats
// once per action.

bool apply_append_rooted_discovery_child_block(
    const baremetal::LoadedPrx& loaded, GraphReplayState& state,
    const std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem,
    RootedDiscoveryGraphStatus& status, std::string& diagnostic) {
  if (parent_node_id > state.graph.nodes.size()) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic = "child append names a nonexistent graph parent";
    return false;
  }
  const auto parent = graph_parent(state.graph, parent_node_id);
  if (parent.request == nullptr || parent.terminal == nullptr ||
      parent.queue_candidates == nullptr) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic = "child append parent has no authoritative frontier";
    return false;
  }
  const auto candidate_index = exact_candidate_index(
      *parent.queue_candidates, supplied_candidate);
  if (!candidate_index.has_value() ||
      state.consumed_candidates[parent_node_id][*candidate_index]) {
    status = RootedDiscoveryGraphStatus::InvalidCandidate;
    diagnostic =
        "child append candidate is not one exact pending parent edge";
    return false;
  }
  const auto occupied = graph_occupied_spans(state.spans);
  const auto forbidden = graph_symbol_views(state.symbols);
  auto child = plan_one_authoritative_child_with_alias_guard(
      loaded,
      {*parent.request, *parent.terminal, *parent.queue_candidates},
      (*parent.queue_candidates)[*candidate_index],
      std::move(child_symbol_stem), occupied, forbidden);
  if (!child.succeeded()) {
    diagnostic = child.diagnostic;
    if (!child.grammar_diagnostic.message.empty()) {
      diagnostic += ": " + child.grammar_diagnostic.message +
                    " at 0x" +
                    fixed_hex(child.grammar_diagnostic.pc, 8) +
                    " word 0x" +
                    fixed_hex(child.grammar_diagnostic.raw_word, 8);
    }
    status = child_graph_rejection_status(child.status);
    return false;
  }
  std::vector<RootedExistingAliasEntryPlan> unexpected_aliases;
  std::string alias_diagnostic;
  if (!plan_existing_aliases_for_child(
          loaded, state, child, {}, unexpected_aliases,
          alias_diagnostic) ||
      !unexpected_aliases.empty()) {
    if (alias_diagnostic.empty()) {
      alias_diagnostic =
          "ordinary child append discovered an undeclared alias";
    }
    diagnostic =
        "ordinary child append rejected undeclared interior: " +
        alias_diagnostic;
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    return false;
  }
  std::string add_diagnostic;
  if (!add_graph_node(
          state, parent_node_id, std::move(child), {}, add_diagnostic)) {
    diagnostic = std::move(add_diagnostic);
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    return false;
  }
  state.graph.diagnostic = kDiscoveryGraphDiagnostic;
  return true;
}

bool apply_append_rooted_discovery_child_with_borrowed_delay(
    const baremetal::LoadedPrx& loaded, GraphReplayState& state,
    const std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    const std::uint32_t delay_owner_node_id,
    std::string child_symbol_stem,
    RootedDiscoveryGraphStatus& status, std::string& diagnostic) {
  if (parent_node_id > state.graph.nodes.size() ||
      delay_owner_node_id > state.graph.nodes.size()) {
    status = RootedDiscoveryGraphStatus::InvalidRequest;
    diagnostic =
        "borrowed-delay append names a nonexistent parent or owner";
    return false;
  }
  const auto parent = graph_parent(state.graph, parent_node_id);
  if (parent.request == nullptr || parent.terminal == nullptr ||
      parent.queue_candidates == nullptr) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic = "borrowed-delay parent has no authoritative frontier";
    return false;
  }
  const auto candidate_index = exact_candidate_index(
      *parent.queue_candidates, supplied_candidate);
  if (!candidate_index.has_value() ||
      state.consumed_candidates[parent_node_id][*candidate_index]) {
    status = RootedDiscoveryGraphStatus::InvalidCandidate;
    diagnostic = "borrowed-delay candidate is not one exact pending edge";
    return false;
  }
  const GraphOwnedSpan* delay_owner = nullptr;
  for (const auto& span : state.spans) {
    if (span.owner_node_id != delay_owner_node_id) continue;
    if (delay_owner != nullptr) {
      status = RootedDiscoveryGraphStatus::InvalidGraph;
      diagnostic = "borrowed-delay owner span is not unique";
      return false;
    }
    delay_owner = &span;
  }
  if (delay_owner == nullptr) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic = "borrowed-delay owner span is absent";
    return false;
  }
  auto occupied = graph_occupied_spans(state.spans);
  occupied.erase(
      std::remove_if(
          occupied.begin(), occupied.end(),
          [&](const OccupiedBlockSpan& span) {
            return span.begin == delay_owner->begin &&
                   span.end == delay_owner->end;
          }),
      occupied.end());
  auto child = plan_one_authoritative_child_with_alias_guard(
      loaded,
      {*parent.request, *parent.terminal, *parent.queue_candidates},
      (*parent.queue_candidates)[*candidate_index],
      std::move(child_symbol_stem), occupied,
      graph_symbol_views(state.symbols));
  const auto full_end =
      child.succeeded()
          ? static_cast<std::uint64_t>(child.request.base_pc) +
                static_cast<std::uint64_t>(child.request.words.size()) *
                    4U
          : 0U;
  if (!child.succeeded() || !child.terminal.has_value() ||
      child.terminal->delay_pc != delay_owner->begin ||
      full_end != delay_owner->begin + 4U ||
      !declared_entry(*delay_owner,
                      static_cast<std::uint32_t>(delay_owner->begin))) {
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    diagnostic =
        "borrowed delay is not the child's sole overlap and declared "
        "owner entry";
    return false;
  }
  const RootedBorrowedDelayPlan borrowed{
      static_cast<std::uint32_t>(state.graph.nodes.size() + 1U),
      delay_owner_node_id,
      static_cast<std::uint32_t>(delay_owner->begin)};
  std::string add_diagnostic;
  if (!add_graph_node(
          state, parent_node_id, std::move(child), {}, add_diagnostic,
          borrowed)) {
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    diagnostic = std::move(add_diagnostic);
    return false;
  }
  state.graph.diagnostic = kDiscoveryGraphDiagnostic;
  return true;
}

bool apply_append_rooted_discovery_child_with_existing_aliases(
    const baremetal::LoadedPrx& loaded, GraphReplayState& state,
    const std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem,
    std::vector<RootedExistingAliasSymbolBinding> alias_symbols,
    RootedDiscoveryGraphStatus& status, std::string& diagnostic) {
  if (parent_node_id > state.graph.nodes.size()) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic =
        "existing-alias child append names a nonexistent graph parent";
    return false;
  }
  const auto parent = graph_parent(state.graph, parent_node_id);
  if (parent.request == nullptr || parent.terminal == nullptr ||
      parent.queue_candidates == nullptr) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic =
        "existing-alias child parent has no authoritative frontier";
    return false;
  }
  const auto candidate_index = exact_candidate_index(
      *parent.queue_candidates, supplied_candidate);
  if (!candidate_index.has_value() ||
      state.consumed_candidates[parent_node_id][*candidate_index]) {
    status = RootedDiscoveryGraphStatus::InvalidCandidate;
    diagnostic =
        "existing-alias child candidate is not one exact pending edge";
    return false;
  }
  const auto occupied = graph_occupied_spans(state.spans);
  const auto forbidden = graph_symbol_views(state.symbols);
  auto child = plan_one_authoritative_child_with_alias_guard(
      loaded,
      {*parent.request, *parent.terminal, *parent.queue_candidates},
      (*parent.queue_candidates)[*candidate_index],
      std::move(child_symbol_stem), occupied, forbidden);
  if (!child.succeeded()) {
    diagnostic = child.diagnostic;
    if (!child.grammar_diagnostic.message.empty()) {
      diagnostic += ": " + child.grammar_diagnostic.message +
                    " at 0x" +
                    fixed_hex(child.grammar_diagnostic.pc, 8) +
                    " word 0x" +
                    fixed_hex(child.grammar_diagnostic.raw_word, 8);
    }
    status = child_graph_rejection_status(child.status);
    return false;
  }
  std::vector<RootedExistingAliasEntryPlan> alias_plans;
  std::string alias_diagnostic;
  if (!plan_existing_aliases_for_child(
          loaded, state, child, std::move(alias_symbols), alias_plans,
          alias_diagnostic)) {
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    diagnostic = std::move(alias_diagnostic);
    return false;
  }
  const auto exemptions = alias_exemptions(alias_plans);
  std::string add_diagnostic;
  if (!add_graph_node(
          state, parent_node_id, std::move(child), exemptions,
          add_diagnostic) ||
      !apply_existing_alias_plans(state, alias_plans, add_diagnostic)) {
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    diagnostic = std::move(add_diagnostic);
    return false;
  }
  state.graph.diagnostic = kDiscoveryGraphDiagnostic;
  return true;
}

bool apply_append_rooted_discovery_child_with_incoming_aliases(
    const baremetal::LoadedPrx& loaded, GraphReplayState& state,
    const std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem,
    std::vector<RootedIncomingAliasSymbolBinding> alias_symbols,
    RootedDiscoveryGraphStatus& status, std::string& diagnostic) {
  if (parent_node_id > state.graph.nodes.size()) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic =
        "incoming-alias child append names a nonexistent graph parent";
    return false;
  }
  const auto parent = graph_parent(state.graph, parent_node_id);
  if (parent.request == nullptr || parent.terminal == nullptr ||
      parent.queue_candidates == nullptr) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic =
        "incoming-alias child parent has no authoritative frontier";
    return false;
  }
  const auto candidate_index = exact_candidate_index(
      *parent.queue_candidates, supplied_candidate);
  if (!candidate_index.has_value() ||
      state.consumed_candidates[parent_node_id][*candidate_index]) {
    status = RootedDiscoveryGraphStatus::InvalidCandidate;
    diagnostic =
        "incoming-alias child candidate is not one exact pending edge";
    return false;
  }
  const auto occupied = graph_occupied_spans(state.spans);
  const auto forbidden = graph_symbol_views(state.symbols);
  auto child = plan_one_authoritative_child_with_alias_guard(
      loaded,
      {*parent.request, *parent.terminal, *parent.queue_candidates},
      (*parent.queue_candidates)[*candidate_index],
      std::move(child_symbol_stem), occupied, forbidden);
  if (!child.succeeded()) {
    status = child_graph_rejection_status(child.status);
    diagnostic = child.diagnostic;
    return false;
  }
  std::vector<RootedExistingAliasEntryPlan> alias_plans;
  std::string alias_diagnostic;
  if (!plan_incoming_aliases_for_child(
          loaded, state, child, std::move(alias_symbols), alias_plans,
          alias_diagnostic) ||
      alias_plans.empty()) {
    if (alias_diagnostic.empty()) {
      alias_diagnostic =
          "incoming-alias transaction found no captured entry";
    }
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    diagnostic = std::move(alias_diagnostic);
    return false;
  }
  const auto exemptions = alias_exemptions(alias_plans);
  std::string add_diagnostic;
  if (!add_graph_node(
          state, parent_node_id, std::move(child), exemptions,
          add_diagnostic) ||
      !apply_existing_alias_plans(state, alias_plans, add_diagnostic)) {
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    diagnostic = std::move(add_diagnostic);
    return false;
  }
  state.graph.diagnostic = kDiscoveryGraphDiagnostic;
  return true;
}

bool apply_append_rooted_discovery_child_with_bidirectional_aliases(
    const baremetal::LoadedPrx& loaded, GraphReplayState& state,
    const std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem,
    std::vector<RootedExistingAliasSymbolBinding> outgoing_aliases,
    std::vector<RootedIncomingAliasSymbolBinding> incoming_aliases,
    RootedDiscoveryGraphStatus& status, std::string& diagnostic) {
  if (parent_node_id > state.graph.nodes.size()) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic =
        "bidirectional-alias child append names a nonexistent graph "
        "parent";
    return false;
  }
  const auto parent = graph_parent(state.graph, parent_node_id);
  if (parent.request == nullptr || parent.terminal == nullptr ||
      parent.queue_candidates == nullptr) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic =
        "bidirectional-alias child parent has no authoritative "
        "frontier";
    return false;
  }
  const auto candidate_index = exact_candidate_index(
      *parent.queue_candidates, supplied_candidate);
  if (!candidate_index.has_value() ||
      state.consumed_candidates[parent_node_id][*candidate_index]) {
    status = RootedDiscoveryGraphStatus::InvalidCandidate;
    diagnostic =
        "bidirectional-alias child candidate is not one exact pending "
        "edge";
    return false;
  }
  const auto occupied = graph_occupied_spans(state.spans);
  const auto forbidden = graph_symbol_views(state.symbols);
  auto child = plan_one_authoritative_child_with_alias_guard(
      loaded,
      {*parent.request, *parent.terminal, *parent.queue_candidates},
      (*parent.queue_candidates)[*candidate_index],
      std::move(child_symbol_stem), occupied, forbidden);
  if (!child.succeeded()) {
    status = child_graph_rejection_status(child.status);
    diagnostic = child.diagnostic;
    return false;
  }
  std::vector<RootedExistingAliasEntryPlan> outgoing_plans;
  std::vector<RootedExistingAliasEntryPlan> incoming_plans;
  std::string alias_diagnostic;
  if (!plan_existing_aliases_for_child(
          loaded, state, child, std::move(outgoing_aliases),
          outgoing_plans, alias_diagnostic) ||
      !plan_incoming_aliases_for_child(
          loaded, state, child, std::move(incoming_aliases),
          incoming_plans, alias_diagnostic) ||
      outgoing_plans.empty() || incoming_plans.empty()) {
    if (alias_diagnostic.empty()) {
      alias_diagnostic =
          "bidirectional-alias transaction found an empty direction";
    }
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    diagnostic = std::move(alias_diagnostic);
    return false;
  }
  outgoing_plans.insert(
      outgoing_plans.end(),
      std::make_move_iterator(incoming_plans.begin()),
      std::make_move_iterator(incoming_plans.end()));
  const auto exemptions = alias_exemptions(outgoing_plans);
  std::string add_diagnostic;
  if (!add_graph_node(
          state, parent_node_id, std::move(child), exemptions,
          add_diagnostic) ||
      !apply_existing_alias_plans(state, outgoing_plans, add_diagnostic)) {
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    diagnostic = std::move(add_diagnostic);
    return false;
  }
  state.graph.diagnostic = kDiscoveryGraphDiagnostic;
  return true;
}

bool apply_resolve_rooted_discovery_existing_entries(
    GraphReplayState& state,
    const std::vector<RootedExistingEntryBinding>& bindings,
    RootedDiscoveryGraphStatus& status, std::string& diagnostic) {
  for (const auto& binding : bindings) {
    if (binding.source_node_id >= state.consumed_candidates.size() ||
        binding.owner_node_id >= state.consumed_candidates.size()) {
      status = RootedDiscoveryGraphStatus::InvalidRequest;
      diagnostic =
          "existing-entry binding names a nonexistent source or owner";
      return false;
    }
    const auto* source_queue =
        graph_queue(state.graph, binding.source_node_id);
    if (source_queue == nullptr) {
      status = RootedDiscoveryGraphStatus::InvalidParent;
      diagnostic = "existing-entry binding source has no frontier";
      return false;
    }
    const RootedQueueCandidate* candidate = nullptr;
    std::size_t candidate_index = 0U;
    for (std::size_t index = 0U; index < source_queue->size(); ++index) {
      if ((*source_queue)[index].pc != binding.pc) continue;
      if (candidate != nullptr) {
        status = RootedDiscoveryGraphStatus::InvalidCandidate;
        diagnostic =
            "existing-entry binding PC is not a unique source "
            "candidate";
        return false;
      }
      candidate = &(*source_queue)[index];
      candidate_index = index;
    }
    if (candidate == nullptr ||
        state.consumed_candidates[binding.source_node_id]
                                 [candidate_index]) {
      status = RootedDiscoveryGraphStatus::InvalidCandidate;
      diagnostic =
          "existing-entry binding is not one pending source candidate";
      return false;
    }
    RootedExistingEntryResolution resolution;
    resolution.source_node_id = binding.source_node_id;
    resolution.owner_node_id = binding.owner_node_id;
    resolution.candidate = *candidate;
    std::string apply_diagnostic;
    if (!apply_existing_entry_resolution(
            state, resolution, apply_diagnostic)) {
      status = RootedDiscoveryGraphStatus::OwnershipConflict;
      diagnostic = std::move(apply_diagnostic);
      return false;
    }
  }
  state.graph.diagnostic = kDiscoveryGraphDiagnostic;
  return true;
}

bool apply_resolve_rooted_discovery_existing_interior_aliases(
    const baremetal::LoadedPrx& loaded, GraphReplayState& state,
    const std::vector<RootedDeferredAliasBinding>& bindings,
    RootedDiscoveryGraphStatus& status, std::string& diagnostic) {
  for (const auto& binding : bindings) {
    std::string alias_diagnostic;
    if (!plan_and_apply_deferred_alias(
            loaded, state, binding, nullptr, alias_diagnostic)) {
      status = RootedDiscoveryGraphStatus::OwnershipConflict;
      diagnostic = std::move(alias_diagnostic);
      return false;
    }
  }
  state.graph.diagnostic = kDiscoveryGraphDiagnostic;
  return true;
}

bool apply_expand_rooted_discovery_owner_backward(
    const baremetal::LoadedPrx& loaded, GraphReplayState& state,
    const std::uint32_t source_node_id, const std::uint32_t candidate_pc,
    const std::uint32_t owner_node_id,
    std::string expanded_host_symbol_stem,
    std::vector<RootedOwnerExpansionAliasBinding> interior_aliases,
    RootedDiscoveryGraphStatus& status, std::string& diagnostic) {
  if (source_node_id >= state.consumed_candidates.size() ||
      owner_node_id >= state.consumed_candidates.size()) {
    status = RootedDiscoveryGraphStatus::InvalidRequest;
    diagnostic = "owner expansion names a nonexistent source or owner";
    return false;
  }
  const auto* source_queue =
      graph_queue(state.graph, source_node_id);
  if (source_queue == nullptr) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic = "owner expansion source has no frontier";
    return false;
  }
  const RootedQueueCandidate* candidate = nullptr;
  for (const auto& possible : *source_queue) {
    if (possible.pc != candidate_pc) continue;
    if (candidate != nullptr) {
      status = RootedDiscoveryGraphStatus::InvalidCandidate;
      diagnostic = "owner expansion PC is not a unique source candidate";
      return false;
    }
    candidate = &possible;
  }
  if (candidate == nullptr) {
    status = RootedDiscoveryGraphStatus::InvalidCandidate;
    diagnostic = "owner expansion PC is absent from its source frontier";
    return false;
  }
  std::string expansion_diagnostic;
  if (!plan_and_apply_owner_expansion(
          loaded, state, source_node_id, owner_node_id, *candidate,
          std::move(expanded_host_symbol_stem),
          std::move(interior_aliases), nullptr, expansion_diagnostic)) {
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    diagnostic = std::move(expansion_diagnostic);
    return false;
  }
  state.graph.diagnostic = kDiscoveryGraphDiagnostic;
  return true;
}

bool apply_append_rooted_discovery_alias_group(
    const baremetal::LoadedPrx& loaded, GraphReplayState& state,
    const std::uint32_t parent_node_id, std::string group_symbol_stem,
    std::vector<RootedAliasSymbolBinding> entry_symbols,
    std::vector<RootedExistingAliasSymbolBinding> outgoing_aliases,
    std::vector<RootedIncomingAliasSymbolBinding> incoming_aliases,
    RootedDiscoveryGraphStatus& status, std::string& diagnostic) {
  if (parent_node_id > state.graph.nodes.size()) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic = "alias-group append names a nonexistent graph parent";
    return false;
  }
  const auto parent = graph_parent(state.graph, parent_node_id);
  if (parent.request == nullptr || parent.terminal == nullptr ||
      parent.queue_candidates == nullptr) {
    status = RootedDiscoveryGraphStatus::InvalidParent;
    diagnostic = "alias-group append parent has no authoritative frontier";
    return false;
  }
  if (parent.queue_candidates->size() != 2U ||
      state.consumed_candidates[parent_node_id].size() != 2U ||
      state.consumed_candidates[parent_node_id][0] ||
      state.consumed_candidates[parent_node_id][1]) {
    status = RootedDiscoveryGraphStatus::InvalidCandidate;
    diagnostic =
        "alias-group append requires one complete unconsumed "
        "two-candidate frontier";
    return false;
  }
  const auto occupied = graph_occupied_spans(state.spans);
  const auto forbidden = graph_symbol_views(state.symbols);
  auto group = plan_two_alias_group_from_authoritative_parent(
      loaded,
      {*parent.request, *parent.terminal, *parent.queue_candidates},
      occupied, forbidden, std::move(group_symbol_stem),
      std::move(entry_symbols));
  if (!group.succeeded()) {
    status = alias_graph_rejection_status(group.status);
    diagnostic = group.diagnostic;
    return false;
  }
  std::vector<std::string_view> group_alias_symbols;
  group_alias_symbols.reserve(
      outgoing_aliases.size() + incoming_aliases.size());
  for (const auto& binding : outgoing_aliases) {
    group_alias_symbols.push_back(binding.symbol_stem);
  }
  for (const auto& binding : incoming_aliases) {
    group_alias_symbols.push_back(binding.symbol_stem);
  }
  std::sort(group_alias_symbols.begin(), group_alias_symbols.end());
  if (std::adjacent_find(group_alias_symbols.begin(),
                         group_alias_symbols.end()) !=
      group_alias_symbols.end()) {
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    diagnostic = "alias-group transaction reuses an alias symbol";
    return false;
  }
  for (const auto& entry : group.entries) {
    if (std::find(group_alias_symbols.begin(), group_alias_symbols.end(),
                  std::string_view(entry.identity.symbol_stem)) !=
        group_alias_symbols.end()) {
      status = RootedDiscoveryGraphStatus::OwnershipConflict;
      diagnostic = "alias-group transaction reuses a sibling entry symbol";
      return false;
    }
  }
  // Alias-group hosts have the same shared artifact shape as ordinary
  // children.  Reuse the complete alias proof rather than making a special
  // ownership exception for a sibling cohort.
  RootedChildBlockPlan shared_host;
  shared_host.status = RootedChildBlockPlanStatus::Success;
  shared_host.request = group.shared_request;
  shared_host.terminal = group.terminal;
  shared_host.queue_candidates = group.queue_candidates;
  shared_host.unresolved_edges = group.unresolved_edges;
  GraphReplayState alias_state = state;
  alias_state.consumed_candidates[parent_node_id][0] = true;
  alias_state.consumed_candidates[parent_node_id][1] = true;
  std::vector<RootedExistingAliasEntryPlan> outgoing_plans;
  std::vector<RootedExistingAliasEntryPlan> incoming_plans;
  std::string alias_diagnostic;
  if (!plan_existing_aliases_for_child(
          loaded, state, shared_host, std::move(outgoing_aliases),
          outgoing_plans, alias_diagnostic) ||
      !plan_incoming_aliases_for_child(
          loaded, alias_state, shared_host, std::move(incoming_aliases),
          incoming_plans, alias_diagnostic)) {
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    diagnostic = "alias-group existing-alias evidence is incomplete: " +
                 alias_diagnostic;
    return false;
  }
  outgoing_plans.insert(
      outgoing_plans.end(), std::make_move_iterator(incoming_plans.begin()),
      std::make_move_iterator(incoming_plans.end()));
  const auto exemptions = alias_exemptions(outgoing_plans);
  std::string add_diagnostic;
  if (!add_graph_node(
          state, parent_node_id, std::move(group), exemptions,
          add_diagnostic) ||
      !apply_existing_alias_plans(state, outgoing_plans, add_diagnostic)) {
    status = RootedDiscoveryGraphStatus::OwnershipConflict;
    diagnostic = std::move(add_diagnostic);
    return false;
  }
  state.graph.diagnostic = kDiscoveryGraphDiagnostic;
  return true;
}

struct RootedWorklistStepOutcome final {
  RootedWorklistAdvanceStatus status{
      RootedWorklistAdvanceStatus::InvalidRequest};
  std::uint32_t source_node_id{};
  std::optional<std::uint32_t> candidate_pc;
  std::string diagnostic;
};

// Advances one live, already-replayed GraphReplayState by exactly one atomic
// worklist transaction, mutating it in place on success. This is the same
// candidate scan and transaction ladder that advance_rooted_discovery_worklist
// documents, factored to run against a persisted state so
// run_rooted_discovery_worklist can iterate it directly without replaying the
// whole graph before every action. Every transaction attempt below is tried
// on a scratch copy of the live state and committed only on success, so a
// failed attempt never leaves partial mutation behind; this mirrors the
// original design, where every attempt independently re-replayed from the
// same pristine graph snapshot.
RootedWorklistStepOutcome step_rooted_discovery_worklist(
    const baremetal::LoadedPrx& loaded, GraphReplayState& state,
    const std::string& symbol_prefix) {
  const auto terminal =
      [](const RootedWorklistAdvanceStatus status,
         const std::uint32_t source_node_id,
         const std::optional<std::uint32_t> candidate_pc,
         std::string diagnostic) {
        RootedWorklistStepOutcome result;
        result.status = status;
        result.source_node_id = source_node_id;
        result.candidate_pc = candidate_pc;
        result.diagnostic = std::move(diagnostic);
        return result;
      };

  std::uint32_t source_node_id = 0U;
  const RootedQueueCandidate* found_candidate = nullptr;
  for (std::size_t source = 0U;
       source < state.consumed_candidates.size() &&
       found_candidate == nullptr;
       ++source) {
    const auto* queue = graph_queue(
        state.graph, static_cast<std::uint32_t>(source));
    if (queue == nullptr ||
        queue->size() != state.consumed_candidates[source].size()) {
      return terminal(
          RootedWorklistAdvanceStatus::InvalidGraph,
          static_cast<std::uint32_t>(source), std::nullopt,
          "rooted worklist replay has inconsistent frontier accounting");
    }
    for (std::size_t index = 0U; index < queue->size(); ++index) {
      if (state.consumed_candidates[source][index]) continue;
      source_node_id = static_cast<std::uint32_t>(source);
      found_candidate = &(*queue)[index];
      break;
    }
  }
  if (found_candidate == nullptr) {
    RootedWorklistStepOutcome result;
    result.status = RootedWorklistAdvanceStatus::Complete;
    result.diagnostic = "rooted discovery static worklist is complete";
    return result;
  }
  const RootedQueueCandidate candidate_value = *found_candidate;
  const auto candidate_pc = candidate_value.pc;

  const auto symbol_base =
      symbol_prefix + "_n" + std::to_string(source_node_id) +
      "_p" + fixed_hex(candidate_pc, 8);

  const GraphOwnedSpan* exact_owner = nullptr;
  for (const auto& span : state.spans) {
    if (std::find(
            span.declared_entries.begin(),
            span.declared_entries.end(),
            candidate_pc) == span.declared_entries.end()) {
      continue;
    }
    if (exact_owner != nullptr) {
      return terminal(
          RootedWorklistAdvanceStatus::InvalidGraph,
          source_node_id, candidate_pc,
          "rooted worklist found ambiguous declared-entry ownership");
    }
    exact_owner = &span;
  }
  if (exact_owner != nullptr) {
    GraphReplayState attempt = state;
    RootedDiscoveryGraphStatus unused_status{};
    std::string diagnostic;
    const bool ok = apply_resolve_rooted_discovery_existing_entries(
        attempt,
        {RootedExistingEntryBinding{
            source_node_id, exact_owner->owner_node_id, candidate_pc}},
        unused_status, diagnostic);
    if (!ok) {
      return terminal(
          RootedWorklistAdvanceStatus::InvalidGraph,
          source_node_id, candidate_pc,
          "rooted worklist exact-entry convergence failed: " +
              diagnostic);
    }
    state = std::move(attempt);
    RootedWorklistStepOutcome result;
    result.status = RootedWorklistAdvanceStatus::Advanced;
    result.source_node_id = source_node_id;
    result.candidate_pc = candidate_pc;
    result.diagnostic =
        "rooted worklist consumed one exact-entry convergence";
    return result;
  }

  const GraphOwnedSpan* interior_owner = nullptr;
  for (const auto& span : state.spans) {
    if (candidate_pc <= span.begin || candidate_pc >= span.end) continue;
    if (interior_owner != nullptr) {
      return terminal(
          RootedWorklistAdvanceStatus::InvalidGraph,
          source_node_id, candidate_pc,
          "rooted worklist found ambiguous interior ownership");
    }
    interior_owner = &span;
  }
  std::string deferred_alias_diagnostic;
  if (interior_owner != nullptr) {
    GraphReplayState attempt = state;
    RootedDiscoveryGraphStatus unused_status{};
    std::string diagnostic;
    const bool ok =
        apply_resolve_rooted_discovery_existing_interior_aliases(
            loaded, attempt,
            {RootedDeferredAliasBinding{
                source_node_id, interior_owner->owner_node_id,
                candidate_pc, symbol_base + "_deferred_alias"}},
            unused_status, diagnostic);
    if (ok) {
      state = std::move(attempt);
      RootedWorklistStepOutcome result;
      result.status = RootedWorklistAdvanceStatus::Advanced;
      result.source_node_id = source_node_id;
      result.candidate_pc = candidate_pc;
      result.diagnostic =
          "rooted worklist declared one deferred interior alias";
      return result;
    }
    deferred_alias_diagnostic = "; deferred-alias attempt: " + diagnostic;
  }

  std::string child_diagnostic;
  {
    GraphReplayState attempt = state;
    RootedDiscoveryGraphStatus unused_status{};
    std::string diagnostic;
    const bool ok = apply_append_rooted_discovery_child_block(
        loaded, attempt, source_node_id, candidate_value,
        symbol_base + "_child", unused_status, diagnostic);
    if (ok) {
      state = std::move(attempt);
      RootedWorklistStepOutcome result;
      result.status = RootedWorklistAdvanceStatus::Advanced;
      result.source_node_id = source_node_id;
      result.candidate_pc = candidate_pc;
      result.diagnostic = "rooted worklist appended one ordinary child";
      return result;
    }
    child_diagnostic = std::move(diagnostic);
  }

  std::string expansion_diagnostic;
  if (child_diagnostic.find("overlaps an ancestor") !=
      std::string::npos) {
    const auto expansion_parent =
        graph_parent(state.graph, source_node_id);
    std::uint64_t natural_end =
        std::numeric_limits<std::uint64_t>::max();
    std::optional<RootedChildBlockPlan> unoccupied_child;
    if (expansion_parent.request != nullptr &&
        expansion_parent.terminal != nullptr &&
        expansion_parent.queue_candidates != nullptr) {
      const auto unoccupied = plan_authoritative_child(
          loaded,
          {*expansion_parent.request, *expansion_parent.terminal,
           *expansion_parent.queue_candidates},
          candidate_value, symbol_base + "_expansion_probe", {},
          graph_symbol_views(state.symbols));
      if (unoccupied.succeeded()) {
        unoccupied_child = unoccupied;
        natural_end =
            static_cast<std::uint64_t>(unoccupied.request.base_pc) +
            static_cast<std::uint64_t>(
                unoccupied.request.words.size()) *
                4U;
      }
    }
    if (unoccupied_child.has_value() &&
        unoccupied_child->terminal.has_value()) {
      for (const auto& span : state.spans) {
        if (span.begin != unoccupied_child->terminal->delay_pc ||
            natural_end != span.begin + 4U ||
            !declared_entry(
                span, static_cast<std::uint32_t>(span.begin))) {
          continue;
        }
        GraphReplayState attempt = state;
        RootedDiscoveryGraphStatus unused_status{};
        std::string diagnostic;
        const bool ok =
            apply_append_rooted_discovery_child_with_borrowed_delay(
                loaded, attempt, source_node_id, candidate_value,
                span.owner_node_id, symbol_base + "_borrowed_delay",
                unused_status, diagnostic);
        if (ok) {
          state = std::move(attempt);
          RootedWorklistStepOutcome result;
          result.status = RootedWorklistAdvanceStatus::Advanced;
          result.source_node_id = source_node_id;
          result.candidate_pc = candidate_pc;
          result.diagnostic =
              "rooted worklist appended one child with a borrowed "
              "delay word";
          return result;
        }
        expansion_diagnostic +=
            "; borrowed-delay attempt: " + diagnostic;
      }
    }
    std::vector<const GraphOwnedSpan*> possible_owners;
    for (const auto& span : state.spans) {
      if (candidate_pc < span.begin && span.begin < natural_end) {
        possible_owners.push_back(&span);
      }
    }
    std::sort(
        possible_owners.begin(), possible_owners.end(),
        [](const GraphOwnedSpan* left, const GraphOwnedSpan* right) {
          return std::tie(left->begin, left->owner_node_id) <
                 std::tie(right->begin, right->owner_node_id);
        });
    for (const auto* owner : possible_owners) {
      std::vector<RootedOwnerExpansionAliasBinding> interior_aliases;
      for (std::size_t source = 0U;
           source < state.consumed_candidates.size(); ++source) {
        const auto* queue = graph_queue(
            state.graph, static_cast<std::uint32_t>(source));
        if (queue == nullptr) continue;
        for (std::size_t index = 0U; index < queue->size();
             ++index) {
          if (state.consumed_candidates[source][index]) continue;
          const auto pc = (*queue)[index].pc;
          if (pc <= candidate_pc || pc >= owner->begin) continue;
          interior_aliases.push_back(
              {static_cast<std::uint32_t>(source), pc,
               symbol_prefix + "_n" +
                   std::to_string(source_node_id) +
                   "_expansion_alias_n" + std::to_string(source) +
                   "_p" + fixed_hex(pc, 8)});
        }
      }
      GraphReplayState attempt = state;
      RootedDiscoveryGraphStatus unused_status{};
      std::string diagnostic;
      const bool ok = apply_expand_rooted_discovery_owner_backward(
          loaded, attempt, source_node_id, candidate_pc,
          owner->owner_node_id, symbol_base + "_expanded_host",
          std::move(interior_aliases), unused_status, diagnostic);
      if (ok) {
        state = std::move(attempt);
        RootedWorklistStepOutcome result;
        result.status = RootedWorklistAdvanceStatus::Advanced;
        result.source_node_id = source_node_id;
        result.candidate_pc = candidate_pc;
        result.diagnostic =
            "rooted worklist expanded one existing owner backward";
        return result;
      }
      expansion_diagnostic +=
          "; owner-expansion owner=" +
          std::to_string(owner->owner_node_id) + " span=0x" +
          fixed_hex(owner->begin, 8) + "-0x" +
          fixed_hex(owner->end, 8) + ": " + diagnostic;
    }
  }

  std::string incoming_diagnostic;
  {
    const auto parent = graph_parent(state.graph, source_node_id);
    if (parent.request != nullptr && parent.terminal != nullptr &&
        parent.queue_candidates != nullptr) {
      const auto planned_child =
          plan_one_authoritative_child_with_alias_guard(
              loaded,
              {*parent.request, *parent.terminal,
               *parent.queue_candidates},
              candidate_value, symbol_base + "_child",
              graph_occupied_spans(state.spans),
              graph_symbol_views(state.symbols));
      if (planned_child.succeeded()) {
        const auto child_begin = static_cast<std::uint64_t>(
            planned_child.request.base_pc);
        const auto child_end =
            child_begin +
            static_cast<std::uint64_t>(
                planned_child.request.words.size()) *
                4U;
        std::vector<RootedExistingAliasSymbolBinding>
            outgoing_bindings;
        const auto child_owner_node_id =
            static_cast<std::uint32_t>(
                state.graph.nodes.size() + 1U);
        for (const auto& outgoing :
             planned_child.queue_candidates) {
          for (const auto& span : state.spans) {
            if (outgoing.pc <= span.begin ||
                outgoing.pc >= span.end ||
                declared_entry(span, outgoing.pc)) {
              continue;
            }
            outgoing_bindings.push_back(
                {span.owner_node_id, outgoing.pc,
                 symbol_prefix + "_n" +
                     std::to_string(source_node_id) +
                     "_outgoing_owner_n" +
                     std::to_string(span.owner_node_id) + "_p" +
                     fixed_hex(outgoing.pc, 8)});
          }
          if (outgoing.pc > child_begin &&
              outgoing.pc < child_end) {
            outgoing_bindings.push_back(
                {child_owner_node_id, outgoing.pc,
                 symbol_prefix + "_n" +
                     std::to_string(source_node_id) +
                     "_outgoing_self_p" +
                     fixed_hex(outgoing.pc, 8)});
          }
        }
        std::vector<RootedIncomingAliasSymbolBinding>
            incoming_bindings;
        for (std::size_t source = 0U;
             source < state.consumed_candidates.size(); ++source) {
          const auto* queue = graph_queue(
              state.graph, static_cast<std::uint32_t>(source));
          if (queue == nullptr) continue;
          for (std::size_t index = 0U; index < queue->size();
               ++index) {
            if (state.consumed_candidates[source][index]) continue;
            const auto pc = (*queue)[index].pc;
            if (pc <= child_begin || pc >= child_end) continue;
            incoming_bindings.push_back(
                {static_cast<std::uint32_t>(source), pc,
                 symbol_prefix + "_n" +
                     std::to_string(source_node_id) + "_incoming_n" +
                     std::to_string(source) + "_p" +
                     fixed_hex(pc, 8)});
          }
        }
        if (!outgoing_bindings.empty() &&
            !incoming_bindings.empty()) {
          GraphReplayState attempt = state;
          RootedDiscoveryGraphStatus unused_status{};
          std::string diagnostic;
          const bool ok =
              apply_append_rooted_discovery_child_with_bidirectional_aliases(
                  loaded, attempt, source_node_id, candidate_value,
                  symbol_base + "_child",
                  std::move(outgoing_bindings),
                  std::move(incoming_bindings), unused_status,
                  diagnostic);
          if (ok) {
            state = std::move(attempt);
            RootedWorklistStepOutcome result;
            result.status = RootedWorklistAdvanceStatus::Advanced;
            result.source_node_id = source_node_id;
            result.candidate_pc = candidate_pc;
            result.diagnostic =
                "rooted worklist appended one child with "
                "bidirectional aliases";
            return result;
          }
          incoming_diagnostic =
              "; bidirectional-alias attempt: " + diagnostic;
        } else if (!outgoing_bindings.empty()) {
          GraphReplayState attempt = state;
          RootedDiscoveryGraphStatus unused_status{};
          std::string diagnostic;
          const bool ok =
              apply_append_rooted_discovery_child_with_existing_aliases(
                  loaded, attempt, source_node_id, candidate_value,
                  symbol_base + "_child",
                  std::move(outgoing_bindings), unused_status,
                  diagnostic);
          if (ok) {
            state = std::move(attempt);
            RootedWorklistStepOutcome result;
            result.status = RootedWorklistAdvanceStatus::Advanced;
            result.source_node_id = source_node_id;
            result.candidate_pc = candidate_pc;
            result.diagnostic =
                "rooted worklist appended one child with outgoing "
                "existing aliases";
            return result;
          }
          incoming_diagnostic =
              "; outgoing-alias attempt: " + diagnostic;
        } else if (!incoming_bindings.empty()) {
          GraphReplayState attempt = state;
          RootedDiscoveryGraphStatus unused_status{};
          std::string diagnostic;
          const bool ok =
              apply_append_rooted_discovery_child_with_incoming_aliases(
                  loaded, attempt, source_node_id, candidate_value,
                  symbol_base + "_child",
                  std::move(incoming_bindings), unused_status,
                  diagnostic);
          if (ok) {
            state = std::move(attempt);
            RootedWorklistStepOutcome result;
            result.status = RootedWorklistAdvanceStatus::Advanced;
            result.source_node_id = source_node_id;
            result.candidate_pc = candidate_pc;
            result.diagnostic =
                "rooted worklist appended one child with captured "
                "incoming aliases";
            return result;
          }
          incoming_diagnostic +=
              "; incoming-alias attempt: " + diagnostic;
        }
      }
    }
  }

  std::string group_diagnostic;
  {
    const auto* source_queue =
        graph_queue(state.graph, source_node_id);
    const bool complete_pair =
        source_queue != nullptr && source_queue->size() == 2U &&
        state.consumed_candidates[source_node_id].size() == 2U &&
        !state.consumed_candidates[source_node_id][0] &&
        !state.consumed_candidates[source_node_id][1];
    if (complete_pair) {
      std::vector<RootedAliasSymbolBinding> entries;
      entries.reserve(2U);
      for (std::size_t index = 0U; index < 2U; ++index) {
        entries.push_back(
            {(*source_queue)[index].pc,
             symbol_prefix + "_n" + std::to_string(source_node_id) +
                 "_p" + fixed_hex((*source_queue)[index].pc, 8) +
                 "_entry"});
      }
      // Derive both directions from the live authoritative graph.  This is
      // deliberately evidence-only: apply_* below rejects if the captured
      // bindings are not the complete collision set.
      std::vector<RootedExistingAliasSymbolBinding> outgoing_bindings;
      std::vector<RootedIncomingAliasSymbolBinding> incoming_bindings;
      const auto prospective_group = plan_two_alias_group_from_authoritative_parent(
          loaded,
          {*graph_parent(state.graph, source_node_id).request,
           *graph_parent(state.graph, source_node_id).terminal,
           *source_queue},
          graph_occupied_spans(state.spans), graph_symbol_views(state.symbols),
          symbol_base + "_group", entries);
      if (prospective_group.succeeded()) {
        const auto begin = static_cast<std::uint64_t>(
            prospective_group.shared_request.base_pc);
        const auto end = begin + static_cast<std::uint64_t>(
            prospective_group.shared_request.words.size()) * 4U;
        const auto owner = static_cast<std::uint32_t>(state.graph.nodes.size() + 1U);
        for (const auto& outgoing : prospective_group.queue_candidates) {
          for (const auto& span : state.spans) {
            if (outgoing.pc > span.begin && outgoing.pc < span.end &&
                !declared_entry(span, outgoing.pc)) {
              outgoing_bindings.push_back({span.owner_node_id, outgoing.pc,
                  symbol_base + "_outgoing_n" + std::to_string(span.owner_node_id) +
                  "_p" + fixed_hex(outgoing.pc, 8)});
            }
          }
          if (outgoing.pc > begin && outgoing.pc < end) {
            outgoing_bindings.push_back({owner, outgoing.pc,
                symbol_base + "_outgoing_self_p" + fixed_hex(outgoing.pc, 8)});
          }
        }
        for (std::size_t source = 0U; source < state.consumed_candidates.size(); ++source) {
          if (source == source_node_id) continue;
          const auto* queue = graph_queue(state.graph, static_cast<std::uint32_t>(source));
          if (queue == nullptr) continue;
          for (std::size_t index = 0U; index < queue->size(); ++index) {
            if (!state.consumed_candidates[source][index] &&
                (*queue)[index].pc > begin && (*queue)[index].pc < end) {
              incoming_bindings.push_back({static_cast<std::uint32_t>(source),
                  (*queue)[index].pc, symbol_base + "_incoming_n" +
                  std::to_string(source) + "_p" + fixed_hex((*queue)[index].pc, 8)});
            }
          }
        }
      }
      GraphReplayState attempt = state;
      RootedDiscoveryGraphStatus unused_status{};
      std::string diagnostic;
      const bool ok = apply_append_rooted_discovery_alias_group(
          loaded, attempt, source_node_id, symbol_base + "_group",
          std::move(entries), std::move(outgoing_bindings),
          std::move(incoming_bindings), unused_status, diagnostic);
      if (ok) {
        state = std::move(attempt);
        RootedWorklistStepOutcome result;
        result.status = RootedWorklistAdvanceStatus::Advanced;
        result.source_node_id = source_node_id;
        result.candidate_pc = candidate_pc;
        result.diagnostic =
            "rooted worklist appended one suffix-sharing group";
        return result;
      }
      group_diagnostic = "; group attempt: " + diagnostic;
    }
  }

  return terminal(
      RootedWorklistAdvanceStatus::RequiresPolicy, source_node_id,
      candidate_pc,
      "rooted worklist requires explicit ownership or grammar policy: " +
          child_diagnostic + expansion_diagnostic +
          deferred_alias_diagnostic + incoming_diagnostic +
          group_diagnostic);
}


}  // namespace

RootedDiscoveryGraphPlan plan_rooted_discovery_graph(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedMainBlockPlan& supplied_root) {
  if (!supplied_root.succeeded()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidRoot,
        "discovery graph requires one successful supplied root");
  }
  const auto authoritative_root = plan_rooted_main_block(
      loaded, catalog, supplied_root.request.base_pc,
      supplied_root.request.identity);
  if (!authoritative_root.succeeded() ||
      !same_rooted_plan(supplied_root, authoritative_root)) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidRoot,
        "supplied discovery root is not the exact authoritative replan");
  }
  RootedDiscoveryGraphPlan result;
  result.status = RootedDiscoveryGraphStatus::Success;
  result.root = authoritative_root;
  result.diagnostic = kDiscoveryGraphDiagnostic;
  return result;
}

RootedDiscoveryGraphPlan append_rooted_discovery_child_block(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    const std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem) {
  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidGraph,
        std::move(replay_diagnostic));
  }
  RootedDiscoveryGraphStatus status = RootedDiscoveryGraphStatus::InvalidGraph;
  std::string diagnostic;
  if (!apply_append_rooted_discovery_child_block(
          loaded, *replayed, parent_node_id, supplied_candidate,
          std::move(child_symbol_stem), status, diagnostic)) {
    return reject_discovery_graph(status, std::move(diagnostic));
  }
  return std::move(replayed->graph);
}

RootedDiscoveryGraphPlan
append_rooted_discovery_child_with_borrowed_delay(
    const baremetal::LoadedPrx& loaded,
    const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    const std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    const std::uint32_t delay_owner_node_id,
    std::string child_symbol_stem) {
  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidGraph,
        std::move(replay_diagnostic));
  }
  RootedDiscoveryGraphStatus status = RootedDiscoveryGraphStatus::InvalidGraph;
  std::string diagnostic;
  if (!apply_append_rooted_discovery_child_with_borrowed_delay(
          loaded, *replayed, parent_node_id, supplied_candidate,
          delay_owner_node_id, std::move(child_symbol_stem), status,
          diagnostic)) {
    return reject_discovery_graph(status, std::move(diagnostic));
  }
  return std::move(replayed->graph);
}

RootedDiscoveryGraphPlan
append_rooted_discovery_child_with_existing_aliases(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    const std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem,
    std::vector<RootedExistingAliasSymbolBinding> alias_symbols) {
  if (alias_symbols.empty()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidRequest,
        "existing-alias child append requires at least one exact alias "
        "binding");
  }
  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidGraph,
        std::move(replay_diagnostic));
  }
  RootedDiscoveryGraphStatus status = RootedDiscoveryGraphStatus::InvalidGraph;
  std::string diagnostic;
  if (!apply_append_rooted_discovery_child_with_existing_aliases(
          loaded, *replayed, parent_node_id, supplied_candidate,
          std::move(child_symbol_stem), std::move(alias_symbols), status,
          diagnostic)) {
    return reject_discovery_graph(status, std::move(diagnostic));
  }
  return std::move(replayed->graph);
}

RootedDiscoveryGraphPlan
append_rooted_discovery_child_with_incoming_aliases(
    const baremetal::LoadedPrx& loaded,
    const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    const std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem,
    std::vector<RootedIncomingAliasSymbolBinding> alias_symbols) {
  if (alias_symbols.empty()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidRequest,
        "incoming-alias child append requires at least one exact alias "
        "binding");
  }
  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidGraph,
        std::move(replay_diagnostic));
  }
  RootedDiscoveryGraphStatus status = RootedDiscoveryGraphStatus::InvalidGraph;
  std::string diagnostic;
  if (!apply_append_rooted_discovery_child_with_incoming_aliases(
          loaded, *replayed, parent_node_id, supplied_candidate,
          std::move(child_symbol_stem), std::move(alias_symbols), status,
          diagnostic)) {
    return reject_discovery_graph(status, std::move(diagnostic));
  }
  return std::move(replayed->graph);
}

RootedDiscoveryGraphPlan
append_rooted_discovery_child_with_bidirectional_aliases(
    const baremetal::LoadedPrx& loaded,
    const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    const std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem,
    std::vector<RootedExistingAliasSymbolBinding> outgoing_aliases,
    std::vector<RootedIncomingAliasSymbolBinding> incoming_aliases) {
  if (outgoing_aliases.empty() || incoming_aliases.empty()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidRequest,
        "bidirectional-alias child append requires both outgoing and "
        "incoming bindings");
  }
  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidGraph,
        std::move(replay_diagnostic));
  }
  RootedDiscoveryGraphStatus status = RootedDiscoveryGraphStatus::InvalidGraph;
  std::string diagnostic;
  if (!apply_append_rooted_discovery_child_with_bidirectional_aliases(
          loaded, *replayed, parent_node_id, supplied_candidate,
          std::move(child_symbol_stem), std::move(outgoing_aliases),
          std::move(incoming_aliases), status, diagnostic)) {
    return reject_discovery_graph(status, std::move(diagnostic));
  }
  return std::move(replayed->graph);
}

RootedDiscoveryGraphPlan
resolve_rooted_discovery_existing_entries(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::vector<RootedExistingEntryBinding> bindings) {
  if (bindings.empty()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidRequest,
        "existing-entry resolution requires at least one binding");
  }
  std::sort(
      bindings.begin(), bindings.end(),
      [](const RootedExistingEntryBinding& left,
         const RootedExistingEntryBinding& right) {
        return std::tie(left.source_node_id, left.pc,
                        left.owner_node_id) <
               std::tie(right.source_node_id, right.pc,
                        right.owner_node_id);
      });
  for (std::size_t index = 1U; index < bindings.size(); ++index) {
    if (bindings[index - 1U].source_node_id ==
            bindings[index].source_node_id &&
        bindings[index - 1U].pc == bindings[index].pc) {
      return reject_discovery_graph(
          RootedDiscoveryGraphStatus::InvalidRequest,
          "existing-entry resolution binds one source edge more than "
          "once");
    }
  }

  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidGraph,
        std::move(replay_diagnostic));
  }
  RootedDiscoveryGraphStatus status = RootedDiscoveryGraphStatus::InvalidGraph;
  std::string diagnostic;
  if (!apply_resolve_rooted_discovery_existing_entries(
          *replayed, bindings, status, diagnostic)) {
    return reject_discovery_graph(status, std::move(diagnostic));
  }
  return std::move(replayed->graph);
}

RootedDiscoveryGraphPlan
resolve_rooted_discovery_existing_interior_aliases(
    const baremetal::LoadedPrx& loaded,
    const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::vector<RootedDeferredAliasBinding> bindings) {
  if (bindings.empty()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidRequest,
        "deferred interior alias resolution requires at least one "
        "binding");
  }
  std::sort(
      bindings.begin(), bindings.end(),
      [](const RootedDeferredAliasBinding& left,
         const RootedDeferredAliasBinding& right) {
        return std::tie(left.source_node_id, left.pc,
                        left.owner_node_id, left.symbol_stem) <
               std::tie(right.source_node_id, right.pc,
                        right.owner_node_id, right.symbol_stem);
      });
  for (std::size_t index = 1U; index < bindings.size(); ++index) {
    if (bindings[index - 1U].source_node_id ==
            bindings[index].source_node_id &&
        bindings[index - 1U].pc == bindings[index].pc) {
      return reject_discovery_graph(
          RootedDiscoveryGraphStatus::InvalidRequest,
          "deferred interior alias binds one source edge more than once");
    }
  }
  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidGraph,
        std::move(replay_diagnostic));
  }
  RootedDiscoveryGraphStatus status = RootedDiscoveryGraphStatus::InvalidGraph;
  std::string diagnostic;
  if (!apply_resolve_rooted_discovery_existing_interior_aliases(
          loaded, *replayed, bindings, status, diagnostic)) {
    return reject_discovery_graph(status, std::move(diagnostic));
  }
  return std::move(replayed->graph);
}

RootedDiscoveryGraphPlan
expand_rooted_discovery_owner_backward(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    const std::uint32_t source_node_id,
    const std::uint32_t candidate_pc,
    const std::uint32_t owner_node_id,
    std::string expanded_host_symbol_stem,
    std::vector<RootedOwnerExpansionAliasBinding> interior_aliases) {
  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidGraph,
        std::move(replay_diagnostic));
  }
  RootedDiscoveryGraphStatus status = RootedDiscoveryGraphStatus::InvalidGraph;
  std::string diagnostic;
  if (!apply_expand_rooted_discovery_owner_backward(
          loaded, *replayed, source_node_id, candidate_pc, owner_node_id,
          std::move(expanded_host_symbol_stem),
          std::move(interior_aliases), status, diagnostic)) {
    return reject_discovery_graph(status, std::move(diagnostic));
  }
  return std::move(replayed->graph);
}

RootedDiscoveryGraphPlan append_rooted_discovery_alias_group(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    const std::uint32_t parent_node_id,
    std::string group_symbol_stem,
    std::vector<RootedAliasSymbolBinding> entry_symbols) {
  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    return reject_discovery_graph(
        RootedDiscoveryGraphStatus::InvalidGraph,
        std::move(replay_diagnostic));
  }
  RootedDiscoveryGraphStatus status = RootedDiscoveryGraphStatus::InvalidGraph;
  std::string diagnostic;
  if (!apply_append_rooted_discovery_alias_group(
          loaded, *replayed, parent_node_id, std::move(group_symbol_stem),
          std::move(entry_symbols), {}, {}, status, diagnostic)) {
    return reject_discovery_graph(status, std::move(diagnostic));
  }
  return std::move(replayed->graph);
}

RootedDiscoveryGraphPlan append_rooted_discovery_alias_group_with_aliases(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    const std::uint32_t parent_node_id, std::string group_symbol_stem,
    std::vector<RootedAliasSymbolBinding> entry_symbols,
    std::vector<RootedExistingAliasSymbolBinding> outgoing_aliases,
    std::vector<RootedIncomingAliasSymbolBinding> incoming_aliases) {
  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(loaded, catalog, supplied_graph,
                                         replay_diagnostic);
  if (!replayed.has_value()) {
    return reject_discovery_graph(RootedDiscoveryGraphStatus::InvalidGraph,
                                  std::move(replay_diagnostic));
  }
  RootedDiscoveryGraphStatus status = RootedDiscoveryGraphStatus::InvalidGraph;
  std::string diagnostic;
  if (!apply_append_rooted_discovery_alias_group(
          loaded, *replayed, parent_node_id, std::move(group_symbol_stem),
          std::move(entry_symbols), std::move(outgoing_aliases),
          std::move(incoming_aliases), status, diagnostic)) {
    return reject_discovery_graph(status, std::move(diagnostic));
  }
  return std::move(replayed->graph);
}

RootedWorklistAdvanceResult advance_rooted_discovery_worklist(
    const baremetal::LoadedPrx& loaded,
    const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::string symbol_prefix) {
  if (!valid_worklist_symbol_prefix(symbol_prefix)) {
    RootedWorklistAdvanceResult result;
    result.status = RootedWorklistAdvanceStatus::InvalidRequest;
    result.diagnostic =
        "rooted worklist symbol prefix is invalid or too long";
    return result;
  }

  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    RootedWorklistAdvanceResult result;
    result.status = RootedWorklistAdvanceStatus::InvalidGraph;
    result.diagnostic = std::move(replay_diagnostic);
    return result;
  }

  auto step =
      step_rooted_discovery_worklist(loaded, *replayed, symbol_prefix);
  RootedWorklistAdvanceResult result;
  result.status = step.status;
  result.source_node_id = step.source_node_id;
  result.candidate_pc = step.candidate_pc;
  result.diagnostic = std::move(step.diagnostic);
  if (step.status == RootedWorklistAdvanceStatus::Advanced ||
      step.status == RootedWorklistAdvanceStatus::Complete) {
    result.graph = std::move(replayed->graph);
  }
  return result;
}

RootedWorklistRunResult run_rooted_discovery_worklist(
    const baremetal::LoadedPrx& loaded,
    const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::string symbol_prefix,
    const std::size_t action_budget) {
  const auto reject =
      [](const RootedWorklistRunStatus status,
         const std::uint32_t source_node_id,
         const std::optional<std::uint32_t> candidate_pc,
         std::string diagnostic) {
        RootedWorklistRunResult result;
        result.status = status;
        result.source_node_id = source_node_id;
        result.candidate_pc = candidate_pc;
        result.diagnostic = std::move(diagnostic);
        return result;
      };
  if (action_budget == 0U) {
    return reject(
        RootedWorklistRunStatus::InvalidRequest, 0U, std::nullopt,
        "rooted worklist run requires a nonzero action budget");
  }
  if (!valid_worklist_symbol_prefix(symbol_prefix)) {
    return reject(
        RootedWorklistRunStatus::InvalidRequest, 0U, std::nullopt,
        "rooted worklist symbol prefix is invalid or too long");
  }

  // Replay validates the supplied graph exactly once here (authoritative
  // root/tamper check included), then every action below mutates that same
  // live state directly through step_rooted_discovery_worklist instead of
  // re-replaying the whole graph from scratch on every iteration. This is
  // the incremental-traversal seam: total work across the run is
  // proportional to the graph produced, not to (actions x graph size).
  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    return reject(
        RootedWorklistRunStatus::InvalidGraph, 0U, std::nullopt,
        std::move(replay_diagnostic));
  }

  RootedWorklistRunResult result;
  for (std::size_t action = 0U; action < action_budget; ++action) {
    auto step =
        step_rooted_discovery_worklist(loaded, *replayed, symbol_prefix);
    result.source_node_id = step.source_node_id;
    result.candidate_pc = step.candidate_pc;
    if (step.status == RootedWorklistAdvanceStatus::Advanced) {
      if (!step.candidate_pc.has_value()) {
        return reject(
            RootedWorklistRunStatus::InvalidGraph, step.source_node_id,
            step.candidate_pc,
            "rooted worklist advanced without a complete candidate "
            "and valid graph");
      }
      result.actions.push_back(
          {step.source_node_id, *step.candidate_pc,
           std::move(step.diagnostic)});
      continue;
    }
    if (step.status == RootedWorklistAdvanceStatus::Complete) {
      result.status = RootedWorklistRunStatus::Complete;
      result.graph = std::move(replayed->graph);
      result.diagnostic =
          "rooted worklist run reached static completion after " +
          std::to_string(result.actions.size()) + " actions";
      return result;
    }
    if (step.status ==
        RootedWorklistAdvanceStatus::RequiresPolicy) {
      result.status = RootedWorklistRunStatus::RequiresPolicy;
      result.graph = std::move(replayed->graph);
      result.diagnostic = std::move(step.diagnostic);
      return result;
    }
    const auto status =
        step.status == RootedWorklistAdvanceStatus::InvalidRequest
            ? RootedWorklistRunStatus::InvalidRequest
            : RootedWorklistRunStatus::InvalidGraph;
    return reject(
        status, step.source_node_id, step.candidate_pc,
        std::move(step.diagnostic));
  }

  result.status = RootedWorklistRunStatus::BudgetExhausted;
  result.graph = std::move(replayed->graph);
  result.diagnostic =
      "rooted worklist run exhausted its action budget after " +
      std::to_string(result.actions.size()) + " actions";
  return result;
}


RootedSuccessorBindingPlan
plan_rooted_discovery_successor_bindings(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph) {
  const auto reject = [](std::string diagnostic) {
    RootedSuccessorBindingPlan result;
    result.diagnostic = std::move(diagnostic);
    return result;
  };

  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    return reject("successor binding requires an exact replayed graph: " +
                  replay_diagnostic);
  }

  RootedSuccessorBindingPlan result;
  const auto effective_request =
      [&](const std::uint32_t node_id)
      -> const CMainBlockRequest* {
    const RootedOwnerExpansionPlan* expansion = nullptr;
    for (const auto& possible :
         replayed->graph.owner_expansions) {
      if (possible.owner_node_id != node_id) continue;
      expansion = &possible;
    }
    if (expansion != nullptr) {
      return &expansion->shared_plan.request;
    }
    return graph_parent(replayed->graph, node_id).request;
  };
  const auto add =
      [&](const std::uint32_t source_node_id,
          const std::uint32_t target_owner_node_id,
          const RootedQueueCandidate& candidate) -> bool {
    if (source_node_id >= replayed->consumed_candidates.size() ||
        target_owner_node_id >=
            replayed->consumed_candidates.size()) {
      result.diagnostic =
          "successor binding names a nonexistent source or target";
      return false;
    }
    const auto source =
        graph_parent(replayed->graph, source_node_id);
    const auto* effective_source =
        effective_request(source_node_id);
    const auto* effective_target =
        effective_request(target_owner_node_id);
    if (source.request == nullptr || source.queue_candidates == nullptr ||
        effective_source == nullptr || effective_target == nullptr) {
      result.diagnostic =
          "successor binding source or target has no owning request";
      return false;
    }
    const auto candidate_index =
        exact_candidate_index(*source.queue_candidates, candidate);
    if (!candidate_index.has_value() ||
        !replayed->consumed_candidates[source_node_id]
                                      [*candidate_index] ||
        candidate.parent_edge_provenance !=
            source.request->identity.edge) {
      result.diagnostic =
          "successor binding is not one exact consumed source edge";
      return false;
    }
    const GraphOwnedSpan* target_span = nullptr;
    for (const auto& span : replayed->spans) {
      if (span.owner_node_id != target_owner_node_id) continue;
      if (target_span != nullptr) {
        result.diagnostic =
            "successor target has non-unique ownership geometry";
        return false;
      }
      target_span = &span;
    }
    if (target_span == nullptr ||
        !declared_entry(*target_span, candidate.pc) ||
        candidate.pc < effective_target->base_pc ||
        (candidate.pc - effective_target->base_pc) % 4U != 0U) {
      result.diagnostic =
          "successor target is not a declared aligned owner entry "
          "(source=" + std::to_string(source_node_id) +
          ", owner=" + std::to_string(target_owner_node_id) +
          ", pc=0x" + fixed_hex(candidate.pc, 8) + ")";
      return false;
    }
    const auto word_offset =
        (candidate.pc - effective_target->base_pc) / 4U;
    if (word_offset >= effective_target->words.size() ||
        effective_source->identity.module !=
            effective_target->identity.module ||
        effective_source->identity.post_relocation_digest !=
            effective_target->identity.post_relocation_digest ||
        effective_source->identity.last_executable_writer !=
            effective_target->identity.last_executable_writer ||
        effective_source->identity.instruction_visibility_epoch !=
            effective_target->identity.instruction_visibility_epoch) {
      result.diagnostic =
          "successor source and target do not share immutable image "
          "evidence";
      return false;
    }
    for (const auto& existing : result.entries) {
      if (existing.source_node_id == source_node_id &&
          same_queue_candidate(existing.candidate, candidate)) {
        result.diagnostic =
            "one consumed source edge maps to more than one target";
        return false;
      }
    }
    result.entries.push_back(
        {source_node_id, target_owner_node_id, candidate,
         effective_source->identity, effective_target->identity,
         word_offset});
    return true;
  };

  for (std::size_t index = 0U;
       index < replayed->graph.nodes.size(); ++index) {
    const auto node_id = static_cast<std::uint32_t>(index + 1U);
    const auto& node = replayed->graph.nodes[index];
    const auto parent =
        graph_parent(replayed->graph, node.parent_node_id);
    if (parent.queue_candidates == nullptr) {
      return reject("successor node parent has no replayed frontier");
    }
    if (const auto* child =
            std::get_if<RootedChildBlockPlan>(&node.plan)) {
      const RootedQueueCandidate* incoming = nullptr;
      for (const auto& candidate : *parent.queue_candidates) {
        if (candidate.pc != child->request.base_pc) continue;
        if (incoming != nullptr) {
          return reject(
              "successor child entry is not unique in its parent frontier");
        }
        incoming = &candidate;
      }
      if (incoming == nullptr ||
          !add(node.parent_node_id, node_id, *incoming)) {
        return reject(result.diagnostic.empty()
                          ? "successor child has no exact incoming edge"
                          : std::move(result.diagnostic));
      }
    } else {
      const auto& group =
          std::get<RootedAliasGroupPlan>(node.plan);
      for (const auto& entry : group.entries) {
        if (!add(node.parent_node_id, node_id, entry.candidate)) {
          return reject(std::move(result.diagnostic));
        }
      }
    }
  }

  for (const auto& alias : replayed->graph.existing_aliases) {
    if (!add(alias.source_node_id, alias.owner_node_id,
             alias.candidate)) {
      return reject(std::move(result.diagnostic));
    }
  }
  for (const auto& resolution :
       replayed->graph.existing_entry_resolutions) {
    if (!add(resolution.source_node_id, resolution.owner_node_id,
             resolution.candidate)) {
      return reject(std::move(result.diagnostic));
    }
  }
  for (const auto& expansion : replayed->graph.owner_expansions) {
    if (!add(expansion.source_node_id, expansion.owner_node_id,
             expansion.candidate)) {
      return reject(std::move(result.diagnostic));
    }
    for (const auto& alias : expansion.interior_aliases) {
      if (!add(alias.source_node_id, alias.owner_node_id,
               alias.candidate)) {
        return reject(std::move(result.diagnostic));
      }
    }
  }

  for (std::uint32_t source_node_id = 0U;
       source_node_id < replayed->consumed_candidates.size();
       ++source_node_id) {
    const auto* queue =
        graph_queue(replayed->graph, source_node_id);
    if (queue == nullptr ||
        queue->size() !=
            replayed->consumed_candidates[source_node_id].size()) {
      return reject(
          "successor accounting found inconsistent replayed frontier");
    }
    for (std::size_t candidate_index = 0U;
         candidate_index < queue->size(); ++candidate_index) {
      std::size_t matches = 0U;
      for (const auto& entry : result.entries) {
        if (entry.source_node_id == source_node_id &&
            same_queue_candidate(
                entry.candidate, (*queue)[candidate_index])) {
          ++matches;
        }
      }
      const auto consumed =
          replayed->consumed_candidates[source_node_id][candidate_index];
      if ((consumed && matches != 1U) ||
          (!consumed && matches != 0U)) {
        return reject(
            "successor bindings do not exactly partition consumed and "
            "pending graph edges");
      }
    }
  }

  std::sort(
      result.entries.begin(), result.entries.end(),
      [](const RootedSuccessorBindingPlanEntry& left,
         const RootedSuccessorBindingPlanEntry& right) {
        return std::tie(left.source_node_id,
                        left.candidate.pc,
                        left.target_owner_node_id) <
               std::tie(right.source_node_id,
                        right.candidate.pc,
                        right.target_owner_node_id);
      });
  result.status = RootedSuccessorBindingPlanStatus::Success;
  result.diagnostic =
      "exact rooted discovery successor bindings planned";
  return result;
}

RootedCompiledProgramPlan
plan_rooted_discovery_compiled_program(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph) {
  const auto reject =
      [](const RootedCompiledProgramPlanStatus status,
         std::string diagnostic) {
    RootedCompiledProgramPlan result;
    result.status = status;
    result.diagnostic = std::move(diagnostic);
    return result;
  };

  std::string replay_diagnostic;
  auto replayed = replay_discovery_graph(
      loaded, catalog, supplied_graph, replay_diagnostic);
  if (!replayed.has_value()) {
    return reject(
        RootedCompiledProgramPlanStatus::InvalidGraph,
        "compiled-program planning requires an exact replayed graph: " +
            replay_diagnostic);
  }
  const auto successor_bindings =
      plan_rooted_discovery_successor_bindings(
          loaded, catalog, replayed->graph);
  if (!successor_bindings.succeeded()) {
    return reject(
        RootedCompiledProgramPlanStatus::InvalidGraph,
        "compiled-program successor replay failed: " +
            successor_bindings.diagnostic);
  }

  const auto owner_count =
      replayed->graph.nodes.size() + 1U;
  std::vector<std::vector<RootedCompiledEntryPlan>>
      owner_entries(owner_count);
  const auto add_entry =
      [&](const std::uint32_t owner_node_id,
          const std::uint32_t pc,
          const std::string& symbol_stem) -> bool {
    if (owner_node_id >= owner_entries.size() ||
        !valid_c_symbol_stem(symbol_stem)) {
      return false;
    }
    owner_entries[owner_node_id].push_back(
        {0U, pc, 0U, symbol_stem});
    return true;
  };

  if (!add_entry(
          0U, replayed->graph.root.request.base_pc,
          replayed->graph.root.request.identity.symbol_stem)) {
    return reject(RootedCompiledProgramPlanStatus::InvalidProgram,
                  "compiled root entry identity is invalid");
  }
  for (std::size_t index = 0U;
       index < replayed->graph.nodes.size(); ++index) {
    const auto owner_node_id =
        static_cast<std::uint32_t>(index + 1U);
    const auto& plan = replayed->graph.nodes[index].plan;
    if (const auto* child =
            std::get_if<RootedChildBlockPlan>(&plan)) {
      if (!add_entry(
              owner_node_id, child->request.base_pc,
              child->request.identity.symbol_stem)) {
        return reject(
            RootedCompiledProgramPlanStatus::InvalidProgram,
            "compiled child entry identity is invalid");
      }
    } else {
      const auto& group =
          std::get<RootedAliasGroupPlan>(plan);
      for (const auto& entry : group.entries) {
        if (!add_entry(
                owner_node_id, entry.candidate.pc,
                entry.identity.symbol_stem)) {
          return reject(
              RootedCompiledProgramPlanStatus::InvalidProgram,
              "compiled grouped entry identity is invalid");
        }
      }
    }
  }
  for (const auto& alias : replayed->graph.existing_aliases) {
    if (!add_entry(
            alias.owner_node_id, alias.candidate.pc,
            alias.identity.symbol_stem)) {
      return reject(
          RootedCompiledProgramPlanStatus::InvalidProgram,
          "compiled existing-alias entry identity is invalid");
    }
  }
  for (const auto& expansion : replayed->graph.owner_expansions) {
    if (!add_entry(
            expansion.owner_node_id,
            expansion.shared_plan.request.base_pc,
            expansion.shared_plan.request.identity.symbol_stem)) {
      return reject(
          RootedCompiledProgramPlanStatus::InvalidProgram,
          "compiled expansion host identity is invalid");
    }
    for (const auto& alias : expansion.interior_aliases) {
      if (!add_entry(
              expansion.owner_node_id, alias.candidate.pc,
              alias.identity.symbol_stem)) {
        return reject(
            RootedCompiledProgramPlanStatus::InvalidProgram,
            "compiled expansion alias identity is invalid");
      }
    }
  }

  const auto effective_request =
      [&](const std::uint32_t owner_node_id)
      -> const CMainBlockRequest* {
    const RootedOwnerExpansionPlan* expansion = nullptr;
    for (const auto& possible :
         replayed->graph.owner_expansions) {
      if (possible.owner_node_id != owner_node_id) continue;
      expansion = &possible;
    }
    if (expansion != nullptr) {
      return &expansion->shared_plan.request;
    }
    return graph_parent(replayed->graph, owner_node_id).request;
  };

  RootedCompiledProgramPlan result;
  result.artifacts.reserve(owner_count);
  std::vector<std::string> artifact_ids;
  artifact_ids.reserve(owner_count);
  std::uint64_t next_implementation_id = 1U;
  for (std::uint32_t owner_node_id = 0U;
       owner_node_id < owner_count; ++owner_node_id) {
    const auto* shared_request =
        effective_request(owner_node_id);
    const GraphOwnedSpan* owner_span = nullptr;
    for (const auto& span : replayed->spans) {
      if (span.owner_node_id != owner_node_id) continue;
      if (owner_span != nullptr) {
        return reject(
            RootedCompiledProgramPlanStatus::InvalidProgram,
            "compiled owner has non-unique shared span");
      }
      owner_span = &span;
    }
    if (shared_request == nullptr || owner_span == nullptr ||
        shared_request->base_pc != owner_span->begin) {
      return reject(
          RootedCompiledProgramPlanStatus::InvalidProgram,
          "compiled owner request does not match final shared span");
    }
    const auto request_end =
        static_cast<std::uint64_t>(shared_request->base_pc) +
        static_cast<std::uint64_t>(shared_request->words.size()) * 4U;
    const auto borrowed = std::find_if(
        replayed->graph.borrowed_delays.begin(),
        replayed->graph.borrowed_delays.end(),
        [owner_node_id](const RootedBorrowedDelayPlan& possible) {
          return possible.transaction_node_id == owner_node_id;
        });
    const auto expected_owned_end =
        borrowed == replayed->graph.borrowed_delays.end()
            ? request_end
            : request_end - 4U;
    if (owner_span->end != expected_owned_end ||
        (borrowed != replayed->graph.borrowed_delays.end() &&
         (borrowed->delay_pc != owner_span->end ||
          !shared_request->words.size()))) {
      return reject(
          RootedCompiledProgramPlanStatus::InvalidProgram,
          "compiled owner request and borrowed-delay span disagree");
    }

    auto entries = std::move(owner_entries[owner_node_id]);
    std::sort(
        entries.begin(), entries.end(),
        [](const RootedCompiledEntryPlan& left,
           const RootedCompiledEntryPlan& right) {
          return std::tie(left.pc, left.symbol_stem) <
                 std::tie(right.pc, right.symbol_stem);
        });
    for (std::size_t index = 1U; index < entries.size(); ++index) {
      if (entries[index - 1U].pc == entries[index].pc) {
        return reject(
            RootedCompiledProgramPlanStatus::InvalidProgram,
            "compiled owner has duplicate entry wrappers");
      }
    }
    std::vector<std::uint32_t> entry_pcs;
    entry_pcs.reserve(entries.size());
    for (auto& entry : entries) {
      if (entry.pc < shared_request->base_pc ||
          (entry.pc - shared_request->base_pc) % 4U != 0U) {
        return reject(
            RootedCompiledProgramPlanStatus::InvalidProgram,
            "compiled entry is outside its aligned shared owner");
      }
      const auto word_offset =
          (entry.pc - shared_request->base_pc) / 4U;
      if (word_offset >= shared_request->words.size() ||
          next_implementation_id >
              std::numeric_limits<std::uint32_t>::max()) {
        return reject(
            RootedCompiledProgramPlanStatus::InvalidProgram,
            "compiled entry offset or implementation ID overflowed");
      }
      entry.word_offset = word_offset;
      entry.implementation_id =
          static_cast<std::uint32_t>(next_implementation_id++);
      entry_pcs.push_back(entry.pc);
    }
    if (entry_pcs != owner_span->declared_entries) {
      return reject(
          RootedCompiledProgramPlanStatus::InvalidProgram,
          "compiled wrappers do not exactly cover declared owner entries");
    }
    const auto artifact_id =
        shared_request->identity.symbol_stem + "_artifact";
    if (std::find(artifact_ids.begin(), artifact_ids.end(),
                  artifact_id) != artifact_ids.end()) {
      return reject(
          RootedCompiledProgramPlanStatus::InvalidProgram,
          "compiled artifact ID is not globally unique");
    }
    artifact_ids.push_back(artifact_id);
    result.artifacts.push_back(
        {owner_node_id, artifact_id, *shared_request,
         std::move(entries),
         static_cast<std::uint32_t>(owner_span->end)});
  }

  for (const auto& binding : successor_bindings.entries) {
    if (binding.source_node_id >= result.artifacts.size() ||
        binding.target_owner_node_id >= result.artifacts.size()) {
      return reject(
          RootedCompiledProgramPlanStatus::InvalidProgram,
          "compiled successor names an absent artifact");
    }
    const auto& source =
        result.artifacts[binding.source_node_id];
    const auto& target =
        result.artifacts[binding.target_owner_node_id];
    if (!same_identity(
            source.shared_request.identity,
            binding.source_identity) ||
        !same_identity(
            target.shared_request.identity,
            binding.target_identity)) {
      return reject(
          RootedCompiledProgramPlanStatus::InvalidProgram,
          "compiled successor identity differs from its shared artifact");
    }
    const RootedCompiledEntryPlan* target_entry = nullptr;
    for (const auto& possible : target.entries) {
      if (possible.pc != binding.candidate.pc) continue;
      if (target_entry != nullptr) {
        return reject(
            RootedCompiledProgramPlanStatus::InvalidProgram,
            "compiled successor target wrapper is ambiguous");
      }
      target_entry = &possible;
    }
    if (target_entry == nullptr ||
        target_entry->word_offset != binding.target_word_offset) {
      return reject(
          RootedCompiledProgramPlanStatus::InvalidProgram,
          "compiled successor target wrapper is missing or stale");
    }
    for (const auto& source_entry : source.entries) {
      result.successors.push_back(
          {source_entry.implementation_id,
           target_entry->implementation_id,
           binding.source_node_id,
           binding.target_owner_node_id,
           binding.candidate,
           RootedCompiledSuccessorKind::Static,
           std::nullopt});
    }
  }
  const auto same_generation =
      [](const CBlockIdentity& left,
         const CBlockIdentity& right) {
        return left.module == right.module &&
               left.post_relocation_digest ==
                   right.post_relocation_digest &&
               left.last_executable_writer ==
                   right.last_executable_writer &&
               left.instruction_visibility_epoch ==
                   right.instruction_visibility_epoch;
      };
  for (const auto& source : result.artifacts) {
    const std::vector<RootedUnresolvedEdge>* unresolved_edges = nullptr;
    for (const auto& expansion :
         replayed->graph.owner_expansions) {
      if (expansion.owner_node_id != source.owner_node_id) continue;
      unresolved_edges =
          &expansion.shared_plan.unresolved_edges;
    }
    if (unresolved_edges == nullptr) {
      unresolved_edges =
          graph_parent(replayed->graph, source.owner_node_id)
              .unresolved_edges;
    }
    if (unresolved_edges == nullptr) {
      return reject(
          RootedCompiledProgramPlanStatus::InvalidProgram,
          "compiled indirect source has no replayed unresolved edges");
    }
    for (const auto& edge : *unresolved_edges) {
      if (edge.resolution != RootedEdgeResolution::DynamicTarget) {
        continue;
      }
      const bool indirect_jump =
          edge.kind == RootedEdgeKind::IndirectJumpTarget;
      const bool indirect_call =
          edge.kind == RootedEdgeKind::IndirectCallTarget;
      if ((!indirect_jump && !indirect_call) ||
          edge.target_pc.has_value() ||
          !edge.target_register.has_value() ||
          edge.parent_edge_provenance !=
              source.shared_request.identity.edge ||
          edge.post_relocation_digest !=
              source.shared_request.identity
                  .post_relocation_digest ||
          edge.last_executable_writer !=
              source.shared_request.identity
                  .last_executable_writer ||
          edge.instruction_visibility_epoch !=
              source.shared_request.identity
                  .instruction_visibility_epoch) {
        return reject(
            RootedCompiledProgramPlanStatus::InvalidProgram,
            "compiled indirect edge evidence is inconsistent");
      }
      for (const auto& target : result.artifacts) {
        if (!same_generation(
                source.shared_request.identity,
                target.shared_request.identity)) {
          continue;
        }
        for (const auto& source_entry : source.entries) {
          for (const auto& target_entry : target.entries) {
            RootedQueueCandidate candidate;
            candidate.pc = target_entry.pc;
            candidate.source_terminal_pc =
                edge.source_terminal_pc;
            candidate.parent_edge_provenance =
                edge.parent_edge_provenance;
            candidate.post_relocation_digest =
                edge.post_relocation_digest;
            candidate.last_executable_writer =
                edge.last_executable_writer;
            candidate.instruction_visibility_epoch =
                edge.instruction_visibility_epoch;
            result.successors.push_back(
                {source_entry.implementation_id,
                 target_entry.implementation_id,
                 source.owner_node_id,
                 target.owner_node_id,
                 std::move(candidate),
                 indirect_jump
                     ? RootedCompiledSuccessorKind::IndirectJump
                     : RootedCompiledSuccessorKind::IndirectCall,
                 edge.target_register});
          }
        }
      }
    }
  }
  std::sort(
      result.successors.begin(), result.successors.end(),
      [](const RootedCompiledSuccessorPlan& left,
         const RootedCompiledSuccessorPlan& right) {
        return std::tie(left.source_implementation_id,
                        left.target_implementation_id,
                        left.candidate.pc, left.kind,
                        left.target_register) <
               std::tie(right.source_implementation_id,
                        right.target_implementation_id,
                        right.candidate.pc, right.kind,
                        right.target_register);
      });
  std::vector<RootedCompiledSuccessorPlan> merged_successors;
  merged_successors.reserve(result.successors.size());
  for (auto& successor : result.successors) {
    if (!merged_successors.empty() &&
        merged_successors.back().source_implementation_id ==
            successor.source_implementation_id &&
        merged_successors.back().target_implementation_id ==
            successor.target_implementation_id) {
      if (merged_successors.back().kind ==
              RootedCompiledSuccessorKind::Static &&
          successor.kind !=
              RootedCompiledSuccessorKind::Static) {
        continue;
      }
      return reject(
          RootedCompiledProgramPlanStatus::InvalidProgram,
          "compiled successor implementation pair is duplicated");
    }
    merged_successors.push_back(std::move(successor));
  }
  result.successors = std::move(merged_successors);
  for (std::size_t index = 1U;
       index < result.successors.size(); ++index) {
    if (result.successors[index - 1U].source_implementation_id ==
            result.successors[index].source_implementation_id &&
        result.successors[index - 1U].target_implementation_id ==
            result.successors[index].target_implementation_id) {
      return reject(
          RootedCompiledProgramPlanStatus::InvalidProgram,
          "compiled successor implementation pair is duplicated");
    }
  }
  result.status = RootedCompiledProgramPlanStatus::Success;
  result.diagnostic =
      "deterministic rooted compiled program planned";
  return result;
}

CEmitResult emit_rooted_compiled_program_c(
    const RootedCompiledProgramPlan& plan,
    std::string program_symbol_stem) {
  const auto reject =
      [](const std::uint32_t pc, std::string diagnostic) {
        CEmitResult result;
        result.status = CEmitStatus::InvalidRequest;
        result.diagnostic = {
            CEmitStatus::InvalidRequest, pc, 0U,
            std::move(diagnostic)};
        return result;
      };
  if (!plan.succeeded()) {
    return reject(
        0U, "compiled-program emission requires a successful plan");
  }
  if (!valid_c_symbol_stem(program_symbol_stem) ||
      plan.artifacts.empty()) {
    return reject(
        0U, "compiled-program symbol or artifact set is invalid");
  }

  struct ImplementationLocation final {
    std::uint32_t owner_node_id{};
    std::uint32_t pc{};
  };
  std::vector<ImplementationLocation> implementation_locations(1U);
  std::vector<std::string> artifact_ids;
  std::vector<std::string> wrapper_symbols;
  std::vector<std::string> artifact_sources;
  artifact_ids.reserve(plan.artifacts.size());
  artifact_sources.reserve(plan.artifacts.size());
  std::uint64_t expected_implementation_id = 1U;

  for (std::size_t artifact_index = 0U;
       artifact_index < plan.artifacts.size(); ++artifact_index) {
    const auto& artifact = plan.artifacts[artifact_index];
    const auto& request = artifact.shared_request;
    const auto full_span_end =
        request.base_pc + static_cast<std::uint32_t>(
                              request.words.size() * 4U);
    const auto owned_span_end =
        artifact.guest_span_end == 0U ? full_span_end
                                     : artifact.guest_span_end;
    if (artifact.owner_node_id != artifact_index ||
        request.words.empty() ||
        owned_span_end <= request.base_pc ||
        owned_span_end > full_span_end ||
        (owned_span_end != full_span_end &&
         owned_span_end + 4U != full_span_end) ||
        artifact.artifact_id !=
            request.identity.symbol_stem + "_artifact" ||
        std::find(
            artifact_ids.begin(), artifact_ids.end(),
            artifact.artifact_id) != artifact_ids.end()) {
      return reject(
          request.base_pc,
          "compiled artifact owner, identity, or ordering was mutated");
    }
    artifact_ids.push_back(artifact.artifact_id);
    if (artifact.entries.empty() ||
        !std::is_sorted(
            artifact.entries.begin(), artifact.entries.end(),
            [](const RootedCompiledEntryPlan& left,
               const RootedCompiledEntryPlan& right) {
              return std::tie(left.pc, left.symbol_stem) <
                     std::tie(right.pc, right.symbol_stem);
            })) {
      return reject(
          request.base_pc,
          "compiled artifact entries are absent or noncanonical");
    }

    std::vector<CMainSharedEntry> shared_entries;
    shared_entries.reserve(artifact.entries.size());
    for (const auto& entry : artifact.entries) {
      if (expected_implementation_id >
              std::numeric_limits<std::uint32_t>::max() ||
          entry.implementation_id != expected_implementation_id ||
          entry.pc < request.base_pc ||
          (entry.pc - request.base_pc) % 4U != 0U ||
          entry.word_offset !=
              (entry.pc - request.base_pc) / 4U ||
          entry.word_offset >= request.words.size() ||
          !valid_c_symbol_stem(entry.symbol_stem) ||
          std::find(
              wrapper_symbols.begin(), wrapper_symbols.end(),
              entry.symbol_stem) != wrapper_symbols.end()) {
        return reject(
            entry.pc,
            "compiled wrapper ID, geometry, symbol, or ordering was "
            "mutated");
      }
      wrapper_symbols.push_back(entry.symbol_stem);
      shared_entries.push_back({entry.pc, entry.symbol_stem});
      implementation_locations.push_back(
          {artifact.owner_node_id, entry.pc});
      ++expected_implementation_id;
    }

    const auto emitted =
        emit_main_shared_block_c(request, std::move(shared_entries));
    if (!emitted.succeeded()) {
      return reject(
          emitted.diagnostic.pc,
          "compiled shared artifact rejected during final emission: " +
              emitted.diagnostic.message);
    }
    artifact_sources.push_back(emitted.source);
  }

  const auto implementation_count =
      static_cast<std::uint32_t>(implementation_locations.size() - 1U);
  for (std::size_t index = 0U; index < plan.successors.size(); ++index) {
    const auto& successor = plan.successors[index];
    if (successor.source_implementation_id == 0U ||
        successor.source_implementation_id > implementation_count ||
        successor.target_implementation_id == 0U ||
        successor.target_implementation_id > implementation_count) {
      return reject(
          successor.candidate.pc,
          "compiled successor names an absent implementation");
    }
    const auto& source =
        implementation_locations[successor.source_implementation_id];
    const auto& target =
        implementation_locations[successor.target_implementation_id];
    const bool static_successor =
        successor.kind == RootedCompiledSuccessorKind::Static;
    const bool indirect_successor =
        successor.kind ==
            RootedCompiledSuccessorKind::IndirectJump ||
        successor.kind ==
            RootedCompiledSuccessorKind::IndirectCall;
    if (source.owner_node_id != successor.source_node_id ||
        target.owner_node_id != successor.target_owner_node_id ||
        target.pc != successor.candidate.pc ||
        (!static_successor && !indirect_successor) ||
        (static_successor &&
         successor.target_register.has_value()) ||
        (indirect_successor &&
         !successor.target_register.has_value())) {
      return reject(
          successor.candidate.pc,
          "compiled successor owner or target frontier or kind was mutated");
    }
    if (index != 0U) {
      const auto& prior = plan.successors[index - 1U];
      if (std::tie(
              prior.source_implementation_id,
              prior.target_implementation_id, prior.candidate.pc) >=
          std::tie(
              successor.source_implementation_id,
              successor.target_implementation_id,
              successor.candidate.pc)) {
        return reject(
            successor.candidate.pc,
            "compiled successors are duplicated or noncanonical");
      }
    }
  }

  std::ostringstream source;
  source << "/* Deterministically generated rooted compiled program by "
            "PSPrecomp; do not edit. */\n";
  for (const auto& artifact_source : artifact_sources) {
    source << '\n' << artifact_source;
  }
  source << "\n#include \"compiled_program.h\"\n\n";
  for (std::size_t artifact_index = 0U;
       artifact_index < plan.artifacts.size(); ++artifact_index) {
    const auto& artifact = plan.artifacts[artifact_index];
    const auto span_end =
        artifact.guest_span_end == 0U
            ? artifact.shared_request.base_pc +
                  static_cast<std::uint32_t>(
                      artifact.shared_request.words.size() * 4U)
            : artifact.guest_span_end;
    source << "static const PspCompiledGuestSpanV1 psprecomp_"
           << program_symbol_stem << "_artifact_" << artifact_index
           << "_spans[] = {\n"
           << "  {UINT32_C(" << artifact.shared_request.base_pc
           << "), UINT32_C(" << span_end << ")}\n"
           << "};\n"
           << "static const PspCompiledManifestEntryV1 psprecomp_"
           << program_symbol_stem << "_artifact_" << artifact_index
           << "_entries[] = {\n";
    for (std::size_t entry_index = 0U;
         entry_index < artifact.entries.size(); ++entry_index) {
      const auto& entry = artifact.entries[entry_index];
      source << "  {UINT32_C(" << entry.implementation_id
             << "), UINT32_C(0), &psprecomp_"
             << entry.symbol_stem << "_block}"
             << (entry_index + 1U == artifact.entries.size() ? "\n"
                                                             : ",\n");
    }
    source << "};\n\n";
  }
  source << "static const PspCompiledArtifactManifestV1 psprecomp_"
         << program_symbol_stem << "_artifacts[] = {\n";
  for (std::size_t artifact_index = 0U;
       artifact_index < plan.artifacts.size(); ++artifact_index) {
    const auto& artifact = plan.artifacts[artifact_index];
    source << "  {\"" << artifact.artifact_id
           << "\", PSPRECOMP_COMPILED_PROFILE_MAIN,\n"
           << "   UINT32_C(1), psprecomp_" << program_symbol_stem
           << "_artifact_" << artifact_index << "_spans, UINT32_C("
           << artifact.entries.size()
           << "), UINT32_C(0),\n"
           << "   psprecomp_" << program_symbol_stem << "_artifact_"
           << artifact_index << "_entries}"
           << (artifact_index + 1U == plan.artifacts.size() ? "\n"
                                                            : ",\n");
  }
  source << "};\n\n"
         << "static const PspCompiledProgramManifestV1 psprecomp_"
         << program_symbol_stem << "_program = {\n"
         << "  PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION,\n"
         << "  (uint32_t)sizeof(PspCompiledProgramManifestV1),\n"
         << "  UINT32_C(" << plan.artifacts.size()
         << "), UINT32_C(0), psprecomp_" << program_symbol_stem
         << "_artifacts\n"
         << "};\n\n";
  if (!plan.successors.empty()) {
    source << "static const PspCompiledSuccessorEntryV1 psprecomp_"
           << program_symbol_stem << "_successor_bindings[] = {\n";
    for (std::size_t index = 0U; index < plan.successors.size(); ++index) {
      const auto& successor = plan.successors[index];
      source << "  {UINT32_C("
             << successor.source_implementation_id << "), UINT32_C("
             << successor.target_implementation_id
             << "), UINT32_C(0), UINT32_C(0)}"
             << (index + 1U == plan.successors.size() ? "\n"
                                                       : ",\n");
    }
    source << "};\n";
  }
  source << "static const PspCompiledSuccessorManifestV1 psprecomp_"
         << program_symbol_stem << "_successor_program = {\n"
         << "  PSPRECOMP_COMPILED_SUCCESSOR_ABI_VERSION,\n"
         << "  (uint32_t)sizeof(PspCompiledSuccessorManifestV1),\n"
         << "  UINT32_C(" << plan.successors.size()
         << "), UINT32_C(0), ";
  if (plan.successors.empty()) {
    source << "(const PspCompiledSuccessorEntryV1 *)0\n";
  } else {
    source << "psprecomp_" << program_symbol_stem
           << "_successor_bindings\n";
  }
  source << "};\n\n"
         << "const PspCompiledProgramManifestV1 *\n"
         << "psprecomp_generated_" << program_symbol_stem
         << "_manifest(void) {\n"
         << "  return &psprecomp_" << program_symbol_stem
         << "_program;\n"
         << "}\n\n"
         << "const PspCompiledSuccessorManifestV1 *\n"
         << "psprecomp_generated_" << program_symbol_stem
         << "_successors(void) {\n"
         << "  return &psprecomp_" << program_symbol_stem
         << "_successor_program;\n"
         << "}\n\n"
         << "uint32_t psprecomp_generated_" << program_symbol_stem
         << "_invoke(\n"
         << "    uint32_t implementation_id, PspCompiledRuntime *runtime,\n"
         << "    PspCompiledExitV1 *exit, int *generated_result) {\n"
         << "  switch (implementation_id) {\n";
  for (const auto& artifact : plan.artifacts) {
    for (const auto& entry : artifact.entries) {
      source << "    case UINT32_C(" << entry.implementation_id << "):\n"
             << "      if (runtime == NULL || exit == NULL || "
                "generated_result == NULL)\n"
             << "        return PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT;\n"
             << "      *generated_result = psprecomp_generated_"
             << entry.symbol_stem << "(runtime, exit);\n"
             << "      return PSPRECOMP_COMPILED_INVOKE_DISPATCHED;\n";
    }
  }
  source << "    default:\n"
         << "      return PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID;\n"
         << "  }\n"
         << "}\n";

  CEmitResult result;
  result.status = CEmitStatus::Success;
  result.source = source.str();
  result.diagnostic = {
      CEmitStatus::Success, plan.artifacts.front().shared_request.base_pc,
      0U, "deterministic rooted compiled program emitted"};
  return result;
}

}  // namespace psprecomp::recompiler::discovery
