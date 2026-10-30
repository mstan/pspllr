#pragma once

#include "allegrex_isa.generated.h"

#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>

namespace psprecomp::cpu {

enum class CoreId : std::uint8_t { Main, MediaEngine };
enum class PrivilegeMode : std::uint8_t { Kernel, User };
enum class EntryContext : std::uint8_t { Reset, PspProcess };

enum class FaultKind : std::uint8_t {
  None,
  InstructionFetch,
  DataLoad,
  DataStore,
  UnknownInstruction,
  UnpredictableInstruction,
  ProfileViolation,
  UnimplementedInstruction,
  MemoryBarrierRejected,
  InvalidCpuState,
  ControlTransferInDelaySlot,
};

enum class ExceptionCode : std::uint8_t {
  Interrupt = 0,
  AddressErrorLoad = 4,
  AddressErrorStore = 5,
  InstructionBusError = 6,
  DataBusError = 7,
  Syscall = 8,
  Breakpoint = 9,
  CoprocessorUnusable = 11,
  ArithmeticOverflow = 12,
};

enum class Cop0ExceptionControlProfile : std::uint8_t {
  Unsupported,
  ExceptionManInit,
};

enum class Cop0InterruptControlProfile : std::uint8_t {
  Unsupported,
  InterruptManInit,
};

enum class Cop0StatusProfile : std::uint8_t {
  Unsupported,
  InterruptManImInit,
};

// HW-MTIC-STATUS-IE-001 (docs/hardware-results/HW-MTIC-STATUS-IE-20260912.md):
// on PSP-1000 Main-core kernel execution, MFIC/MTIC rd=0 and CP0 Status bit 0
// are one bit. `mtic rt,$0` writes Status.IE with rt & 1, `mfic` reads
// Status.IE, and an MTC0 Status that changes bit 0 is seen by the very next
// `mfic`. The opt-in profile makes the separate interrupt-control latch a
// mirror of Status bit 0; without it the latch stays the independent
// HW-IRQ-002 state and Status bit 0 is untouched by MTIC.
enum class Cop0InterruptLatchProfile : std::uint8_t {
  Unsupported,
  StatusIeIsLatch,
};

enum class Cop0CountCompareProfile : std::uint8_t {
  Unsupported,
  InterruptManInit,
};

// Group B (beads-tud.23.3): the source-backed 01g ExceptionMan/InterruptMan
// interrupt dispatch path. Under this profile the COP0 control registers the
// exception vector and intrExcepHandler use as context storage (0 EPC, 2
// Status, 3 Cause, 4/5 v0/v1, 8 context frame pointer, 23) are plain
// firmware-owned storage, the three MTC0 Status forms the handler issues are
// admitted, INTC masked/raw pending reads are admitted, and INTC masked
// pending is mirrored into Cause.IP2 at every scheduler boundary.
enum class Cop0InterruptDispatchProfile : std::uint8_t {
  Unsupported,
  InterruptMan01g,
  // Source-backed extension: original ThreadMan sets software IP1 by
  // MFC0/ORI/MTC0, and InterruptMan acknowledges software IP0/IP1 by RMW.
  // Only suspended-latch read-modify-write requests are admitted; generic
  // Cause masks, active delivery and HW-IRQ-001 remain unqualified.
  InterruptMan01gSoftwareCauseRmw,
};

inline constexpr std::uint32_t kCop0CauseInterruptPendingMask = 0x0000ff00U;
inline constexpr std::uint32_t kCop0CauseTimerInterruptPending = 0x00008000U;

struct Cop0State final {
  std::uint32_t status{};
  std::uint32_t cause{};
  // MTC0 Status writes outside the reboot-mask path are admitted only by the
  // opt-in Status IM profile. The profile models the firmware-owned
  // InterruptMan IM-byte initialization forms measured on PSP-1000 hardware:
  // Status := (old & 0xffff00ff) | 0x400, Status := old | 0x200, and
  // Status := old | 0x8000. The IM2 clear-to-set hardware observation
  // qualifies only the literal IM1-set form under its captured conditions.
  // It qualifies only immediate data readback for those IM-only writes, not
  // Status hazards in general, IRQ delivery, or other Status fields.
  Cop0StatusProfile status_profile{Cop0StatusProfile::Unsupported};
  // Measured coupling of the MFIC/MTIC latch to Status bit 0; see the enum.
  // Under the profile every MTIC, MFIC and admitted MTC0 Status keeps
  // interrupt_control_enabled equal to (status & 1), and a mismatch between
  // the two is a fail-closed model inconsistency rather than a guess.
  Cop0InterruptLatchProfile interrupt_latch_profile{
      Cop0InterruptLatchProfile::Unsupported};
  std::uint32_t config{};
  bool config_valid{};
  std::uint32_t register24{};
  bool register24_valid{};
  std::uint32_t epc{};
  std::uint32_t error_epc{};
  std::uint32_t tag_lo{};
  bool tag_lo_valid{};
  std::uint32_t tag_hi{};
  bool tag_hi_valid{};
  std::uint32_t bad_virtual_address{};
  std::uint32_t exception_base{};
  bool exception_base_valid{};
  Cop0ExceptionControlProfile exception_control_profile{
      Cop0ExceptionControlProfile::Unsupported};
  std::uint32_t sccode{};
  // COP0 control-bank index 8, 9, 18, and 25 writes are admitted only by the
  // opt-in ExceptionMan init profile. The profile models the firmware-owned
  // latch writes from the actual PSP-1000 6.61 ExceptionMan instruction
  // sequence, with a live PSP-1000 6.60 snapshot as consistency evidence;
  // reset values, NMI behavior, and profiler storage semantics remain
  // fail-closed.
  // control8 is the exception-table latch. Only the reached zero initializer
  // is qualified; reads and nonzero writes remain closed.
  std::uint32_t control8{};
  bool control8_valid{};
  std::uint32_t control9{};
  bool control9_valid{};
  std::uint32_t control18{};
  bool control18_valid{};
  std::uint32_t control25{};
  bool control25_valid{};
  // COP0 control-bank index 12, 14, 15, and 16 accesses are admitted only by
  // the opt-in interrupt-control profile. The profile models firmware-owned
  // syscall-table, stack-latch, and TCB pointer storage from the reached 6.61
  // InterruptMan/ThreadMan instruction sequences. Value-form storage is a
  // functional inference; reset values, write masks, interrupt stack-switch
  // behavior, and hazards remain fail-closed.
  Cop0InterruptControlProfile interrupt_control_profile{
      Cop0InterruptControlProfile::Unsupported};
  std::uint32_t control12{};
  bool control12_valid{};
  std::uint32_t control14{};
  bool control14_valid{};
  std::uint32_t control15{};
  bool control15_valid{};
  std::uint32_t control16{};
  bool control16_valid{};
  // COP0 control-bank index 13 (uOFW COP0_CTRL_IS_INTERRUPT): the kernel
  // maintains this latch itself as an interrupt-context counter, so it is
  // plain read/write storage with no hardware side effects. Control indices
  // outside the explicit latch/profile set fail closed.
  std::uint32_t interrupt_context{};
  // CP0 Count/Compare timer behavior is admitted only by an opt-in profile.
  // Until guest code writes Compare, timer pending state is unknown and any
  // effective-Cause or interrupt-admission dependency must fail closed rather
  // than assuming a reset/no-timer state. The raw cause field remains external
  // and non-timer Cause state; effective Cause ORs IP7 only when timer state is
  // known.
  Cop0CountCompareProfile count_compare_profile{
      Cop0CountCompareProfile::Unsupported};
  bool count_epoch_valid{};
  std::uint32_t count_epoch_value{};
  std::uint64_t count_epoch_active_cycle{};
  std::uint32_t count_epoch_phase_numerator{};
  bool compare_valid{};
  std::uint32_t compare{};
  bool timer_pending_valid{};
  bool timer_pending{};
  bool timer_deadline_valid{};
  std::uint64_t timer_deadline_active_cycle{};
  // Interrupt dispatch context storage (see Cop0InterruptDispatchProfile).
  // refs/uofw/src/kd/exceptionman/excep.S:40-58 writes control 4/5 (v0/v1),
  // 3 (Cause), 2 (Status) and 0 (EPC) on every exception entry;
  // refs/uofw/src/kd/interruptman/start.S:34-120 and :719-780 read and
  // restore them and write control 8 with the interrupt context frame and
  // control 23. Each is valid only after a guest write or an explicit seed.
  Cop0InterruptDispatchProfile interrupt_dispatch_profile{
      Cop0InterruptDispatchProfile::Unsupported};
  std::uint32_t control0{};
  bool control0_valid{};
  std::uint32_t control2{};
  bool control2_valid{};
  std::uint32_t control3{};
  bool control3_valid{};
  std::uint32_t control4{};
  bool control4_valid{};
  std::uint32_t control5{};
  bool control5_valid{};
  std::uint32_t control23{};
  bool control23_valid{};
};

[[nodiscard]] bool cop0_count_compare_profile_enabled(
    const Cop0State& cop0) noexcept;
[[nodiscard]] std::optional<std::uint32_t> cop0_effective_cause(
    const Cop0State& cop0) noexcept;

struct CpuFault final {
  FaultKind kind{FaultKind::None};
  std::uint32_t pc{};
  std::uint32_t address{};
  std::uint32_t raw_word{};
  allegrex::Diagnostic decode;
  std::string message;
};

struct ExecutionProvenance final {
  std::string module;
  std::string segment;
  std::string edge;
  std::string post_relocation_digest;
  std::string last_executable_writer;
  std::uint64_t instruction_visibility_epoch{};
};

struct Cop1State final {
  // Store uninterpreted words. Host floating-point conversion would destroy
  // signed-zero and NaN payload state used by guest code.
  std::array<std::uint32_t, 32> fpr{};
  std::uint32_t fcr31{};
};

struct VfpuState final {
  struct Prefix final {
    std::uint32_t raw{};
    bool valid{};
    bool pending{};
  };

  // The 7-bit scalar encoding is the architectural identity. Vector and
  // matrix names are overlapping views over these 128 uninterpreted words.
  std::array<std::uint32_t, 128> vpr{};
  // Reset contents are not hardware-defined. Validity prevents deterministic
  // host initialization from becoming an accidental guest reset contract.
  std::array<bool, 128> valid{};
  // Prefix reset contents are likewise not pinned. Producers make their raw
  // state valid and pending; later consumers must apply and clear it atomically.
  Prefix source_prefix;
  Prefix target_prefix;
  Prefix destination_prefix;
};

struct CpuState final {
  explicit CpuState(CoreId core_id, std::uint32_t entry = 0U,
                    EntryContext entry_context = EntryContext::Reset);

  [[nodiscard]] allegrex::CpuProfile profile() const noexcept;
  [[nodiscard]] std::optional<PrivilegeMode> effective_privilege()
      const noexcept;
  void set_base_privilege(PrivilegeMode mode) noexcept;
  [[nodiscard]] std::uint32_t read_gpr(std::uint8_t index) const noexcept;
  void write_gpr(std::uint8_t index, std::uint32_t value) noexcept;
  [[nodiscard]] std::uint32_t read_fpr(std::uint8_t index) const noexcept;
  void write_fpr(std::uint8_t index, std::uint32_t value) noexcept;
  [[nodiscard]] std::uint32_t read_vpr(std::uint8_t index) const noexcept;
  [[nodiscard]] bool vpr_is_valid(std::uint8_t index) const noexcept;
  void write_vpr(std::uint8_t index, std::uint32_t value) noexcept;

  CoreId core;
  std::array<std::uint32_t, 32> gpr{};
  std::uint32_t hi{};
  std::uint32_t lo{};
  std::uint32_t pc{};
  std::uint32_t next_pc{};
  bool in_delay_slot{};
  std::uint32_t delay_slot_owner_pc{};
  bool ll_valid{};
  std::uint32_t ll_address{};
  // A qualified MTC0 Status write can change interrupt-state visibility. MIPS
  // Release 2 documents an EHB mechanism for this class, but Allegrex EHB/SYNC
  // behavior is not yet pinned for this runtime. Until HW-CP0-001 settles the
  // clear path, Status reads fail closed while this marker is set instead of
  // promising read-after-write timing.
  bool cp0_status_readback_hazard{};
  // MFIC/MTIC rd=0 expose a separate immediate 0/1 interrupt-admission
  // latch. Reset and ME values remain invalid until explicitly seeded or
  // written; the PSP process-entry value is hardware-pinned to enabled.
  bool interrupt_control_valid{};
  bool interrupt_control_enabled{};
  Cop0State cop0;
  Cop1State cop1;
  VfpuState vfpu;
  bool pending_exception{};
  bool count_active_cycles_valid{};
  std::uint64_t count_active_cycles{};
  std::uint64_t retired_cycles{};
  std::uint64_t next_event_deadline{std::numeric_limits<std::uint64_t>::max()};
  bool runnable{true};
  CpuFault fault;
  ExecutionProvenance provenance;
};

[[nodiscard]] bool same_cpu_state(const CpuState& left,
                                  const CpuState& right) noexcept;

}  // namespace psprecomp::cpu
