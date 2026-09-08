#include "cpu_state.hpp"
#include "guest_clock.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

namespace pc = psprecomp::cpu;

void require(const bool condition, const std::string& detail) {
  if (!condition) throw std::runtime_error(detail);
}

pc::CountClockProfile profile(std::uint32_t seed_count,
                              std::uint64_t seed_cycle,
                              std::uint32_t numerator,
                              std::uint32_t denominator) {
  return {seed_count, seed_cycle, numerator, denominator,
          "synthetic-count-clock-profile",
          "unit-test evidence, not PSP timing"};
}

void require_status(const pc::CountClockRead& read,
                    const pc::CountClockReadStatus status,
                    const std::string& detail) {
  require(read.status == status, detail);
}

void require_count(const pc::CountClockRead& read, const std::uint32_t count,
                   const std::string& detail) {
  require(read.status == pc::CountClockReadStatus::Success &&
              read.count == count,
          detail);
}

void require_invalid(pc::CountClockProfile invalid,
                     const std::string& detail) {
  try {
    const pc::CountClock ignored(std::move(invalid));
    static_cast<void>(ignored);
  } catch (const std::invalid_argument&) {
    return;
  }
  throw std::runtime_error(detail);
}

}  // namespace

int main() {
  try {
    {
      const pc::CountClock clock;
      require(!clock.available(), "default count clock should be unavailable");
      require(!clock.profile().has_value(),
              "default count clock exposed a seeded profile");
      require_status(clock.read_count32(pc::CoreId::Main, 0U),
                     pc::CountClockReadStatus::Unavailable,
                     "unbound count clock did not fail explicitly");
    }

    {
      const pc::CountClock clock(profile(0x12345678U, 1000U, 1U, 4U));
      require(clock.available(), "bound count clock should be available");
      require(clock.profile()->identity == "synthetic-count-clock-profile",
              "bound count clock did not preserve profile identity");
      require(clock.profile()->evidence == "unit-test evidence, not PSP timing",
              "bound count clock did not preserve evidence");
      require(*clock.profile() == profile(0x12345678U, 1000U, 1U, 4U),
              "bound count clock profile equality failed");
      require(clock.same_profile(
                  pc::CountClock(profile(0x12345678U, 1000U, 1U, 4U))),
              "count clock did not expose stable profile comparison");
      require(!clock.same_profile(
                  pc::CountClock(profile(0x12345678U, 1000U, 1U, 5U))),
              "count clock profile comparison missed a changed ratio");
      require_count(clock.read_count32(pc::CoreId::Main, 1000U), 0x12345678U,
                    "count clock did not return seed at epoch");
      require_count(clock.read_count32(pc::CoreId::Main, 1003U), 0x12345678U,
                    "count clock did not floor subtick deltas");
      require_count(clock.read_count32(pc::CoreId::Main, 1004U), 0x12345679U,
                    "count clock did not advance on the denominator boundary");
      require_status(clock.read_count32(pc::CoreId::Main, 999U),
                     pc::CountClockReadStatus::BeforeEpoch,
                     "count clock accepted a cycle before the seed epoch");
      require_status(clock.read_count32(pc::CoreId::MediaEngine, 1000U),
                     pc::CountClockReadStatus::UnsupportedCore,
                     "count clock accepted the Media Engine");
    }

    {
      const pc::CountClock clock(profile(0xfffffff0U, 0U, 1U, 1U));
      require_count(clock.read_count32(pc::CoreId::Main, 32U), 0x00000010U,
                    "count clock did not wrap modulo 2^32");
    }

    {
      const pc::CountClock clock(profile(0U, 0U, 7U, 4U));
      require_count(clock.read_count32(
                        pc::CoreId::Main,
                        std::numeric_limits<std::uint64_t>::max()),
                    0xfffffffeU,
                    "count clock failed a large delta whose product exceeds "
                    "uint64_t");
    }

    {
      const pc::CountClock clock(
          profile(0x89abcdefU, 123456789U, 0xffffffffU, 0xffffffffU));
      require_count(clock.read_count32(
                        pc::CoreId::Main,
                        std::numeric_limits<std::uint64_t>::max()),
                    0x825000d9U,
                    "count clock failed max u32 ratio at a large nonzero "
                    "epoch");
    }

    {
      const pc::CountClock clock(profile(5U, 10U, 1U, 3U));
      const auto phase = clock.phase_numerator(pc::CoreId::Main, 14U);
      require(phase.status == pc::CountClockReadStatus::Success &&
                  phase.phase_numerator == 1U,
              "count clock phase did not preserve fractional active cycles");
      require_status(clock.read_count32_from_epoch(pc::CoreId::Main, 20U, 14U,
                                                   1U, 13U),
                     pc::CountClockReadStatus::BeforeEpoch,
                     "mutable Count epoch accepted a cycle before its epoch");
      require_count(clock.read_count32_from_epoch(pc::CoreId::Main, 20U, 14U,
                                                  1U, 16U),
                    21U,
                    "mutable Count epoch did not include the stored fractional phase");
      require(clock.phase_numerator(pc::CoreId::MediaEngine, 14U).status ==
                  pc::CountClockReadStatus::UnsupportedCore,
              "Count phase accepted the Media Engine");
    }


    {
      auto invalid = profile(0U, 0U, 0U, 1U);
      require_invalid(std::move(invalid),
                      "count clock accepted a zero numerator");
      invalid = profile(0U, 0U, 1U, 0U);
      require_invalid(std::move(invalid),
                      "count clock accepted a zero denominator");
      invalid = profile(0U, 0U, 1U, 1U);
      invalid.identity.clear();
      require_invalid(std::move(invalid),
                      "count clock accepted an empty identity");
      invalid = profile(0U, 0U, 1U, 1U);
      invalid.evidence.clear();
      require_invalid(std::move(invalid),
                      "count clock accepted empty evidence");
    }

    std::cout << "guest count clock passed\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& error) {
    std::cerr << "guest count clock failed: " << error.what() << '\n';
    return EXIT_FAILURE;
  }
}
