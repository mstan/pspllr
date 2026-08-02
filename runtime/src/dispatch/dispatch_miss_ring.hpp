#pragma once

// D7 (PLAN.md "Interpreter floor + coverage feedback") and D12 (PLAN.md
// "Observability: always-on rings, TCP JSON, tripwires, no printf") require a
// dispatch-miss ring: an always-on bounded record of every point where the
// compiled tier could not or did not complete a live instruction and control
// fell to the interpreter floor. CLAUDE.md's required work loop item 7 says
// every runtime execution is followed by inspecting `dispatch_misses.log` and
// the post-mortem report; that file is a DUMP produced on demand from this
// ring, never a live log stream (PRINCIPLES.md "Observability is part of
// correctness": "The TCP server queries history; it does not arm
// observation.").
//
// The ring performs no I/O and no ring-slot allocation on the miss path:
// capacity is fixed at construction, and once full the oldest record is
// silently overwritten. (Copying the record's ExecutionProvenance can still
// allocate for its digest string -- the one allocation `record` may perform;
// under `noexcept`, an out-of-memory there terminates rather than unwinding
// through the dispatcher.) `total_recorded()` keeps counting past capacity so
// a consumer can always compute how many records were evicted before its
// query window.

#include "compiled_registry.hpp"
#include "compiled_runtime.h"
#include "cpu_state.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace psprecomp::dispatch {

// Every site where the compiled dispatcher could not retire the live
// instruction from a compiled block and instead consulted (or deferred to)
// the shared-decoder interpreter floor.
enum class DispatchMissKind : std::uint8_t {
  // registry_.select() found no usable compiled entry for the live CpuState
  // (CompiledSelectionStatus other than Found, restricted to the subset the
  // dispatcher treats as a safe pre-fetch miss). The dispatcher steps exactly
  // one interpreter instruction to make progress.
  RegistryMiss = 0,
  // A selected compiled block began the live instruction and declined via a
  // captured-fetch-eligible exit (fetch fault, content mismatch, unsupported
  // instruction, control-in-delay-slot, data load/store fault, or trapping
  // arithmetic overflow). `replayed` records whether the retained capture was
  // successfully consumed and completed by the interpreter's shared
  // post-fetch body (true) or whether the runtime lacked the optional capture
  // capability and the decline surfaced as a plain terminal exit instead
  // (false) -- PLAN.md D7: "Misses are leads; resolution flows back through
  // the D6 classifier" applies to both outcomes equally.
  CompiledDecline = 1,
};

// One dispatch-miss observation. Field layout intentionally mirrors the two
// evidence classes a post-mortem needs to classify a miss per PRINCIPLES.md
// "Fix the class and close the loop": which decoder/provenance identity was
// executing, and the exact reason/detail the compiled tier or registry gave.
struct DispatchMissRecord final {
  // Monotonic identity, assigned at record time and never reused. Stable
  // across eviction so a consumer can detect and report a gap.
  std::uint64_t sequence{};
  // Scheduler guest-cycle ruler value (PLAN.md D10: "one shared per-
  // instruction cycle-cost function") at the moment of the miss.
  std::uint64_t cycle{};
  DispatchMissKind kind{DispatchMissKind::RegistryMiss};
  // The live guest PC the compiled dispatcher was attempting to service.
  std::uint32_t pc{};
  // RegistryMiss: the CompiledSelectionStatus (as its underlying value).
  // CompiledDecline: the PspCompiledExitReason (as its underlying value).
  std::uint32_t reason{};
  // CompiledDecline only; zero for RegistryMiss.
  std::uint32_t detail{};
  std::uint32_t address{};
  std::uint32_t raw_word{};
  std::uint32_t expected_word{};
  // True only for CompiledDecline entries whose captured fetch was consumed
  // and completed by the interpreter floor. Always false for RegistryMiss,
  // which is itself the interpreter-floor execution.
  bool replayed{};
  // Execution provenance of the CPU state at the time of the miss (module,
  // segment, edge, post-relocation digest, last executable writer, and
  // instruction-visibility epoch) -- the exact fields PRINCIPLES.md's decoder
  // gates and D6 classifier require to attribute a miss to a module/segment.
  cpu::ExecutionProvenance provenance;
};

// Fixed-capacity, always-on, single-writer ring. Constructed once with the
// dispatcher and never re-armed; `record` is the only mutator and is called
// exactly at the two miss sites in compiled_dispatcher.cpp. Readers query a
// snapshot without disturbing the writer -- there is no pause/step here, only
// index-ranged reads over history already captured, per PRINCIPLES.md
// "Cache visibility is value semantics" / D12's "Probes query windows;
// nothing arms at probe time."
class DispatchMissRing final {
 public:
  // Default capacity absent an explicit numeric value in PLAN.md D7/D12 for
  // this specific ring (D12 names the ring but, like the frame/syscall/MMIO/
  // IRQ/handoff/cache rings alongside it, does not pin a capacity number).
  // 4096 is chosen as the minimal faithful default: large enough to survive
  // one scheduler quantum of bursty misses during bring-up without growing
  // unbounded, and identical in kind (power-of-two bound, silent oldest-
  // eviction) to the capacity policy every other named PLAN.md ring uses.
  static constexpr std::size_t kDefaultCapacity = 4096U;

  explicit DispatchMissRing(std::size_t capacity = kDefaultCapacity)
      : capacity_(capacity == 0U ? 1U : capacity) {
    records_.resize(capacity_);
  }

  DispatchMissRing(const DispatchMissRing&) = delete;
  DispatchMissRing& operator=(const DispatchMissRing&) = delete;

  // The always-on hot path called from noexcept dispatcher code; no I/O, no
  // ring growth (see the file comment for the one provenance-string
  // allocation caveat). `sequence`/`cycle` are stamped internally.
  void record(DispatchMissKind kind, std::uint32_t pc, std::uint32_t reason,
              std::uint32_t detail, std::uint32_t address,
              std::uint32_t raw_word, std::uint32_t expected_word,
              bool replayed, const cpu::ExecutionProvenance& provenance,
              std::uint64_t cycle) noexcept {
    DispatchMissRecord entry;
    entry.sequence = total_recorded_;
    entry.cycle = cycle;
    entry.kind = kind;
    entry.pc = pc;
    entry.reason = reason;
    entry.detail = detail;
    entry.address = address;
    entry.raw_word = raw_word;
    entry.expected_word = expected_word;
    entry.replayed = replayed;
    entry.provenance = provenance;
    records_[static_cast<std::size_t>(total_recorded_ % capacity_)] =
        std::move(entry);
    ++total_recorded_;
  }

  [[nodiscard]] std::size_t capacity() const noexcept { return capacity_; }

  // Records currently retained (<= capacity()).
  [[nodiscard]] std::size_t size() const noexcept {
    return total_recorded_ < capacity_ ? static_cast<std::size_t>(total_recorded_)
                                       : capacity_;
  }

  // Ever-incrementing count, including evicted records. total_recorded() -
  // size() is exactly the number of records evicted so far.
  [[nodiscard]] std::uint64_t total_recorded() const noexcept {
    return total_recorded_;
  }

  // The oldest sequence number still held, or total_recorded() if empty.
  [[nodiscard]] std::uint64_t oldest_retained_sequence() const noexcept {
    return total_recorded_ > capacity_ ? total_recorded_ - capacity_ : 0U;
  }

  // Index-ranged query over history: returns every retained record with
  // sequence in [from_sequence, total_recorded()), oldest first. A
  // from_sequence older than oldest_retained_sequence() silently starts at
  // the oldest still-retained record -- the caller can detect that gap by
  // comparing its requested from_sequence against oldest_retained_sequence().
  [[nodiscard]] std::vector<DispatchMissRecord> query(
      std::uint64_t from_sequence) const {
    std::vector<DispatchMissRecord> out;
    const auto oldest = oldest_retained_sequence();
    auto start = from_sequence < oldest ? oldest : from_sequence;
    out.reserve(start >= total_recorded_
                    ? 0U
                    : static_cast<std::size_t>(total_recorded_ - start));
    for (auto seq = start; seq < total_recorded_; ++seq) {
      out.push_back(records_[static_cast<std::size_t>(seq % capacity_)]);
    }
    return out;
  }

  [[nodiscard]] std::vector<DispatchMissRecord> query_all() const {
    return query(0U);
  }

 private:
  std::size_t capacity_;
  std::uint64_t total_recorded_{};
  std::vector<DispatchMissRecord> records_;
};

// Renders the human-readable dispatch_misses.log line for one record. Public
// so both the post-mortem dump writer and tests share exactly one format.
[[nodiscard]] std::string format_dispatch_miss_record(
    const DispatchMissRecord& record);

// Post-mortem DUMP of the complete retained ring to `path`, one
// format_dispatch_miss_record() line per record, oldest first, plus a header
// line reporting capacity/total_recorded/evicted. This is called on demand
// after a run (CLAUDE.md work-loop item 7); it is never invoked from the
// miss-recording path itself, so the ring stays a pure in-memory structure
// with no I/O on the hot path.
//
// Returns false only on an I/O failure opening/writing `path`.
[[nodiscard]] bool dump_dispatch_misses_log(const DispatchMissRing& ring,
                                            const std::string& path);

}  // namespace psprecomp::dispatch
