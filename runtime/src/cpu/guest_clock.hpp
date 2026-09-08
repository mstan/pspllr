#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace psprecomp::cpu {

enum class CoreId : std::uint8_t;

struct CountClockProfile final {
  std::uint32_t seed_count{};
  std::uint64_t seed_cycle{};
  std::uint32_t ticks_per_cycle_numerator{};
  std::uint32_t ticks_per_cycle_denominator{};
  std::string identity;
  std::string evidence;
};

[[nodiscard]] bool operator==(const CountClockProfile& left,
                              const CountClockProfile& right) noexcept;
[[nodiscard]] bool operator!=(const CountClockProfile& left,
                              const CountClockProfile& right) noexcept;

enum class CountClockReadStatus : std::uint8_t {
  Success,
  Unavailable,
  UnsupportedCore,
  BeforeEpoch,
};

struct CountClockRead final {
  CountClockReadStatus status{CountClockReadStatus::Unavailable};
  std::uint32_t count{};

  [[nodiscard]] bool ok() const noexcept {
    return status == CountClockReadStatus::Success;
  }
};

struct CountClockPhaseRead final {
  CountClockReadStatus status{CountClockReadStatus::Unavailable};
  std::uint32_t phase_numerator{};

  [[nodiscard]] bool ok() const noexcept {
    return status == CountClockReadStatus::Success;
  }
};

class CountClock final {
 public:
  CountClock() noexcept;
  explicit CountClock(CountClockProfile profile);

  [[nodiscard]] bool available() const noexcept;
  [[nodiscard]] const std::optional<CountClockProfile>& profile()
      const noexcept;
  [[nodiscard]] bool same_profile(const CountClock& other) const noexcept;
  [[nodiscard]] CountClockRead read_count32(CoreId core,
                                            std::uint64_t cycle) const noexcept;
  [[nodiscard]] CountClockPhaseRead phase_numerator(
      CoreId core, std::uint64_t cycle) const noexcept;
  [[nodiscard]] CountClockRead read_count32_from_epoch(
      CoreId core, std::uint32_t epoch_value, std::uint64_t epoch_cycle,
      std::uint32_t epoch_phase_numerator, std::uint64_t cycle) const noexcept;

 private:
  const std::optional<CountClockProfile> profile_;
};

}  // namespace psprecomp::cpu
