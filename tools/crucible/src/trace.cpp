#include "crucible/cache.hpp"

#include <algorithm>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace psp::crucible {
namespace {

class XorShift64Star {
 public:
  explicit XorShift64Star(std::uint64_t seed)
      : state_(seed == 0 ? 0x9e3779b97f4a7c15ULL : seed) {}

  std::uint64_t next() {
    state_ ^= state_ >> 12;
    state_ ^= state_ << 25;
    state_ ^= state_ >> 27;
    return state_ * 0x2545f4914f6cdd1dULL;
  }

 private:
  std::uint64_t state_;
};

const char* kind_name(ActionKind kind) {
  switch (kind) {
    case ActionKind::CachedRead: return "cached-read";
    case ActionKind::CachedWrite: return "cached-write";
    case ActionKind::UncachedRead: return "uncached-read";
    case ActionKind::UncachedWrite: return "uncached-write";
    case ActionKind::DeviceRead: return "device-read";
    case ActionKind::DeviceWrite: return "device-write";
    case ActionKind::InstructionFetch: return "ifetch";
    case ActionKind::CacheOperation: return "cache-op";
  }
  return "invalid";
}

const char* cache_op_name(CacheOp op) {
  switch (op) {
    case CacheOp::DWriteback: return "d-writeback";
    case CacheOp::DInvalidate: return "d-invalidate";
    case CacheOp::DWritebackInvalidate: return "d-writeback-invalidate";
    case CacheOp::IInvalidate: return "i-invalidate";
  }
  return "invalid";
}

bool multiply_overflows(std::size_t left, std::size_t right) {
  return right != 0 && left > std::numeric_limits<std::size_t>::max() / right;
}

void validate_trace_geometry(const CacheGeometry& geometry,
                             std::size_t ram_size) {
  if (geometry.line_size < 4 ||
      (geometry.line_size & (geometry.line_size - 1)) != 0 ||
      geometry.set_count == 0 || geometry.way_count == 0 ||
      geometry.line_size > ram_size ||
      geometry.line_size > std::numeric_limits<std::uint32_t>::max() ||
      geometry.set_count > std::numeric_limits<std::uint32_t>::max() ||
      geometry.way_count > std::numeric_limits<std::uint32_t>::max() ||
      geometry.replacement != ReplacementPolicy::LeastRecentlyUsed) {
    throw std::invalid_argument("invalid random-trace cache geometry");
  }
  if (multiply_overflows(geometry.set_count, geometry.way_count)) {
    throw std::invalid_argument("random-trace cache line count overflows");
  }
  const auto line_count = geometry.set_count * geometry.way_count;
  if (multiply_overflows(line_count, geometry.line_size) ||
      line_count * geometry.line_size > ram_size ||
      ram_size % geometry.line_size != 0) {
    throw std::invalid_argument("random-trace cache capacity/RAM is invalid");
  }
}

void validate_trace_profile(std::size_t ram_size, const CacheProfile& profile) {
  if (ram_size < 4 ||
      ram_size > std::numeric_limits<std::uint32_t>::max()) {
    throw std::invalid_argument("random-trace RAM is not addressable");
  }
  validate_trace_geometry(profile.main_cpu, ram_size);
  validate_trace_geometry(profile.media_engine, ram_size);
}

}  // namespace

CacheProfile default_cache_profile() {
  CacheProfile profile;
  profile.main_cpu = {kPspLineSize, 128, 2,
                      ReplacementPolicy::LeastRecentlyUsed};
  profile.media_engine = {kPspLineSize, 128, 2,
                          ReplacementPolicy::LeastRecentlyUsed};
  profile.media_engine_geometry_pinned = false;
  return profile;
}

CacheProfile legacy_64_set_4_way_profile_for_sensitivity() {
  auto profile = default_cache_profile();
  profile.main_cpu = {kPspLineSize, 64, 4,
                      ReplacementPolicy::LeastRecentlyUsed};
  return profile;
}

DifferentialResult run_differential(const std::vector<Action>& trace,
                                    std::size_t ram_size,
                                    CacheProfile profile) {
  auto strict = make_strict_model(ram_size, profile);
  auto candidate = make_candidate_model(ram_size, profile);
  auto result = run_differential_models(trace, *strict, *candidate);
  result.candidate_stats = candidate->candidate_stats();
  return result;
}

DifferentialResult run_differential_models(const std::vector<Action>& trace,
                                           MemoryModel& strict,
                                           MemoryModel& candidate) {
  for (std::size_t index = 0; index < trace.size(); ++index) {
    try {
      const auto expected = strict.apply(trace[index]);
      const auto actual = candidate.apply(trace[index]);
      if (expected.has_value() != actual.has_value() ||
          (expected && (expected->value != actual->value ||
                        expected->label != actual->label))) {
        std::ostringstream out;
        out << "observation mismatch at action " << index << ": "
            << describe(trace[index]);
        if (expected) out << ", strict=0x" << std::hex << expected->value;
        if (actual) out << ", candidate=0x" << std::hex << actual->value;
        return {false, index, out.str()};
      }
      // Physical RAM is directly observable by bus masters. Compare it after
      // every action, not merely after explicit read observations.
      if (strict.physical_ram() != candidate.physical_ram()) {
        const auto mismatch = std::mismatch(strict.physical_ram().begin(),
                                            strict.physical_ram().end(),
                                            candidate.physical_ram().begin());
        const auto address = static_cast<std::size_t>(
            mismatch.first - strict.physical_ram().begin());
        std::ostringstream out;
        out << "physical RAM mismatch at action " << index << ": "
            << describe(trace[index]) << ", first byte addr=0x" << std::hex
            << address << " strict=0x" << static_cast<unsigned>(*mismatch.first)
            << " candidate=0x" << static_cast<unsigned>(*mismatch.second);
        return {false, index, out.str()};
      }
    } catch (const std::exception& error) {
      return {false, index,
              "exception at action " + std::to_string(index) + ": " +
                  error.what() + " (" + describe(trace[index]) + ")"};
    }
  }
  if (strict.physical_ram() != candidate.physical_ram()) {
    return {false, trace.size(),
            "terminal physical RAM mismatch after " +
                std::to_string(trace.size()) + " actions"};
  }
  const auto strict_snapshot = strict.architectural_snapshot();
  const auto candidate_snapshot = candidate.architectural_snapshot();
  if (!(strict_snapshot == candidate_snapshot)) {
    return {false, trace.size(),
            "terminal architectural cache snapshot mismatch after " +
                std::to_string(trace.size()) + " actions"};
  }
  return {true, trace.size(),
          "matched " + std::to_string(trace.size()) +
              " actions, physical RAM, and non-mutating cache snapshot"};
}

std::vector<Action> make_random_trace(std::uint64_t seed,
                                      std::size_t action_count,
                                      std::size_t ram_size,
                                      CacheProfile profile) {
  validate_trace_profile(ram_size, profile);
  XorShift64Star random(seed);
  std::vector<Action> trace;
  if (action_count > trace.max_size()) {
    throw std::invalid_argument("random trace action count is too large");
  }
  trace.reserve(action_count);
  for (std::size_t index = 0; index < action_count; ++index) {
    Action action;
    action.kind = static_cast<ActionKind>(random.next() % 8);
    action.cpu = (random.next() & 1) ? Cpu::Main : Cpu::MediaEngine;
    action.agent = (random.next() & 1) ? Agent::Dma : Agent::Ge;
    action.value = static_cast<std::uint32_t>(random.next());
    (void)random.next();

    if (action.kind == ActionKind::CacheOperation) {
      action.cache_op = static_cast<CacheOp>(random.next() % 4);
      const auto max_range = std::min<std::size_t>(256, ram_size);
      action.size = static_cast<std::uint32_t>(
          1 + random.next() % max_range);
    } else {
      static constexpr std::uint32_t sizes[] = {1, 2, 4};
      action.size = sizes[random.next() % 3];
    }

    const std::size_t max_address = ram_size - action.size;
    action.address = static_cast<std::uint32_t>(random.next() % (max_address + 1));
    // Force regular conflict-set pressure and line-crossing scalar accesses.
    const auto& geometry = action.cpu == Cpu::Main ? profile.main_cpu
                                                   : profile.media_engine;
    const auto ram_line_count = ram_size / geometry.line_size;
    if (index % 19 == 0 && action.size == 4 && ram_line_count > 1) {
      const auto boundary_line =
          1 + random.next() % (ram_line_count - 1);
      action.address = static_cast<std::uint32_t>(
          boundary_line * geometry.line_size - 2);
    } else if (index % 23 == 0 && action.size <= 4) {
      const std::size_t stride = geometry.set_count * geometry.line_size;
      const auto stride_slots = ram_size / stride;
      action.address = static_cast<std::uint32_t>(
          (random.next() % stride_slots) * stride);
      if (action.address + action.size > ram_size) action.address = 0;
    }
    trace.push_back(action);
  }
  return trace;
}

std::string describe(const Action& action) {
  std::ostringstream out;
  out << kind_name(action.kind) << " cpu="
      << (action.cpu == Cpu::Main ? "main" : "me") << " addr=0x" << std::hex
      << action.address << " size=" << std::dec << action.size << " value=0x"
      << std::hex << action.value;
  if (action.kind == ActionKind::CacheOperation) {
    out << " op=" << cache_op_name(action.cache_op);
  }
  if (action.kind == ActionKind::DeviceRead ||
      action.kind == ActionKind::DeviceWrite) {
    out << " agent=" << (action.agent == Agent::Dma ? "dma" : "ge");
  }
  return out.str();
}

}  // namespace psp::crucible
