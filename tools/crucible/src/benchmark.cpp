#include "crucible/cache.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace pc = psp::crucible;

namespace {

pc::Action a(pc::ActionKind kind, std::uint32_t address,
             std::uint32_t value = 0, std::uint32_t size = 4,
             pc::Cpu cpu = pc::Cpu::Main) {
  pc::Action x;
  x.kind = kind;
  x.address = address;
  x.value = value;
  x.size = size;
  x.cpu = cpu;
  return x;
}

pc::Action cache(pc::CacheOp kind, std::uint32_t address, std::uint32_t size,
                 pc::Cpu cpu = pc::Cpu::Main) {
  auto x = a(pc::ActionKind::CacheOperation, address, 0, size, cpu);
  x.cache_op = kind;
  return x;
}

struct BenchResult {
  double milliseconds{};
  std::uint64_t checksum{};
  std::vector<std::uint8_t> ram;
  pc::CandidateStats candidate_stats{};
  bool has_candidate_stats{};
};

pc::CandidateStats subtract_stats(const pc::CandidateStats& after,
                                  const pc::CandidateStats& before) {
  return {after.fast_actions - before.fast_actions,
          after.ambiguity_deopts - before.ambiguity_deopts,
          after.slow_replays - before.slow_replays};
}

BenchResult run(pc::MemoryModel& model, const std::vector<pc::Action>& trace,
                std::size_t repetitions) {
  auto* const candidate = dynamic_cast<pc::CandidateMemoryModel*>(&model);
  const auto before = candidate != nullptr ? candidate->candidate_stats()
                                            : pc::CandidateStats{};
  std::uint64_t checksum = 1469598103934665603ULL;
  const auto start = std::chrono::steady_clock::now();
  for (std::size_t repeat = 0; repeat < repetitions; ++repeat) {
    for (const auto& action : trace) {
      if (const auto observed = model.apply(action)) {
        checksum ^= observed->value;
        checksum *= 1099511628211ULL;
      }
    }
  }
  const auto stop = std::chrono::steady_clock::now();
  const auto terminal_digest = model.drain_and_snapshot();
  checksum ^= terminal_digest;
  checksum *= 1099511628211ULL;
  return {std::chrono::duration<double, std::milli>(stop - start).count(),
          checksum, model.physical_ram(),
          candidate != nullptr ? subtract_stats(candidate->candidate_stats(),
                                                before)
                               : pc::CandidateStats{},
          candidate != nullptr};
}

void append_copy(std::vector<pc::Action>& t, std::uint32_t source,
                 std::uint32_t target, std::uint32_t bytes) {
  for (std::uint32_t offset = 0; offset < bytes; offset += 4) {
    t.push_back(a(pc::ActionKind::UncachedWrite, source + offset,
                  0x9e370000U ^ offset));
    t.push_back(a(pc::ActionKind::CachedRead, source + offset));
    t.push_back(a(pc::ActionKind::CachedWrite, target + offset,
                  0x9e370000U ^ offset));
  }
  t.push_back(cache(pc::CacheOp::DWriteback, target, bytes));
}

std::vector<std::pair<std::string, std::vector<pc::Action>>> workloads() {
  using K = pc::ActionKind;
  using C = pc::CacheOp;
  std::vector<std::pair<std::string, std::vector<pc::Action>>> result;

  std::vector<pc::Action> memcpy_trace;
  append_copy(memcpy_trace, 0x1000, 0x5000, 4096);
  result.push_back({"memcpy-4KiB", std::move(memcpy_trace)});

  std::vector<pc::Action> memset_trace;
  for (std::uint32_t offset = 0; offset < 4096; offset += 4) {
    memset_trace.push_back(a(K::CachedWrite, 0x8000 + offset, 0));
  }
  memset_trace.push_back(cache(C::DWriteback, 0x8000, 4096));
  result.push_back({"memset-4KiB", std::move(memset_trace)});

  std::vector<pc::Action> context;
  for (std::uint32_t offset = 0; offset < 512; offset += 4) {
    context.push_back(a(K::CachedWrite, 0xa000 + offset, 0xc0000000U + offset));
  }
  for (std::uint32_t offset = 0; offset < 512; offset += 4) {
    context.push_back(a(K::CachedRead, 0xa000 + offset));
  }
  result.push_back({"context-save-restore", std::move(context)});

  std::vector<pc::Action> relocation;
  for (std::uint32_t offset = 0; offset < 4096; offset += 4) {
    relocation.push_back(a(K::CachedWrite, 0xc000 + offset,
                           0x08000000U + offset));
    relocation.push_back(a(K::CachedRead, 0xc000 + offset));
    relocation.push_back(a(K::CachedWrite, 0xc000 + offset,
                           0x08800000U + offset));
  }
  relocation.push_back(cache(C::DWritebackInvalidate, 0xc000, 4096));
  relocation.push_back(cache(C::IInvalidate, 0xc000, 4096));
  result.push_back({"relocation-loop", std::move(relocation)});

  std::vector<pc::Action> ge;
  for (std::uint32_t offset = 0; offset < 2048; offset += 4) {
    ge.push_back(a(K::CachedWrite, 0x10000 + offset, 0x10000000U | offset));
  }
  ge.push_back(cache(C::DWriteback, 0x10000, 2048));
  for (std::uint32_t offset = 0; offset < 2048; offset += 4) {
    auto read = a(K::DeviceRead, 0x10000 + offset);
    read.agent = pc::Agent::Ge;
    ge.push_back(read);
  }
  result.push_back({"GE-list-build-fetch", std::move(ge)});

  std::vector<pc::Action> audio;
  for (std::uint32_t offset = 0; offset < 4096; offset += 4) {
    audio.push_back(a(K::CachedWrite, 0x12000 + offset, offset ^ 0x55555555));
  }
  audio.push_back(cache(C::DWriteback, 0x12000, 4096));
  for (std::uint32_t offset = 0; offset < 4096; offset += 4) {
    audio.push_back(a(K::DeviceRead, 0x12000 + offset));
  }
  result.push_back({"audio-ring", std::move(audio)});

  std::vector<pc::Action> mailbox;
  for (std::uint32_t n = 0; n < 256; ++n) {
    mailbox.push_back(a(K::CachedWrite, 0x16000, n, 4, pc::Cpu::Main));
    mailbox.push_back(cache(C::DWriteback, 0x16000, 4, pc::Cpu::Main));
    mailbox.push_back(cache(C::DInvalidate, 0x16000, 4,
                            pc::Cpu::MediaEngine));
    mailbox.push_back(a(K::CachedRead, 0x16000, 0, 4,
                        pc::Cpu::MediaEngine));
  }
  result.push_back({"main-ME-mailbox", std::move(mailbox)});
  return result;
}

}  // namespace

int main() {
#ifndef PSP_CRUCIBLE_RELEASE_BENCHMARK
  std::cerr << "Benchmark requires a Release configuration; reconfigure with "
               "-DCMAKE_BUILD_TYPE=Release.\n";
  return EXIT_FAILURE;
#endif
  constexpr std::size_t repetitions = 10;
  constexpr std::size_t samples = 7;
  std::cout << "P0 cache microbenchmark (median of " << samples << " samples, "
            << repetitions << " repetitions/sample; order alternates)\n";
  std::cout << std::left << std::setw(25) << "workload" << std::right
            << std::setw(14) << "strict-ms" << std::setw(16) << "candidate-ms"
            << std::setw(12) << "ratio" << std::setw(10) << "deopts"
            << std::setw(10) << "replays" << '\n';

  bool valid = true;
  for (const auto& [name, trace] : workloads()) {
    const auto differential = pc::run_differential(trace);
    if (!differential.matched) {
      std::cerr << "Differential precheck failed for " << name << ": "
                << differential.message << '\n';
      valid = false;
      continue;
    }
    std::vector<double> strict_times;
    std::vector<double> candidate_times;
    bool same = true;
    bool all_fast = true;
    pc::CandidateStats candidate_stats{};
    for (std::size_t sample = 0; sample < samples; ++sample) {
      auto strict = pc::make_strict_model();
      auto candidate = pc::make_candidate_model();
      BenchResult strict_result;
      BenchResult candidate_result;
      if ((sample & 1U) == 0) {
        strict_result = run(*strict, trace, repetitions);
        candidate_result = run(*candidate, trace, repetitions);
      } else {
        candidate_result = run(*candidate, trace, repetitions);
        strict_result = run(*strict, trace, repetitions);
      }
      same &= strict_result.checksum == candidate_result.checksum &&
              strict_result.ram == candidate_result.ram;
      all_fast &= candidate_result.has_candidate_stats &&
                  candidate_result.candidate_stats.ambiguity_deopts == 0 &&
                  candidate_result.candidate_stats.slow_replays == 0;
      candidate_stats = candidate_result.candidate_stats;
      strict_times.push_back(strict_result.milliseconds);
      candidate_times.push_back(candidate_result.milliseconds);
    }
    std::sort(strict_times.begin(), strict_times.end());
    std::sort(candidate_times.begin(), candidate_times.end());
    const double strict_median = strict_times[samples / 2];
    const double candidate_median = candidate_times[samples / 2];
    valid &= same && all_fast;
    std::cout << std::left << std::setw(25) << name << std::right << std::fixed
              << std::setprecision(3) << std::setw(14) << strict_median
              << std::setw(16) << candidate_median << std::setw(12)
              << candidate_median / strict_median
              << std::setw(10) << candidate_stats.ambiguity_deopts
              << std::setw(10) << candidate_stats.slow_replays
              << (same ? (all_fast ? "" : "  DEOPT") : "  MISMATCH")
              << '\n';
  }
  if (!valid) {
    std::cerr << "Benchmark correctness guard failed.\n";
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
