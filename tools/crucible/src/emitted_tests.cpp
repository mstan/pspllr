#include "crucible/cache.hpp"
#include "crucible/emitted.h"
#include "crucible/emitted_block_workloads.h"

#include <array>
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
  const auto authorized = psp_emitted_block_begin(context, &block);
  if (authorized != PSP_EMITTED_FAST) {
    throw std::runtime_error("leased random block begin failed");
  }
  const auto guard = psp_emitted_block_authorize(
      &block, &site, action_value.address, action_value.size, &lease);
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
  if (psp_emitted_block_begin(context, &first) != PSP_EMITTED_FAST ||
      psp_emitted_block_begin(context, &nested) != PSP_EMITTED_ERROR ||
      psp_emitted_block_authorize(&first, &site, 0x100, 4, &lease) !=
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
      psp_emitted_block_begin(context, &block) != PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site_a, 0, 4, &lease_a) !=
          PSP_EMITTED_FAST ||
      psp_emitted_block_authorize(&block, &site_b, stride, 4, &lease_b) !=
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
