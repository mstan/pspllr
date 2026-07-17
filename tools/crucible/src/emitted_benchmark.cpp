#define PSP_EMITTED_CANONICAL_BACKEND_API 1
#include "crucible/cache.hpp"
#include "crucible/emitted_workloads.h"

#define psp_emitted_load_u32 psp_emitted_canonical_load_u32
#define psp_emitted_store_u32 psp_emitted_canonical_store_u32

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

namespace pc = psp::crucible;

namespace {

constexpr std::uint32_t kWords = 1024;
constexpr std::uint32_t kFirstAddress = 0x1000;
constexpr std::uint32_t kSecondAddress = 0x5000;
constexpr std::uint32_t kSeed = 0x13579bdf;
constexpr std::size_t kSamples = 21;
constexpr double kTargetSeconds = 0.100;

enum class Variant : std::size_t { Direct, Helper, Inline, Count };

const char* variant_name(Variant variant) {
  switch (variant) {
    case Variant::Direct:
      return "direct-floor";
    case Variant::Helper:
      return "helper-ABI";
    case Variant::Inline:
      return "inline-site-cache";
    case Variant::Count:
      break;
  }
  return "unknown";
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

std::uint32_t initial_word(std::uint32_t index) {
  return UINT32_C(0x9e370000) ^ (index * UINT32_C(0x10201));
}

std::uint64_t mix(std::uint64_t checksum, std::uint32_t value) {
  checksum ^= value;
  return checksum * UINT64_C(1099511628211);
}

void initialize_model(pc::MemoryModel& model,
                      psp_emitted_workload_kind kind) {
  if (kind != PSP_EMITTED_WORKLOAD_MEMCPY &&
      kind != PSP_EMITTED_WORKLOAD_RELOCATION) {
    return;
  }
  for (std::uint32_t index = 0; index < kWords; ++index) {
    (void)model.apply(action(pc::ActionKind::UncachedWrite,
                             kFirstAddress + index * 4, initial_word(index)));
  }
}

std::uint64_t run_strict_reference(pc::MemoryModel& model,
                                   psp_emitted_workload_kind kind) {
  std::uint64_t checksum = UINT64_C(1469598103934665603);
  for (std::uint32_t index = 0; index < kWords; ++index) {
    const auto first = kFirstAddress + index * 4;
    const auto second = kSecondAddress + index * 4;
    std::uint32_t value = 0;
    switch (kind) {
      case PSP_EMITTED_WORKLOAD_MEMCPY: {
        const auto observed =
            model.apply(action(pc::ActionKind::CachedRead, first));
        if (!observed) throw std::runtime_error("strict memcpy load vanished");
        value = observed->value;
        (void)model.apply(
            action(pc::ActionKind::CachedWrite, second, value));
        break;
      }
      case PSP_EMITTED_WORKLOAD_MEMSET:
        value = kSeed;
        (void)model.apply(action(pc::ActionKind::CachedWrite, first, value));
        break;
      case PSP_EMITTED_WORKLOAD_CONTEXT: {
        value = kSeed ^
                (UINT32_C(0x9e3779b9) * (index + UINT32_C(1)));
        (void)model.apply(action(pc::ActionKind::CachedWrite, first, value));
        const auto observed =
            model.apply(action(pc::ActionKind::CachedRead, first));
        if (!observed || observed->value != value) {
          throw std::runtime_error("strict context restore mismatch");
        }
        value = observed->value;
        break;
      }
      case PSP_EMITTED_WORKLOAD_RELOCATION: {
        const auto observed =
            model.apply(action(pc::ActionKind::CachedRead, first));
        if (!observed) {
          throw std::runtime_error("strict relocation load vanished");
        }
        value = observed->value + kSeed;
        (void)model.apply(action(pc::ActionKind::CachedWrite, first, value));
        break;
      }
    }
    checksum = mix(checksum, value);
  }
  return checksum;
}

bool precheck(psp_emitted_workload_kind kind, Variant variant) {
  auto strict = pc::make_strict_model();
  auto emitted = pc::make_emitted_model();
  initialize_model(*strict, kind);
  initialize_model(*emitted, kind);
  const auto expected_checksum = run_strict_reference(*strict, kind);
  emitted->begin_emitted_block();
  auto first =
      emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  auto second =
      emitted->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  const auto actual =
      variant == Variant::Inline
          ? psp_emitted_run_inline_workload(
                emitted->emitted_context(), &first, &second, kind,
                kFirstAddress, kSecondAddress, kWords, kSeed)
          : psp_emitted_run_helper_workload(
                emitted->emitted_context(), &first, &second, kind,
                kFirstAddress, kSecondAddress, kWords, kSeed);
  const bool matched =
      actual.errors == 0 && actual.deopts == 0 &&
      actual.checksum == expected_checksum &&
      strict->physical_ram() == emitted->physical_ram() &&
      strict->architectural_snapshot() == emitted->architectural_snapshot();
  if (!matched) {
    std::cerr << "precheck mismatch: " << psp_emitted_workload_name(kind)
              << '/' << variant_name(variant) << " checksum expected=0x"
              << std::hex << expected_checksum << " actual=0x"
              << actual.checksum << std::dec << " errors=" << actual.errors
              << " deopts=" << actual.deopts << '\n';
  }
  return matched;
}

bool direct_precheck(psp_emitted_workload_kind kind) {
  std::vector<std::uint32_t> first(kWords);
  std::vector<std::uint32_t> second(kWords);
  if (kind == PSP_EMITTED_WORKLOAD_MEMCPY ||
      kind == PSP_EMITTED_WORKLOAD_RELOCATION) {
    for (std::uint32_t index = 0; index < kWords; ++index) {
      first[index] = initial_word(index);
    }
  }
  const auto report = psp_emitted_run_direct_workload(
      first.data(), second.data(), kind, kWords, kSeed);
  auto strict = pc::make_strict_model();
  initialize_model(*strict, kind);
  const auto expected = run_strict_reference(*strict, kind);
  return report.checksum == expected && report.errors == 0 &&
         report.deopts == 0;
}

bool control_path_precheck() {
  auto model = pc::make_emitted_model();
  auto site = model->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
  auto* context = model->emitted_context();
  if (psp_emitted_store_u32(context, &site, 0x100, UINT32_C(0x44332211)) !=
      PSP_EMITTED_REPLAYED) {
    return false;
  }
  const auto before_crossing = model->architectural_snapshot();
  if (psp_emitted_store_u32(context, &site, 0x13e, UINT32_C(0xaabbccdd)) !=
          PSP_EMITTED_DEOPT ||
      !(before_crossing == model->architectural_snapshot())) {
    return false;
  }
  auto invalidate = action(pc::ActionKind::CacheOperation, 0x100);
  invalidate.cache_op = pc::CacheOp::DInvalidate;
  invalidate.size = static_cast<std::uint32_t>(pc::kPspLineSize);
  (void)model->apply(invalidate);
  const auto reject_before = model->emitted_stats().generation_rejects;
  std::uint32_t value = 0;
  return psp_emitted_load_u32(context, &site, 0x100, &value) ==
             PSP_EMITTED_REPLAYED &&
         model->emitted_stats().generation_rejects == reject_before + 1;
}

struct Invocation {
  explicit Invocation(psp_emitted_workload_kind workload, Variant selected)
      : kind(workload), variant(selected), first(kWords), second(kWords) {
    if (variant == Variant::Direct) {
      if (kind == PSP_EMITTED_WORKLOAD_MEMCPY ||
          kind == PSP_EMITTED_WORKLOAD_RELOCATION) {
        for (std::uint32_t index = 0; index < kWords; ++index) {
          first[index] = initial_word(index);
        }
      }
    } else {
      model = pc::make_emitted_model();
      initialize_model(*model, kind);
      model->begin_emitted_block();
      first_site =
          model->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
      second_site =
          model->make_emitted_site(pc::Cpu::Main, pc::CacheKind::Data);
    }
  }

  psp_emitted_workload_report run() {
    if (variant == Variant::Direct) {
      return psp_emitted_run_direct_workload(first.data(), second.data(), kind,
                                             kWords, kSeed);
    }
    if (variant == Variant::Helper) {
      return psp_emitted_run_helper_workload(
          model->emitted_context(), &first_site, &second_site, kind,
          kFirstAddress, kSecondAddress, kWords, kSeed);
    }
    return psp_emitted_run_inline_workload(
        model->emitted_context(), &first_site, &second_site, kind,
        kFirstAddress, kSecondAddress, kWords, kSeed);
  }

  psp_emitted_workload_kind kind;
  Variant variant;
  std::vector<std::uint32_t> first;
  std::vector<std::uint32_t> second;
  std::unique_ptr<pc::EmittedMemoryModel> model;
  psp_emitted_site first_site{};
  psp_emitted_site second_site{};
};

struct TimedSample {
  double nanoseconds_per_access{};
  std::uint64_t accesses{};
  std::uint64_t checksum{};
  pc::EmittedStats stats{};
};

TimedSample time_batches(psp_emitted_workload_kind kind, Variant variant,
                         std::size_t batches) {
  Invocation invocation(kind, variant);
  (void)invocation.run();  // Untimed warmup.
  const auto before = invocation.model ? invocation.model->emitted_stats()
                                       : pc::EmittedStats{};
  std::uint64_t accesses = 0;
  std::uint64_t checksum = 0;
  const auto start = std::chrono::steady_clock::now();
  for (std::size_t batch = 0; batch < batches; ++batch) {
    const auto report = invocation.run();
    accesses += report.accesses;
    checksum = mix(checksum, static_cast<std::uint32_t>(report.checksum));
    checksum = mix(checksum,
                   static_cast<std::uint32_t>(report.checksum >> 32));
  }
  const auto stop = std::chrono::steady_clock::now();
  auto stats = invocation.model ? invocation.model->emitted_stats()
                                : pc::EmittedStats{};
  stats.fast_hits -= before.fast_hits;
  stats.guard_misses -= before.guard_misses;
  stats.generation_rejects -= before.generation_rejects;
  stats.slow_replays -= before.slow_replays;
  stats.line_crossing_deopts -= before.line_crossing_deopts;
  stats.generation_bumps -= before.generation_bumps;
  stats.blocks -= before.blocks;
  const auto nanoseconds =
      std::chrono::duration<double, std::nano>(stop - start).count();
  return {nanoseconds / static_cast<double>(accesses), accesses, checksum,
          stats};
}

std::size_t calibrate(psp_emitted_workload_kind kind, Variant variant) {
  std::size_t batches = 1;
  while (batches < (UINT32_C(1) << 20)) {
    const auto sample = time_batches(kind, variant, batches);
    const double elapsed = sample.nanoseconds_per_access *
                           static_cast<double>(sample.accesses) / 1.0e9;
    if (elapsed >= kTargetSeconds) return batches;
    const auto scale = static_cast<std::size_t>(
        std::max(2.0, std::min(16.0, kTargetSeconds / elapsed * 1.05)));
    batches *= scale;
  }
  return batches;
}

double percentile(const std::vector<double>& sorted, double p) {
  const double rank = p * static_cast<double>(sorted.size() - 1);
  const auto low = static_cast<std::size_t>(rank);
  const auto high = std::min(low + 1, sorted.size() - 1);
  const double fraction = rank - static_cast<double>(low);
  return sorted[low] + (sorted[high] - sorted[low]) * fraction;
}

struct Summary {
  double median{};
  double mad{};
  double p10{};
  double p90{};
  std::uint64_t accesses{};
  pc::EmittedStats stats{};
  std::uint64_t checksum{};
};

Summary summarize(std::vector<TimedSample> samples) {
  std::vector<double> values;
  for (const auto& sample : samples) values.push_back(sample.nanoseconds_per_access);
  std::sort(values.begin(), values.end());
  const double median = percentile(values, 0.5);
  std::vector<double> deviations;
  for (const auto value : values) deviations.push_back(std::abs(value - median));
  std::sort(deviations.begin(), deviations.end());
  Summary result{median, percentile(deviations, 0.5), percentile(values, 0.1),
                 percentile(values, 0.9)};
  for (const auto& sample : samples) {
    result.accesses += sample.accesses;
    result.checksum ^= sample.checksum;
    result.stats.fast_hits += sample.stats.fast_hits;
    result.stats.guard_misses += sample.stats.guard_misses;
    result.stats.generation_rejects += sample.stats.generation_rejects;
    result.stats.slow_replays += sample.stats.slow_replays;
    result.stats.line_crossing_deopts += sample.stats.line_crossing_deopts;
    result.stats.generation_bumps += sample.stats.generation_bumps;
    result.stats.blocks += sample.stats.blocks;
  }
  return result;
}

void print_build() {
  std::cout << "build: config=Release C=" << PSP_EMITTED_C_COMPILER
            << " CXX=" << PSP_EMITTED_CXX_COMPILER << '\n';
  std::cout << "flags: C=[" << PSP_EMITTED_C_FLAGS << "] CXX=["
            << PSP_EMITTED_CXX_FLAGS << "]\n";
}

}  // namespace

int main() {
#ifndef PSP_CRUCIBLE_RELEASE_BENCHMARK
  std::cerr << "Benchmark requires a Release configuration.\n";
  return EXIT_FAILURE;
#endif
  const std::array<psp_emitted_workload_kind, 4> workloads = {
      PSP_EMITTED_WORKLOAD_MEMCPY, PSP_EMITTED_WORKLOAD_MEMSET,
      PSP_EMITTED_WORKLOAD_CONTEXT, PSP_EMITTED_WORKLOAD_RELOCATION};
  const std::array<Variant, 3> variants = {Variant::Direct, Variant::Helper,
                                           Variant::Inline};

  std::cout << "EXPLORATORY / PROVISIONAL emitted load-store ABI benchmark\n"
               "No result from this executable freezes an ABI winner.\n";
  print_build();
  std::cout << "method: one untimed warmup; 21 interleaved samples; each "
               "sample calibrated to >=100ms; ns/access includes guards, "
               "replays, and workload data dependencies.\n";
  std::cout << "scope: the inline path retains a resolved line per access "
               "site but still runs the full guard per access; block-level "
               "guard hoisting is not implemented or measured.\n"
               "correctness: direct floor checks workload checksums; helper "
               "and inline paths additionally match strict terminal cache "
               "state and RAM.\n";
  if (!control_path_precheck()) {
    std::cerr << "Generation-guard / crossing-deopt control failed; refusing "
                 "to time.\n";
    return EXIT_FAILURE;
  }
  std::cout << "controls: stale generation rejected and replayed; crossing "
               "u32 deoptimized before any partial cache effect.\n";

  for (const auto kind : workloads) {
    if (!direct_precheck(kind) || !precheck(kind, Variant::Helper) ||
        !precheck(kind, Variant::Inline)) {
      std::cerr << "Correctness precheck failed; refusing to time.\n";
      return EXIT_FAILURE;
    }
    std::array<std::size_t, 3> batches{};
    std::array<std::vector<TimedSample>, 3> samples;
    for (const auto variant : variants) {
      batches[static_cast<std::size_t>(variant)] = calibrate(kind, variant);
    }
    for (std::size_t sample = 0; sample < kSamples; ++sample) {
      for (std::size_t order = 0; order < variants.size(); ++order) {
        const auto variant = variants[(order + sample) % variants.size()];
        const auto index = static_cast<std::size_t>(variant);
        samples[index].push_back(time_batches(kind, variant, batches[index]));
      }
    }

    std::cout << "\n" << psp_emitted_workload_name(kind) << '\n';
    std::cout << std::left << std::setw(17) << "variant" << std::right
              << std::setw(12) << "median" << std::setw(12) << "MAD"
              << std::setw(12) << "p10" << std::setw(12) << "p90"
              << std::setw(10) << "batches" << '\n';
    for (const auto variant : variants) {
      const auto index = static_cast<std::size_t>(variant);
      const auto result = summarize(std::move(samples[index]));
      std::cout << std::left << std::setw(17) << variant_name(variant)
                << std::right << std::fixed << std::setprecision(3)
                << std::setw(12) << result.median << std::setw(12)
                << result.mad << std::setw(12) << result.p10 << std::setw(12)
                << result.p90 << std::setw(10) << batches[index] << '\n';
      std::cout << "  counters: accesses=" << result.accesses
                << " fast=" << result.stats.fast_hits
                << " guard-miss=" << result.stats.guard_misses
                << " generation-reject=" << result.stats.generation_rejects
                << " replay=" << result.stats.slow_replays
                << " line-deopt=" << result.stats.line_crossing_deopts
                << " generation-bump=" << result.stats.generation_bumps
                << " checksum=0x" << std::hex << result.checksum << std::dec
                << '\n';
    }
  }
  return EXIT_SUCCESS;
}
