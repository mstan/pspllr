#include "crucible/cache.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace psp::crucible {
namespace {

struct StrictLine {
  explicit StrictLine(std::size_t line_size) : bytes(line_size, 0) {}
  std::vector<std::uint8_t> bytes;
  std::uint32_t tag{};
  std::uint64_t age{};
  bool valid{};
  bool dirty{};
};

struct StrictCache {
  explicit StrictCache(const CacheGeometry& geometry) : geometry(geometry) {
    sets.reserve(geometry.set_count);
    for (std::size_t set = 0; set < geometry.set_count; ++set) {
      std::vector<StrictLine> lines;
      lines.reserve(geometry.way_count);
      for (std::size_t way = 0; way < geometry.way_count; ++way) {
        lines.emplace_back(geometry.line_size);
      }
      sets.push_back(std::move(lines));
    }
  }
  CacheGeometry geometry;
  std::vector<std::vector<StrictLine>> sets;
  std::uint64_t clock{};
};

struct StrictCpuCaches {
  explicit StrictCpuCaches(const CacheGeometry& geometry)
      : dcache(geometry), icache(geometry) {}
  StrictCache dcache;
  StrictCache icache;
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

class StrictModel final : public MemoryModel {
 public:
  StrictModel(std::size_t ram_size, const CacheProfile& profile)
      : StrictModel(validate_config(ram_size, profile)) {}

  std::optional<Observation> apply(const Action& action) override {
    validate_action(action);
    switch (action.kind) {
      case ActionKind::CachedRead:
        return Observation{read_cached(dcache(action.cpu), action.address,
                                       action.size),
                           "cached-read"};
      case ActionKind::CachedWrite:
        write_cached(dcache(action.cpu), action.address, action.value,
                     action.size);
        return std::nullopt;
      case ActionKind::UncachedRead:
        return Observation{read_physical(action.address, action.size),
                           "uncached-read"};
      case ActionKind::UncachedWrite:
        write_physical(action.address, action.value, action.size);
        return std::nullopt;
      case ActionKind::DeviceRead:
        return Observation{read_physical(action.address, action.size),
                           action.agent == Agent::Dma ? "dma-read" : "ge-read"};
      case ActionKind::DeviceWrite:
        write_physical(action.address, action.value, action.size);
        return std::nullopt;
      case ActionKind::InstructionFetch:
        return Observation{read_cached(icache(action.cpu), action.address,
                                       action.size),
                           "instruction-fetch"};
      case ActionKind::CacheOperation:
        perform_cache_op(action);
        return std::nullopt;
    }
    throw std::logic_error("unknown action kind");
  }

  const std::vector<std::uint8_t>& physical_ram() const override { return ram_; }

  ArchitecturalCacheSnapshot architectural_snapshot() const override {
    ArchitecturalCacheSnapshot snapshot;
    const auto reserve_count =
        2 * (main_.dcache.geometry.set_count *
                 main_.dcache.geometry.way_count +
             me_.dcache.geometry.set_count * me_.dcache.geometry.way_count);
    snapshot.lines.reserve(reserve_count);
    append_snapshot(snapshot, main_.dcache, Cpu::Main, CacheKind::Data);
    append_snapshot(snapshot, main_.icache, Cpu::Main, CacheKind::Instruction);
    append_snapshot(snapshot, me_.dcache, Cpu::MediaEngine, CacheKind::Data);
    append_snapshot(snapshot, me_.icache, Cpu::MediaEngine,
                    CacheKind::Instruction);
    return snapshot;
  }

  std::uint64_t drain_and_snapshot() override {
    drain(main_.dcache);
    drain(me_.dcache);
    invalidate_all(main_.dcache);
    invalidate_all(main_.icache);
    invalidate_all(me_.dcache);
    invalidate_all(me_.icache);
    std::uint64_t digest = 1469598103934665603ULL;
    for (const auto byte : ram_) {
      digest ^= byte;
      digest *= 1099511628211ULL;
    }
    return digest;
  }

  std::string name() const override { return "strict"; }

 private:
  explicit StrictModel(const ValidatedConfig& config)
      : ram_(config.ram_size, 0),
        main_(config.profile.main_cpu),
        me_(config.profile.media_engine) {}

  std::vector<std::uint8_t> ram_;
  StrictCpuCaches main_;
  StrictCpuCaches me_;

  StrictCpuCaches& cpu(Cpu id) { return id == Cpu::Main ? main_ : me_; }
  StrictCache& dcache(Cpu id) { return cpu(id).dcache; }
  StrictCache& icache(Cpu id) { return cpu(id).icache; }

  void validate_action(const Action& action) const {
    if (action.size == 0 || action.address > ram_.size() ||
        action.size > ram_.size() - action.address) {
      throw std::out_of_range("memory action outside physical RAM");
    }
    if (action.kind != ActionKind::CacheOperation && action.size > 4) {
      throw std::invalid_argument("scalar memory action exceeds four bytes");
    }
  }

  std::uint32_t read_physical(std::uint32_t address, std::uint32_t size) const {
    std::uint32_t value = 0;
    for (std::uint32_t i = 0; i < size; ++i) {
      value |= static_cast<std::uint32_t>(ram_[address + i]) << (8 * i);
    }
    return value;
  }

  void write_physical(std::uint32_t address, std::uint32_t value,
                      std::uint32_t size) {
    for (std::uint32_t i = 0; i < size; ++i) {
      ram_[address + i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
  }

  void writeback(StrictCache& cache, StrictLine& line, std::size_t set_index) {
    if (!line.valid || !line.dirty) return;
    const auto& geometry = cache.geometry;
    const std::size_t base =
        (static_cast<std::size_t>(line.tag) * geometry.set_count + set_index) *
        geometry.line_size;
    std::copy(line.bytes.begin(), line.bytes.end(), ram_.begin() + base);
    line.dirty = false;
  }

  StrictLine& find_or_fill(StrictCache& cache, std::uint32_t address) {
    const auto& geometry = cache.geometry;
    const std::size_t line_number = address / geometry.line_size;
    const std::size_t set_index = line_number % geometry.set_count;
    const std::uint32_t tag =
        static_cast<std::uint32_t>(line_number / geometry.set_count);
    auto& set = cache.sets[set_index];
    for (auto& line : set) {
      if (line.valid && line.tag == tag) {
        line.age = ++cache.clock;
        return line;
      }
    }
    auto victim = std::find_if(set.begin(), set.end(),
                               [](const StrictLine& line) { return !line.valid; });
    if (victim == set.end()) {
      victim = std::min_element(set.begin(), set.end(),
                                [](const StrictLine& a, const StrictLine& b) {
                                  return a.age < b.age;
                                });
      writeback(cache, *victim, set_index);
    }
    const std::size_t base = line_number * geometry.line_size;
    std::copy_n(ram_.begin() + base, geometry.line_size, victim->bytes.begin());
    victim->tag = tag;
    victim->age = ++cache.clock;
    victim->valid = true;
    victim->dirty = false;
    return *victim;
  }

  std::uint32_t read_cached(StrictCache& cache, std::uint32_t address,
                            std::uint32_t size) {
    std::uint32_t value = 0;
    for (std::uint32_t i = 0; i < size; ++i) {
      auto& line = find_or_fill(cache, address + i);
      value |= static_cast<std::uint32_t>(
                   line.bytes[(address + i) % cache.geometry.line_size])
               << (8 * i);
    }
    return value;
  }

  void write_cached(StrictCache& cache, std::uint32_t address,
                    std::uint32_t value, std::uint32_t size) {
    for (std::uint32_t i = 0; i < size; ++i) {
      auto& line = find_or_fill(cache, address + i);
      line.bytes[(address + i) % cache.geometry.line_size] =
          static_cast<std::uint8_t>(value >> (8 * i));
      line.dirty = true;
    }
  }

  void perform_cache_op(const Action& action) {
    StrictCache& cache = action.cache_op == CacheOp::IInvalidate
                             ? icache(action.cpu)
                             : dcache(action.cpu);
    const auto& geometry = cache.geometry;
    const std::size_t first = action.address / geometry.line_size;
    const std::size_t last =
        (action.address + action.size - 1) / geometry.line_size;
    for (std::size_t line_number = first; line_number <= last; ++line_number) {
      const std::size_t set_index = line_number % geometry.set_count;
      const std::uint32_t tag =
          static_cast<std::uint32_t>(line_number / geometry.set_count);
      for (auto& line : cache.sets[set_index]) {
        if (!line.valid || line.tag != tag) continue;
        if (action.cache_op == CacheOp::DWriteback ||
            action.cache_op == CacheOp::DWritebackInvalidate) {
          writeback(cache, line, set_index);
        }
        if (action.cache_op != CacheOp::DWriteback) {
          line.valid = false;
          line.dirty = false;
        }
      }
    }
  }

  void drain(StrictCache& cache) {
    for (std::size_t set = 0; set < cache.sets.size(); ++set) {
      for (auto& line : cache.sets[set]) writeback(cache, line, set);
    }
  }

  static void invalidate_all(StrictCache& cache) {
    for (auto& set : cache.sets) {
      for (auto& line : set) {
        line.valid = false;
        line.dirty = false;
      }
    }
  }

  static void append_snapshot(ArchitecturalCacheSnapshot& snapshot,
                              const StrictCache& cache, Cpu cpu_id,
                              CacheKind kind) {
    for (std::size_t set = 0; set < cache.sets.size(); ++set) {
      for (std::size_t way = 0; way < cache.sets[set].size(); ++way) {
        const auto& line = cache.sets[set][way];
        CacheLineSnapshot entry;
        entry.cpu = cpu_id;
        entry.cache = kind;
        entry.set = static_cast<std::uint32_t>(set);
        entry.way = static_cast<std::uint32_t>(way);
        entry.valid = line.valid;
        if (line.valid) {
          entry.dirty = line.dirty;
          entry.tag = line.tag;
          std::uint32_t rank = 1;
          for (const auto& peer : cache.sets[set]) {
            if (peer.valid && peer.age < line.age) ++rank;
          }
          entry.replacement_rank = rank;
          entry.data = line.bytes;
        }
        snapshot.lines.push_back(std::move(entry));
      }
    }
  }
};

}  // namespace

std::unique_ptr<MemoryModel> make_strict_model(std::size_t ram_size,
                                               CacheProfile profile) {
  return std::make_unique<StrictModel>(ram_size, profile);
}

}  // namespace psp::crucible
