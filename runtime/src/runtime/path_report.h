// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <sstream>
#include <string>

namespace PspllrPathReport {
// Wall-clock partitions on the harness thread. Guest execution includes its
// synchronous HLE, graphics and audio calls; worker CPU time is not added to
// wall time. No pixel readbacks, recording, allocations or I/O per frame.
using Clock = std::chrono::steady_clock;
inline uint64_t Ns() {
  return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
             Clock::now().time_since_epoch())
      .count();
}
// One finished frame. guestUs is the guest clock at its end, so a window of the
// ring gives guest time against busy time.
struct FrameTime {
  uint64_t guestUs = 0;
  uint32_t wallNs = 0, controlNs = 0, guestNs = 0, renderNs = 0, pacedNs = 0,
           presentNs = 0;
};
struct Frames {
  // Waits inside the three partitions, never added to them: paced is time spent
  // sleeping until the frame is due, present is time inside the swap call.
  uint64_t paced = 0, present = 0, lastPaced = 0, lastPresent = 0,
           pacedTotal = 0, presentTotal = 0;
  std::array<FrameTime, 16384> ring{};
  uint64_t start = 0, mark = 0, frames = 0, total = 0, lastWall = 0,
           bookkeepingNs = 0;
  std::array<uint64_t, 3> current{}, last{}, totals{};
  unsigned stage = 0;
  void Begin() {
    start = mark = Ns();
    current = {};
    paced = present = 0;
    stage = 0;
    bookkeepingNs += Ns() - mark;
  }
  void Stage(unsigned next) {
    if (!start)
      return;
    const auto now = Ns();
    current[stage] += now - mark;
    mark = now;
    stage = next;
    bookkeepingNs += Ns() - now;
  }
  void End(uint64_t guestUs = 0) {
    if (!start)
      return;
    const auto now = Ns();
    current[stage] += now - mark;
    lastWall = now - start;
    last = current;
    for (size_t i = 0; i < 3; ++i)
      totals[i] += last[i];
    lastPaced = paced;
    lastPresent = present;
    pacedTotal += paced;
    presentTotal += present;
    const auto ns = [](uint64_t value) {
      return (uint32_t)std::min<uint64_t>(value, UINT32_MAX);
    };
    ring[frames % ring.size()] = {guestUs,     ns(lastWall), ns(last[0]),
                                  ns(last[1]), ns(last[2]),  ns(paced),
                                  ns(present)};
    ++frames;
    total += lastWall;
    start = 0;
    bookkeepingNs += Ns() - now;
  }
  std::string JSON() const {
    std::ostringstream o;
    o << "{\"scope\":\"harness-thread wall; guest includes synchronous "
         "services; no worker double counting\",\"frames\":"
      << frames << ",\"bookkeepingNs\":" << bookkeepingNs
      << ",\"totalNs\":" << total << ",\"lastFrameNs\":" << lastWall
      << ",\"last\":{\"controlWaitNs\":" << last[0]
      << ",\"guestAndServicesNs\":" << last[1]
      << ",\"renderPresentNs\":" << last[2]
      << ",\"pacedSleepNs\":" << lastPaced
      << ",\"presentCallNs\":" << lastPresent
      << "},\"totals\":{\"controlWaitNs\":" << totals[0]
      << ",\"guestAndServicesNs\":" << totals[1]
      << ",\"renderPresentNs\":" << totals[2]
      << ",\"pacedSleepNs\":" << pacedTotal
      << ",\"presentCallNs\":" << presentTotal << "}}";
    return o.str();
  }
};
inline Frames frameRecord;
// Attribute the enclosing scope to one of the waits above.
struct Wait {
  uint64_t &sum;
  const uint64_t start = Ns();
  explicit Wait(uint64_t &target) : sum(target) {}
  Wait(const Wait &) = delete;
  Wait &operator=(const Wait &) = delete;
  ~Wait() { sum += Ns() - start; }
};
// Where loud sound comes from. A row is one block that holds a sample at or past
// the 16-bit limit, in a source or in the result, so quiet play costs no rows.
struct AudioLevel {
  uint64_t guestUs = 0;
  int32_t peak = 0;        // Largest result before it is clamped to 16 bits.
  uint16_t stage = 0;      // 0: software synthesizer, 1: output mixer.
  uint16_t sources = 0;    // Voices or channels that were playing.
  uint16_t sourceFull = 0; // Input samples already at the limit.
  uint16_t atLimit = 0;    // Result samples exactly at the limit.
  uint16_t clamped = 0;    // Result samples past it: made by this stage.
};
struct AudioLevels {
  std::array<AudioLevel, 4096> ring{};
  uint64_t rows = 0;
  std::array<uint64_t, 2> blocks{};
  AudioLevel now;
  static bool Full(int32_t v) { return v >= 32767 || v <= -32768; }
  template <class Sample> void Source(const Sample *samples, unsigned count) {
    ++now.sources;
    for (unsigned i = 0; i < count; ++i)
      now.sourceFull += Full((int32_t)samples[i]);
  }
  void Result(int32_t v) {
    now.peak = std::max(now.peak, v < 0 ? -v : v);
    if (v > 32767 || v < -32768)
      ++now.clamped;
    else if (Full(v))
      ++now.atLimit;
  }
  void End(unsigned stage, uint64_t guestUs) {
    ++blocks[stage];
    if (now.sourceFull || now.atLimit || now.clamped) {
      now.stage = (uint16_t)stage;
      now.guestUs = guestUs;
      ring[rows++ % ring.size()] = now;
    }
    now = {};
  }
};
inline AudioLevels voiceLevels, outputLevels;
inline uint64_t interpretedInstructions = 0;
} // namespace PspllrPathReport
