#define PSP_EMITTED_CANONICAL_BACKEND_API 1
#include "crucible/cache.hpp"
#include "crucible/emitted.h"

#define psp_emitted_load_u8 psp_emitted_canonical_load_u8
#define psp_emitted_load_u16 psp_emitted_canonical_load_u16
#define psp_emitted_load_u32 psp_emitted_canonical_load_u32
#define psp_emitted_store_u8 psp_emitted_canonical_store_u8
#define psp_emitted_store_u16 psp_emitted_canonical_store_u16
#define psp_emitted_store_u32 psp_emitted_canonical_store_u32

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

namespace psp::crucible {
namespace {

struct EmittedCache {
  explicit EmittedCache(const CacheGeometry& value)
      : geometry(value),
        tags(value.set_count * value.way_count),
        ages(value.set_count * value.way_count),
        generations(value.set_count, 1),
        valid(value.set_count * value.way_count),
        dirty(value.set_count * value.way_count),
        bytes(value.set_count * value.way_count * value.line_size) {}
  CacheGeometry geometry;
  std::vector<std::uint32_t> tags;
  std::vector<std::uint64_t> ages;
  std::vector<std::uint64_t> generations;
  std::vector<std::uint8_t> valid;
  std::vector<std::uint8_t> dirty;
  std::vector<std::uint8_t> bytes;
  std::uint64_t clock{};
};

struct EmittedCpu {
  explicit EmittedCpu(const CacheGeometry& geometry)
      : data(geometry), instruction(geometry) {}
  EmittedCache data;
  EmittedCache instruction;
};

bool multiply_overflows(std::size_t left, std::size_t right) {
  return right != 0 && left > std::numeric_limits<std::size_t>::max() / right;
}

std::uint64_t next_owner_cookie() {
  static std::atomic<std::uint64_t> next{1};
  auto current = next.load(std::memory_order_relaxed);
  for (;;) {
    if (current == 0 || current == std::numeric_limits<std::uint64_t>::max()) {
      throw std::overflow_error("emitted-context owner cookie exhausted");
    }
    if (next.compare_exchange_weak(current, current + 1,
                                   std::memory_order_relaxed)) {
      return current;
    }
  }
}

struct ValidatedConfig {
  std::size_t ram_size{};
  CacheProfile profile;
};

void validate_geometry(const CacheGeometry& geometry, std::size_t ram_size) {
  if (geometry.line_size < 4 ||
      (geometry.line_size & (geometry.line_size - 1)) != 0 ||
      geometry.set_count == 0 || geometry.way_count == 0 ||
      geometry.replacement != ReplacementPolicy::LeastRecentlyUsed ||
      geometry.line_size > ram_size ||
      geometry.line_size > std::numeric_limits<std::uint32_t>::max() ||
      geometry.set_count > std::numeric_limits<std::uint32_t>::max() ||
      geometry.way_count > std::numeric_limits<std::uint32_t>::max() ||
      multiply_overflows(geometry.set_count, geometry.way_count)) {
    throw std::invalid_argument("invalid emitted-cache geometry");
  }
  const auto lines = geometry.set_count * geometry.way_count;
  if (multiply_overflows(lines, geometry.line_size) ||
      lines * geometry.line_size > ram_size ||
      ram_size % geometry.line_size != 0) {
    throw std::invalid_argument("emitted-cache capacity/RAM is invalid");
  }
}

ValidatedConfig validate_config(std::size_t ram_size,
                                const CacheProfile& profile) {
  if (ram_size == 0 || ram_size > std::numeric_limits<std::uint32_t>::max()) {
    throw std::invalid_argument("RAM size is not representable by trace ABI");
  }
  validate_geometry(profile.main_cpu, ram_size);
  validate_geometry(profile.media_engine, ram_size);
  return {ram_size, profile};
}

class EmittedModel final : public EmittedMemoryModel {
 public:
  EmittedModel(std::size_t ram_size, const CacheProfile& profile)
      : EmittedModel(validate_config(ram_size, profile)) {}

 private:
  explicit EmittedModel(const ValidatedConfig& config)
      : ram_(config.ram_size, 0),
        main_(config.profile.main_cpu),
        me_(config.profile.media_engine) {
    context_.opaque = this;
    context_.owner_cookie = next_owner_cookie();
    context_.slow_load = &EmittedModel::slow_load_callback;
    context_.slow_store = &EmittedModel::slow_store_callback;
    context_.fast_hits = &stats_.fast_hits;
    context_.guard_misses = &stats_.guard_misses;
    context_.generation_rejects = &stats_.generation_rejects;
    context_.active_block_token = &active_block_token_;
    context_.next_block_token = &next_block_token_;
    context_.block_entries = &stats_.block_entries;
    context_.block_authorizations = &stats_.block_authorizations;
    context_.block_fast_hits = &stats_.block_fast_hits;
    context_.block_deopts = &stats_.block_deopts;
    context_.block_revocations = &stats_.block_revocations;
    context_.active_block_core = &active_block_core_;
    context_.barrier_owner = &context_;
    context_.barrier_reason_counts = barrier_reason_counts_.data();
    context_.barrier_reason_count =
        static_cast<std::uint32_t>(barrier_reason_counts_.size());
    context_.address_classifier_opaque = this;
    context_.classify_address = &EmittedModel::classify_trace_address;
    context_.address_epoch = &address_epoch_;
    context_.abi_version = PSP_EMITTED_ABI_VERSION;
    context_.address_limit = static_cast<std::uint32_t>(ram_.size());
    reset_sites();
  }

 public:

  std::optional<Observation> apply(const Action& action) override {
    barrier_for_action(action);
    validate_action(action);
    switch (action.kind) {
      case ActionKind::CachedRead:
        return Observation{emitted_read(data(action.cpu), site(action.cpu, false),
                                        action.address, action.size),
                           "cached-read"};
      case ActionKind::CachedWrite:
        emitted_write(data(action.cpu), site(action.cpu, false), action.address,
                      action.value, action.size);
        return std::nullopt;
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
      case ActionKind::InstructionFetch:
        return Observation{emitted_read(instruction(action.cpu),
                                        site(action.cpu, true), action.address,
                                        action.size),
                           "instruction-fetch"};
      case ActionKind::CacheOperation:
        cache_operation(action);
        return std::nullopt;
    }
    throw std::logic_error("unknown action kind");
  }

  const std::vector<std::uint8_t>& physical_ram() const override { return ram_; }

  ArchitecturalCacheSnapshot architectural_snapshot() const override {
    ArchitecturalCacheSnapshot snapshot;
    append_snapshot(snapshot, main_.data, Cpu::Main, CacheKind::Data);
    append_snapshot(snapshot, main_.instruction, Cpu::Main,
                    CacheKind::Instruction);
    append_snapshot(snapshot, me_.data, Cpu::MediaEngine, CacheKind::Data);
    append_snapshot(snapshot, me_.instruction, Cpu::MediaEngine,
                    CacheKind::Instruction);
    return snapshot;
  }

  std::uint64_t drain_and_snapshot() override {
    barrier(PSP_EMITTED_BARRIER_CACHE_OPERATION);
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

  std::string name() const override { return "emitted-inline-accessor"; }

  void begin_emitted_block() override {
    barrier(PSP_EMITTED_BARRIER_DISPATCHER_EXIT);
    reset_sites();
    ++stats_.blocks;
  }

  psp_emitted_context* emitted_context() override { return &context_; }

  psp_emitted_site make_emitted_site(Cpu cpu_id, CacheKind kind) override {
    psp_emitted_site result{};
    result.owner = &context_;
    result.owner_cookie = context_.owner_cookie;
    result.cpu = static_cast<std::uint8_t>(cpu_id == Cpu::MediaEngine ? 1 : 0);
    result.cache_kind =
        static_cast<std::uint8_t>(kind == CacheKind::Instruction ? 1 : 0);
    auto& selected = kind == CacheKind::Instruction ? instruction(cpu_id)
                                                    : data(cpu_id);
    result.line_size =
        static_cast<std::uint32_t>(selected.geometry.line_size);
    return result;
  }

  EmittedStats emitted_stats() const override { return stats_; }

 private:
  std::vector<std::uint8_t> ram_;
  EmittedCpu main_;
  EmittedCpu me_;
  EmittedStats stats_{};
  psp_emitted_context context_{};
  std::array<psp_emitted_site, 4> sites_{};
  std::array<std::uint64_t, PSP_EMITTED_BARRIER_REASON_COUNT>
      barrier_reason_counts_{};
  std::uint64_t active_block_token_{};
  std::uint8_t active_block_core_{UINT8_MAX};
  std::uint64_t next_block_token_{1};
  std::uint64_t address_epoch_{1};

  static psp_emitted_result classify_trace_address(
      void* opaque, std::uint32_t address, std::uint32_t size,
      psp_emitted_privilege privilege, std::uint32_t* canonical_address) {
    auto* model = static_cast<EmittedModel*>(opaque);
    if (model == nullptr || canonical_address == nullptr || size == 0U ||
        (privilege != PSP_EMITTED_PRIVILEGE_USER &&
         privilege != PSP_EMITTED_PRIVILEGE_KERNEL)) {
      return PSP_EMITTED_ERROR;
    }
    if (size > model->ram_.size() ||
        address > model->ram_.size() - size) {
      return PSP_EMITTED_DEOPT;
    }
    *canonical_address = address;
    return PSP_EMITTED_FAST;
  }

  EmittedCpu& cpu(Cpu id) { return id == Cpu::Main ? main_ : me_; }
  EmittedCache& data(Cpu id) { return cpu(id).data; }
  EmittedCache& instruction(Cpu id) { return cpu(id).instruction; }
  psp_emitted_site& site(Cpu id, bool instruction_cache) {
    return sites_[(id == Cpu::MediaEngine ? 2u : 0u) +
                  (instruction_cache ? 1u : 0u)];
  }

  void reset_sites() {
    for (std::size_t index = 0; index < sites_.size(); ++index) {
      sites_[index] = make_emitted_site(index >= 2 ? Cpu::MediaEngine
                                                  : Cpu::Main,
                                        (index & 1u) != 0
                                            ? CacheKind::Instruction
                                            : CacheKind::Data);
    }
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
    for (std::uint32_t index = 0; index < size; ++index) {
      value |= static_cast<std::uint32_t>(ram_[address + index]) << (8 * index);
    }
    return value;
  }

  void bus_write(std::uint32_t address, std::uint32_t value,
                 std::uint32_t size) {
    for (std::uint32_t index = 0; index < size; ++index) {
      ram_[address + index] =
          static_cast<std::uint8_t>(value >> (8 * index));
    }
  }

  std::uint8_t* line_bytes(EmittedCache& cache, std::size_t slot) {
    return cache.bytes.data() + slot * cache.geometry.line_size;
  }

  void barrier(const psp_emitted_barrier_reason reason) {
    if (psp_emitted_context_barrier(&context_, reason) != PSP_EMITTED_FAST) {
      throw std::runtime_error("emitted cache barrier failed closed");
    }
  }

  void barrier_for_action(const Action& action) {
    if (active_block_token_ != 0U && active_block_core_ != UINT8_MAX &&
        action.kind != ActionKind::DeviceRead &&
        action.kind != ActionKind::DeviceWrite &&
        active_block_core_ !=
            static_cast<std::uint8_t>(action.cpu == Cpu::MediaEngine ? 1U
                                                                     : 0U)) {
      barrier(PSP_EMITTED_BARRIER_CORE_HANDOFF);
    }
    switch (action.kind) {
      case ActionKind::CachedRead:
      case ActionKind::CachedWrite:
      case ActionKind::InstructionFetch:
        barrier(PSP_EMITTED_BARRIER_DISPATCHER_EXIT);
        return;
      case ActionKind::UncachedRead:
      case ActionKind::UncachedWrite:
        barrier(PSP_EMITTED_BARRIER_SLOW_PATH);
        return;
      case ActionKind::DeviceRead:
      case ActionKind::DeviceWrite:
        barrier(PSP_EMITTED_BARRIER_DEVICE_ACTION);
        return;
      case ActionKind::CacheOperation:
        barrier(PSP_EMITTED_BARRIER_CACHE_OPERATION);
        return;
    }
    barrier(PSP_EMITTED_BARRIER_SLOW_PATH);
  }

  static void rebase_clock(EmittedCache& cache) {
    std::uint64_t next_age = 0;
    for (std::size_t set = 0; set < cache.geometry.set_count; ++set) {
      const auto first = set * cache.geometry.way_count;
      std::vector<std::size_t> resident;
      resident.reserve(cache.geometry.way_count);
      for (std::size_t way = 0; way < cache.geometry.way_count; ++way) {
        const auto slot = first + way;
        if (cache.valid[slot] != 0) resident.push_back(slot);
      }
      std::sort(resident.begin(), resident.end(), [&](std::size_t left,
                                                       std::size_t right) {
        return cache.ages[left] < cache.ages[right];
      });
      for (const auto slot : resident) cache.ages[slot] = ++next_age;
    }
    cache.clock = next_age;
  }

  void bump(EmittedCache& cache, std::size_t set) {
    auto& generation = cache.generations[set];
    if (generation == std::numeric_limits<std::uint64_t>::max()) {
      generation = 0;  // Permanently poisoned: never permit an ABA fast hit.
    } else if (generation != 0) {
      ++generation;
    }
    ++stats_.generation_bumps;
  }

  void spill(EmittedCache& cache, std::size_t slot, std::size_t set) {
    if (cache.valid[slot] == 0 || cache.dirty[slot] == 0) return;
    const auto base =
        (static_cast<std::size_t>(cache.tags[slot]) * cache.geometry.set_count +
         set) *
        cache.geometry.line_size;
    std::copy_n(line_bytes(cache, slot), cache.geometry.line_size,
                ram_.begin() + base);
    cache.dirty[slot] = 0;
  }

  std::size_t acquire(EmittedCache& cache, std::uint32_t address) {
    if (cache.clock == std::numeric_limits<std::uint64_t>::max()) {
      rebase_clock(cache);
    }
    const auto line_number =
        static_cast<std::uint32_t>(address / cache.geometry.line_size);
    const auto set = line_number % cache.geometry.set_count;
    const auto tag =
        static_cast<std::uint32_t>(line_number / cache.geometry.set_count);
    const auto first = set * cache.geometry.way_count;
    std::size_t victim = first;
    std::size_t first_invalid = std::numeric_limits<std::size_t>::max();
    std::uint64_t oldest = std::numeric_limits<std::uint64_t>::max();
    for (std::size_t way = 0; way < cache.geometry.way_count; ++way) {
      const auto slot = first + way;
      if (cache.valid[slot] != 0 && cache.tags[slot] == tag) {
        cache.ages[slot] = ++cache.clock;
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
    const auto base = static_cast<std::size_t>(line_number) *
                      cache.geometry.line_size;
    std::copy_n(ram_.begin() + base, cache.geometry.line_size,
                line_bytes(cache, victim));
    cache.tags[victim] = tag;
    cache.valid[victim] = 1;
    cache.dirty[victim] = 0;
    cache.ages[victim] = ++cache.clock;
    bump(cache, set);
    return victim;
  }

  void populate(psp_emitted_site& site_value, EmittedCache& cache,
                std::uint32_t address, std::size_t slot) {
    const auto line_number =
        static_cast<std::uint32_t>(address / cache.geometry.line_size);
    const auto set = line_number % cache.geometry.set_count;
    site_value.line_bytes = line_bytes(cache, slot);
    site_value.dirty = &cache.dirty[slot];
    site_value.age = &cache.ages[slot];
    site_value.clock = &cache.clock;
    site_value.set_generation = &cache.generations[set];
    site_value.generation = cache.generations[set];
    site_value.line_number = line_number;
    site_value.line_size =
        static_cast<std::uint32_t>(cache.geometry.line_size);
  }

  EmittedCache& cache_for(const psp_emitted_site& site_value) {
    const auto id = site_value.cpu == 0 ? Cpu::Main : Cpu::MediaEngine;
    return site_value.cache_kind == 0 ? data(id) : instruction(id);
  }

  static psp_emitted_result slow_load_callback(
      psp_emitted_context* context, psp_emitted_site* site_value,
      std::uint32_t address, std::uint32_t size, std::uint32_t* value) {
    auto& self = *static_cast<EmittedModel*>(context->opaque);
    if (psp_emitted_context_barrier(context, PSP_EMITTED_BARRIER_SLOW_PATH) !=
        PSP_EMITTED_FAST) {
      return PSP_EMITTED_ERROR;
    }
    if (site_value->owner != context ||
        site_value->owner_cookie != context->owner_cookie ||
        site_value->cpu > 1 ||
        site_value->cache_kind > 1) {
      return PSP_EMITTED_ERROR;
    }
    auto& cache = self.cache_for(*site_value);
    const auto slot = self.acquire(cache, address);
    self.populate(*site_value, cache, address, slot);
    *value = 0;
    const auto offset = address % cache.geometry.line_size;
    for (std::uint32_t index = 0; index < size; ++index) {
      *value |= static_cast<std::uint32_t>(site_value->line_bytes[offset + index])
                << (8 * index);
    }
    ++self.stats_.slow_replays;
    return PSP_EMITTED_REPLAYED;
  }

  static psp_emitted_result slow_store_callback(
      psp_emitted_context* context, psp_emitted_site* site_value,
      std::uint32_t address, std::uint32_t size, std::uint32_t value) {
    auto& self = *static_cast<EmittedModel*>(context->opaque);
    if (psp_emitted_context_barrier(context, PSP_EMITTED_BARRIER_SLOW_PATH) !=
        PSP_EMITTED_FAST) {
      return PSP_EMITTED_ERROR;
    }
    if (site_value->owner != context ||
        site_value->owner_cookie != context->owner_cookie ||
        site_value->cpu > 1 ||
        site_value->cache_kind > 1) {
      return PSP_EMITTED_ERROR;
    }
    auto& cache = self.cache_for(*site_value);
    const auto slot = self.acquire(cache, address);
    self.populate(*site_value, cache, address, slot);
    const auto offset = address % cache.geometry.line_size;
    for (std::uint32_t index = 0; index < size; ++index) {
      site_value->line_bytes[offset + index] =
          static_cast<std::uint8_t>(value >> (8 * index));
    }
    *site_value->dirty = 1;
    ++self.stats_.slow_replays;
    return PSP_EMITTED_REPLAYED;
  }

  std::uint32_t slow_read_crossing(EmittedCache& cache,
                                   std::uint32_t address,
                                   std::uint32_t size) {
    std::uint32_t value = 0;
    for (std::uint32_t index = 0; index < size; ++index) {
      const auto slot = acquire(cache, address + index);
      value |= static_cast<std::uint32_t>(
                   line_bytes(cache, slot)[(address + index) %
                                           cache.geometry.line_size])
               << (8 * index);
    }
    return value;
  }

  void slow_write_crossing(EmittedCache& cache, std::uint32_t address,
                           std::uint32_t value, std::uint32_t size) {
    for (std::uint32_t index = 0; index < size; ++index) {
      const auto slot = acquire(cache, address + index);
      line_bytes(cache, slot)[(address + index) % cache.geometry.line_size] =
          static_cast<std::uint8_t>(value >> (8 * index));
      cache.dirty[slot] = 1;
    }
  }

  std::uint32_t emitted_read(EmittedCache& cache, psp_emitted_site& site_value,
                             std::uint32_t address, std::uint32_t size) {
    std::uint32_t value = 0;
    psp_emitted_result result = PSP_EMITTED_DEOPT;
    if (size == 1) {
      std::uint8_t typed{};
      result = psp_emitted_load_u8(&context_, &site_value, address, &typed);
      value = typed;
    } else if (size == 2) {
      std::uint16_t typed{};
      result = psp_emitted_load_u16(&context_, &site_value, address, &typed);
      value = typed;
    } else if (size == 4) {
      result = psp_emitted_load_u32(&context_, &site_value, address, &value);
    }
    if (result == PSP_EMITTED_DEOPT) {
      ++stats_.line_crossing_deopts;
      ++stats_.slow_replays;
      return slow_read_crossing(cache, address, size);
    }
    if (result == PSP_EMITTED_ERROR) throw std::runtime_error("emitted load failed");
    return value;
  }

  void emitted_write(EmittedCache& cache, psp_emitted_site& site_value,
                     std::uint32_t address, std::uint32_t value,
                     std::uint32_t size) {
    psp_emitted_result result = PSP_EMITTED_DEOPT;
    if (size == 1) {
      result = psp_emitted_store_u8(&context_, &site_value, address,
                                    static_cast<std::uint8_t>(value));
    } else if (size == 2) {
      result = psp_emitted_store_u16(&context_, &site_value, address,
                                     static_cast<std::uint16_t>(value));
    } else if (size == 4) {
      result = psp_emitted_store_u32(&context_, &site_value, address, value);
    }
    if (result == PSP_EMITTED_DEOPT) {
      ++stats_.line_crossing_deopts;
      ++stats_.slow_replays;
      slow_write_crossing(cache, address, value, size);
    } else if (result == PSP_EMITTED_ERROR) {
      throw std::runtime_error("emitted store failed");
    }
  }

  void cache_operation(const Action& action) {
    auto& cache = action.cache_op == CacheOp::IInvalidate
                      ? instruction(action.cpu)
                      : data(action.cpu);
    const auto first_line =
        static_cast<std::uint32_t>(action.address / cache.geometry.line_size);
    const auto last_line = static_cast<std::uint32_t>(
        (action.address + action.size - 1) / cache.geometry.line_size);
    for (std::uint32_t line_number = first_line; line_number <= last_line;
         ++line_number) {
      const auto set = line_number % cache.geometry.set_count;
      const auto tag =
          static_cast<std::uint32_t>(line_number / cache.geometry.set_count);
      const auto first = set * cache.geometry.way_count;
      for (std::size_t way = 0; way < cache.geometry.way_count; ++way) {
        const auto slot = first + way;
        if (cache.valid[slot] == 0 || cache.tags[slot] != tag) continue;
        if (action.cache_op == CacheOp::DWriteback ||
            action.cache_op == CacheOp::DWritebackInvalidate) {
          spill(cache, slot, set);
        }
        if (action.cache_op != CacheOp::DWriteback) {
          cache.valid[slot] = 0;
          cache.dirty[slot] = 0;
          bump(cache, set);
        }
      }
    }
  }

  void drain(EmittedCache& cache) {
    for (std::size_t set = 0; set < cache.geometry.set_count; ++set) {
      for (std::size_t way = 0; way < cache.geometry.way_count; ++way) {
        spill(cache, set * cache.geometry.way_count + way, set);
      }
    }
  }

  void invalidate_all(EmittedCache& cache) {
    for (std::size_t set = 0; set < cache.geometry.set_count; ++set) {
      bool changed = false;
      for (std::size_t way = 0; way < cache.geometry.way_count; ++way) {
        const auto slot = set * cache.geometry.way_count + way;
        changed = changed || cache.valid[slot] != 0;
        cache.valid[slot] = 0;
        cache.dirty[slot] = 0;
      }
      if (changed) bump(cache, set);
    }
  }

  static void append_snapshot(ArchitecturalCacheSnapshot& snapshot,
                              const EmittedCache& cache, Cpu cpu_id,
                              CacheKind kind) {
    for (std::size_t set = 0; set < cache.geometry.set_count; ++set) {
      for (std::size_t way = 0; way < cache.geometry.way_count; ++way) {
        const auto slot = set * cache.geometry.way_count + way;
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
          for (std::size_t peer_way = 0; peer_way < cache.geometry.way_count;
               ++peer_way) {
            const auto peer = set * cache.geometry.way_count + peer_way;
            if (cache.valid[peer] != 0 && cache.ages[peer] < cache.ages[slot]) {
              ++rank;
            }
          }
          entry.replacement_rank = rank;
          const auto* begin =
              cache.bytes.data() + slot * cache.geometry.line_size;
          entry.data.assign(begin, begin + cache.geometry.line_size);
        }
        snapshot.lines.push_back(std::move(entry));
      }
    }
  }
};

}  // namespace

std::unique_ptr<EmittedMemoryModel> make_emitted_model(std::size_t ram_size,
                                                       CacheProfile profile) {
  return std::make_unique<EmittedModel>(ram_size, profile);
}

}  // namespace psp::crucible
