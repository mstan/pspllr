#include "guest_clock.hpp"

#include "cpu_state.hpp"

#include <stdexcept>
#include <utility>

namespace psprecomp::cpu {
namespace {

void validate_profile(const CountClockProfile& profile) {
  if (profile.ticks_per_cycle_numerator == 0U ||
      profile.ticks_per_cycle_denominator == 0U) {
    throw std::invalid_argument(
        "Count clock profile requires a positive ticks-per-cycle ratio");
  }
  if (profile.identity.empty() || profile.evidence.empty()) {
    throw std::invalid_argument(
        "Count clock profile requires identity and evidence");
  }
}

std::uint32_t scaled_delta_mod32(
    const std::uint64_t delta, const std::uint32_t numerator,
    const std::uint32_t denominator) noexcept {
  // Let delta = q * denominator + r. Then floor(delta * n / denominator)
  // is q * n + floor(r * n / denominator). Only the result modulo 2^32 is
  // needed, so q is reduced to its low 32 bits before multiplying. Both
  // low32(q) * n and r * n fit in uint64_t because every factor is <= u32max.
  const auto quotient = delta / denominator;
  const auto remainder = static_cast<std::uint32_t>(delta % denominator);

  const auto quotient_low_product =
      static_cast<std::uint64_t>(static_cast<std::uint32_t>(quotient)) *
      numerator;
  const auto remainder_product =
      static_cast<std::uint64_t>(remainder) * numerator;

  auto advance = static_cast<std::uint32_t>(quotient_low_product);
  advance += static_cast<std::uint32_t>(remainder_product / denominator);
  return advance;
}

}  // namespace

bool operator==(const CountClockProfile& left,
                const CountClockProfile& right) noexcept {
  return left.seed_count == right.seed_count &&
         left.seed_cycle == right.seed_cycle &&
         left.ticks_per_cycle_numerator == right.ticks_per_cycle_numerator &&
         left.ticks_per_cycle_denominator ==
             right.ticks_per_cycle_denominator &&
         left.identity == right.identity && left.evidence == right.evidence;
}

bool operator!=(const CountClockProfile& left,
                const CountClockProfile& right) noexcept {
  return !(left == right);
}

CountClock::CountClock() noexcept : profile_(std::nullopt) {}

CountClock::CountClock(CountClockProfile profile)
    : profile_(std::move(profile)) {
  validate_profile(*profile_);
}

bool CountClock::available() const noexcept { return profile_.has_value(); }

const std::optional<CountClockProfile>& CountClock::profile() const noexcept {
  return profile_;
}

bool CountClock::same_profile(const CountClock& other) const noexcept {
  return profile_ == other.profile_;
}

CountClockPhaseRead CountClock::phase_numerator(
    const CoreId core, const std::uint64_t cycle) const noexcept {
  if (!profile_.has_value()) {
    return {CountClockReadStatus::Unavailable, 0U};
  }
  if (core != CoreId::Main) {
    return {CountClockReadStatus::UnsupportedCore, 0U};
  }
  if (cycle < profile_->seed_cycle) {
    return {CountClockReadStatus::BeforeEpoch, 0U};
  }

  const auto delta = cycle - profile_->seed_cycle;
  const auto remainder =
      static_cast<std::uint32_t>(delta % profile_->ticks_per_cycle_denominator);
  const auto product = static_cast<std::uint64_t>(remainder) *
                       profile_->ticks_per_cycle_numerator;
  return {CountClockReadStatus::Success,
          static_cast<std::uint32_t>(
              product % profile_->ticks_per_cycle_denominator)};
}

CountClockRead CountClock::read_count32_from_epoch(
    const CoreId core, const std::uint32_t epoch_value,
    const std::uint64_t epoch_cycle,
    const std::uint32_t epoch_phase_numerator,
    const std::uint64_t cycle) const noexcept {
  if (!profile_.has_value()) {
    return {CountClockReadStatus::Unavailable, 0U};
  }
  if (core != CoreId::Main) {
    return {CountClockReadStatus::UnsupportedCore, 0U};
  }
  if (epoch_phase_numerator >= profile_->ticks_per_cycle_denominator) {
    return {CountClockReadStatus::Unavailable, 0U};
  }
  if (cycle < epoch_cycle) {
    return {CountClockReadStatus::BeforeEpoch, 0U};
  }

  const auto delta = cycle - epoch_cycle;
  const auto numerator = profile_->ticks_per_cycle_numerator;
  const auto denominator = profile_->ticks_per_cycle_denominator;
  const auto quotient = delta / denominator;
  const auto remainder = static_cast<std::uint32_t>(delta % denominator);
  const auto quotient_low_product =
      static_cast<std::uint64_t>(static_cast<std::uint32_t>(quotient)) *
      numerator;
  const auto remainder_product =
      static_cast<std::uint64_t>(remainder) * numerator +
      epoch_phase_numerator;

  auto advance = static_cast<std::uint32_t>(quotient_low_product);
  advance += static_cast<std::uint32_t>(remainder_product / denominator);
  return {CountClockReadStatus::Success,
          static_cast<std::uint32_t>(epoch_value + advance)};
}

CountClockRead CountClock::read_count32(const CoreId core,
                                        const std::uint64_t cycle) const
    noexcept {
  if (!profile_.has_value()) {
    return {CountClockReadStatus::Unavailable, 0U};
  }
  if (core != CoreId::Main) {
    return {CountClockReadStatus::UnsupportedCore, 0U};
  }
  if (cycle < profile_->seed_cycle) {
    return {CountClockReadStatus::BeforeEpoch, 0U};
  }

  const auto delta = cycle - profile_->seed_cycle;
  const auto advance =
      scaled_delta_mod32(delta, profile_->ticks_per_cycle_numerator,
                         profile_->ticks_per_cycle_denominator);
  return {CountClockReadStatus::Success,
          static_cast<std::uint32_t>(profile_->seed_count + advance)};
}

}  // namespace psprecomp::cpu
