#include "crucible/cache.hpp"

#include <cstdlib>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace pc = psp::crucible;

namespace {

class SnapshotFaultModel final : public pc::MemoryModel {
 public:
  explicit SnapshotFaultModel(std::unique_ptr<pc::MemoryModel> inner)
      : inner_(std::move(inner)) {}

  std::optional<pc::Observation> apply(const pc::Action& value) override {
    return inner_->apply(value);
  }
  const std::vector<std::uint8_t>& physical_ram() const override {
    return inner_->physical_ram();
  }
  pc::ArchitecturalCacheSnapshot architectural_snapshot() const override {
    auto snapshot = inner_->architectural_snapshot();
    for (auto& line : snapshot.lines) {
      if (line.valid && !line.data.empty()) {
        line.data[0] ^= 0x80;
        break;
      }
    }
    return snapshot;
  }
  std::uint64_t drain_and_snapshot() override {
    return inner_->drain_and_snapshot();
  }
  std::string name() const override { return "test-snapshot-fault"; }

 private:
  std::unique_ptr<pc::MemoryModel> inner_;
};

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

pc::Action op(pc::CacheOp cache_op, std::uint32_t address,
              std::uint32_t size = pc::kPspLineSize,
              pc::Cpu cpu = pc::Cpu::Main) {
  auto result = action(pc::ActionKind::CacheOperation, address, 0, size, cpu);
  result.cache_op = cache_op;
  return result;
}

bool same_observation(const std::optional<pc::Observation>& left,
                      const std::optional<pc::Observation>& right) {
  return left.has_value() == right.has_value() &&
         (!left || (left->value == right->value && left->label == right->label));
}

bool check_trace(
    const std::string& name, const std::vector<pc::Action>& trace,
    const std::vector<std::pair<std::size_t, std::uint32_t>>& expected,
    pc::CacheProfile profile = pc::default_cache_profile()) {
  const auto diff = pc::run_differential(trace, pc::kDefaultRamSize, profile);
  if (!diff.matched) {
    std::cerr << "FAIL " << name << ": " << diff.message << '\n';
    return false;
  }
  auto strict = pc::make_strict_model(pc::kDefaultRamSize, profile);
  std::size_t expectation = 0;
  for (std::size_t index = 0; index < trace.size(); ++index) {
    const auto observed = strict->apply(trace[index]);
    if (expectation < expected.size() && expected[expectation].first == index) {
      if (!observed || observed->value != expected[expectation].second) {
        std::cerr << "FAIL " << name << ": expected observation 0x" << std::hex
                  << expected[expectation].second << " at action " << std::dec
                  << index << '\n';
        return false;
      }
      ++expectation;
    }
  }
  if (expectation != expected.size()) {
    std::cerr << "FAIL " << name << ": unvisited expected observation\n";
    return false;
  }
  std::cout << "PASS " << name << " (" << trace.size() << " actions; "
            << diff.message << ")\n";
  return true;
}

bool invalid_profile_rejected(const pc::CacheProfile& profile,
                              std::size_t ram_size) {
  bool strict = false;
  bool candidate = false;
  bool generator = false;
  try {
    (void)pc::make_strict_model(ram_size, profile);
  } catch (const std::invalid_argument&) {
    strict = true;
  }
  try {
    (void)pc::make_candidate_model(ram_size, profile);
  } catch (const std::invalid_argument&) {
    candidate = true;
  }
  try {
    (void)pc::make_random_trace(1, 1, ram_size, profile);
  } catch (const std::invalid_argument&) {
    generator = true;
  }
  return strict && candidate && generator;
}

bool candidate_cross_line_deopt_is_pre_effect() {
  using K = pc::ActionKind;
  auto strict = pc::make_strict_model();
  auto candidate = pc::make_candidate_model();
  constexpr std::uint32_t conflict_stride = 128 * pc::kPspLineSize;

  // Keep two dirty lines in one set so even an LRU-only mutation made before a
  // deopt is observable in the canonical snapshot.
  const std::vector<pc::Action> setup = {
      action(K::CachedWrite, 0x0000, 0x11223344),
      action(K::CachedWrite, conflict_stride, 0x55667788)};
  for (const auto& item : setup) {
    if (!same_observation(strict->apply(item), candidate->apply(item))) {
      std::cerr << "FAIL candidate deopt setup observations differ\n";
      return false;
    }
  }

  const auto before_snapshot = candidate->architectural_snapshot();
  const auto before_ram = candidate->physical_ram();
  const auto before_stats = candidate->candidate_stats();
  const auto crossing_store = action(K::CachedWrite, 0x003e, 0xaabbccdd);
  const auto step = candidate->try_fast(crossing_store);
  const auto after_deopt = candidate->candidate_stats();
  if (step.kind != pc::CandidateStepKind::Deopt || step.observation ||
      !(before_snapshot == candidate->architectural_snapshot()) ||
      before_ram != candidate->physical_ram() ||
      after_deopt.fast_actions != before_stats.fast_actions ||
      after_deopt.ambiguity_deopts != before_stats.ambiguity_deopts + 1 ||
      after_deopt.slow_replays != before_stats.slow_replays) {
    std::cerr << "FAIL candidate crossing store changed state before deopt\n";
    return false;
  }

  bool mismatch_rejected = false;
  try {
    (void)candidate->replay_slow(action(K::CachedWrite, 0x003d, 0xaabbccdd));
  } catch (const std::logic_error&) {
    mismatch_rejected = true;
  }
  const auto after_mismatch = candidate->candidate_stats();
  if (!mismatch_rejected || !(before_snapshot == candidate->architectural_snapshot()) ||
      before_ram != candidate->physical_ram() ||
      after_mismatch.fast_actions != after_deopt.fast_actions ||
      after_mismatch.ambiguity_deopts != after_deopt.ambiguity_deopts ||
      after_mismatch.slow_replays != after_deopt.slow_replays) {
    std::cerr << "FAIL candidate mismatched replay was not rejected cleanly\n";
    return false;
  }
  bool intervening_access_rejected = false;
  try {
    (void)candidate->try_fast(action(K::CachedRead, 0x0080));
  } catch (const std::logic_error&) {
    intervening_access_rejected = true;
  }
  const auto after_intervening_access = candidate->candidate_stats();
  if (!intervening_access_rejected ||
      !(before_snapshot == candidate->architectural_snapshot()) ||
      before_ram != candidate->physical_ram() ||
      after_intervening_access.fast_actions != after_deopt.fast_actions ||
      after_intervening_access.ambiguity_deopts !=
          after_deopt.ambiguity_deopts ||
      after_intervening_access.slow_replays != after_deopt.slow_replays) {
    std::cerr << "FAIL candidate allowed an access while deopt was pending\n";
    return false;
  }
  bool drain_rejected = false;
  try {
    (void)candidate->drain_and_snapshot();
  } catch (const std::logic_error&) {
    drain_rejected = true;
  }
  if (!drain_rejected || !(before_snapshot == candidate->architectural_snapshot()) ||
      before_ram != candidate->physical_ram()) {
    std::cerr << "FAIL candidate drain mutated a pending deopt\n";
    return false;
  }

  const auto expected = strict->apply(crossing_store);
  const auto replayed = candidate->replay_slow(crossing_store);
  const auto after_replay = candidate->candidate_stats();
  if (!same_observation(expected, replayed) ||
      strict->physical_ram() != candidate->physical_ram() ||
      !(strict->architectural_snapshot() == candidate->architectural_snapshot()) ||
      after_replay.slow_replays != after_deopt.slow_replays + 1) {
    std::cerr << "FAIL candidate crossing store replay differs from strict\n";
    return false;
  }
  bool double_replay_rejected = false;
  try {
    (void)candidate->replay_slow(crossing_store);
  } catch (const std::logic_error&) {
    double_replay_rejected = true;
  }
  if (!double_replay_rejected) {
    std::cerr << "FAIL candidate double replay was not rejected\n";
    return false;
  }

  // The exact 60+4/61+4 boundary is the first scalar crossing for a 64-byte
  // line: the first access is fast, while the second must deopt pre-effect.
  const auto same_line_read = action(K::CachedRead, 0x003c, 0, 4);
  const auto fast = candidate->try_fast(same_line_read);
  const auto expected_fast = strict->apply(same_line_read);
  if (fast.kind != pc::CandidateStepKind::Fast ||
      !same_observation(fast.observation, expected_fast)) {
    std::cerr << "FAIL candidate same-line boundary access did not stay fast\n";
    return false;
  }
  const auto boundary_snapshot = candidate->architectural_snapshot();
  const auto crossing_read = action(K::CachedRead, 0x003d, 0, 4);
  const auto crossing = candidate->try_fast(crossing_read);
  if (crossing.kind != pc::CandidateStepKind::Deopt || crossing.observation ||
      !(boundary_snapshot == candidate->architectural_snapshot())) {
    std::cerr << "FAIL candidate crossing read changed cache before deopt\n";
    return false;
  }
  const auto expected_crossing = strict->apply(crossing_read);
  const auto replayed_crossing = candidate->replay_slow(crossing_read);
  if (!same_observation(expected_crossing, replayed_crossing) ||
      strict->physical_ram() != candidate->physical_ram() ||
      !(strict->architectural_snapshot() == candidate->architectural_snapshot())) {
    std::cerr << "FAIL candidate crossing read replay differs from strict\n";
    return false;
  }

  // The normal model entry point performs the same one-deopt/one-replay
  // protocol, so differential traces cannot hide replay behind a test hook.
  const auto wrapper_crossing = action(K::InstructionFetch, 0x007d, 0, 4);
  const auto before_wrapper = candidate->candidate_stats();
  const auto expected_wrapper = strict->apply(wrapper_crossing);
  const auto actual_wrapper = candidate->apply(wrapper_crossing);
  const auto after_wrapper = candidate->candidate_stats();
  if (!same_observation(expected_wrapper, actual_wrapper) ||
      after_wrapper.ambiguity_deopts != before_wrapper.ambiguity_deopts + 1 ||
      after_wrapper.slow_replays != before_wrapper.slow_replays + 1 ||
      strict->physical_ram() != candidate->physical_ram() ||
      !(strict->architectural_snapshot() == candidate->architectural_snapshot())) {
    std::cerr << "FAIL candidate wrapper did not perform one pre-effect replay\n";
    return false;
  }

  std::cout << "PASS candidate crossing deopts are pre-effect and replay once\n";
  return true;
}

}  // namespace

int main() {
  using K = pc::ActionKind;
  using C = pc::CacheOp;
  using P = pc::Cpu;
  bool ok = true;

  ok &= candidate_cross_line_deopt_is_pre_effect();

  const auto profile = pc::default_cache_profile();
  if (profile.main_cpu.line_size != 64 || profile.main_cpu.set_count != 128 ||
      profile.main_cpu.way_count != 2 ||
      profile.main_cpu.line_size * profile.main_cpu.set_count *
              profile.main_cpu.way_count !=
          16 * 1024 ||
      profile.media_engine_geometry_pinned) {
    std::cerr << "FAIL default cache profile\n";
    ok = false;
  } else {
    std::cout << "PASS main geometry is 16KiB/64-byte/128x2 and ME is unpinned\n";
  }

  auto described_device = action(K::DeviceRead, 0x40);
  described_device.agent = pc::Agent::Ge;
  const auto described_op = op(C::DWritebackInvalidate, 0x80);
  if (pc::describe(described_device).find("agent=ge") == std::string::npos ||
      pc::describe(described_op).find("op=d-writeback-invalidate") ==
          std::string::npos) {
    std::cerr << "FAIL trace descriptions omit agent/cache-op identity\n";
    ok = false;
  } else {
    std::cout << "PASS trace descriptions identify device agents and cache ops\n";
  }

  ok &= check_trace(
      "cached write is invisible to DMA until writeback",
      {action(K::CachedWrite, 0x100, 0x44332211),
       action(K::DeviceRead, 0x100), op(C::DWriteback, 0x100),
       action(K::DeviceRead, 0x100)},
      {{1, 0}, {3, 0x44332211}});

  ok &= check_trace(
      "device write remains stale until D invalidate",
      {action(K::UncachedWrite, 0x180, 0x11111111),
       action(K::CachedRead, 0x180),
       action(K::DeviceWrite, 0x180, 0x22222222),
       action(K::CachedRead, 0x180), op(C::DInvalidate, 0x180),
       action(K::CachedRead, 0x180)},
      {{1, 0x11111111}, {3, 0x11111111}, {5, 0x22222222}});

  ok &= check_trace(
      "dirty invalidate discards rather than writing back",
      {action(K::CachedWrite, 0x200, 0xaabbccdd),
       action(K::DeviceWrite, 0x201, 0x11, 1),
       action(K::CachedRead, 0x200), op(C::DInvalidate, 0x200),
       action(K::CachedRead, 0x200), action(K::DeviceRead, 0x200)},
      {{2, 0xaabbccdd}, {4, 0x00001100}, {5, 0x00001100}});

  ok &= check_trace(
      "writeback-invalidate preserves dirty bytes and drops line",
      {action(K::CachedWrite, 0x240, 0x12345678),
       op(C::DWritebackInvalidate, 0x240), action(K::DeviceRead, 0x240),
       action(K::DeviceWrite, 0x240, 0x89abcdef),
       action(K::CachedRead, 0x240)},
      {{2, 0x12345678}, {4, 0x89abcdef}});

  ok &= check_trace(
      "main and ME retain independent stale lines",
      {action(K::CachedRead, 0x300, 0, 4, P::MediaEngine),
       action(K::CachedWrite, 0x300, 0xfeedface, 4, P::Main),
       op(C::DWriteback, 0x300, pc::kPspLineSize, P::Main),
       action(K::CachedRead, 0x300, 0, 4, P::MediaEngine),
       op(C::DInvalidate, 0x300, pc::kPspLineSize, P::MediaEngine),
       action(K::CachedRead, 0x300, 0, 4, P::MediaEngine)},
      {{0, 0}, {3, 0}, {5, 0xfeedface}});

  ok &= check_trace(
      "cached and uncached aliases disagree on the same CPU",
      {action(K::CachedWrite, 0x380, 0x01020304),
       action(K::UncachedRead, 0x380), action(K::CachedRead, 0x380),
       op(C::DWriteback, 0x380), action(K::UncachedRead, 0x380)},
      {{1, 0}, {2, 0x01020304}, {4, 0x01020304}});

  auto ge_read = action(K::DeviceRead, 0x3c0);
  ge_read.agent = pc::Agent::Ge;
  ok &= check_trace(
      "partial-line CPU DMA and GE observations resolve by bytes",
      {action(K::UncachedWrite, 0x3c0, 0xaaaaaaaa),
       action(K::CachedWrite, 0x3c1, 0x11, 1),
       action(K::DeviceWrite, 0x3c2, 0x22, 1), ge_read,
       op(C::DWriteback, 0x3c0), ge_read},
      {{3, 0xaa22aaaa}, {5, 0xaaaa11aa}});

  constexpr std::uint32_t main_conflict_stride = 8 * 1024;
  const std::vector<pc::Action> three_conflicts = {
      action(K::CachedWrite, 0, 0x76543210),
      action(K::CachedWrite, main_conflict_stride, 0x11111111),
      action(K::CachedWrite, 2 * main_conflict_stride, 0x22222222),
      action(K::DeviceRead, 0),
      action(K::DeviceRead, main_conflict_stride),
      action(K::DeviceRead, 2 * main_conflict_stride)};
  ok &= check_trace(
      "prototype 128x2 LRU: exactly one of three dirty 8KiB conflicts evicts",
      three_conflicts, {{3, 0x76543210}, {4, 0}, {5, 0}});
  ok &= check_trace(
      "legacy 64x4 sensitivity: zero of three dirty conflicts evict",
      three_conflicts, {{3, 0}, {4, 0}, {5, 0}},
      pc::legacy_64_set_4_way_profile_for_sensitivity());

  auto independent_me_profile = pc::default_cache_profile();
  independent_me_profile.media_engine =
      pc::legacy_64_set_4_way_profile_for_sensitivity().main_cpu;
  const std::vector<pc::Action> me_three_conflicts = {
      action(K::CachedWrite, 0, 0x2468ace0, 4, P::MediaEngine),
      action(K::CachedRead, main_conflict_stride, 0, 4, P::MediaEngine),
      action(K::CachedRead, 2 * main_conflict_stride, 0, 4, P::MediaEngine),
      action(K::DeviceRead, 0)};
  ok &= check_trace(
      "ME geometry config is independent from pinned main geometry",
      me_three_conflicts, {{1, 0}, {2, 0}, {3, 0}}, independent_me_profile);

  ok &= check_trace(
      "D writeback does not update I-cache without I invalidate",
      {action(K::UncachedWrite, 0x1400, 0x11111111),
       action(K::InstructionFetch, 0x1400),
       action(K::CachedWrite, 0x1400, 0x22222222),
       op(C::DWriteback, 0x1400), action(K::InstructionFetch, 0x1400),
       op(C::IInvalidate, 0x1400), action(K::InstructionFetch, 0x1400)},
      {{1, 0x11111111}, {4, 0x11111111}, {6, 0x22222222}});

  ok &= check_trace(
      "DMA executable landing is stale until I invalidate",
      {action(K::InstructionFetch, 0x1480),
       action(K::DeviceWrite, 0x1480, 0x03e00008),
       action(K::InstructionFetch, 0x1480), op(C::IInvalidate, 0x1480),
       action(K::InstructionFetch, 0x1480)},
      {{0, 0}, {2, 0}, {4, 0x03e00008}});

  ok &= check_trace(
      "unaligned access crossing a 64-byte line",
      {action(K::CachedWrite, 2 * pc::kPspLineSize - 2, 0x78563412),
       op(C::DWriteback, 2 * pc::kPspLineSize - 2, 4),
       action(K::DeviceRead, 2 * pc::kPspLineSize - 2)},
      {{2, 0x78563412}});

  ok &= check_trace(
      "set lookup checks later ways after an invalid-way hole",
      {action(K::CachedWrite, 0x2000, 0x11111111),
       action(K::CachedWrite, 0x2000 + main_conflict_stride, 0xabcdef01),
       action(K::CachedRead, 0x2000), op(C::DInvalidate, 0x2000),
       action(K::CachedRead, 0x2000 + main_conflict_stride)},
      {{2, 0x11111111}, {4, 0xabcdef01}});

  bool strict_rejected_tail = false;
  bool candidate_rejected_tail = false;
  try {
    (void)pc::make_strict_model(pc::kDefaultRamSize - 1);
  } catch (const std::invalid_argument&) {
    strict_rejected_tail = true;
  }
  try {
    (void)pc::make_candidate_model(pc::kDefaultRamSize - 1);
  } catch (const std::invalid_argument&) {
    candidate_rejected_tail = true;
  }
  if (!strict_rejected_tail || !candidate_rejected_tail) {
    std::cerr << "FAIL non-line-aligned RAM was not rejected by both models\n";
    ok = false;
  } else {
    std::cout << "PASS non-line-aligned RAM is rejected by both models\n";
  }

  std::vector<pc::CacheProfile> invalid_profiles;
  auto invalid = pc::default_cache_profile();
  invalid.main_cpu.line_size = 0;
  invalid_profiles.push_back(invalid);
  invalid = pc::default_cache_profile();
  invalid.main_cpu.line_size = 48;
  invalid_profiles.push_back(invalid);
  invalid = pc::default_cache_profile();
  invalid.main_cpu.set_count = 0;
  invalid_profiles.push_back(invalid);
  invalid = pc::default_cache_profile();
  invalid.main_cpu.way_count = 0;
  invalid_profiles.push_back(invalid);
  invalid = pc::default_cache_profile();
  invalid.main_cpu.set_count = std::numeric_limits<std::uint32_t>::max();
  invalid.main_cpu.way_count = std::numeric_limits<std::uint32_t>::max();
  invalid_profiles.push_back(invalid);
  invalid = pc::default_cache_profile();
  invalid.media_engine.line_size = 0;
  invalid_profiles.push_back(invalid);
  invalid = pc::default_cache_profile();
  invalid.media_engine.set_count = std::numeric_limits<std::uint32_t>::max();
  invalid.media_engine.way_count = std::numeric_limits<std::uint32_t>::max();
  invalid_profiles.push_back(invalid);
  for (const auto& bad_profile : invalid_profiles) {
    if (!invalid_profile_rejected(bad_profile, pc::kDefaultRamSize)) {
      std::cerr << "FAIL invalid/extreme geometry was not uniformly rejected\n";
      ok = false;
    }
  }
  if (ok) {
    std::cout << "PASS zero, non-power-of-two, and extreme geometries reject\n";
  }

  const auto oversized_ram =
      static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()) + 1;
  if (!invalid_profile_rejected(pc::default_cache_profile(), oversized_ram)) {
    std::cerr << "FAIL unrepresentable RAM size was not rejected before allocation\n";
    ok = false;
  } else {
    std::cout << "PASS unrepresentable RAM size rejects before allocation\n";
  }

  pc::CacheProfile single_line_profile;
  single_line_profile.main_cpu = {512, 1, 1,
                                  pc::ReplacementPolicy::LeastRecentlyUsed};
  single_line_profile.media_engine = single_line_profile.main_cpu;
  const auto single_line_trace =
      pc::make_random_trace(0x1234, 200, 512, single_line_profile);
  const auto single_line_result = pc::run_differential(
      single_line_trace, 512, single_line_profile);
  if (!single_line_result.matched) {
    std::cerr << "FAIL line-size-equals-RAM property: "
              << single_line_result.message << '\n';
    ok = false;
  } else {
    std::cout << "PASS line-size-equals-RAM random property\n";
  }

  auto differing_me_profile = pc::default_cache_profile();
  differing_me_profile.media_engine = {
      128, 32, 2, pc::ReplacementPolicy::LeastRecentlyUsed};
  const auto differing_me_trace =
      pc::make_random_trace(0x5678, 5000, pc::kDefaultRamSize,
                            differing_me_profile);
  const auto differing_me_result = pc::run_differential(
      differing_me_trace, pc::kDefaultRamSize, differing_me_profile);
  if (!differing_me_result.matched) {
    std::cerr << "FAIL differing-ME geometry random property: "
              << differing_me_result.message << '\n';
    ok = false;
  } else {
    std::cout << "PASS differing-ME-line-size random property\n";
  }

  auto fault_strict = pc::make_strict_model();
  SnapshotFaultModel fault_candidate(pc::make_candidate_model());
  const std::vector<pc::Action> stale_clean_trace = {
      action(K::CachedRead, 0x440)};
  const auto fault_result = pc::run_differential_models(
      stale_clean_trace, *fault_strict, fault_candidate);
  if (fault_result.matched ||
      fault_result.message.find("cache snapshot mismatch") ==
          std::string::npos) {
    std::cerr << "FAIL terminal internal-cache fault was not detected\n";
    ok = false;
  } else {
    std::cout << "PASS terminal stale-clean/internal cache fault is detected\n";
  }

  const std::vector<std::uint64_t> seeds = {
      1ULL, 0x5eedULL, 0xdeadbeefULL, 0xc001d00dULL};
  for (const auto seed : seeds) {
    const auto trace = pc::make_random_trace(seed, 25000);
    const auto result = pc::run_differential(trace);
    if (!result.matched) {
      std::cerr << "FAIL randomized seed " << seed << ": " << result.message
                << '\n';
      ok = false;
    } else if (result.candidate_stats.ambiguity_deopts == 0 ||
               result.candidate_stats.slow_replays !=
                   result.candidate_stats.ambiguity_deopts) {
      std::cerr << "FAIL randomized seed " << seed
                << ": candidate deopt/replay accounting is incomplete\n";
      ok = false;
    } else {
      std::cout << "PASS randomized seed " << seed << " (" << result.message
                << "; deopt=" << result.candidate_stats.ambiguity_deopts
                << ", replay=" << result.candidate_stats.slow_replays
                << ")\n";
    }
  }

  if (!ok) return EXIT_FAILURE;
  std::cout << "All cache crucible tests passed.\n";
  return EXIT_SUCCESS;
}
