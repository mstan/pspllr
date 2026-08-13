#include "crucible/cache.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace psp::crucible {
namespace {

struct FastCache {
  explicit FastCache(const CacheGeometry& geometry)
      : geometry(geometry),
        tags(geometry.set_count * geometry.way_count),
        ages(geometry.set_count * geometry.way_count),
        valid(geometry.set_count * geometry.way_count),
        dirty(geometry.set_count * geometry.way_count),
        bytes(geometry.set_count * geometry.way_count * geometry.line_size) {}
  CacheGeometry geometry;
  std::vector<std::uint32_t> tags;
  std::vector<std::uint64_t> ages;
  std::vector<std::uint8_t> valid;
  std::vector<std::uint8_t> dirty;
  std::vector<std::uint8_t> bytes;
  std::uint64_t clock{};
  std::uint32_t hot_line_number{std::numeric_limits<std::uint32_t>::max()};
  std::size_t hot_slot{std::numeric_limits<std::size_t>::max()};
};

struct FastCpu {
  explicit FastCpu(const CacheGeometry& geometry)
      : data(geometry), instruction(geometry) {}
  FastCache data;
  FastCache instruction;
};

struct ValidatedConfig {
  std::size_t ram_size{};
  CacheProfile profile;
};

bool multiply_overflows(std::size_t left, std::size_t right) {
  return right != 0 && left > std::numeric_limits<std::size_t>::max() / right;
}

void validate_geometry(const CacheGeometry& geometry, std::size_t ram_size) {
  if (geometry.line_size < 4 ||
      (geometry.line_size & (geometry.line_size - 1)) != 0 ||
      geometry.set_count == 0 || geometry.way_count == 0) {
    throw std::invalid_argument("cache geometry values must be nonzero");
  }
  if (geometry.replacement != ReplacementPolicy::LeastRecentlyUsed) {
    throw std::invalid_argument("unsupported replacement policy");
  }
  if (geometry.line_size > ram_size ||
      geometry.line_size > std::numeric_limits<std::uint32_t>::max() ||
      geometry.set_count > std::numeric_limits<std::uint32_t>::max() ||
      geometry.way_count > std::numeric_limits<std::uint32_t>::max()) {
    throw std::invalid_argument("cache geometry exceeds addressable RAM/metadata");
  }
  if (multiply_overflows(geometry.set_count, geometry.way_count)) {
    throw std::invalid_argument("cache line-count product overflows");
  }
  const auto line_count = geometry.set_count * geometry.way_count;
  if (multiply_overflows(line_count, geometry.line_size) ||
      line_count * geometry.line_size > ram_size) {
    throw std::invalid_argument("cache capacity overflows or exceeds harness RAM");
  }
  if (ram_size % geometry.line_size != 0) {
    throw std::invalid_argument("RAM size must be cache-line aligned");
  }
}

ValidatedConfig validate_config(std::size_t ram_size,
                                const CacheProfile& profile) {
  if (ram_size == 0 ||
      ram_size > std::numeric_limits<std::uint32_t>::max()) {
    throw std::invalid_argument("RAM size is not representable by the trace ABI");
  }
  validate_geometry(profile.main_cpu, ram_size);
  validate_geometry(profile.media_engine, ram_size);
  return {ram_size, profile};
}

class CandidateModel final : public CandidateMemoryModel {
 public:
  CandidateModel(std::size_t ram_size, const CacheProfile& profile)
      : CandidateModel(validate_config(ram_size, profile)) {}

  std::optional<Observation> apply(const Action& action) override {
    const auto step = try_fast(action);
    if (step.kind == CandidateStepKind::Fast) return step.observation;
    if (step.kind == CandidateStepKind::Deopt) {
      return replay_slow(action);
    }
    return apply_non_candidate(action);
  }

  CandidateStep try_fast(const Action& action) override {
    validate_action(action);
    if (pending_deopt_.has_value()) {
      throw std::logic_error("candidate deopt must replay before another access");
    }
    switch (action.kind) {
      case ActionKind::CachedRead: {
        auto& cache = data(action.cpu);
        if (!same_line(cache, action.address, action.size)) {
          pending_deopt_ = action;
          increment(stats_.ambiguity_deopts);
          return {CandidateStepKind::Deopt, std::nullopt};
        }
        const auto value = fast_read_same_line(cache, action.address,
                                               action.size);
        increment(stats_.fast_actions);
        return {CandidateStepKind::Fast,
                Observation{value, "cached-read"}};
      }
      case ActionKind::CachedWrite: {
        auto& cache = data(action.cpu);
        if (!same_line(cache, action.address, action.size)) {
          pending_deopt_ = action;
          increment(stats_.ambiguity_deopts);
          return {CandidateStepKind::Deopt, std::nullopt};
        }
        fast_write_same_line(cache, action.address, action.value, action.size);
        increment(stats_.fast_actions);
        return {CandidateStepKind::Fast, std::nullopt};
      }
      case ActionKind::InstructionFetch: {
        auto& cache = instruction(action.cpu);
        if (!same_line(cache, action.address, action.size)) {
          pending_deopt_ = action;
          increment(stats_.ambiguity_deopts);
          return {CandidateStepKind::Deopt, std::nullopt};
        }
        const auto value = fast_read_same_line(cache, action.address,
                                               action.size);
        increment(stats_.fast_actions);
        return {CandidateStepKind::Fast,
                Observation{value, "instruction-fetch"}};
      }
      case ActionKind::UncachedRead:
      case ActionKind::UncachedWrite:
      case ActionKind::DeviceRead:
      case ActionKind::DeviceWrite:
      case ActionKind::CacheOperation:
        return {CandidateStepKind::NotCandidate, std::nullopt};
    }
    throw std::logic_error("unknown action kind");
  }

  std::optional<Observation> replay_slow(const Action& action) override {
    validate_action(action);
    if (!pending_deopt_.has_value() || !same_action(*pending_deopt_, action)) {
      throw std::logic_error("candidate slow replay does not match a pending deopt");
    }
    // Consume before effects. A replay that throws cannot be retried and turn
    // one guest access into two cache effects.
    pending_deopt_.reset();
    switch (action.kind) {
      case ActionKind::CachedRead:
        if (same_line(data(action.cpu), action.address, action.size)) break;
        {
          const auto value =
              slow_read_crossing(data(action.cpu), action.address, action.size);
          increment(stats_.slow_replays);
          return Observation{value, "cached-read"};
        }
      case ActionKind::CachedWrite:
        if (same_line(data(action.cpu), action.address, action.size)) break;
        slow_write_crossing(data(action.cpu), action.address, action.value,
                            action.size);
        increment(stats_.slow_replays);
        return std::nullopt;
      case ActionKind::InstructionFetch:
        if (same_line(instruction(action.cpu), action.address, action.size)) {
          break;
        }
        {
          const auto value = slow_read_crossing(instruction(action.cpu),
                                                action.address, action.size);
          increment(stats_.slow_replays);
          return Observation{value, "instruction-fetch"};
        }
      case ActionKind::UncachedRead:
      case ActionKind::UncachedWrite:
      case ActionKind::DeviceRead:
      case ActionKind::DeviceWrite:
      case ActionKind::CacheOperation:
        break;
    }
    throw std::logic_error("candidate slow replay requires a cross-line cache access");
  }

  CandidateStats candidate_stats() const override { return stats_; }

  const std::vector<std::uint8_t>& physical_ram() const override { return ram_; }

  ArchitecturalCacheSnapshot architectural_snapshot() const override {
    ArchitecturalCacheSnapshot snapshot;
    const auto reserve_count =
        2 * (main_.data.geometry.set_count * main_.data.geometry.way_count +
             me_.data.geometry.set_count * me_.data.geometry.way_count);
    snapshot.lines.reserve(reserve_count);
    append_snapshot(snapshot, main_.data, Cpu::Main, CacheKind::Data);
    append_snapshot(snapshot, main_.instruction, Cpu::Main,
                    CacheKind::Instruction);
    append_snapshot(snapshot, me_.data, Cpu::MediaEngine, CacheKind::Data);
    append_snapshot(snapshot, me_.instruction, Cpu::MediaEngine,
                    CacheKind::Instruction);
    return snapshot;
  }

  std::uint64_t drain_and_snapshot() override {
    if (pending_deopt_.has_value()) {
      throw std::logic_error("candidate deopt must replay before draining");
    }
    drain(main_.data);
    drain(me_.data);
    invalidate_all(main_.data);
    invalidate_all(main_.instruction);
    invalidate_all(me_.data);
    invalidate_all(me_.instruction);
    std::uint64_t digest = 1469598103934665603ULL;
    for (const auto byte : ram_) {
      digest ^= byte;
      digest *= 1099511628211ULL;
    }
    return digest;
  }

  std::string name() const override { return "candidate-fast-path"; }

 private:
  explicit CandidateModel(const ValidatedConfig& config)
      : ram_(config.ram_size, 0),
        main_(config.profile.main_cpu),
        me_(config.profile.media_engine) {}

  std::vector<std::uint8_t> ram_;
  FastCpu main_;
  FastCpu me_;
  CandidateStats stats_{};
  std::optional<Action> pending_deopt_;

  FastCpu& cpu(Cpu id) { return id == Cpu::Main ? main_ : me_; }
  FastCache& data(Cpu id) { return cpu(id).data; }
  FastCache& instruction(Cpu id) { return cpu(id).instruction; }

  static void increment(std::uint64_t& value) {
    if (value != std::numeric_limits<std::uint64_t>::max()) ++value;
  }

  static bool same_action(const Action& left, const Action& right) {
    return left.kind == right.kind && left.cpu == right.cpu &&
           left.agent == right.agent && left.cache_op == right.cache_op &&
           left.address == right.address && left.value == right.value &&
           left.size == right.size;
  }

  void validate_action(const Action& action) const {
    if (action.size == 0 || action.address > ram_.size() ||
        action.size > ram_.size() - action.address) {
      throw std::out_of_range("memory action outside physical RAM");
    }
    if (action.kind != ActionKind::CacheOperation && action.size > 4) {
      throw std::invalid_argument("scalar memory action exceeds four bytes");
    }
  }

  std::uint32_t bus_read(std::uint32_t address, std::uint32_t size) const {
    std::uint32_t value = 0;
    for (std::uint32_t byte = 0; byte < size; ++byte) {
      value |= static_cast<std::uint32_t>(ram_[address + byte]) << (byte * 8);
    }
    return value;
  }

  void bus_write(std::uint32_t address, std::uint32_t value,
                 std::uint32_t size) {
    for (std::uint32_t byte = 0; byte < size; ++byte) {
      ram_[address + byte] = static_cast<std::uint8_t>(value >> (byte * 8));
    }
  }

  std::uint8_t* line_bytes(FastCache& cache, std::size_t slot) {
    return cache.bytes.data() + slot * cache.geometry.line_size;
  }

  void spill(FastCache& cache, std::size_t slot, std::size_t set) {
    if (cache.valid[slot] == 0 || cache.dirty[slot] == 0) return;
    const auto& geometry = cache.geometry;
    const std::size_t base =
        (static_cast<std::size_t>(cache.tags[slot]) * geometry.set_count + set) *
        geometry.line_size;
    std::copy_n(line_bytes(cache, slot), geometry.line_size,
                ram_.begin() + base);
    cache.dirty[slot] = 0;
  }

  std::size_t acquire(FastCache& cache, std::uint32_t address) {
    const auto& geometry = cache.geometry;
    const std::uint32_t line_number =
        static_cast<std::uint32_t>(address / geometry.line_size);
    const std::size_t set = line_number % geometry.set_count;
    const std::uint32_t tag =
        static_cast<std::uint32_t>(line_number / geometry.set_count);
    if (cache.hot_line_number == line_number &&
        cache.hot_slot != std::numeric_limits<std::size_t>::max() &&
        cache.valid[cache.hot_slot] != 0 && cache.tags[cache.hot_slot] == tag &&
        cache.hot_slot / geometry.way_count == set) {
      cache.ages[cache.hot_slot] = ++cache.clock;
      return cache.hot_slot;
    }

    const std::size_t first = set * geometry.way_count;
    std::size_t victim = first;
    std::size_t first_invalid = std::numeric_limits<std::size_t>::max();
    std::uint64_t oldest = std::numeric_limits<std::uint64_t>::max();
    // Search all ways for a hit before using an invalid hole. This ordering is
    // regression-tested because stopping early can create duplicate tags.
    for (std::size_t way = 0; way < geometry.way_count; ++way) {
      const std::size_t slot = first + way;
      if (cache.valid[slot] != 0 && cache.tags[slot] == tag) {
        cache.ages[slot] = ++cache.clock;
        cache.hot_line_number = line_number;
        cache.hot_slot = slot;
        return slot;
      }
      if (cache.valid[slot] == 0) {
        if (first_invalid == std::numeric_limits<std::size_t>::max()) {
          first_invalid = slot;
        }
      } else if (cache.ages[slot] < oldest) {
        oldest = cache.ages[slot];
        victim = slot;
      }
    }
    if (first_invalid != std::numeric_limits<std::size_t>::max()) {
      victim = first_invalid;
    }
    spill(cache, victim, set);
    const std::size_t base =
        static_cast<std::size_t>(line_number) * geometry.line_size;
    std::copy_n(ram_.begin() + base, geometry.line_size,
                line_bytes(cache, victim));
    cache.tags[victim] = tag;
    cache.valid[victim] = 1;
    cache.dirty[victim] = 0;
    cache.ages[victim] = ++cache.clock;
    cache.hot_line_number = line_number;
    cache.hot_slot = victim;
    return victim;
  }

  static bool same_line(const FastCache& cache, std::uint32_t address,
                        std::uint32_t size) {
    const auto line_size = static_cast<std::uint32_t>(cache.geometry.line_size);
    return address % line_size <= line_size - size;
  }

  std::uint32_t fast_read_same_line(FastCache& cache, std::uint32_t address,
                                    std::uint32_t size) {
    const std::size_t slot = acquire(cache, address);
    const auto* bytes = line_bytes(cache, slot) +
                        address % cache.geometry.line_size;
    std::uint32_t value = 0;
    for (std::uint32_t i = 0; i < size; ++i) {
      value |= static_cast<std::uint32_t>(bytes[i]) << (8 * i);
    }
    return value;
  }

  void fast_write_same_line(FastCache& cache, std::uint32_t address,
                            std::uint32_t value, std::uint32_t size) {
    const std::size_t slot = acquire(cache, address);
    auto* bytes = line_bytes(cache, slot) + address % cache.geometry.line_size;
    for (std::uint32_t i = 0; i < size; ++i) {
      bytes[i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
    cache.dirty[slot] = 1;
  }

  std::uint32_t slow_read_crossing(FastCache& cache, std::uint32_t address,
                                   std::uint32_t size) {
    std::uint32_t value = 0;
    for (std::uint32_t i = 0; i < size; ++i) {
      const std::size_t slot = acquire(cache, address + i);
      value |= static_cast<std::uint32_t>(
                   line_bytes(cache, slot)[(address + i) %
                                           cache.geometry.line_size])
               << (8 * i);
    }
    return value;
  }

  void slow_write_crossing(FastCache& cache, std::uint32_t address,
                           std::uint32_t value, std::uint32_t size) {
    for (std::uint32_t i = 0; i < size; ++i) {
      const std::size_t slot = acquire(cache, address + i);
      line_bytes(cache, slot)[(address + i) % cache.geometry.line_size] =
          static_cast<std::uint8_t>(value >> (8 * i));
      cache.dirty[slot] = 1;
    }
  }

  std::optional<Observation> apply_non_candidate(const Action& action) {
    switch (action.kind) {
      case ActionKind::UncachedRead:
        return Observation{bus_read(action.address, action.size),
                           "uncached-read"};
      case ActionKind::UncachedWrite:
        bus_write(action.address, action.value, action.size);
        return std::nullopt;
      case ActionKind::DeviceRead:
        return Observation{bus_read(action.address, action.size),
                           action.agent == Agent::Dma ? "dma-read" : "ge-read"};
      case ActionKind::DeviceWrite:
        bus_write(action.address, action.value, action.size);
        return std::nullopt;
      case ActionKind::CacheOperation:
        cache_operation(action);
        return std::nullopt;
      case ActionKind::CachedRead:
      case ActionKind::CachedWrite:
      case ActionKind::InstructionFetch:
        break;
    }
    throw std::logic_error("candidate non-fast dispatch lost a cache action");
  }

  void cache_operation(const Action& action) {
    FastCache& cache = action.cache_op == CacheOp::IInvalidate
                           ? instruction(action.cpu)
                           : data(action.cpu);
    const auto& geometry = cache.geometry;
    const std::uint32_t first_line =
        static_cast<std::uint32_t>(action.address / geometry.line_size);
    const std::uint32_t last_line = static_cast<std::uint32_t>(
        (action.address + action.size - 1) / geometry.line_size);
    for (std::uint32_t line_number = first_line; line_number <= last_line;
         ++line_number) {
      const std::size_t set = line_number % geometry.set_count;
      const std::uint32_t tag =
          static_cast<std::uint32_t>(line_number / geometry.set_count);
      const std::size_t first = set * geometry.way_count;
      for (std::size_t way = 0; way < geometry.way_count; ++way) {
        const std::size_t slot = first + way;
        if (cache.valid[slot] == 0 || cache.tags[slot] != tag) continue;
        if (action.cache_op == CacheOp::DWriteback ||
            action.cache_op == CacheOp::DWritebackInvalidate) {
          spill(cache, slot, set);
        }
        if (action.cache_op != CacheOp::DWriteback) {
          cache.valid[slot] = 0;
          cache.dirty[slot] = 0;
          if (cache.hot_slot == slot) clear_hot(cache);
        }
      }
    }
  }

  void drain(FastCache& cache) {
    const auto& geometry = cache.geometry;
    for (std::size_t set = 0; set < geometry.set_count; ++set) {
      for (std::size_t way = 0; way < geometry.way_count; ++way) {
        spill(cache, set * geometry.way_count + way, set);
      }
    }
  }

  static void clear_hot(FastCache& cache) {
    cache.hot_slot = std::numeric_limits<std::size_t>::max();
    cache.hot_line_number = std::numeric_limits<std::uint32_t>::max();
  }

  static void invalidate_all(FastCache& cache) {
    std::fill(cache.valid.begin(), cache.valid.end(), std::uint8_t{0});
    std::fill(cache.dirty.begin(), cache.dirty.end(), std::uint8_t{0});
    clear_hot(cache);
  }

  static void append_snapshot(ArchitecturalCacheSnapshot& snapshot,
                              const FastCache& cache, Cpu cpu_id,
                              CacheKind kind) {
    const auto& geometry = cache.geometry;
    for (std::size_t set = 0; set < geometry.set_count; ++set) {
      for (std::size_t way = 0; way < geometry.way_count; ++way) {
        const std::size_t slot = set * geometry.way_count + way;
        CacheLineSnapshot entry;
        entry.cpu = cpu_id;
        entry.cache = kind;
        entry.set = static_cast<std::uint32_t>(set);
        entry.way = static_cast<std::uint32_t>(way);
        entry.valid = cache.valid[slot] != 0;
        if (entry.valid) {
          entry.dirty = cache.dirty[slot] != 0;
          entry.tag = cache.tags[slot];
          std::uint32_t rank = 1;
          for (std::size_t peer_way = 0; peer_way < geometry.way_count;
               ++peer_way) {
            const auto peer = set * geometry.way_count + peer_way;
            if (cache.valid[peer] != 0 &&
                cache.ages[peer] < cache.ages[slot]) {
              ++rank;
            }
          }
          entry.replacement_rank = rank;
          const auto* first =
              cache.bytes.data() + slot * geometry.line_size;
          entry.data.assign(first, first + geometry.line_size);
        }
        snapshot.lines.push_back(std::move(entry));
      }
    }
  }
};

}  // namespace

std::unique_ptr<CandidateMemoryModel> make_candidate_model(
    std::size_t ram_size, CacheProfile profile) {
  return std::make_unique<CandidateModel>(ram_size, profile);
}

}  // namespace psp::crucible
