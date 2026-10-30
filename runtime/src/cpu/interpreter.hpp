#pragma once

#include "cpu_state.hpp"
#include "guest_clock.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>

struct PspCompiledRuntime;

namespace psprecomp::cpu {

class CooperativeScheduler;

struct CountClockReadContext final {
  const CountClock* clock{};
  std::uint64_t active_cycle{};
};

enum class MemoryFaultKind : std::uint8_t { AddressError, BusError };

enum class MemoryCapabilityStatus : std::uint8_t {
  Unsupported,
  Rejected,
  Success,
};

enum class MemoryBarrierReason : std::uint8_t {
  CacheOperation,
  DeviceAction,
  ScheduledEvent,
  InterruptAdmission,
  CountTimer,
  Snapshot,
  Synchronization,
};

// Opaque, non-copyable capabilities. Only a Memory implementation can encode
// or inspect them; consumers may retain and present them back to that same
// implementation but cannot construct a valid authority locally.
class MemoryDispatchToken final {
 public:
  MemoryDispatchToken() = default;
  MemoryDispatchToken(const MemoryDispatchToken&) = delete;
  MemoryDispatchToken& operator=(const MemoryDispatchToken&) = delete;
  MemoryDispatchToken(MemoryDispatchToken&&) = delete;
  MemoryDispatchToken& operator=(MemoryDispatchToken&&) = delete;

 private:
  friend class Memory;
  std::array<std::uint64_t, 8> words_{};
};

class CachedStoreLease final {
 public:
  CachedStoreLease() = default;
  CachedStoreLease(const CachedStoreLease&) = delete;
  CachedStoreLease& operator=(const CachedStoreLease&) = delete;
  CachedStoreLease(CachedStoreLease&&) = delete;
  CachedStoreLease& operator=(CachedStoreLease&&) = delete;

 private:
  friend class Memory;
  std::array<std::uint64_t, 16> words_{};
};

// Read-only counterpart to CachedStoreLease.  It is deliberately a separate
// opaque authority so a caller cannot reinterpret a store proof as a read
// proof (or vice versa).  It is an optional compiled-dispatch optimization;
// Unsupported must always be handled through the authoritative generic load.
class CachedLoadLease final {
 public:
  CachedLoadLease() = default;
  CachedLoadLease(const CachedLoadLease&) = delete;
  CachedLoadLease& operator=(const CachedLoadLease&) = delete;
  CachedLoadLease(CachedLoadLease&&) = delete;
  CachedLoadLease& operator=(CachedLoadLease&&) = delete;

 private:
  friend class Memory;
  std::array<std::uint64_t, 16> words_{};
};

class CapturedFetchTicket final {
 public:
  CapturedFetchTicket() = default;
  CapturedFetchTicket(const CapturedFetchTicket&) = delete;
  CapturedFetchTicket& operator=(const CapturedFetchTicket&) = delete;
  CapturedFetchTicket(CapturedFetchTicket&&) = delete;
  CapturedFetchTicket& operator=(CapturedFetchTicket&&) = delete;

 private:
  friend class Memory;
  std::array<std::uint64_t, 16> words_{};
};

struct MemoryFault final {
  MemoryFaultKind kind{MemoryFaultKind::AddressError};
  std::uint32_t address{};
  std::string message;
};

// Fixed-size result returned when an opaque captured-fetch ticket is
// atomically accepted. Failure messages are intentionally excluded: current
// architectural fetch-fault completion depends only on the kind, while the
// address remains part of the exact exit attestation.
struct CapturedFetchOutcome final {
  bool fetched{};
  std::uint32_t word{};
  MemoryFaultKind fault_kind{MemoryFaultKind::AddressError};
  std::uint32_t fault_address{};
};

class Memory {
 public:
  virtual ~Memory() = default;
  // Optional optimization capability. The default is deliberately
  // unavailable: only an authoritative memory implementation may prove that
  // a complete guest span is contiguous cached Main RAM for this exact CPU
  // state. Callers must treat nullopt as an advisory slow-path result.
  [[nodiscard]] virtual std::optional<std::uint32_t>
  cached_main_ram_span_offset(const CpuState&, std::uint32_t,
                              std::uint32_t) const {
    return std::nullopt;
  }
  // Optional cooperative compiled-dispatch capability. Defaults are
  // deliberately unavailable and leave every output untouched.
  [[nodiscard]] virtual MemoryCapabilityStatus begin_dispatch(
      const void*, std::uint64_t, const CpuState&,
      MemoryDispatchToken&) noexcept {
    return MemoryCapabilityStatus::Unsupported;
  }
  [[nodiscard]] virtual bool dispatch_active(
      const void*, const MemoryDispatchToken&,
      const CpuState&) const noexcept {
    return false;
  }
  [[nodiscard]] virtual MemoryCapabilityStatus release_dispatch(
      const void*, const MemoryDispatchToken&) noexcept {
    return MemoryCapabilityStatus::Unsupported;
  }
  [[nodiscard]] virtual MemoryCapabilityStatus acquire_cached_store_lease(
      const MemoryDispatchToken&, const CpuState&, std::uint32_t,
      std::uint32_t, CachedStoreLease&) noexcept {
    return MemoryCapabilityStatus::Unsupported;
  }
  [[nodiscard]] virtual MemoryCapabilityStatus commit_cached_store_lease(
      const MemoryDispatchToken&, const CachedStoreLease&,
      std::uint32_t) noexcept {
    return MemoryCapabilityStatus::Unsupported;
  }
  [[nodiscard]] virtual MemoryCapabilityStatus acquire_cached_load_lease(
      const MemoryDispatchToken&, const CpuState&, std::uint32_t,
      std::uint32_t, CachedLoadLease&) noexcept {
    return MemoryCapabilityStatus::Unsupported;
  }
  // On failure implementations must leave value untouched.  A successful
  // read has exactly the cache-visible effects of its generic cached load.
  [[nodiscard]] virtual MemoryCapabilityStatus read_cached_load_lease(
      const MemoryDispatchToken&, const CachedLoadLease&,
      std::uint32_t&) noexcept {
    return MemoryCapabilityStatus::Unsupported;
  }
  // Optional one-shot post-fetch handoff. Implementations that support it
  // perform the ordinary instruction fetch exactly once while retaining an
  // opaque proof that its complete success-or-failure outcome belongs to this
  // dispatch and complete CPU frontier. Defaults are unsupported and leave
  // outputs untouched.
  [[nodiscard]] virtual MemoryCapabilityStatus capture_compiled_fetch(
      const void*, const MemoryDispatchToken&, const CpuState&,
      std::uint32_t, CapturedFetchTicket&, bool&, std::uint32_t&,
      MemoryFault&) {
    return MemoryCapabilityStatus::Unsupported;
  }
  [[nodiscard]] virtual MemoryCapabilityStatus accept_captured_fetch(
      const void*, const MemoryDispatchToken&, const CapturedFetchTicket&,
      const CpuState&, std::uint32_t, CapturedFetchOutcome&) noexcept {
    return MemoryCapabilityStatus::Unsupported;
  }
  [[nodiscard]] virtual MemoryCapabilityStatus abandon_captured_fetch(
      const void*, const CapturedFetchTicket&) noexcept {
    return MemoryCapabilityStatus::Unsupported;
  }
  [[nodiscard]] virtual MemoryCapabilityStatus dispatch_barrier(
      MemoryBarrierReason) noexcept {
    return MemoryCapabilityStatus::Unsupported;
  }
  // Optional instruction-facing CACHE operation. The default is deliberately
  // unavailable: the interpreter still performs the pre-effect ordering
  // barrier, then preserves the historical fail-closed diagnostic for
  // Unsupported until a memory implementation admits one exact selector.
  [[nodiscard]] virtual MemoryCapabilityStatus execute_cache_instruction(
      const CpuState&, std::uint32_t, std::uint32_t, MemoryFault&) {
    return MemoryCapabilityStatus::Unsupported;
  }
  // Local LL/SC is only qualified for memory domains that can preserve the
  // existing same-agent reservation contract. The default admits legacy test
  // memories; authoritative memories override it to reject unsupported
  // regions before LL load or SC reservation/result effects.
  [[nodiscard]] virtual bool preflight_local_llsc(
      const CpuState&, std::uint32_t, MemoryFault& fault) {
    fault = {};
    return true;
  }
  virtual bool fetch_u32(const CpuState& state, std::uint32_t address,
                         std::uint32_t& value, MemoryFault& fault) = 0;
  virtual bool load(const CpuState& state, std::uint32_t address,
                    std::uint32_t size, std::uint32_t& value,
                    MemoryFault& fault) = 0;
  virtual bool store(const CpuState& state, std::uint32_t address,
                     std::uint32_t value, std::uint32_t size,
                     MemoryFault& fault) = 0;
  // A quad transfer is one guest instruction. Implementations preflight the
  // complete 16-byte range so rejection cannot expose partial register or
  // memory effects.
  virtual bool load_u32x4(const CpuState& state, std::uint32_t address,
                          std::array<std::uint32_t, 4>& values,
                          MemoryFault& fault) = 0;
  virtual bool store_u32x4(const CpuState& state, std::uint32_t address,
                           const std::array<std::uint32_t, 4>& values,
                           MemoryFault& fault) = 0;
  // Partial-quad transfers name selected words within one 16-byte-aligned
  // block. Implementations must validate the complete selected span before
  // any cache, memory, or output effect. The default admits only the existing
  // full-quad operation and rejects narrower masks without effects.
  virtual bool load_u32x4_masked(
      const CpuState& state, std::uint32_t aligned_address,
      std::uint8_t word_mask, std::array<std::uint32_t, 4>& values,
      MemoryFault& fault) {
    if ((aligned_address & 15U) == 0U && word_mask == 0x0fU) {
      return load_u32x4(state, aligned_address, values, fault);
    }
    fault = {MemoryFaultKind::AddressError, aligned_address,
             "atomic masked quad load is unavailable"};
    return false;
  }
  virtual bool store_u32x4_masked(
      const CpuState& state, std::uint32_t aligned_address,
      std::uint8_t word_mask,
      const std::array<std::uint32_t, 4>& values,
      MemoryFault& fault) {
    if ((aligned_address & 15U) == 0U && word_mask == 0x0fU) {
      return store_u32x4(state, aligned_address, values, fault);
    }
    fault = {MemoryFaultKind::AddressError, aligned_address,
             "atomic masked quad store is unavailable"};
    return false;
  }

  bool load_u32(const CpuState& state, const std::uint32_t address,
                std::uint32_t& value, MemoryFault& fault) {
    return load(state, address, 4U, value, fault);
  }
  bool store_u32(const CpuState& state, const std::uint32_t address,
                 const std::uint32_t value, MemoryFault& fault) {
    return store(state, address, value, 4U, fault);
  }

 protected:
  [[nodiscard]] static std::array<std::uint64_t, 8>& token_words(
      MemoryDispatchToken& token) noexcept {
    return token.words_;
  }
  [[nodiscard]] static const std::array<std::uint64_t, 8>& token_words(
      const MemoryDispatchToken& token) noexcept {
    return token.words_;
  }
  [[nodiscard]] static std::array<std::uint64_t, 16>& lease_words(
      CachedStoreLease& lease) noexcept {
    return lease.words_;
  }
  [[nodiscard]] static const std::array<std::uint64_t, 16>& lease_words(
      const CachedStoreLease& lease) noexcept {
    return lease.words_;
  }
  [[nodiscard]] static std::array<std::uint64_t, 16>& lease_words(
      CachedLoadLease& lease) noexcept {
    return lease.words_;
  }
  [[nodiscard]] static const std::array<std::uint64_t, 16>& lease_words(
      const CachedLoadLease& lease) noexcept {
    return lease.words_;
  }
  [[nodiscard]] static std::array<std::uint64_t, 16>& captured_fetch_words(
      CapturedFetchTicket& ticket) noexcept {
    return ticket.words_;
  }
  [[nodiscard]] static const std::array<std::uint64_t, 16>&
  captured_fetch_words(const CapturedFetchTicket& ticket) noexcept {
    return ticket.words_;
  }
};

enum class StepStatus : std::uint8_t {
  NoAction,
  Retired,
  ExceptionEntered,
  InterruptEntered,
  Faulted,
};

struct StepResult final {
  StepStatus status{StepStatus::Faulted};
  std::uint32_t raw_word{};
  const allegrex::InstructionInfo* instruction{};
};

// A fixed reference-execution contract, separate from the legacy partial
// arithmetic corpus. ControlTransport admits a cause-clear control write but
// rejects every scalar computation, including compares, before effects.
enum class ScalarCop1Profile : std::uint8_t {
  CorpusPartial,
  ControlTransport,
};

class Interpreter final {
 public:
  explicit Interpreter(
      ScalarCop1Profile profile = ScalarCop1Profile::CorpusPartial);
  [[nodiscard]] ScalarCop1Profile scalar_cop1_profile() const noexcept {
    return scalar_cop1_profile_;
  }
  [[nodiscard]] bool supports(allegrex::InstructionId id) const noexcept;
  [[nodiscard]] bool interrupt_requested(
      const CpuState& state) const noexcept;
  [[nodiscard]] std::optional<bool> interrupt_requested_known(
      const CpuState& state) const noexcept;
  [[nodiscard]] bool interrupt_eligible(
      const CpuState& state) const noexcept;
  [[nodiscard]] std::optional<bool> interrupt_eligible_known(
      const CpuState& state) const noexcept;
  [[nodiscard]] StepResult step(
      CpuState& state, Memory& memory,
      const CountClockReadContext* count_clock = nullptr) const;

 private:
  const ScalarCop1Profile scalar_cop1_profile_;
  friend class CooperativeScheduler;
  friend struct ::PspCompiledRuntime;
  [[nodiscard]] StepResult admit_interrupt(CpuState& state) const;
  [[nodiscard]] StepResult execute_fetch_failure(
      CpuState& state, MemoryFaultKind kind) const;
  [[nodiscard]] StepResult execute_fetched(
      CpuState& state, Memory& memory, std::uint32_t word,
      const CountClockReadContext* count_clock = nullptr) const;
};

}  // namespace psprecomp::cpu
