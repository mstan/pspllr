#define PSP_EMITTED_CANONICAL_BACKEND_API 1
#include "crucible/cache.hpp"
#include "crucible/emitted_block_workloads.h"

#define psp_emitted_load_u32 psp_emitted_canonical_load_u32

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace pc = psp::crucible;

namespace {

constexpr std::uint32_t kBaseAddress = UINT32_C(0x10000);
constexpr std::uint32_t kSeed = UINT32_C(0x13579bdf);
constexpr std::size_t kSampleCount = 21;
constexpr double kMinimumSampleSeconds = 0.100;
constexpr double kCalibrationSeconds = 0.130;
constexpr std::array<std::uint32_t, 8> kSalts = {
    UINT32_C(0x9e3779b9), UINT32_C(0x3c6ef372),
    UINT32_C(0xdaa66d2b), UINT32_C(0x78dde6e4),
    UINT32_C(0x1715609d), UINT32_C(0xb54cda56),
    UINT32_C(0x5384540f), UINT32_C(0xf1bbcdc8)};

enum class Variant : std::size_t { Site, Lease, Hybrid, Count };

const char* variant_name(Variant variant) {
  switch (variant) {
    case Variant::Site:
      return "per-access-site";
    case Variant::Lease:
      return "block-lease";
    case Variant::Hybrid:
      return "length-hybrid";
    case Variant::Count:
      break;
  }
  return "unknown";
}

bool variant_uses_lease(Variant variant, std::size_t access_count) {
  return variant == Variant::Lease ||
         (variant == Variant::Hybrid && access_count > 1);
}

pc::Action action(pc::ActionKind kind, std::uint32_t address,
                  std::uint32_t value = 0) {
  pc::Action result;
  result.kind = kind;
  result.address = address;
  result.value = value;
  result.size = 4;
  return result;
}

pc::Action invalidate(std::uint32_t address) {
  auto result = action(pc::ActionKind::CacheOperation, address);
  result.cache_op = pc::CacheOp::DInvalidate;
  result.size = static_cast<std::uint32_t>(pc::kPspLineSize);
  return result;
}

std::uint64_t mix(std::uint64_t checksum, std::uint32_t value) {
  checksum ^= value;
  return checksum * UINT64_C(1099511628211);
}

std::uint32_t access_address(std::size_t access_index) {
  if (access_index == 0) return kBaseAddress;
  return kBaseAddress +
         static_cast<std::uint32_t>((access_index / 2) * 8);
}

std::uint64_t apply_reference_block(pc::MemoryModel& model,
                                    std::size_t access_count,
                                    std::uint32_t base_address = kBaseAddress,
                                    std::uint32_t seed = kSeed) {
  std::uint64_t checksum = UINT64_C(1469598103934665603);
  for (std::size_t index = 0; index < access_count; ++index) {
    const auto pair = index / 2;
    const auto address_value =
        base_address + static_cast<std::uint32_t>(pair * 8);
    std::uint32_t value = seed ^ kSalts[pair];
    if (access_count == 1 || (index & 1u) == 0) {
      (void)model.apply(
          action(pc::ActionKind::CachedWrite, address_value, value));
    } else {
      const auto observed =
          model.apply(action(pc::ActionKind::CachedRead, address_value));
      if (!observed) throw std::runtime_error("reference read vanished");
      value = observed->value;
    }
    checksum = mix(checksum, value);
  }
  return checksum;
}

psp_emitted_block_workload_report run_block(
    Variant variant, std::size_t access_count, psp_emitted_context* context,
    std::array<psp_emitted_site, 16>& sites, std::uint32_t base_address,
    std::uint32_t seed) {
  if (variant == Variant::Site) {
    if (access_count == 1) {
      return psp_emitted_run_site_block_1(context, sites.data(), base_address,
                                          seed);
    }
    if (access_count == 4) {
      return psp_emitted_run_site_block_4(context, sites.data(), base_address,
                                          seed);
    }
    if (access_count == 16) {
      return psp_emitted_run_site_block_16(context, sites.data(), base_address,
                                           seed);
    }
  } else if (variant == Variant::Lease) {
    if (access_count == 1) {
      return psp_emitted_run_lease_block_1(context, sites.data(), base_address,
                                           seed);
    }
    if (access_count == 4) {
      return psp_emitted_run_lease_block_4(context, sites.data(), base_address,
                                           seed);
    }
    if (access_count == 16) {
      return psp_emitted_run_lease_block_16(context, sites.data(), base_address,
                                            seed);
    }
  } else if (variant == Variant::Hybrid) {
    if (access_count == 1) {
      return psp_emitted_run_hybrid_block_1(context, sites.data(), base_address,
                                            seed);
    }
    if (access_count == 4) {
      return psp_emitted_run_hybrid_block_4(context, sites.data(),
                                            base_address, seed);
    }
    if (access_count == 16) {
      return psp_emitted_run_hybrid_block_16(context, sites.data(),
                                             base_address, seed);
    }
  }
  throw std::invalid_argument("unsupported fixed block shape");
}

void warm_sites(pc::MemoryModel& strict, pc::EmittedMemoryModel& emitted,
                std::array<psp_emitted_site, 16>& sites,
                std::size_t access_count, Variant variant) {
  const std::size_t site_count =
      variant_uses_lease(variant, access_count) ? 1 : access_count;
  for (std::size_t index = 0; index < site_count; ++index) {
    const auto address_value = access_address(index);
    (void)strict.apply(action(pc::ActionKind::CachedRead, address_value));
    std::uint32_t value = 0;
    const auto result = psp_emitted_load_u32(
        emitted.emitted_context(), &sites[index], address_value, &value);
    if (result != PSP_EMITTED_REPLAYED) {
      throw std::runtime_error("site warmup did not replay exactly once");
    }
  }
}

bool exact_state(const pc::MemoryModel& expected,
                 const pc::MemoryModel& actual) {
  return expected.physical_ram() == actual.physical_ram() &&
         expected.architectural_snapshot() ==
             actual.architectural_snapshot();
}

bool correctness_gate(std::size_t access_count, Variant variant) {
  auto strict = pc::make_strict_model();
  auto emitted = pc::make_emitted_model();
  std::array<psp_emitted_site, 16> sites{};
  for (auto& site : sites) {
    site = emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  }
  warm_sites(*strict, *emitted, sites, access_count, variant);
  const auto expected_checksum = apply_reference_block(*strict, access_count);
  const auto actual = run_block(variant, access_count,
                                emitted->emitted_context(), sites,
                                kBaseAddress, kSeed);
  const bool controls =
      actual.accesses == access_count && actual.fast == access_count &&
      actual.replayed == 0 && actual.deopts == 0 && actual.errors == 0 &&
      actual.terminal_result == PSP_EMITTED_FAST &&
      (variant_uses_lease(variant, access_count)
           ? (actual.block_entries == 1 && actual.authorizations == 1)
           : (actual.block_entries == 0 && actual.authorizations == 0));
  if (!controls || actual.checksum != expected_checksum ||
      !exact_state(*strict, *emitted)) {
    std::cerr << "correctness gate failed: N=" << access_count << ' '
              << variant_name(variant) << " expected=0x" << std::hex
              << expected_checksum << " actual=0x" << actual.checksum
              << std::dec << " accesses=" << actual.accesses
              << " fast=" << actual.fast << " replay=" << actual.replayed
              << " deopt=" << actual.deopts << " error=" << actual.errors
              << '\n';
    return false;
  }
  return true;
}

bool replay_matches(std::size_t access_count, pc::MemoryModel& strict,
                    pc::EmittedMemoryModel& emitted) {
  const auto expected = apply_reference_block(strict, access_count);
  const auto actual = apply_reference_block(emitted, access_count);
  return expected == actual && exact_state(strict, emitted);
}

bool cold_authorization_control(Variant variant) {
  auto strict = pc::make_strict_model();
  auto emitted = pc::make_emitted_model();
  std::array<psp_emitted_site, 16> sites{};
  sites[0] =
      emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  const auto before_ram = emitted->physical_ram();
  const auto before_cache = emitted->architectural_snapshot();
  const auto report = run_block(variant, 4,
                                emitted->emitted_context(), sites,
                                kBaseAddress, kSeed);
  if (report.accesses != 0 || report.deopts != 1 || report.errors != 0 ||
      report.terminal_result != PSP_EMITTED_DEOPT ||
      *emitted->emitted_context()->active_block_token != 0 ||
      before_ram != emitted->physical_ram() ||
      !(before_cache == emitted->architectural_snapshot())) {
    return false;
  }
  return replay_matches(4, *strict, *emitted);
}

bool stale_generation_control(Variant variant) {
  auto strict = pc::make_strict_model();
  auto emitted = pc::make_emitted_model();
  std::array<psp_emitted_site, 16> sites{};
  sites[0] =
      emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  std::uint32_t value = 0;
  (void)strict->apply(action(pc::ActionKind::CachedRead, kBaseAddress));
  if (psp_emitted_load_u32(emitted->emitted_context(), &sites[0],
                           kBaseAddress, &value) != PSP_EMITTED_REPLAYED) {
    return false;
  }
  (void)strict->apply(invalidate(kBaseAddress));
  (void)emitted->apply(invalidate(kBaseAddress));
  const auto before = emitted->emitted_stats();
  const auto report = run_block(variant, 4,
                                emitted->emitted_context(), sites,
                                kBaseAddress, kSeed);
  const auto after = emitted->emitted_stats();
  if (report.accesses != 0 || report.deopts != 1 || report.errors != 0 ||
      after.generation_rejects != before.generation_rejects + 1 ||
      *emitted->emitted_context()->active_block_token != 0) {
    return false;
  }
  return replay_matches(4, *strict, *emitted);
}

bool conflict_control(Variant variant) {
  constexpr std::uint32_t kSetStride =
      static_cast<std::uint32_t>(128 * pc::kPspLineSize);
  auto strict = pc::make_strict_model();
  auto emitted = pc::make_emitted_model();
  std::array<psp_emitted_site, 16> sites{};
  sites[0] =
      emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  std::uint32_t value = 0;
  (void)strict->apply(action(pc::ActionKind::CachedRead, kBaseAddress));
  if (psp_emitted_load_u32(emitted->emitted_context(), &sites[0],
                           kBaseAddress, &value) != PSP_EMITTED_REPLAYED) {
    return false;
  }
  (void)strict->apply(
      action(pc::ActionKind::CachedRead, kBaseAddress + kSetStride));
  (void)emitted->apply(
      action(pc::ActionKind::CachedRead, kBaseAddress + kSetStride));
  const auto before = emitted->emitted_stats();
  const auto report = run_block(variant, 4,
                                emitted->emitted_context(), sites,
                                kBaseAddress, kSeed);
  const auto after = emitted->emitted_stats();
  if (report.accesses != 0 || report.deopts != 1 || report.errors != 0 ||
      after.generation_rejects != before.generation_rejects + 1 ||
      *emitted->emitted_context()->active_block_token != 0) {
    return false;
  }
  return replay_matches(4, *strict, *emitted);
}

bool crossing_control() {
  constexpr std::uint32_t kCrossingAddress = UINT32_C(0x13e);
  auto strict = pc::make_strict_model();
  auto emitted = pc::make_emitted_model();
  std::array<psp_emitted_site, 16> sites{};
  sites[0] =
      emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  const auto before_ram = emitted->physical_ram();
  const auto before_cache = emitted->architectural_snapshot();
  const auto before_stats = emitted->emitted_stats();
  const auto report = run_block(Variant::Lease, 1,
                                emitted->emitted_context(), sites,
                                kCrossingAddress, kSeed);
  if (report.accesses != 0 || report.deopts != 1 || report.errors != 0 ||
      report.terminal_result != PSP_EMITTED_DEOPT ||
      *emitted->emitted_context()->active_block_token != 0 ||
      before_ram != emitted->physical_ram() ||
      !(before_cache == emitted->architectural_snapshot()) ||
      emitted->emitted_stats().block_fast_hits !=
          before_stats.block_fast_hits) {
    return false;
  }
  const auto replay_value = kSeed ^ kSalts[0];
  (void)strict->apply(action(pc::ActionKind::CachedWrite, kCrossingAddress,
                             replay_value));
  const auto slow_before = emitted->emitted_stats().slow_replays;
  (void)emitted->apply(action(pc::ActionKind::CachedWrite, kCrossingAddress,
                              replay_value));
  const auto slow_after = emitted->emitted_stats().slow_replays;
  return slow_after == slow_before + 1 && exact_state(*strict, *emitted);
}

bool hybrid_single_access_control() {
  constexpr std::uint32_t kCrossingAddress = UINT32_C(0x13e);
  auto strict = pc::make_strict_model();
  auto emitted = pc::make_emitted_model();
  std::array<psp_emitted_site, 16> sites{};
  sites[0] =
      emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  const auto before_ram = emitted->physical_ram();
  const auto before_cache = emitted->architectural_snapshot();
  const auto before = emitted->emitted_stats();
  const auto report = run_block(Variant::Hybrid, 1,
                                emitted->emitted_context(), sites,
                                kCrossingAddress, kSeed);
  const auto deopted = emitted->emitted_stats();
  if (report.accesses != 1 || report.fast != 0 || report.replayed != 0 ||
      report.deopts != 1 || report.errors != 0 || report.block_entries != 0 ||
      report.authorizations != 0 ||
      report.terminal_result != PSP_EMITTED_DEOPT ||
      before_ram != emitted->physical_ram() ||
      !(before_cache == emitted->architectural_snapshot()) ||
      deopted.block_entries != before.block_entries ||
      deopted.slow_replays != before.slow_replays) {
    return false;
  }
  const auto replay_value = kSeed ^ kSalts[0];
  (void)strict->apply(action(pc::ActionKind::CachedWrite, kCrossingAddress,
                             replay_value));
  (void)emitted->apply(action(pc::ActionKind::CachedWrite, kCrossingAddress,
                              replay_value));
  const auto replayed = emitted->emitted_stats();
  return replayed.slow_replays == before.slow_replays + 1 &&
         exact_state(*strict, *emitted);
}

pc::EmittedStats subtract_stats(const pc::EmittedStats& after,
                                const pc::EmittedStats& before) {
  pc::EmittedStats result;
  result.fast_hits = after.fast_hits - before.fast_hits;
  result.guard_misses = after.guard_misses - before.guard_misses;
  result.generation_rejects =
      after.generation_rejects - before.generation_rejects;
  result.slow_replays = after.slow_replays - before.slow_replays;
  result.line_crossing_deopts =
      after.line_crossing_deopts - before.line_crossing_deopts;
  result.generation_bumps = after.generation_bumps - before.generation_bumps;
  result.blocks = after.blocks - before.blocks;
  result.block_entries = after.block_entries - before.block_entries;
  result.block_authorizations =
      after.block_authorizations - before.block_authorizations;
  result.block_fast_hits =
      after.block_fast_hits - before.block_fast_hits;
  result.block_deopts = after.block_deopts - before.block_deopts;
  result.block_revocations =
      after.block_revocations - before.block_revocations;
  return result;
}

void add_stats(pc::EmittedStats& total, const pc::EmittedStats& value) {
  total.fast_hits += value.fast_hits;
  total.guard_misses += value.guard_misses;
  total.generation_rejects += value.generation_rejects;
  total.slow_replays += value.slow_replays;
  total.line_crossing_deopts += value.line_crossing_deopts;
  total.generation_bumps += value.generation_bumps;
  total.blocks += value.blocks;
  total.block_entries += value.block_entries;
  total.block_authorizations += value.block_authorizations;
  total.block_fast_hits += value.block_fast_hits;
  total.block_deopts += value.block_deopts;
  total.block_revocations += value.block_revocations;
}

class Invocation {
 public:
  Invocation(std::size_t access_count, Variant variant)
      : access_count_(access_count), variant_(variant),
        model_(pc::make_emitted_model()) {
    for (auto& site : sites_) {
      site = model_->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
    }
    const auto site_count =
        variant_uses_lease(variant_, access_count_) ? 1 : access_count_;
    for (std::size_t index = 0; index < site_count; ++index) {
      std::uint32_t value = 0;
      if (psp_emitted_load_u32(model_->emitted_context(), &sites_[index],
                               access_address(index), &value) !=
          PSP_EMITTED_REPLAYED) {
        throw std::runtime_error("timed invocation warmup failed");
      }
    }
  }

  psp_emitted_block_workload_report run() {
    const auto report = run_block(variant_, access_count_,
                                  model_->emitted_context(), sites_,
                                  kBaseAddress, kSeed);
    if (report.accesses != access_count_ || report.fast != access_count_ ||
        report.deopts != 0 || report.errors != 0 ||
        report.terminal_result != PSP_EMITTED_FAST ||
        (variant_uses_lease(variant_, access_count_)
             ? (report.block_entries != 1 || report.authorizations != 1)
             : (report.block_entries != 0 || report.authorizations != 0))) {
      throw std::runtime_error("timed block left its proven fast path");
    }
    return report;
  }

  pc::EmittedStats stats() const { return model_->emitted_stats(); }

 private:
  std::size_t access_count_;
  Variant variant_;
  std::unique_ptr<pc::EmittedMemoryModel> model_;
  std::array<psp_emitted_site, 16> sites_{};
};

struct TimedSample {
  double seconds{};
  double nanoseconds_per_block{};
  double nanoseconds_per_access{};
  std::uint64_t blocks{};
  std::uint64_t checksum{};
  pc::EmittedStats stats{};
};

TimedSample time_batches(std::size_t access_count, Variant variant,
                         std::size_t batches) {
  Invocation invocation(access_count, variant);
  (void)invocation.run();
  const auto before = invocation.stats();
  std::uint64_t checksum = 0;
  const auto start = std::chrono::steady_clock::now();
  for (std::size_t batch = 0; batch < batches; ++batch) {
    const auto report = invocation.run();
    checksum = mix(checksum, static_cast<std::uint32_t>(report.checksum));
    checksum = mix(checksum,
                   static_cast<std::uint32_t>(report.checksum >> 32));
  }
  const auto stop = std::chrono::steady_clock::now();
  const auto seconds = std::chrono::duration<double>(stop - start).count();
  const auto blocks = static_cast<std::uint64_t>(batches);
  const auto accesses = blocks * static_cast<std::uint64_t>(access_count);
  return {seconds,
          seconds * 1.0e9 / static_cast<double>(blocks),
          seconds * 1.0e9 / static_cast<double>(accesses),
          blocks,
          checksum,
          subtract_stats(invocation.stats(), before)};
}

std::size_t calibrate(std::size_t access_count, Variant variant) {
  std::size_t batches = 1;
  while (batches < (std::size_t{1} << 30)) {
    const auto sample = time_batches(access_count, variant, batches);
    if (sample.seconds >= kCalibrationSeconds) return batches;
    const double raw_scale = kCalibrationSeconds / sample.seconds * 1.05;
    const auto scale = static_cast<std::size_t>(
        std::max(2.0, std::min(32.0, raw_scale)));
    batches *= scale;
  }
  return batches;
}

TimedSample measure_at_least(std::size_t access_count, Variant variant,
                             std::size_t& batches) {
  for (;;) {
    auto sample = time_batches(access_count, variant, batches);
    if (sample.seconds >= kMinimumSampleSeconds) return sample;
    batches *= 2;
  }
}

double percentile(const std::vector<double>& sorted, double fraction) {
  const double rank = fraction * static_cast<double>(sorted.size() - 1);
  const auto low = static_cast<std::size_t>(rank);
  const auto high = std::min(low + 1, sorted.size() - 1);
  const double remainder = rank - static_cast<double>(low);
  return sorted[low] + (sorted[high] - sorted[low]) * remainder;
}

struct Distribution {
  double median{};
  double mad{};
  double p10{};
  double p90{};
};

Distribution distribution(std::vector<double> values) {
  std::sort(values.begin(), values.end());
  const auto median = percentile(values, 0.5);
  std::vector<double> deviations;
  deviations.reserve(values.size());
  for (const auto value : values) {
    deviations.push_back(std::abs(value - median));
  }
  std::sort(deviations.begin(), deviations.end());
  return {median, percentile(deviations, 0.5), percentile(values, 0.1),
          percentile(values, 0.9)};
}

struct Summary {
  Distribution blocks;
  Distribution accesses;
  std::uint64_t timed_blocks{};
  std::uint64_t checksum{};
  pc::EmittedStats stats{};
};

Summary summarize(const std::vector<TimedSample>& samples) {
  std::vector<double> blocks;
  std::vector<double> accesses;
  blocks.reserve(samples.size());
  accesses.reserve(samples.size());
  Summary result;
  for (const auto& sample : samples) {
    blocks.push_back(sample.nanoseconds_per_block);
    accesses.push_back(sample.nanoseconds_per_access);
    result.timed_blocks += sample.blocks;
    result.checksum ^= sample.checksum;
    add_stats(result.stats, sample.stats);
  }
  result.blocks = distribution(std::move(blocks));
  result.accesses = distribution(std::move(accesses));
  return result;
}

void print_distribution(const char* label, const Distribution& value) {
  std::cout << "  " << std::left << std::setw(10) << label << std::right
            << " median=" << std::setw(9) << std::fixed
            << std::setprecision(3) << value.median << " MAD=" << std::setw(9)
            << value.mad << " p10=" << std::setw(9) << value.p10
            << " p90=" << std::setw(9) << value.p90 << '\n';
}

void print_summary(Variant variant, const Summary& summary,
                   std::size_t batches) {
  std::cout << variant_name(variant) << " accepted-batches>=" << batches
            << " total-blocks=" << summary.timed_blocks << '\n';
  print_distribution("ns/block", summary.blocks);
  print_distribution("ns/access", summary.accesses);
  std::cout << "  counters: site-fast=" << summary.stats.fast_hits
            << " guard-miss=" << summary.stats.guard_misses
            << " generation-reject=" << summary.stats.generation_rejects
            << " replay=" << summary.stats.slow_replays
            << " block-entry=" << summary.stats.block_entries
            << " authorization=" << summary.stats.block_authorizations
            << " leased-hit=" << summary.stats.block_fast_hits
            << " block-deopt=" << summary.stats.block_deopts
            << " revocation=" << summary.stats.block_revocations
            << " checksum=0x" << std::hex << summary.checksum << std::dec
            << '\n';
}

void print_build() {
  std::cout << "build: config=Release C=" << PSP_BLOCK_C_COMPILER
            << " CXX=" << PSP_BLOCK_CXX_COMPILER << '\n';
  std::cout << "flags: C=[" << PSP_BLOCK_C_FLAGS << "] CXX=["
            << PSP_BLOCK_CXX_FLAGS << "]\n";
#ifdef PSP_BLOCK_STACK_USAGE_ARTIFACT
  std::cout << "artifact note: C compiler stack-usage sidecar enabled; "
               "inspect emitted_block_workloads.c.*.su and the C object with "
               "the toolchain's size/nm utility. Code/stack size is not "
               "inferred from function addresses.\n";
#else
  std::cout << "artifact note: this compiler has no configured portable "
               "code-size/stack-usage report.\n";
#endif
}

bool report_control(const char* name, bool passed) {
  if (!passed) std::cerr << "control failed: " << name << '\n';
  return passed;
}

}  // namespace

int main() {
#ifndef PSP_CRUCIBLE_RELEASE_BENCHMARK
  std::cerr << "Benchmark requires a Release configuration.\n";
  return EXIT_FAILURE;
#endif
  std::cout << "NARROW / PROVISIONAL ABI-v4 block-lease benchmark\n"
               "This executable does not select or freeze an emitted ABI.\n";
  print_build();
  std::cout << "method: actual noinline C symbols with exactly N={1,4,16} "
               "static guest accesses; per-access sites retain site[0..N-1]; "
               "lease executes one begin + one authorization + N hits.\n"
               "hybrid: provisional GCC-derived fixed symbols select site "
               "for N=1 and lease for N={4,16}; other toolchains retain that "
               "choice so disagreements remain observable.\n"
               "timing: 21 paired/interleaved samples per N and variant; "
               "every accepted sample >=100ms; one untimed warmup; "
               "steady-clock wall time.\n"
               "correctness: untimed strict prechecks require exact checksum, "
               "terminal architectural cache snapshot, and physical RAM.\n";

  bool controls_passed = true;
  controls_passed &= report_control(
      "lease cold authorization",
      cold_authorization_control(Variant::Lease));
  controls_passed &= report_control(
      "hybrid cold authorization",
      cold_authorization_control(Variant::Hybrid));
  controls_passed &= report_control(
      "lease stale generation", stale_generation_control(Variant::Lease));
  controls_passed &= report_control(
      "hybrid stale generation", stale_generation_control(Variant::Hybrid));
  controls_passed &= report_control("lease same-set conflict",
                                    conflict_control(Variant::Lease));
  controls_passed &= report_control("hybrid same-set conflict",
                                    conflict_control(Variant::Hybrid));
  controls_passed &=
      report_control("lease crossing pre-effect deopt", crossing_control());
  controls_passed &= report_control("hybrid one-access site selection",
                                    hybrid_single_access_control());
  if (!controls_passed) {
    std::cerr << "untimed fail-closed control failed; refusing to time\n";
    return EXIT_FAILURE;
  }
  std::cout << "controls: PASS lease+hybrid cold authorization, stale "
               "generation, and same-set conflict; lease crossing complete "
               "deopt + exactly one dispatcher replay; hybrid N=1 selected "
               "the site path and replayed once with zero block entries.\n";

  constexpr std::array<std::size_t, 3> kAccessCounts = {1, 4, 16};
  constexpr std::array<Variant, 3> kVariants = {
      Variant::Site, Variant::Lease, Variant::Hybrid};
  for (const auto access_count : kAccessCounts) {
    for (const auto variant : kVariants) {
      if (!correctness_gate(access_count, variant)) {
        std::cerr << "strict correctness gate failed; refusing to time\n";
        return EXIT_FAILURE;
      }
    }

    std::array<std::size_t, static_cast<std::size_t>(Variant::Count)>
        batches{};
    std::array<std::vector<TimedSample>,
               static_cast<std::size_t>(Variant::Count)>
        samples;
    for (const auto variant : kVariants) {
      batches[static_cast<std::size_t>(variant)] =
          calibrate(access_count, variant);
    }
    for (std::size_t sample = 0; sample < kSampleCount; ++sample) {
      for (std::size_t order = 0; order < kVariants.size(); ++order) {
        const auto variant = kVariants[(order + sample) % kVariants.size()];
        const auto index = static_cast<std::size_t>(variant);
        samples[index].push_back(measure_at_least(
            access_count, variant, batches[index]));
      }
    }

    std::cout << "\nN=" << access_count << " static accesses\n";
    for (const auto variant : kVariants) {
      const auto index = static_cast<std::size_t>(variant);
      print_summary(variant, summarize(samples[index]), batches[index]);
    }
    std::vector<double> paired_speedup;
    paired_speedup.reserve(kSampleCount);
    for (std::size_t sample = 0; sample < kSampleCount; ++sample) {
      paired_speedup.push_back(
          samples[static_cast<std::size_t>(Variant::Site)][sample]
              .nanoseconds_per_block /
          samples[static_cast<std::size_t>(Variant::Lease)][sample]
              .nanoseconds_per_block);
    }
    print_distribution("site/lease", distribution(std::move(paired_speedup)));
    std::vector<double> selected_to_hybrid;
    selected_to_hybrid.reserve(kSampleCount);
    const auto selected = access_count == 1 ? Variant::Site : Variant::Lease;
    for (std::size_t sample = 0; sample < kSampleCount; ++sample) {
      selected_to_hybrid.push_back(
          samples[static_cast<std::size_t>(selected)][sample]
              .nanoseconds_per_block /
          samples[static_cast<std::size_t>(Variant::Hybrid)][sample]
              .nanoseconds_per_block);
    }
    print_distribution("chosen/hyb", distribution(std::move(selected_to_hybrid)));
  }
  return EXIT_SUCCESS;
}
