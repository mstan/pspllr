#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "crucible/emitted.h"

namespace psp::crucible {

constexpr std::size_t kPspLineSize = 64;
constexpr std::size_t kDefaultRamSize = 512 * 1024;

enum class ReplacementPolicy : std::uint8_t { LeastRecentlyUsed };

struct CacheGeometry {
  std::size_t line_size{kPspLineSize};
  std::size_t set_count{128};
  std::size_t way_count{2};
  ReplacementPolicy replacement{ReplacementPolicy::LeastRecentlyUsed};
};

struct CacheProfile {
  CacheGeometry main_cpu{};
  // The ME geometry has not been pinned by the evidence used for P0. It is a
  // separate field so no main-CPU geometry conclusion silently applies to it.
  CacheGeometry media_engine{};
  bool media_engine_geometry_pinned{false};
};

CacheProfile default_cache_profile();
CacheProfile legacy_64_set_4_way_profile_for_sensitivity();

enum class Cpu : std::uint8_t { Main, MediaEngine };
enum class Agent : std::uint8_t { Dma, Ge };
enum class CacheOp : std::uint8_t {
  DWriteback,
  DInvalidate,
  DWritebackInvalidate,
  IInvalidate,
};

enum class ActionKind : std::uint8_t {
  CachedRead,
  CachedWrite,
  UncachedRead,
  UncachedWrite,
  DeviceRead,
  DeviceWrite,
  InstructionFetch,
  CacheOperation,
};

struct Action {
  ActionKind kind{};
  Cpu cpu{Cpu::Main};
  Agent agent{Agent::Dma};
  CacheOp cache_op{CacheOp::DWriteback};
  std::uint32_t address{};
  std::uint32_t value{};
  std::uint32_t size{4};
};

struct Observation {
  std::uint32_t value{};
  std::string label;
};

enum class CacheKind : std::uint8_t { Data, Instruction };

// Canonical snapshot format. Implementations independently emit entries in
// CPU (Main, ME), cache (D, I), set, then way order. Invalid entries normalize
// tag, dirty, replacement rank, and data to zero/empty.
struct CacheLineSnapshot {
  Cpu cpu{Cpu::Main};
  CacheKind cache{CacheKind::Data};
  std::uint32_t set{};
  std::uint32_t way{};
  bool valid{};
  bool dirty{};
  std::uint32_t tag{};
  std::uint32_t replacement_rank{};
  std::vector<std::uint8_t> data;

  bool operator==(const CacheLineSnapshot& other) const {
    return cpu == other.cpu && cache == other.cache && set == other.set &&
           way == other.way && valid == other.valid && dirty == other.dirty &&
           tag == other.tag && replacement_rank == other.replacement_rank &&
           data == other.data;
  }
};

struct ArchitecturalCacheSnapshot {
  std::vector<CacheLineSnapshot> lines;

  bool operator==(const ArchitecturalCacheSnapshot& other) const {
    return lines == other.lines;
  }
};

class MemoryModel {
 public:
  virtual ~MemoryModel() = default;
  virtual std::optional<Observation> apply(const Action& action) = 0;
  virtual const std::vector<std::uint8_t>& physical_ram() const = 0;
  virtual ArchitecturalCacheSnapshot architectural_snapshot() const = 0;
  // Deterministically write back Main then ME, invalidate all caches, and
  // return a physical-RAM snapshot digest.
  virtual std::uint64_t drain_and_snapshot() = 0;
  virtual std::string name() const = 0;
};

// The candidate model has a deliberately narrow fast-path probe. A Deopt
// result is transactional: it has not changed any cache or RAM state, so the
// caller can replay the action through the candidate's generic path exactly
// once. This models a compiled access leaving its fast path before an
// architecturally visible effect; it is not a claim that an unpinned hardware
// behavior has been resolved.
enum class CandidateStepKind : std::uint8_t { Fast, Deopt, NotCandidate };

struct CandidateStep {
  CandidateStepKind kind{CandidateStepKind::NotCandidate};
  std::optional<Observation> observation;
};

struct CandidateStats {
  std::uint64_t fast_actions{};
  std::uint64_t ambiguity_deopts{};
  std::uint64_t slow_replays{};
};

class CandidateMemoryModel : public MemoryModel {
 public:
  // This may mutate state only for CandidateStepKind::Fast. A Deopt records
  // one pending action identity; callers must not expose an observation before
  // replay_slow() consumes that exact action.
  virtual CandidateStep try_fast(const Action& action) = 0;
  // Replays exactly one prior, matching Deopt using the candidate's generic
  // semantics. Missing, mismatched, and already-consumed replays fail closed.
  // This is intentionally separate from the strict oracle, which remains
  // external.
  virtual std::optional<Observation> replay_slow(const Action& action) = 0;
  virtual CandidateStats candidate_stats() const = 0;
};

struct EmittedStats {
  std::uint64_t fast_hits{};
  std::uint64_t guard_misses{};
  std::uint64_t generation_rejects{};
  std::uint64_t slow_replays{};
  std::uint64_t line_crossing_deopts{};
  std::uint64_t generation_bumps{};
  std::uint64_t blocks{};
  std::uint64_t block_entries{};
  std::uint64_t block_authorizations{};
  std::uint64_t block_fast_hits{};
  std::uint64_t block_deopts{};
  std::uint64_t block_revocations{};
};

class EmittedMemoryModel : public MemoryModel {
 public:
  virtual void begin_emitted_block() = 0;
  virtual psp_emitted_context* emitted_context() = 0;
  virtual psp_emitted_site make_emitted_site(Cpu cpu, CacheKind kind) = 0;
  virtual EmittedStats emitted_stats() const = 0;
};

std::unique_ptr<MemoryModel> make_strict_model(
    std::size_t ram_size = kDefaultRamSize,
    CacheProfile profile = default_cache_profile());
std::unique_ptr<CandidateMemoryModel> make_candidate_model(
    std::size_t ram_size = kDefaultRamSize,
    CacheProfile profile = default_cache_profile());
std::unique_ptr<EmittedMemoryModel> make_emitted_model(
    std::size_t ram_size = kDefaultRamSize,
    CacheProfile profile = default_cache_profile());

struct DifferentialResult {
  bool matched{};
  std::size_t action_index{};
  std::string message;
  CandidateStats candidate_stats{};
};

DifferentialResult run_differential(const std::vector<Action>& trace,
                                    std::size_t ram_size = kDefaultRamSize,
                                    CacheProfile profile = default_cache_profile());
DifferentialResult run_differential_models(const std::vector<Action>& trace,
                                           MemoryModel& strict,
                                           MemoryModel& candidate);
std::vector<Action> make_random_trace(std::uint64_t seed,
                                      std::size_t action_count,
                                      std::size_t ram_size = kDefaultRamSize,
                                      CacheProfile profile = default_cache_profile());
std::string describe(const Action& action);

}  // namespace psp::crucible
