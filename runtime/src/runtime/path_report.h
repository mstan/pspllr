// SPDX-License-Identifier: MIT
#pragma once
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
struct Frames {
  uint64_t start = 0, mark = 0, frames = 0, total = 0, lastWall = 0,
           bookkeepingNs = 0;
  std::array<uint64_t, 3> current{}, last{}, totals{};
  unsigned stage = 0;
  void Begin() {
    start = mark = Ns();
    current = {};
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
  void End() {
    if (!start)
      return;
    const auto now = Ns();
    current[stage] += now - mark;
    lastWall = now - start;
    last = current;
    for (size_t i = 0; i < 3; ++i)
      totals[i] += last[i];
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
      << "},\"totals\":{\"controlWaitNs\":" << totals[0]
      << ",\"guestAndServicesNs\":" << totals[1]
      << ",\"renderPresentNs\":" << totals[2] << "}}";
    return o.str();
  }
};
inline Frames frameRecord;
inline uint64_t interpretedInstructions = 0;
} // namespace PspllrPathReport
