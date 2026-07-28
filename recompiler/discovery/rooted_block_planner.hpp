#pragma once

#include "c_emitter.hpp"
#include "prx_entry_catalog.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace psprecomp::recompiler::discovery {

enum class RootedBlockPlanStatus : std::uint8_t {
  Success,
  InvalidRequest,
  InvalidAuthority,
  InvalidBlock,
};

enum class PrxRootIdentityStatus : std::uint8_t {
  Success,
  InvalidEvidence,
};

struct CanonicalPrxRootIdentity final {
  std::string module;
  std::string segment;
  std::string edge;
};

struct PrxRootIdentityResult final {
  PrxRootIdentityStatus status{PrxRootIdentityStatus::InvalidEvidence};
  CanonicalPrxRootIdentity identity;
  std::string diagnostic;

  [[nodiscard]] bool succeeded() const noexcept {
    return status == PrxRootIdentityStatus::Success;
  }
};

// Produces a reversible printable v1 identity from exact catalog evidence.
// Origins are independently sorted and deduplicated. Arbitrary guest string
// bytes are length-prefixed and lowercase-hex encoded.
[[nodiscard]] PrxRootIdentityResult canonical_prx_root_identity(
    const PrxEntry& entry);

enum class RootedEdgeKind : std::uint8_t {
  JumpTarget,
  CallTarget,
  BranchTaken,
  BranchFallthrough,
  CallContinuation,
  IndirectJumpTarget,
  IndirectCallTarget,
  LikelyBranchTaken,
  LikelyBranchAnnulFallthrough,
};

enum class RootedEdgeResolution : std::uint8_t {
  DynamicTarget,
  OutsideLoadedImage,
  NonExecutable,
  NotFileBacked,
};

struct RootedQueueCandidate final {
  std::uint32_t pc{};
  std::uint32_t source_terminal_pc{};
  PrxEntrySegmentEvidence segment;
  std::vector<RootedEdgeKind> origins;
  std::string parent_edge_provenance;
  std::string post_relocation_digest;
  std::string last_executable_writer;
  std::uint64_t instruction_visibility_epoch{};
};

struct RootedUnresolvedEdge final {
  RootedEdgeKind kind{RootedEdgeKind::IndirectJumpTarget};
  RootedEdgeResolution resolution{RootedEdgeResolution::DynamicTarget};
  std::uint32_t source_terminal_pc{};
  std::optional<std::uint32_t> target_pc;
  std::optional<std::uint8_t> target_register;
  std::optional<std::uint8_t> link_register;
  std::string parent_edge_provenance;
  std::string post_relocation_digest;
  std::string last_executable_writer;
  std::uint64_t instruction_visibility_epoch{};
};

struct RootedMainBlockPlan final {
  RootedBlockPlanStatus status{RootedBlockPlanStatus::InvalidRequest};
  CMainBlockRequest request;
  std::optional<CMainTerminalEvidence> terminal;
  std::vector<RootedQueueCandidate> queue_candidates;
  std::vector<RootedUnresolvedEdge> unresolved_edges;
  CEmitDiagnostic grammar_diagnostic;
  std::string diagnostic;

  [[nodiscard]] bool succeeded() const noexcept {
    return status == RootedBlockPlanStatus::Success;
  }
};

enum class RootedChildBlockPlanStatus : std::uint8_t {
  Success,
  InvalidRequest,
  InvalidParent,
  InvalidCandidate,
  ExistingParent,
  OverlapsParent,
  InvalidBlock,
  RequiresAliasGroup,
};

struct RootedChildBlockPlan final {
  RootedChildBlockPlanStatus status{
      RootedChildBlockPlanStatus::InvalidRequest};
  std::optional<std::uint32_t> existing_pc;
  CMainBlockRequest request;
  std::optional<CMainTerminalEvidence> terminal;
  std::vector<RootedQueueCandidate> queue_candidates;
  std::vector<RootedUnresolvedEdge> unresolved_edges;
  CEmitDiagnostic grammar_diagnostic;
  std::string diagnostic;

  [[nodiscard]] bool succeeded() const noexcept {
    return status == RootedChildBlockPlanStatus::Success;
  }
};

enum class RootedAliasGroupPlanStatus : std::uint8_t {
  Success,
  InvalidRequest,
  InvalidRoot,
  InvalidParentCandidate,
  InvalidParent,
  InvalidHost,
  InvalidAlias,
  RequiresHostExpansion,
};

struct RootedAliasSymbolBinding final {
  std::uint32_t pc{};
  std::string symbol_stem;
};

struct RootedAliasEntryPlan final {
  RootedQueueCandidate candidate;
  CBlockIdentity identity;
  std::uint32_t word_offset{};
};

struct RootedAliasGroupPlan final {
  RootedAliasGroupPlanStatus status{
      RootedAliasGroupPlanStatus::InvalidRequest};
  CMainBlockRequest shared_request;
  std::optional<CMainTerminalEvidence> terminal;
  std::vector<RootedQueueCandidate> queue_candidates;
  std::vector<RootedUnresolvedEdge> unresolved_edges;
  std::vector<RootedAliasEntryPlan> entries;
  CEmitDiagnostic grammar_diagnostic;
  std::string diagnostic;

  [[nodiscard]] bool succeeded() const noexcept {
    return status == RootedAliasGroupPlanStatus::Success;
  }
};

// Plans exactly one non-recursive Main block rooted at an authoritative
// catalog entry from offline byte-owned storage. This reads at most 128
// file-backed executable words and returns the shortest prefix ending in a
// supported terminal plus safe delay. Catalog equality attests root/segment
// metadata, not executable content. Planning derives canonical module,
// PT_LOAD, root-edge, and whole relocated-image identity fields when blank,
// or requires exact matches when supplied. The symbol stem, last executable
// writer, and visibility epoch remain external attestations and are only
// syntax-checked here. Static terminal targets and call continuations become
// deterministic one-hop queue candidates only when one executable
// file-backed segment contains the complete target instruction; other static
// and register-indirect edges remain explicit unresolved evidence. Candidate
// provenance carries the canonical parent edge text verbatim but never turns
// it into a child identity. This does not consume the queue, recurse, emit
// source, create child symbols, or register.
[[nodiscard]] RootedMainBlockPlan plan_rooted_main_block(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    std::uint32_t entry_pc, CBlockIdentity identity);

// Revalidates one supplied authoritative parent and one exact member of its
// static queue, then plans only that child. It does not accept unresolved
// edges, split overlapping blocks, consume the child's frontier, recurse,
// emit, or register. The child symbol remains caller-selected; every other
// child identity field is derived from revalidated evidence.
[[nodiscard]] RootedChildBlockPlan plan_one_rooted_child_block(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedMainBlockPlan& supplied_parent,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem);

// Revalidates one authoritative root and consumes exactly its complete
// two-candidate static frontier as one grouped overlapping alias cohort. The
// lower candidate remains the natural host; a higher candidate must be an
// exact suffix ending at the same terminal/delay frontier. The host is never
// hard-capped or split. This returns planning and wrapper identity evidence
// only; it does not emit, register, recurse, or consume the group's outgoing
// frontier.
[[nodiscard]] RootedAliasGroupPlan plan_two_rooted_alias_group(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedMainBlockPlan& supplied_parent,
    std::string group_symbol_stem,
    std::vector<RootedAliasSymbolBinding> entry_symbols);

// Applies the same exact two-entry grouping rule one level below a revalidated
// root-to-child authority chain.
[[nodiscard]] RootedAliasGroupPlan plan_two_rooted_child_alias_group(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedMainBlockPlan& supplied_root,
    const RootedQueueCandidate& supplied_parent_candidate,
    const RootedChildBlockPlan& supplied_parent,
    std::string group_symbol_stem,
    std::vector<RootedAliasSymbolBinding> entry_symbols);

// Revalidates a root-to-child-to-group authority chain and consumes one exact
// member of the grouped host's outgoing static frontier. Group ownership and
// both wrapper identities remain ancestors; the new child cannot overlap any
// ancestor or independently own an overlapping sibling cohort. The returned
// child's own frontier remains unconsumed.
[[nodiscard]] RootedChildBlockPlan
plan_one_rooted_alias_group_child_block(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedMainBlockPlan& supplied_root,
    const RootedQueueCandidate& supplied_parent_candidate,
    const RootedChildBlockPlan& supplied_parent,
    const RootedAliasGroupPlan& supplied_group,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem);

// Revalidates the same root-to-child-to-group chain and consumes the parent
// group's complete two-candidate outgoing frontier as one further exact
// suffix-sharing alias group. This remains bounded to one nested group and
// leaves the new group's outgoing frontier unconsumed.
[[nodiscard]] RootedAliasGroupPlan plan_two_rooted_nested_alias_group(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedMainBlockPlan& supplied_root,
    const RootedQueueCandidate& supplied_parent_candidate,
    const RootedChildBlockPlan& supplied_parent,
    const RootedAliasGroupPlan& supplied_parent_group,
    std::string group_symbol_stem,
    std::vector<RootedAliasSymbolBinding> entry_symbols);

}  // namespace psprecomp::recompiler::discovery
