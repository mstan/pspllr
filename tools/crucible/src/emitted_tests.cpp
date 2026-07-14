#include "crucible/cache.hpp"
#include "crucible/emitted.h"

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

namespace pc = psp::crucible;

namespace {

pc::Action action(pc::ActionKind kind, std::uint32_t address,
                  std::uint32_t value = 0, std::uint32_t size = 4,
                  pc::Cpu cpu = pc::Cpu::Main) {
  pc::Action result;
  result.kind = kind;
  result.address = address;
  result.value = value;
  result.size = size;
  result.cpu = cpu;
  return result;
}

pc::Action op(pc::CacheOp kind, std::uint32_t address,
              pc::Cpu cpu = pc::Cpu::Main) {
  auto result = action(pc::ActionKind::CacheOperation, address, 0,
                       pc::kPspLineSize, cpu);
  result.cache_op = kind;
  return result;
}

bool partitioned_diff(const std::string& name,
                      const std::vector<pc::Action>& trace,
                      std::size_t seed,
                      pc::CacheProfile profile = pc::default_cache_profile()) {
  auto strict = pc::make_strict_model(pc::kDefaultRamSize, profile);
  auto emitted = pc::make_emitted_model(pc::kDefaultRamSize, profile);
  std::size_t remaining = 0;
  for (std::size_t index = 0; index < trace.size(); ++index) {
    if (remaining == 0) {
      emitted->begin_emitted_block();
      seed = seed * 1664525u + 1013904223u;
      remaining = 1 + seed % 31;
    }
    const auto expected = strict->apply(trace[index]);
    const auto actual = emitted->apply(trace[index]);
    if (expected.has_value() != actual.has_value() ||
        (expected && (expected->value != actual->value ||
                      expected->label != actual->label)) ||
        strict->physical_ram() != emitted->physical_ram()) {
      std::cerr << "FAIL " << name << " at action " << index << ": "
                << pc::describe(trace[index]) << '\n';
      return false;
    }
    --remaining;
  }
  if (!(strict->architectural_snapshot() ==
        emitted->architectural_snapshot())) {
    std::cerr << "FAIL " << name << ": terminal cache snapshot mismatch\n";
    return false;
  }
  std::cout << "PASS " << name << " (fast="
            << emitted->emitted_stats().fast_hits << ", replay="
            << emitted->emitted_stats().slow_replays << ", deopt="
            << emitted->emitted_stats().line_crossing_deopts << ")\n";
  return true;
}

bool direct_guard_probes() {
  using K = pc::ActionKind;
  using C = pc::CacheOp;
  auto model = pc::make_emitted_model();
  auto* context = model->emitted_context();
  auto main_d = model->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  auto main_i =
      model->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Instruction);
  auto me_d =
      model->make_emitted_site(pc::Cpu::MediaEngine, pc::CacheKind::Data);
  std::uint32_t value = 0;

  if (psp_emitted_store_u32(context, &main_d, 0x100, 0x44332211) !=
          PSP_EMITTED_REPLAYED ||
      psp_emitted_load_u32(context, &main_d, 0x100, &value) !=
          PSP_EMITTED_FAST ||
      value != 0x44332211) {
    std::cerr << "FAIL direct same-line slow replay/fast hit\n";
    return false;
  }

  // Filling an unrelated set must not invalidate the cached site.
  (void)model->apply(action(K::CachedRead, 0x140));
  if (psp_emitted_load_u32(context, &main_d, 0x100, &value) !=
      PSP_EMITTED_FAST) {
    std::cerr << "FAIL unrelated-set generation independence\n";
    return false;
  }

  // Writeback changes bytes/dirty state, not the line mapping.
  (void)model->apply(op(C::DWriteback, 0x100));
  if (psp_emitted_load_u32(context, &main_d, 0x100, &value) !=
      PSP_EMITTED_FAST) {
    std::cerr << "FAIL D writeback spuriously changed mapping generation\n";
    return false;
  }

  // Prime independent CPU/cache sites, then mutate the Main D set.
  (void)psp_emitted_load_u32(context, &main_i, 0x100, &value);
  (void)psp_emitted_load_u32(context, &me_d, 0x100, &value);
  (void)model->apply(op(C::DInvalidate, 0x100));
  if (psp_emitted_load_u32(context, &main_i, 0x100, &value) !=
          PSP_EMITTED_FAST ||
      psp_emitted_load_u32(context, &me_d, 0x100, &value) !=
          PSP_EMITTED_FAST ||
      psp_emitted_load_u32(context, &main_d, 0x100, &value) !=
          PSP_EMITTED_REPLAYED) {
    std::cerr << "FAIL CPU/D/I generation independence or invalidate replay\n";
    return false;
  }

  // Conflict fills mutate only this set; an old site cannot survive eviction
  // and same-address refilling (the practical ABA probe).
  constexpr std::uint32_t stride = 128 * pc::kPspLineSize;
  (void)model->apply(action(K::CachedRead, 0x100 + stride));
  (void)model->apply(action(K::CachedRead, 0x100 + 2 * stride));
  if (psp_emitted_load_u32(context, &main_d, 0x100, &value) !=
      PSP_EMITTED_REPLAYED) {
    std::cerr << "FAIL conflict/ABA generation guard\n";
    return false;
  }

  // A crossing store must return before touching either line. The model then
  // performs the backend replay as one architectural action.
  const auto before = model->architectural_snapshot();
  if (psp_emitted_store_u32(context, &main_d, 0x13e, 0xaabbccdd) !=
          PSP_EMITTED_DEOPT ||
      !(before == model->architectural_snapshot())) {
    std::cerr << "FAIL crossing deopt had a partial cache effect\n";
    return false;
  }
  const auto deopts = model->emitted_stats().line_crossing_deopts;
  (void)model->apply(action(K::CachedWrite, 0x13e, 0xaabbccdd));
  if (model->emitted_stats().line_crossing_deopts != deopts + 1) {
    std::cerr << "FAIL crossing backend replay was not accounted\n";
    return false;
  }

  // Invalid ABI state and unsupported scalar widths fail closed.
  psp_emitted_context bad{};
  if (psp_emitted_load_scalar(&bad, &main_d, 0x100, 4, &value) !=
          PSP_EMITTED_ERROR ||
      psp_emitted_load_scalar(context, &main_d, 0x100, 3, &value) !=
          PSP_EMITTED_ERROR) {
    std::cerr << "FAIL invalid accessor state did not fail closed\n";
    return false;
  }

  std::uint64_t poisoned_generation = 0;
  auto poisoned = main_d;
  poisoned.generation = 0;
  poisoned.set_generation = &poisoned_generation;
  if (psp_emitted_site_hits(context, &poisoned, 0x100) != 0 ||
      model->emitted_stats().generation_rejects == 0 ||
      model->emitted_stats().guard_misses == 0) {
    std::cerr << "FAIL poisoned generation or guard counters\n";
    return false;
  }
  auto invalid_identity = model->make_emitted_site(pc::Cpu::Main,
                                                     pc::CacheKind::Data);
  invalid_identity.cpu = 9;
  if (psp_emitted_load_u32(context, &invalid_identity, 0x100, &value) !=
      PSP_EMITTED_ERROR) {
    std::cerr << "FAIL invalid site identity did not fail closed\n";
    return false;
  }
  auto other_model = pc::make_emitted_model();
  if (psp_emitted_load_u32(other_model->emitted_context(), &main_d, 0x100,
                           &value) != PSP_EMITTED_ERROR) {
    std::cerr << "FAIL site was accepted by a foreign runtime context\n";
    return false;
  }

  std::cout << "PASS direct ABI generation/deopt/fail-closed probes\n";
  return true;
}

bool invalid_config_rejected_before_allocation() {
  auto profile = pc::default_cache_profile();
  profile.main_cpu.set_count = std::numeric_limits<std::size_t>::max();
  try {
    (void)pc::make_emitted_model(pc::kDefaultRamSize, profile);
  } catch (const std::invalid_argument&) {
    std::cout << "PASS invalid emitted config rejected before allocation\n";
    return true;
  }
  std::cerr << "FAIL invalid emitted config was accepted\n";
  return false;
}

bool direct_lru_probe() {
  using K = pc::ActionKind;
  constexpr std::uint32_t stride = 128 * pc::kPspLineSize;
  auto strict = pc::make_strict_model();
  auto emitted = pc::make_emitted_model();
  auto* context = emitted->emitted_context();
  auto site_a = emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  auto site_b = emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  auto site_c = emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  std::uint32_t value = 0;

  (void)strict->apply(action(K::CachedWrite, 0, 0x11111111));
  (void)strict->apply(action(K::CachedWrite, stride, 0x22222222));
  (void)strict->apply(action(K::CachedRead, 0));
  (void)strict->apply(action(K::CachedRead, 0));
  (void)strict->apply(action(K::CachedWrite, 2 * stride, 0x33333333));
  if (psp_emitted_store_u32(context, &site_a, 0, 0x11111111) !=
          PSP_EMITTED_REPLAYED ||
      psp_emitted_store_u32(context, &site_b, stride, 0x22222222) !=
          PSP_EMITTED_REPLAYED ||
      psp_emitted_load_u32(context, &site_a, 0, &value) !=
          PSP_EMITTED_REPLAYED ||
      psp_emitted_load_u32(context, &site_a, 0, &value) != PSP_EMITTED_FAST ||
      psp_emitted_store_u32(context, &site_c, 2 * stride, 0x33333333) !=
          PSP_EMITTED_REPLAYED ||
      value != 0x11111111 ||
      !(strict->architectural_snapshot() == emitted->architectural_snapshot())) {
    std::cerr << "FAIL direct multi-site fast hit did not preserve LRU\n";
    return false;
  }
  if (psp_emitted_load_u32(context, &site_a,
                           static_cast<std::uint32_t>(pc::kDefaultRamSize - 2),
                           &value) != PSP_EMITTED_ERROR) {
    std::cerr << "FAIL emitted ABI accepted out-of-range scalar\n";
    return false;
  }
  std::cout << "PASS direct multi-site fast hit updates architectural LRU\n";
  return true;
}

}  // namespace

int main() {
  using K = pc::ActionKind;
  bool ok = direct_guard_probes();
  ok &= invalid_config_rejected_before_allocation();
  ok &= direct_lru_probe();

  // A fast hit on A must refresh LRU so a subsequent third conflict evicts B.
  constexpr std::uint32_t stride = 128 * pc::kPspLineSize;
  ok &= partitioned_diff(
      "inline hit participates in architectural LRU",
      {action(K::CachedWrite, 0, 0x11111111),
       action(K::CachedWrite, stride, 0x22222222),
       action(K::CachedRead, 0), action(K::CachedWrite, 2 * stride, 0x33333333),
       action(K::CachedRead, 0)},
      7);

  const std::vector<pc::Action> crossing = {
      action(K::CachedWrite, 62, 0x78563412), action(K::CachedRead, 62),
      action(K::UncachedRead, 62)};
  ok &= partitioned_diff("crossing backend replay has no partial effect",
                         crossing, 11);

  for (std::uint64_t seed = 1; seed <= 8; ++seed) {
    const auto trace = pc::make_random_trace(seed * 0x9e3779b97f4a7c15ULL,
                                             12500);
    ok &= partitioned_diff("random block partitions seed " +
                               std::to_string(seed),
                            trace, static_cast<std::size_t>(seed * 31337));
  }
  auto differing_geometry = pc::default_cache_profile();
  differing_geometry.main_cpu = {
      32, 8, 2, pc::ReplacementPolicy::LeastRecentlyUsed};
  differing_geometry.media_engine = {
      128, 4, 1, pc::ReplacementPolicy::LeastRecentlyUsed};
  const auto differing_trace = pc::make_random_trace(
      UINT64_C(0x6d6978656467656f), 50000, pc::kDefaultRamSize,
      differing_geometry);
  ok &= partitioned_diff("differing Main/ME geometry", differing_trace, 91,
                         differing_geometry);
  return ok ? 0 : 1;
}
