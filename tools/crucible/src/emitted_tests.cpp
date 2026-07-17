#define PSP_EMITTED_CANONICAL_BACKEND_API 1
#include "crucible/cache.hpp"
#include "crucible/emitted.h"
#include "crucible/emitted_block_workloads.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#define psp_emitted_load_u32 psp_emitted_canonical_load_u32
#define psp_emitted_store_u32 psp_emitted_canonical_store_u32
#define psp_emitted_load_scalar psp_emitted_canonical_load_scalar
#define psp_emitted_store_scalar psp_emitted_canonical_store_scalar

namespace pc = psp::crucible;

namespace {

psp_emitted_result test_block_begin(psp_emitted_context* context,
                                    psp_emitted_block* block) {
  if (!psp_emitted_context_supports_blocks(context) || block == nullptr ||
      *context->active_block_token != 0U ||
      *context->active_block_core != UINT8_MAX ||
      *context->next_block_token == 0U ||
      *context->next_block_token == UINT64_MAX) {
    return PSP_EMITTED_ERROR;
  }
  *block = {};
  block->context = context;
  block->owner_cookie = context->owner_cookie;
  return PSP_EMITTED_FAST;
}

psp_emitted_result test_block_authorize(
    psp_emitted_block* block, const psp_emitted_site* site,
    std::uint32_t address, std::uint32_t size, psp_emitted_lease* lease) {
  psp_emitted_span span{};
  const auto classified = psp_emitted_classify_span(
      block != nullptr ? block->context : nullptr, address, size,
      site != nullptr ? site->line_size : 0U,
      PSP_EMITTED_PRIVILEGE_USER, &span);
  if (classified != PSP_EMITTED_FAST) {
    return classified;
  }
  const auto kind = site != nullptr && site->cache_kind == 1U
                        ? PSP_EMITTED_ACCESS_INSTRUCTION_FETCH
                        : PSP_EMITTED_ACCESS_DATA;
  const auto core = site != nullptr ? site->cpu : UINT8_MAX;
  if (psp_emitted_block_begin(block->context, core, &span, block) !=
      PSP_EMITTED_FAST) {
    return PSP_EMITTED_ERROR;
  }
  return psp_emitted_block_authorize(block, site, &span, kind, lease);
}

#define psp_emitted_block_begin(context, block) \
  test_block_begin((context), (block))
#define psp_emitted_block_authorize(block, site, address, size, lease) \
  test_block_authorize((block), (site), (address), (size), (lease))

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

std::optional<pc::Observation> apply_leased(
    pc::EmittedMemoryModel& model, const pc::Action& action_value,
    std::array<psp_emitted_site, 4>& sites) {
  const bool instruction =
      action_value.kind == pc::ActionKind::InstructionFetch;
  const auto site_index =
      (action_value.cpu == pc::Cpu::MediaEngine ? 2u : 0u) +
      (instruction ? 1u : 0u);
  if (action_value.kind != pc::ActionKind::CachedRead &&
      action_value.kind != pc::ActionKind::CachedWrite && !instruction) {
    return model.apply(action_value);
  }

  auto& site = sites[site_index];
  auto* context = model.emitted_context();
  psp_emitted_block block{};
  psp_emitted_lease lease{};
  psp_emitted_span span{};
  const auto block_core = static_cast<std::uint8_t>(
      action_value.cpu == pc::Cpu::MediaEngine ? 1U : 0U);
  const auto privilege = PSP_EMITTED_PRIVILEGE_USER;
  const auto classified = psp_emitted_classify_span(
      context, action_value.address, action_value.size, site.line_size,
      privilege, &span);
  if (classified == PSP_EMITTED_DEOPT) {
    return model.apply(action_value);
  }
  if (classified != PSP_EMITTED_FAST) {
    throw std::runtime_error("leased random classification failed");
  }
  const auto authorized =
      (psp_emitted_block_begin)(context, block_core, &span, &block);
  if (authorized != PSP_EMITTED_FAST) {
    throw std::runtime_error("leased random block begin failed");
  }
  const auto access_kind = instruction
                               ? PSP_EMITTED_ACCESS_INSTRUCTION_FETCH
                               : PSP_EMITTED_ACCESS_DATA;
  const auto guard =
      (psp_emitted_block_authorize)(&block, &site, &span, access_kind,
                                    &lease);
  if (guard == PSP_EMITTED_ERROR) {
    throw std::runtime_error("leased random authorization failed");
  }

  if (guard == PSP_EMITTED_DEOPT &&
      !psp_emitted_same_line(&site, action_value.address,
                             action_value.size)) {
    return model.apply(action_value);
  }

  psp_emitted_result result = PSP_EMITTED_ERROR;
  std::uint32_t value = 0;
  const bool write = action_value.kind == pc::ActionKind::CachedWrite;
  if (guard == PSP_EMITTED_FAST) {
    if (write) {
      result = psp_emitted_block_store_scalar(
          &block, &lease, action_value.address, action_value.size,
          action_value.value);
    } else {
      result = psp_emitted_block_load_scalar(
          &block, &lease, action_value.address, action_value.size, &value);
    }
    if (result == PSP_EMITTED_FAST) psp_emitted_block_release(&block);
  } else if (write) {
    result = psp_emitted_store_scalar(context, &site, action_value.address,
                                      action_value.size, action_value.value);
  } else {
    result = psp_emitted_load_scalar(context, &site, action_value.address,
                                     action_value.size, &value);
  }
  if (result == PSP_EMITTED_ERROR || result == PSP_EMITTED_DEOPT) {
    throw std::runtime_error("leased random access failed to replay");
  }
  if (write) return std::nullopt;
  return pc::Observation{value, instruction ? "instruction-fetch"
                                            : "cached-read"};
}

bool leased_random_diff(const std::string& name,
                        const std::vector<pc::Action>& trace,
                        pc::CacheProfile profile =
                            pc::default_cache_profile()) {
  auto strict = pc::make_strict_model(pc::kDefaultRamSize, profile);
  auto emitted = pc::make_emitted_model(pc::kDefaultRamSize, profile);
  std::array<psp_emitted_site, 4> sites = {
      emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data),
      emitted->make_emitted_site(pc::Cpu::Main,
                                 pc::CacheKind::Instruction),
      emitted->make_emitted_site(pc::Cpu::MediaEngine,
                                 pc::CacheKind::Data),
      emitted->make_emitted_site(pc::Cpu::MediaEngine,
                                 pc::CacheKind::Instruction)};
  for (std::size_t index = 0; index < trace.size(); ++index) {
    const auto expected = strict->apply(trace[index]);
    const auto actual = apply_leased(*emitted, trace[index], sites);
    if (expected.has_value() != actual.has_value() ||
        (expected && (expected->value != actual->value ||
                      expected->label != actual->label)) ||
        strict->physical_ram() != emitted->physical_ram()) {
      std::cerr << "FAIL " << name << " at action " << index << ": "
                << pc::describe(trace[index]) << '\n';
      return false;
    }
  }
  if (!(strict->architectural_snapshot() ==
        emitted->architectural_snapshot())) {
    std::cerr << "FAIL " << name << ": terminal cache snapshot mismatch\n";
    return false;
  }
  const auto stats = emitted->emitted_stats();
  if (stats.block_entries == 0 || stats.block_authorizations == 0 ||
      stats.block_fast_hits == 0 || stats.block_deopts == 0) {
    std::cerr << "FAIL " << name << ": block paths lacked counter coverage\n";
    return false;
  }
  std::cout << "PASS " << name << " (entries=" << stats.block_entries
            << ", auth=" << stats.block_authorizations
            << ", fast=" << stats.block_fast_hits
            << ", deopt=" << stats.block_deopts << ")\n";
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

bool block_lease_probes() {
  using C = pc::CacheOp;
  using K = pc::ActionKind;
  auto model = pc::make_emitted_model();
  auto* context = model->emitted_context();
  auto site = model->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  psp_emitted_block block{};
  psp_emitted_lease lease{};
  std::uint32_t value = UINT32_C(0xfeedface);

  const auto cold_before = model->architectural_snapshot();
  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_DEOPT ||
      !(cold_before == model->architectural_snapshot()) || block.active != 0) {
    std::cerr << "FAIL cold block authorization was not a pre-effect exit\n";
    return false;
  }

  if (psp_emitted_store_u32(context, &site, 0x100, UINT32_C(0x44332211)) !=
      PSP_EMITTED_REPLAYED) {
    std::cerr << "FAIL block probe could not prime resident site\n";
    return false;
  }
  const auto guards_before = model->emitted_stats().guard_misses;
  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_FAST ||
      psp_emitted_block_load_u32(&block, &lease, 0x100, &value) !=
          PSP_EMITTED_FAST ||
      psp_emitted_lease_load_u32(&lease, 0, &value) != PSP_EMITTED_FAST ||
      value != UINT32_C(0x44332211) ||
      model->emitted_stats().guard_misses != guards_before) {
    std::cerr << "FAIL authorized block hit repeated the full guard or diverged\n";
    return false;
  }
  psp_emitted_block_release(&block);
  if (psp_emitted_block_load_u32(&block, &lease, 0x100, &value) !=
      PSP_EMITTED_ERROR) {
    std::cerr << "FAIL lease remained usable after block release\n";
    return false;
  }

  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_FAST ||
      psp_emitted_lease_load_u32(&lease, 0, nullptr) != PSP_EMITTED_ERROR ||
      psp_emitted_block_exit(&block, PSP_EMITTED_ERROR) !=
          PSP_EMITTED_ERROR ||
      *context->active_block_token != 0) {
    std::cerr << "FAIL dominated null output was treated as replayable\n";
    return false;
  }
  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_FAST ||
      psp_emitted_lease_store_scalar(&lease, 0, 3,
                                     UINT32_C(0x44332211)) !=
          PSP_EMITTED_ERROR ||
      psp_emitted_block_exit(&block, PSP_EMITTED_ERROR) !=
          PSP_EMITTED_ERROR ||
      *context->active_block_token != 0) {
    std::cerr << "FAIL dominated invalid scalar size was replayable\n";
    return false;
  }
  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_FAST ||
      psp_emitted_block_load_u32(&block, &lease, 0x104, &value) !=
          PSP_EMITTED_DEOPT ||
      *context->active_block_token != 0) {
    std::cerr << "FAIL guarded access escaped its authorized span\n";
    return false;
  }
  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_FAST ||
      psp_emitted_lease_load_u32(&lease, 1, &value) != PSP_EMITTED_DEOPT ||
      psp_emitted_block_exit(&block, PSP_EMITTED_DEOPT) !=
          PSP_EMITTED_DEOPT ||
      *context->active_block_token != 0) {
    std::cerr << "FAIL dominated span miss was not a terminal deopt\n";
    return false;
  }

  const auto generation_before_writeback = site.generation;
  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL writeback barrier setup\n";
    return false;
  }
  (void)model->apply(op(C::DWriteback, 0x100));
  const auto after_writeback = model->architectural_snapshot();
  if (psp_emitted_block_load_u32(&block, &lease, 0x100, &value) !=
          PSP_EMITTED_DEOPT ||
      !(after_writeback == model->architectural_snapshot()) ||
      site.generation != generation_before_writeback) {
    std::cerr << "FAIL D writeback did not act as a nonmapping block barrier\n";
    return false;
  }
  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL unchanged site did not reauthorize after D writeback\n";
    return false;
  }
  psp_emitted_block_release(&block);

  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL invalidate barrier setup\n";
    return false;
  }
  (void)model->apply(op(C::DInvalidate, 0x100));
  if (psp_emitted_block_load_u32(&block, &lease, 0x100, &value) !=
      PSP_EMITTED_DEOPT) {
    std::cerr << "FAIL invalidate did not revoke active block\n";
    return false;
  }
  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "FAIL stale generation reauthorized after invalidate\n";
    return false;
  }

  (void)model->apply(action(K::CachedRead, 0x100));
  site = model->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  if (psp_emitted_load_u32(context, &site, 0x100, &value) !=
      PSP_EMITTED_REPLAYED) {
    std::cerr << "FAIL line/crossing setup\n";
    return false;
  }
  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL line-change block authorization\n";
    return false;
  }
  const auto line_before = model->architectural_snapshot();
  if (psp_emitted_block_store_u32(&block, &lease, 0x13e,
                                  UINT32_C(0xaabbccdd)) !=
          PSP_EMITTED_DEOPT ||
      !(line_before == model->architectural_snapshot())) {
    std::cerr << "FAIL crossing leased store had a partial effect\n";
    return false;
  }

  *site.clock = std::numeric_limits<std::uint64_t>::max();
  value = UINT32_C(0xfeedface);
  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_FAST ||
      psp_emitted_block_load_u32(&block, &lease, 0x100, &value) !=
          PSP_EMITTED_DEOPT ||
      value != UINT32_C(0xfeedface) ||
      psp_emitted_load_u32(context, &site, 0x100, &value) !=
          PSP_EMITTED_REPLAYED ||
      *site.clock == std::numeric_limits<std::uint64_t>::max()) {
    std::cerr << "FAIL clock rollover did not exit/rebase/replay safely\n";
    return false;
  }

  psp_emitted_block first{};
  psp_emitted_block nested{};
  psp_emitted_span nested_span{};
  if (psp_emitted_classify_span(context, 0x100U, 4U, site.line_size,
                                PSP_EMITTED_PRIVILEGE_USER, &nested_span) !=
          PSP_EMITTED_FAST ||
      (psp_emitted_block_begin)(context, 0U, &nested_span, &first) !=
          PSP_EMITTED_FAST ||
      (psp_emitted_block_begin)(context, 0U, &nested_span, &nested) !=
          PSP_EMITTED_ERROR ||
      (psp_emitted_block_authorize)(&first, &site, &nested_span,
                                    PSP_EMITTED_ACCESS_DATA, &lease) !=
          PSP_EMITTED_ERROR) {
    std::cerr << "FAIL nested begin did not revoke the original lease\n";
    return false;
  }

  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site, 0x100, 4, &lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL forged-token setup\n";
    return false;
  }
  auto forged = block;
  ++forged.token;
  if (psp_emitted_block_load_u32(&forged, &lease, 0x100, &value) !=
          PSP_EMITTED_ERROR ||
      psp_emitted_block_load_u32(&block, &lease, 0x100, &value) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "FAIL forged token did not revoke the real active lease\n";
    return false;
  }

  auto foreign = pc::make_emitted_model();
  auto foreign_site =
      foreign->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &foreign_site, 0x100, 4, &lease) !=
          PSP_EMITTED_ERROR) {
    std::cerr << "FAIL foreign site was authorized by block context\n";
    return false;
  }

  auto poisoned_model = pc::make_emitted_model();
  auto* poisoned_context = poisoned_model->emitted_context();
  *poisoned_context->next_block_token =
      std::numeric_limits<std::uint64_t>::max();
  psp_emitted_block poisoned_block{};
  if (psp_emitted_block_begin(poisoned_context, &poisoned_block) !=
          PSP_EMITTED_ERROR ||
      psp_emitted_block_begin(poisoned_context, &poisoned_block) !=
          PSP_EMITTED_ERROR ||
      *poisoned_context->active_block_token != 0) {
    std::cerr << "FAIL exhausted block token did not remain fail closed\n";
    return false;
  }

  const auto stats = model->emitted_stats();
  if (stats.block_entries < 8 || stats.block_authorizations < 4 ||
      stats.block_fast_hits == 0 || stats.block_deopts < 5 ||
      stats.block_revocations < 3) {
    std::cerr << "FAIL block lease counters did not cover required paths\n";
    return false;
  }
  std::cout << "PASS block lease authorization/revocation/pre-effect probes\n";
  return true;
}

bool reasoned_barrier_matrix() {
  using B = psp_emitted_barrier_reason;
  using C = pc::CacheOp;
  using K = pc::ActionKind;
  auto model = pc::make_emitted_model();
  auto* context = model->emitted_context();
  auto site = model->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  std::uint32_t value = 0U;
  if (!psp_emitted_context_supports_barriers(context) ||
      psp_emitted_store_u32(context, &site, 0x100U,
                            UINT32_C(0x44332211)) != PSP_EMITTED_REPLAYED) {
    std::cerr << "FAIL reasoned barrier setup\n";
    return false;
  }

  constexpr std::array<B, PSP_EMITTED_BARRIER_REASON_COUNT> kReasons = {
      PSP_EMITTED_BARRIER_DISPATCHER_EXIT,
      PSP_EMITTED_BARRIER_GUEST_CALL,
      PSP_EMITTED_BARRIER_SCHEDULED_EVENT,
      PSP_EMITTED_BARRIER_INTERRUPT_ADMISSION,
      PSP_EMITTED_BARRIER_CACHE_OPERATION,
      PSP_EMITTED_BARRIER_MAPPING_MUTATION,
      PSP_EMITTED_BARRIER_DEVICE_ACTION,
      PSP_EMITTED_BARRIER_CORE_HANDOFF,
      PSP_EMITTED_BARRIER_SLOW_PATH};
  for (const auto reason : kReasons) {
    psp_emitted_block block{};
    psp_emitted_lease lease{};
    const auto count_before = context->barrier_reason_counts[reason];
    const auto revocations_before = model->emitted_stats().block_revocations;
    if (psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
        psp_emitted_block_authorize(&block, &site, 0x100U, 4U, &lease) !=
            PSP_EMITTED_FAST ||
        psp_emitted_block_barrier(&block, reason) != PSP_EMITTED_FAST ||
        *context->active_block_token != 0U ||
        context->barrier_reason_counts[reason] != count_before + 1U ||
        model->emitted_stats().block_revocations != revocations_before + 1U ||
        psp_emitted_block_load_u32(&block, &lease, 0x100U, &value) !=
            PSP_EMITTED_ERROR) {
      std::cerr << "FAIL reasoned barrier did not terminally end reason "
                << static_cast<unsigned>(reason) << '\n';
      return false;
    }
    const auto duplicate_count = context->barrier_reason_counts[reason];
    if (psp_emitted_block_barrier(&block, reason) != PSP_EMITTED_ERROR ||
        context->barrier_reason_counts[reason] != duplicate_count ||
        *context->active_block_token != 0U) {
      std::cerr << "FAIL duplicate block barrier was not fail closed\n";
      return false;
    }
  }

  const auto split_guest_before =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_GUEST_CALL];
  const auto split = psp_emitted_run_lease_guest_call_split_2(
      context, &site, 0x100U, UINT32_C(0x13579bdf));
  if (split.terminal_result != PSP_EMITTED_FAST || split.accesses != 2U ||
      split.fast != 2U || split.block_entries != 2U ||
      split.authorizations != 2U || split.deopts != 0U ||
      split.errors != 0U || *context->active_block_token != 0U ||
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_GUEST_CALL] !=
          split_guest_before + 1U) {
    std::cerr << "FAIL fixed generated C fell through or omitted split authorization\n";
    return false;
  }

  psp_emitted_block live{};
  psp_emitted_lease live_lease{};
  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL malformed barrier ownership setup\n";
    return false;
  }
  auto forged = live;
  ++forged.token;
  const auto forged_count =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_GUEST_CALL];
  if (psp_emitted_block_barrier(&forged, PSP_EMITTED_BARRIER_GUEST_CALL) !=
          PSP_EMITTED_ERROR ||
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_GUEST_CALL] !=
          forged_count ||
      *context->active_block_token != 0U ||
      psp_emitted_block_load_u32(&live, &live_lease, 0x100U, &value) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "FAIL forged barrier ownership did not revoke without attribution\n";
    return false;
  }

  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL copied context barrier setup\n";
    return false;
  }
  auto copied_context = *context;
  const auto malformed_count =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_MAPPING_MUTATION];
  if (psp_emitted_context_barrier(
          &copied_context, PSP_EMITTED_BARRIER_MAPPING_MUTATION) !=
          PSP_EMITTED_ERROR ||
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_MAPPING_MUTATION] !=
          malformed_count ||
      *context->active_block_token != 0U ||
      psp_emitted_block_load_u32(&live, &live_lease, 0x100U, &value) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "FAIL copied barrier context retained an active lease\n";
    return false;
  }

  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL invalid reason barrier setup\n";
    return false;
  }
  const auto counts_before_invalid = std::array<std::uint64_t,
                                                PSP_EMITTED_BARRIER_REASON_COUNT>{
      context->barrier_reason_counts[0], context->barrier_reason_counts[1],
      context->barrier_reason_counts[2], context->barrier_reason_counts[3],
      context->barrier_reason_counts[4], context->barrier_reason_counts[5],
      context->barrier_reason_counts[6], context->barrier_reason_counts[7],
      context->barrier_reason_counts[8]};
  if (psp_emitted_context_barrier(
          context, static_cast<B>(PSP_EMITTED_BARRIER_REASON_COUNT)) !=
          PSP_EMITTED_ERROR ||
      *context->active_block_token != 0U ||
      !std::equal(counts_before_invalid.begin(), counts_before_invalid.end(),
                  context->barrier_reason_counts)) {
    std::cerr << "FAIL invalid barrier reason mutated attribution or stayed live\n";
    return false;
  }

  const auto physical_before_reject = model->physical_ram();
  const auto device_before =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_DEVICE_ACTION];
  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL rejected device barrier setup\n";
    return false;
  }
  bool device_rejected = false;
  try {
    (void)model->apply(
        action(K::DeviceWrite, static_cast<std::uint32_t>(pc::kDefaultRamSize),
               UINT32_C(0xaabbccdd)));
  } catch (const std::out_of_range&) {
    device_rejected = true;
  }
  if (!device_rejected || model->physical_ram() != physical_before_reject ||
      *context->active_block_token != 0U ||
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_DEVICE_ACTION] !=
          device_before + 1U ||
      psp_emitted_block_load_u32(&live, &live_lease, 0x100U, &value) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "FAIL rejected device action crossed its pre-effect barrier\n";
    return false;
  }

  const auto generation_before_writeback = site.generation;
  const auto cache_before =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CACHE_OPERATION];
  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL reasoned writeback setup\n";
    return false;
  }
  (void)model->apply(op(C::DWriteback, 0x100U));
  if (*context->active_block_token != 0U ||
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CACHE_OPERATION] !=
          cache_before + 1U ||
      site.generation != generation_before_writeback ||
      psp_emitted_block_load_u32(&live, &live_lease, 0x100U, &value) !=
          PSP_EMITTED_DEOPT ||
      psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL writeback barrier changed mapping or could not reauthorize\n";
    return false;
  }
  const auto cache_before_invalidate =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CACHE_OPERATION];
  (void)model->apply(op(C::DInvalidate, 0x100U));
  psp_emitted_block probe{};
  if (*context->active_block_token != 0U ||
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CACHE_OPERATION] !=
          cache_before_invalidate + 1U ||
      psp_emitted_block_begin(context, &probe) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&probe, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "FAIL invalidate barrier retained stale authorization\n";
    return false;
  }

  site = model->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  if (psp_emitted_load_u32(context, &site, 0x100U, &value) !=
      PSP_EMITTED_REPLAYED) {
    std::cerr << "FAIL core-handoff barrier setup fill\n";
    return false;
  }
  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL core-handoff barrier setup\n";
    return false;
  }
  const auto handoff_before =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CORE_HANDOFF];
  bool handoff_rejected = false;
  try {
    (void)model->apply(action(
        K::CachedRead, static_cast<std::uint32_t>(pc::kDefaultRamSize), 0U, 4U,
        pc::Cpu::MediaEngine));
  } catch (const std::out_of_range&) {
    handoff_rejected = true;
  }
  if (!handoff_rejected || *context->active_block_token != 0U ||
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CORE_HANDOFF] !=
          handoff_before + 1U ||
      psp_emitted_block_load_u32(&live, &live_lease, 0x100U, &value) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "FAIL rejected core handoff crossed its pre-effect barrier\n";
    return false;
  }

  const auto same_core_before =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CORE_HANDOFF];
  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL same-core barrier setup\n";
    return false;
  }
  try {
    (void)model->apply(action(
        K::CachedRead, static_cast<std::uint32_t>(pc::kDefaultRamSize), 0U, 4U,
        pc::Cpu::Main));
  } catch (const std::out_of_range&) {
  }
  if (context->barrier_reason_counts[PSP_EMITTED_BARRIER_CORE_HANDOFF] !=
          same_core_before ||
      *context->active_block_token != 0U) {
    std::cerr << "FAIL same-core boundary emitted a false handoff\n";
    return false;
  }

  auto me_site =
      model->make_emitted_site(pc::Cpu::MediaEngine, pc::CacheKind::Data);
  if (psp_emitted_load_u32(context, &me_site, 0x180U, &value) !=
      PSP_EMITTED_REPLAYED) {
    std::cerr << "FAIL ME handoff setup fill\n";
    return false;
  }
  const auto me_same_before =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CORE_HANDOFF];
  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &me_site, 0x180U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL ME same-core barrier setup\n";
    return false;
  }
  try {
    (void)model->apply(action(
        K::CachedRead, static_cast<std::uint32_t>(pc::kDefaultRamSize), 0U, 4U,
        pc::Cpu::MediaEngine));
  } catch (const std::out_of_range&) {
  }
  if (context->barrier_reason_counts[PSP_EMITTED_BARRIER_CORE_HANDOFF] !=
          me_same_before ||
      *context->active_block_token != 0U) {
    std::cerr << "FAIL ME-to-ME boundary emitted a false handoff\n";
    return false;
  }

  const auto reverse_before =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CORE_HANDOFF];
  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &me_site, 0x180U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL reverse handoff barrier setup\n";
    return false;
  }
  try {
    (void)model->apply(action(
        K::CachedRead, static_cast<std::uint32_t>(pc::kDefaultRamSize), 0U, 4U,
        pc::Cpu::Main));
  } catch (const std::out_of_range&) {
  }
  if (context->barrier_reason_counts[PSP_EMITTED_BARRIER_CORE_HANDOFF] !=
          reverse_before + 1U ||
      *context->active_block_token != 0U) {
    std::cerr << "FAIL ME-to-Main handoff was not attributed exactly once\n";
    return false;
  }

  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL ME cache barrier setup\n";
    return false;
  }
  const auto me_handoff_before =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CORE_HANDOFF];
  const auto me_cache_before =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CACHE_OPERATION];
  (void)model->apply(op(C::DWriteback, 0x200U, pc::Cpu::MediaEngine));
  if (*context->active_block_token != 0U ||
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CORE_HANDOFF] !=
          me_handoff_before + 1U ||
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_CACHE_OPERATION] !=
          me_cache_before + 1U ||
      psp_emitted_block_load_u32(&live, &live_lease, 0x100U, &value) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "FAIL ME cache operation omitted handoff or cache barrier\n";
    return false;
  }

  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL slow-path action barrier setup\n";
    return false;
  }
  const auto slow_before =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_SLOW_PATH];
  bool slow_rejected = false;
  try {
    (void)model->apply(
        action(K::UncachedRead,
               static_cast<std::uint32_t>(pc::kDefaultRamSize)));
  } catch (const std::out_of_range&) {
    slow_rejected = true;
  }
  if (!slow_rejected || *context->active_block_token != 0U ||
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_SLOW_PATH] !=
          slow_before + 1U ||
      psp_emitted_block_load_u32(&live, &live_lease, 0x100U, &value) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "FAIL uncached slow path crossed its pre-effect barrier\n";
    return false;
  }

  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL dispatcher action barrier setup\n";
    return false;
  }
  const auto dispatcher_before =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_DISPATCHER_EXIT];
  bool dispatcher_rejected = false;
  try {
    (void)model->apply(
        action(K::CachedRead,
               static_cast<std::uint32_t>(pc::kDefaultRamSize)));
  } catch (const std::out_of_range&) {
    dispatcher_rejected = true;
  }
  if (!dispatcher_rejected || *context->active_block_token != 0U ||
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_DISPATCHER_EXIT] !=
          dispatcher_before + 1U ||
      psp_emitted_block_load_u32(&live, &live_lease, 0x100U, &value) !=
          PSP_EMITTED_DEOPT) {
    std::cerr << "FAIL dispatcher action crossed its pre-effect barrier\n";
    return false;
  }

  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL saturated barrier counter setup\n";
    return false;
  }
  auto& saturated =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_MAPPING_MUTATION];
  const auto saved_mapping_count = saturated;
  saturated = std::numeric_limits<std::uint64_t>::max();
  const bool saturation_rejected =
      psp_emitted_context_barrier(
          context, PSP_EMITTED_BARRIER_MAPPING_MUTATION) == PSP_EMITTED_ERROR &&
      *context->active_block_token == 0U &&
      saturated == std::numeric_limits<std::uint64_t>::max() &&
      psp_emitted_block_load_u32(&live, &live_lease, 0x100U, &value) ==
          PSP_EMITTED_DEOPT;
  saturated = saved_mapping_count;
  if (!saturation_rejected) {
    std::cerr << "FAIL saturated barrier counter wrapped or retained lease\n";
    return false;
  }

  if (psp_emitted_block_begin(context, &live) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&live, &site, 0x100U, 4U, &live_lease) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL saturated revocation setup\n";
    return false;
  }
  const auto saved_revocations = *context->block_revocations;
  const auto guest_before_saturated_revoke =
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_GUEST_CALL];
  *context->block_revocations = std::numeric_limits<std::uint64_t>::max();
  const bool revocation_saturated =
      psp_emitted_context_barrier(context,
                                  PSP_EMITTED_BARRIER_GUEST_CALL) ==
          PSP_EMITTED_ERROR &&
      *context->active_block_token == 0U &&
      *context->active_block_core == UINT8_MAX &&
      *context->block_revocations ==
          std::numeric_limits<std::uint64_t>::max() &&
      context->barrier_reason_counts[PSP_EMITTED_BARRIER_GUEST_CALL] ==
          guest_before_saturated_revoke;
  *context->block_revocations = saved_revocations;
  if (!revocation_saturated) {
    std::cerr << "FAIL saturated revocation counter wrapped or admitted effects\n";
    return false;
  }

  for (auto* metric : {context->block_entries, context->block_authorizations,
                       context->block_fast_hits, context->block_deopts,
                       context->fast_hits, context->guard_misses,
                       context->generation_rejects}) {
    const auto saved = *metric;
    *metric = std::numeric_limits<std::uint64_t>::max();
    psp_emitted_increment_metric(metric);
    if (*metric != std::numeric_limits<std::uint64_t>::max()) {
      std::cerr << "FAIL diagnostic metric wrapped at saturation\n";
      return false;
    }
    *metric = saved;
  }

  std::cout << "PASS explicit barrier reasons, ownership, atomic rejection, "
               "and cache distinctions\n";
  return true;
}

bool block_lru_probe() {
  using K = pc::ActionKind;
  constexpr std::uint32_t stride = 128 * pc::kPspLineSize;
  auto strict = pc::make_strict_model();
  auto emitted = pc::make_emitted_model();
  auto* context = emitted->emitted_context();
  auto site_a = emitted->make_emitted_site(pc::Cpu::Main,
                                            pc::CacheKind::Data);
  auto site_b = emitted->make_emitted_site(pc::Cpu::Main,
                                            pc::CacheKind::Data);
  psp_emitted_block block{};
  psp_emitted_lease lease_a{};
  psp_emitted_lease lease_b{};
  psp_emitted_span span_a{};
  psp_emitted_span span_b{};
  std::uint32_t value = 0;

  (void)strict->apply(action(K::CachedWrite, 0, UINT32_C(0x11111111)));
  (void)strict->apply(
      action(K::CachedWrite, stride, UINT32_C(0x22222222)));
  (void)strict->apply(action(K::CachedRead, 0));
  (void)strict->apply(action(K::CachedRead, 0));
  (void)strict->apply(action(K::CachedRead, stride));
  (void)strict->apply(action(K::CachedRead, 0));
  (void)strict->apply(
      action(K::CachedWrite, 2 * stride, UINT32_C(0x33333333)));

  if (psp_emitted_store_u32(context, &site_a, 0, UINT32_C(0x11111111)) !=
          PSP_EMITTED_REPLAYED ||
      psp_emitted_store_u32(context, &site_b, stride,
                            UINT32_C(0x22222222)) != PSP_EMITTED_REPLAYED ||
      psp_emitted_load_u32(context, &site_a, 0, &value) !=
          PSP_EMITTED_REPLAYED ||
      psp_emitted_classify_span(context, 0U, 4U, site_a.line_size,
                                PSP_EMITTED_PRIVILEGE_USER, &span_a) !=
          PSP_EMITTED_FAST ||
      psp_emitted_classify_span(context, stride, 4U, site_b.line_size,
                                PSP_EMITTED_PRIVILEGE_USER, &span_b) !=
          PSP_EMITTED_FAST ||
      (psp_emitted_block_begin)(context, 0U, &span_a, &block) !=
          PSP_EMITTED_FAST ||
      (psp_emitted_block_authorize)(
          &block, &site_a, &span_a, PSP_EMITTED_ACCESS_DATA, &lease_a) !=
          PSP_EMITTED_FAST ||
      (psp_emitted_block_authorize)(
          &block, &site_b, &span_b, PSP_EMITTED_ACCESS_DATA, &lease_b) !=
          PSP_EMITTED_FAST ||
      psp_emitted_block_load_u32(&block, &lease_a, 0, &value) !=
          PSP_EMITTED_FAST ||
      psp_emitted_block_load_u32(&block, &lease_b, stride, &value) !=
          PSP_EMITTED_FAST ||
      psp_emitted_block_load_u32(&block, &lease_a, 0, &value) !=
          PSP_EMITTED_FAST) {
    std::cerr << "FAIL same-set multi-lease LRU setup/access sequence\n";
    return false;
  }
  psp_emitted_block_release(&block);
  (void)emitted->apply(
      action(K::CachedWrite, 2 * stride, UINT32_C(0x33333333)));
  if (!(strict->architectural_snapshot() ==
        emitted->architectural_snapshot()) ||
      strict->physical_ram() != emitted->physical_ram()) {
    std::cerr << "FAIL leased hits did not preserve exact same-set LRU\n";
    return false;
  }
  std::cout << "PASS same-set multi-lease hits preserve architectural LRU\n";
  return true;
}

bool hybrid_fixed_shape_probe() {
  using K = pc::ActionKind;
  constexpr std::uint32_t base = UINT32_C(0x10000);
  constexpr std::uint32_t seed = UINT32_C(0x13579bdf);
  constexpr std::array<std::uint32_t, 8> salts = {
      UINT32_C(0x9e3779b9), UINT32_C(0x3c6ef372),
      UINT32_C(0xdaa66d2b), UINT32_C(0x78dde6e4),
      UINT32_C(0x1715609d), UINT32_C(0xb54cda56),
      UINT32_C(0x5384540f), UINT32_C(0xf1bbcdc8)};
  for (const std::size_t access_count : {std::size_t{1}, std::size_t{4},
                                         std::size_t{16}}) {
    auto strict = pc::make_strict_model();
    auto emitted = pc::make_emitted_model();
    std::array<psp_emitted_site, 16> sites{};
    sites[0] =
        emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
    (void)strict->apply(action(K::CachedRead, base));
    std::uint32_t warm_value = 0;
    if (psp_emitted_load_u32(emitted->emitted_context(), &sites[0], base,
                             &warm_value) != PSP_EMITTED_REPLAYED) {
      std::cerr << "FAIL hybrid fixed-shape warmup N=" << access_count
                << '\n';
      return false;
    }
    for (std::size_t index = 0; index < access_count; ++index) {
      const auto pair = index / 2;
      const auto address_value =
          base + static_cast<std::uint32_t>(pair * 8);
      if (access_count == 1 || (index & 1u) == 0) {
        (void)strict->apply(
            action(K::CachedWrite, address_value, seed ^ salts[pair]));
      } else {
        (void)strict->apply(action(K::CachedRead, address_value));
      }
    }
    psp_emitted_block_workload_report report{};
    if (access_count == 1) {
      report = psp_emitted_run_hybrid_block_1(
          emitted->emitted_context(), sites.data(), base, seed);
    } else if (access_count == 4) {
      report = psp_emitted_run_hybrid_block_4(
          emitted->emitted_context(), sites.data(), base, seed);
    } else {
      report = psp_emitted_run_hybrid_block_16(
          emitted->emitted_context(), sites.data(), base, seed);
    }
    const bool expects_lease = access_count > 1;
    const auto stats = emitted->emitted_stats();
    if (report.accesses != access_count || report.fast != access_count ||
        report.replayed != 0 || report.deopts != 0 || report.errors != 0 ||
        report.block_entries != (expects_lease ? 1u : 0u) ||
        report.authorizations != (expects_lease ? 1u : 0u) ||
        stats.block_fast_hits != (expects_lease ? access_count : 0u) ||
        strict->physical_ram() != emitted->physical_ram() ||
        !(strict->architectural_snapshot() ==
          emitted->architectural_snapshot())) {
      std::cerr << "FAIL hybrid fixed-shape selection/state N="
                << access_count << '\n';
      return false;
    }
  }
  std::cout << "PASS hybrid fixed shapes select site/lease and preserve exact "
               "state\n";
  return true;
}

}  // namespace

int main() {
  using K = pc::ActionKind;
  bool ok = direct_guard_probes();
  ok &= invalid_config_rejected_before_allocation();
  ok &= direct_lru_probe();
  ok &= block_lease_probes();
  ok &= reasoned_barrier_matrix();
  ok &= block_lru_probe();
  ok &= hybrid_fixed_shape_probe();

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
  for (std::uint64_t seed = 1; seed <= 4; ++seed) {
    auto trace = pc::make_random_trace(
        seed * UINT64_C(0xd1b54a32d192ed03), 10000);
    trace.insert(trace.begin(),
                 {action(K::CachedWrite, 0x400, UINT32_C(0x12345678)),
                  action(K::CachedRead, 0x400),
                  action(K::CachedRead, 0x400)});
    ok &= leased_random_diff("leased random seed " + std::to_string(seed),
                             trace);
  }
  return ok ? 0 : 1;
}
