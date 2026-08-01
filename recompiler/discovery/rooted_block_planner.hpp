#pragma once

#include "c_emitter.hpp"
#include "prx_entry_catalog.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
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
  // The statically known successor of a SYNC barrier terminal. It is its own
  // kind rather than a BranchFallthrough because no branch was evaluated and no
  // delay slot separates it from the terminal.
  BarrierFallthrough,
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

enum class RootedDiscoveryGraphStatus : std::uint8_t {
  Success,
  InvalidRequest,
  InvalidRoot,
  InvalidGraph,
  InvalidParent,
  InvalidCandidate,
  OwnershipConflict,
};

using RootedDiscoveryNodePlan =
    std::variant<RootedChildBlockPlan, RootedAliasGroupPlan>;

// Node zero is always the authoritative root snapshot. Stored nodes use
// stable one-based IDs equal to their index plus one, and may name only an
// earlier parent. The variant retains the exact plan that was minted from
// that parent's then-unconsumed frontier.
struct RootedDiscoveryGraphNode final {
  std::uint32_t parent_node_id{};
  RootedDiscoveryNodePlan plan;
};

struct RootedExistingAliasSymbolBinding final {
  std::uint32_t owner_node_id{};
  std::uint32_t pc{};
  std::string symbol_stem;
};

struct RootedIncomingAliasSymbolBinding final {
  std::uint32_t source_node_id{};
  std::uint32_t pc{};
  std::string symbol_stem;
};

struct RootedExistingAliasEntryPlan final {
  std::uint32_t transaction_node_id{};
  std::uint32_t source_node_id{};
  std::uint32_t owner_node_id{};
  RootedQueueCandidate candidate;
  CBlockIdentity identity;
  std::uint32_t word_offset{};
};

struct RootedExistingEntryBinding final {
  std::uint32_t source_node_id{};
  std::uint32_t owner_node_id{};
  std::uint32_t pc{};
};

struct RootedDeferredAliasBinding final {
  std::uint32_t source_node_id{};
  std::uint32_t owner_node_id{};
  std::uint32_t pc{};
  std::string symbol_stem;
};

struct RootedExistingEntryResolution final {
  std::uint32_t source_node_id{};
  std::uint32_t owner_node_id{};
  RootedQueueCandidate candidate;
};

struct RootedOwnerExpansionPlan final {
  // Number of child nodes already committed when this non-node transaction
  // occurred. This preserves exact replay order relative to later aliases.
  std::uint32_t transaction_node_count{};
  std::uint32_t source_node_id{};
  std::uint32_t owner_node_id{};
  RootedQueueCandidate candidate;
  RootedChildBlockPlan shared_plan;
  std::uint32_t owner_word_offset{};
  std::vector<RootedExistingAliasEntryPlan> interior_aliases;
};

struct RootedOwnerExpansionAliasBinding final {
  std::uint32_t source_node_id{};
  std::uint32_t pc{};
  std::string symbol_stem;
};

struct RootedBorrowedDelayPlan final {
  std::uint32_t transaction_node_id{};
  std::uint32_t owner_node_id{};
  std::uint32_t delay_pc{};
};

struct RootedDiscoveryGraphPlan final {
  RootedDiscoveryGraphStatus status{
      RootedDiscoveryGraphStatus::InvalidRequest};
  RootedMainBlockPlan root;
  std::vector<RootedDiscoveryGraphNode> nodes;
  std::vector<RootedExistingAliasEntryPlan> existing_aliases;
  std::vector<RootedExistingEntryResolution>
      existing_entry_resolutions;
  std::vector<RootedOwnerExpansionPlan> owner_expansions;
  std::vector<RootedBorrowedDelayPlan> borrowed_delays;
  std::string diagnostic;

  [[nodiscard]] bool succeeded() const noexcept {
    return status == RootedDiscoveryGraphStatus::Success;
  }
};

enum class RootedWorklistAdvanceStatus : std::uint8_t {
  Advanced,
  Complete,
  RequiresPolicy,
  InvalidRequest,
  InvalidGraph,
};

struct RootedWorklistAdvanceResult final {
  RootedWorklistAdvanceStatus status{
      RootedWorklistAdvanceStatus::InvalidRequest};
  RootedDiscoveryGraphPlan graph;
  std::uint32_t source_node_id{};
  std::optional<std::uint32_t> candidate_pc;
  std::string diagnostic;

  [[nodiscard]] bool advanced() const noexcept {
    return status == RootedWorklistAdvanceStatus::Advanced;
  }
};

enum class RootedWorklistRunStatus : std::uint8_t {
  BudgetExhausted,
  Complete,
  RequiresPolicy,
  InvalidRequest,
  InvalidGraph,
};

struct RootedWorklistAction final {
  std::uint32_t source_node_id{};
  std::uint32_t candidate_pc{};
  std::string diagnostic;
};

struct RootedWorklistRunResult final {
  RootedWorklistRunStatus status{
      RootedWorklistRunStatus::InvalidRequest};
  RootedDiscoveryGraphPlan graph;
  std::vector<RootedWorklistAction> actions;
  std::uint32_t source_node_id{};
  std::optional<std::uint32_t> candidate_pc;
  std::string diagnostic;

  [[nodiscard]] bool stopped_cleanly() const noexcept {
    return status == RootedWorklistRunStatus::BudgetExhausted ||
           status == RootedWorklistRunStatus::Complete;
  }
};

enum class RootedSuccessorBindingPlanStatus : std::uint8_t {
  Success,
  InvalidGraph,
};

struct RootedSuccessorBindingPlanEntry final {
  std::uint32_t source_node_id{};
  std::uint32_t target_owner_node_id{};
  RootedQueueCandidate candidate;
  CBlockIdentity source_identity;
  CBlockIdentity target_identity;
  std::uint32_t target_word_offset{};
};

struct RootedSuccessorBindingPlan final {
  RootedSuccessorBindingPlanStatus status{
      RootedSuccessorBindingPlanStatus::InvalidGraph};
  std::vector<RootedSuccessorBindingPlanEntry> entries;
  std::string diagnostic;

  [[nodiscard]] bool succeeded() const noexcept {
    return status == RootedSuccessorBindingPlanStatus::Success;
  }
};

enum class RootedCompiledProgramPlanStatus : std::uint8_t {
  Success,
  InvalidGraph,
  InvalidProgram,
};

struct RootedCompiledEntryPlan final {
  std::uint32_t implementation_id{};
  std::uint32_t pc{};
  std::uint32_t word_offset{};
  std::string symbol_stem;
};

struct RootedCompiledArtifactPlan final {
  std::uint32_t owner_node_id{};
  std::string artifact_id;
  CMainBlockRequest shared_request;
  std::vector<RootedCompiledEntryPlan> entries;
  std::uint32_t guest_span_end{};
};

enum class RootedCompiledSuccessorKind : std::uint8_t {
  Static,
  IndirectJump,
  IndirectCall,
};

struct RootedCompiledSuccessorPlan final {
  std::uint32_t source_implementation_id{};
  std::uint32_t target_implementation_id{};
  std::uint32_t source_node_id{};
  std::uint32_t target_owner_node_id{};
  RootedQueueCandidate candidate;
  RootedCompiledSuccessorKind kind{
      RootedCompiledSuccessorKind::Static};
  std::optional<std::uint8_t> target_register;
};

struct RootedCompiledProgramPlan final {
  RootedCompiledProgramPlanStatus status{
      RootedCompiledProgramPlanStatus::InvalidGraph};
  std::vector<RootedCompiledArtifactPlan> artifacts;
  std::vector<RootedCompiledSuccessorPlan> successors;
  std::string diagnostic;

  [[nodiscard]] bool succeeded() const noexcept {
    return status == RootedCompiledProgramPlanStatus::Success;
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

// Starts a replayable graph-wide authority from one exact rooted plan. Every
// later append re-catalogs the image, replans the root, and topologically
// replays every stored node before considering the new request.
[[nodiscard]] RootedDiscoveryGraphPlan plan_rooted_discovery_graph(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedMainBlockPlan& supplied_root);

// Atomically appends one ordinary child from an exact, unconsumed candidate
// of any existing node. Ownership spans, symbols, and pending candidates are
// checked across the complete replayed graph, not only along the parent path.
[[nodiscard]] RootedDiscoveryGraphPlan
append_rooted_discovery_child_block(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem);

// Appends one child and, in the same atomic transaction, consumes any named
// outgoing candidates as new declared entry wrappers inside already owned
// graph spans or the new child's own exact natural span. This is the only
// admission path for a newly discovered cross-sibling or self-interior edge;
// no bytes are re-owned.
[[nodiscard]] RootedDiscoveryGraphPlan
append_rooted_discovery_child_with_existing_aliases(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem,
    std::vector<RootedExistingAliasSymbolBinding> alias_symbols);

// Appends one child while atomically consuming every already-pending edge
// captured strictly inside that new owner as an exact suffix wrapper. This is
// the inverse direction of child-owned outgoing existing aliases: each binding
// names an earlier source node, while the newly appended child is the owner.
[[nodiscard]] RootedDiscoveryGraphPlan
append_rooted_discovery_child_with_incoming_aliases(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem,
    std::vector<RootedIncomingAliasSymbolBinding> alias_symbols);

// Appends one child while atomically binding both directions of ownership
// collision: new outgoing entries inside an existing/self owner and earlier
// pending entries captured by the new owner. Replay treats both sets as one
// node transaction.
[[nodiscard]] RootedDiscoveryGraphPlan
append_rooted_discovery_child_with_bidirectional_aliases(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::string child_symbol_stem,
    std::vector<RootedExistingAliasSymbolBinding> outgoing_aliases,
    std::vector<RootedIncomingAliasSymbolBinding> incoming_aliases);

// Appends a control block whose final architectural delay word is already
// owned as another block's declared entry. The new owner span ends at the
// delay PC while generated code still guards and executes that borrowed word.
[[nodiscard]] RootedDiscoveryGraphPlan
append_rooted_discovery_child_with_borrowed_delay(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::uint32_t parent_node_id,
    const RootedQueueCandidate& supplied_candidate,
    std::uint32_t delay_owner_node_id,
    std::string child_symbol_stem);

// Atomically consumes exact pending candidates that converge on entry PCs
// already declared by graph owners. No bytes or symbols are added. Replay
// revalidates the exact source candidate, owner entry, and shared immutable
// artifact evidence before retaining each resolution.
[[nodiscard]] RootedDiscoveryGraphPlan
resolve_rooted_discovery_existing_entries(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::vector<RootedExistingEntryBinding> bindings);

// Consumes pending edges that are exact natural suffix entries strictly
// inside already-owned spans. These transactions replay after owner
// expansions, so the wrapper is validated against the effective shared body.
[[nodiscard]] RootedDiscoveryGraphPlan
resolve_rooted_discovery_existing_interior_aliases(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::vector<RootedDeferredAliasBinding> bindings);

// Atomically expands one existing owner backward to an earlier pending entry
// whose natural block ends at the exact same terminal/frontier and contains
// the old owner as a word-for-word suffix. The owner node ID and all child
// references remain stable; the old symbol becomes a suffix wrapper and the
// supplied symbol names the expanded shared host.
[[nodiscard]] RootedDiscoveryGraphPlan
expand_rooted_discovery_owner_backward(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::uint32_t source_node_id, std::uint32_t candidate_pc,
    std::uint32_t owner_node_id, std::string expanded_host_symbol_stem,
    std::vector<RootedOwnerExpansionAliasBinding> interior_aliases = {});

// Atomically consumes an existing node's complete two-candidate frontier as
// one exact suffix-sharing alias group. Both alias entry PCs become declared
// entries in the new shared ownership span.
[[nodiscard]] RootedDiscoveryGraphPlan
append_rooted_discovery_alias_group(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::uint32_t parent_node_id, std::string group_symbol_stem,
    std::vector<RootedAliasSymbolBinding> entry_symbols);

// Appends a complete two-entry suffix group while atomically declaring every
// evidence-derived outgoing and incoming interior alias.  The bindings are
// checked for complete coverage; neither an existing owner nor an earlier
// pending entry is silently bypassed.
[[nodiscard]] RootedDiscoveryGraphPlan
append_rooted_discovery_alias_group_with_aliases(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::uint32_t parent_node_id, std::string group_symbol_stem,
    std::vector<RootedAliasSymbolBinding> entry_symbols,
    std::vector<RootedExistingAliasSymbolBinding> outgoing_aliases,
    std::vector<RootedIncomingAliasSymbolBinding> incoming_aliases);

// Replays the complete graph and advances its lexicographically first pending
// static frontier by exactly one atomic action. Exact declared-entry
// convergence is consumed directly; otherwise an ordinary child is attempted,
// followed by exact alias, owner-expansion, borrowed-delay, and complete
// two-entry suffix-sharing transactions when their full evidence is already
// present. Unsupported grammar and unproven ownership choices return
// RequiresPolicy with the exact source/PC and no invented graph mutation.
// Symbols are derived deterministically from the caller's valid lowercase
// stem.
[[nodiscard]] RootedWorklistAdvanceResult
advance_rooted_discovery_worklist(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::string symbol_prefix);

// Repeatedly applies the exact one-action driver up to a nonzero caller-owned
// action budget. Each accepted action and its stable source/PC are retained in
// order. Budget exhaustion returns the resumable graph; Complete and
// RequiresPolicy return the exact valid frontier reached after prior actions.
// Invalid input or replay discards graph output. This is a bounded progressive
// driver, not one atomic all-or-nothing transaction.
[[nodiscard]] RootedWorklistRunResult
run_rooted_discovery_worklist(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph,
    std::string symbol_prefix, std::size_t action_budget);

// Replays one complete supplied graph, then derives every already-consumed
// static edge as a provenance transition from its exact source owner to the
// final shared target owner. Grouped entries, existing-host aliases,
// convergences, backward expansions, and expansion-interior aliases all map
// to the target owner's final shared identity and word offset. Pending and
// unresolved edges remain absent. This is data-only planning: implementation
// IDs, generated C, registry construction, and runtime mutation remain later
// seams.
[[nodiscard]] RootedSuccessorBindingPlan
plan_rooted_discovery_successor_bindings(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph);

// Converts one replayed graph into deterministic data-only compiled-program
// ownership. Every stable owner becomes exactly one shared artifact. Natural,
// grouped, existing-alias, and expansion entry symbols become sorted wrappers
// with globally stable nonzero implementation IDs. Successor records are
// expanded across every wrapper that may enter the same source body and name
// the exact target wrapper ID. Dynamic JR/JALR exits are conservatively
// expanded only to already compiled ordinary entries in the same immutable
// image generation; runtime frontier matching still decides the actual
// register-selected target. This does not emit C or construct the runtime
// registry.
[[nodiscard]] RootedCompiledProgramPlan
plan_rooted_discovery_compiled_program(
    const baremetal::LoadedPrx& loaded, const PrxEntryCatalog& catalog,
    const RootedDiscoveryGraphPlan& supplied_graph);

// Emits a complete generated-C translation unit for one immutable compiled
// program plan: every artifact becomes one shared body with exact entry
// wrappers, followed by data-only program and successor manifests plus an
// integer-only invocation switch. Canonical owner, artifact, entry,
// sequential implementation-ID, and successor ordering must remain exactly
// as planned; mutations reject atomically.
[[nodiscard]] CEmitResult emit_rooted_compiled_program_c(
    const RootedCompiledProgramPlan& plan,
    std::string program_symbol_stem);

}  // namespace psprecomp::recompiler::discovery
