#pragma once

#include "aes128.hpp"
#include "device_interrupt_sink.hpp"
#include "interpreter.hpp"
#include "kirk_personalization.hpp"
#include "kirk_private.hpp"
#include "kirk_static.hpp"
#include "machine_memory.hpp"
#include "mmio_device.hpp"
#include "scheduler.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace psprecomp::devices {

constexpr std::uint32_t kKirkMmioPhysicalBase = 0x1de00000U;
constexpr std::uint32_t kKirkCompleteEventKind = 0x4b433038U;
constexpr std::uint32_t kKirkCommand8CompleteEventKind = kKirkCompleteEventKind;

// refs/uofw/include/common/hardware.h:88-90.
constexpr std::uint32_t kKirkStatusPhase1Finish = 0x01U;
constexpr std::uint32_t kKirkStatusPhase2Finish = 0x02U;
constexpr std::uint32_t kKirkStatusNeedPhase2 = 0x10U;

// memlmd_02.c:34 KIRK_INTERRUPT 0x18; INTC bank 0 bit 24.
constexpr std::size_t kKirkInterruptBank = 0U;
constexpr std::uint32_t kKirkInterruptSourceBit = 1U << 24U;

// Opt-in model of the asynchronous KIRK command interface as memlmd command 8
// uses it: the 0x20/0x24 async processing patterns, the 0x08 error clear, the
// phase-2 dispatch shape, the status bit field, and the phase-completion
// interrupt output. Present only when the boot handoff selects it; when absent
// the device behaves exactly as it did before the async model existed.
//
// The three behaviours that were unqualified when this model was first written
// are now measured on a PSP-1000 (HW-KIRK-ASYNC-IRQ-001), so the profile has no
// policy knobs: starting clears the status, completion raises IRQ 24 exactly
// when (status & arm_pattern) != 0, and 0x28 clears the written bits with the
// interrupt line following the same predicate.
struct KirkAsyncInterfaceProfile final {
  std::string profile_identity;
  std::string evidence_identity;
};

// Opt-in source-backed exception for the command-17 destination register.
// The measured API capture accepts NULL/size-zero output; firmware source
// connects that argument to this register. The ordinary DMA path remains
// unchanged unless this profile is selected.
struct KirkCommand17NullDestinationProfile final {
  std::string profile_identity;
  std::string evidence_identity;
};

// Where the async state machine stands between 0x20 and 0x24. Only meaningful
// when the async interface profile is configured.
enum class KirkAsyncStage : std::uint8_t {
  Idle,
  Armed,
  Started,
  Completed,
  Acknowledged,
};

struct KirkStaticKeyProfile final {
  crypto::AesBlock command7_seed43_key{};
  crypto::AesBlock command1_keyslot2_key{};
  std::string profile_identity;
  std::string evidence_identity;
};

struct KirkCommand15CapturedProfile final {
  std::uint32_t source{};
  std::uint32_t destination{};
  std::array<std::uint8_t, 28U> input{};
  std::array<std::uint8_t, 28U> output{};
  std::uint32_t result{};
  std::uint64_t latency_cycles{};
  std::string profile_identity;
  std::string evidence_identity;
  std::string timing_evidence;
};

struct KirkDeviceConfig final {
  crypto::AesBlock mesh1{};
  crypto::AesBlock mesh2{};
  std::string mesh_identity;
  std::uint64_t command8_latency_cycles{};
  std::string timing_evidence;
  bool cpu_interface_initialized{};
  std::string initialization_evidence;
  std::optional<std::uint64_t> command11_latency_cycles;
  std::string command11_timing_evidence;
  std::optional<std::uint64_t> command17_latency_cycles;
  std::string command17_timing_evidence;
  std::optional<KirkStaticKeyProfile> static_keys;
  std::optional<std::uint64_t> command7_latency_cycles;
  std::string command7_timing_evidence;
  std::optional<std::uint64_t> command1_latency_cycles;
  std::string command1_timing_evidence;
  std::optional<KirkCommand15CapturedProfile> command15_captured_profile{};
  std::optional<KirkAsyncInterfaceProfile> async_interface{};
  std::optional<KirkCommand17NullDestinationProfile>
      command17_null_destination_profile{};
};

struct KirkTransactionReport final {
  std::uint64_t transaction_id{};
  std::uint64_t deadline{};
  std::uint32_t command{};
  std::uint32_t result{};
  std::uint32_t source{};
  std::uint32_t destination{};
  std::uint32_t input_size{};
  std::uint32_t output_size{};
  std::string input_sha256;
  std::string output_sha256;
  std::string mesh_identity;
  std::string mesh_digest;
  std::string curve_parameter_sha256;
  std::string public_key_sha256;
  std::string static_key_profile_identity;
  std::string static_key_evidence_identity;
  std::string command7_key_sha256;
  std::string command1_key_sha256;
  std::string captured_profile_identity;
  std::string captured_evidence_identity;
  std::string captured_seeded_state_identity;
};

struct KirkCommand8TransactionReport final {
  std::uint64_t transaction_id{};
  std::uint64_t deadline{};
  std::uint32_t source{};
  std::uint32_t destination{};
  std::uint32_t input_size{};
  std::uint32_t output_size{};
  std::string input_sha256;
  std::string output_sha256;
  std::string mesh_identity;
  std::string mesh_digest;
};

struct KirkDeviceDiagnosticState final {
  bool bound{};
  bool command_valid{};
  bool source_valid{};
  bool destination_valid{};
  std::uint32_t programmed_command{};
  std::uint32_t programmed_source{};
  std::uint32_t programmed_destination{};
  bool fatal_model_error{};
  std::uint32_t fatal_model_error_code{};
  std::uint32_t status_pattern{};
  bool result_valid{};
  std::uint32_t result{};
  bool pending{};
  std::uint64_t pending_transaction_id{};
  std::uint64_t pending_deadline{};
  std::uint32_t pending_command{};
  std::uint32_t pending_source{};
  std::uint32_t pending_destination{};
  std::string static_key_profile_identity;
  std::string command7_key_sha256;
  std::string command1_key_sha256;
  bool command15_captured_profile_configured{};
  bool command15_captured_profile_consumed{};
  std::string command15_captured_profile_identity;
  std::string command15_captured_evidence_identity;
  std::string command15_captured_input_sha256;
  std::string command15_captured_output_sha256;
  std::string command15_captured_seeded_state_identity;
  bool async_interface_configured{};
  std::string async_profile_identity;
  std::string async_evidence_identity;
  KirkAsyncStage async_stage{KirkAsyncStage::Idle};
  bool arm_pattern_valid{};
  std::uint32_t arm_pattern{};
  std::uint32_t last_completion_status{};
  bool interrupt_line_asserted{};
  bool interrupt_sink_bound{};
  std::uint32_t error_signal{};
  bool error_signal_valid{};
};

// Narrow physical model of the reached 6.61 reboot KIRK command-1,
// command-7, command-8, command-11, command-15, and command-17 MMIO
// transactions. Command 15 defaults to the fail-closed start rejection; an
// optional profile only replays one exact captured 28-byte service transaction
// and records an opaque seeded-state identity. It is not a PRNG algorithm and
// does not make later RNG-consuming KIRK commands supported.
// uOFW maps CPU-visible registers as start 0x0c,
// command 0x10, result 0x14, status/phase pattern 0x1c, ack 0x28, source 0x2c,
// and destination 0x30. Reboot writes command, source, destination, then
// start=1; on the normal path it waits for status bit 0, reads result, and
// acknowledges by writing the observed status to 0x28. Latencies are explicit
// functional scheduling assumptions, not measured hardware timing claims.
class KirkDevice final : public memory::MmioDevice, public cpu::SchedulerHooks {
 public:
  explicit KirkDevice(KirkDeviceConfig config,
                      cpu::CooperativeScheduler& scheduler);

  void bind_memory(memory::MachineMemory& memory) override;

  // One-time attachment of the interrupt output. The sink owns the pending
  // latch; the device owns only the line state. Attaching twice, or attaching
  // without the async interface profile, is a configuration error.
  void bind_interrupt_sink(memory::DeviceInterruptSink& sink);

  [[nodiscard]] bool interrupt_line_asserted() const noexcept;

  [[nodiscard]] const KirkDeviceConfig& config() const noexcept;
  [[nodiscard]] const std::string& mesh_digest() const noexcept;
  [[nodiscard]] KirkDeviceDiagnosticState diagnostic_state() const noexcept;
  [[nodiscard]] std::optional<KirkTransactionReport>
  last_completed_transaction() const;
  [[nodiscard]] std::optional<KirkCommand8TransactionReport>
  last_completed_command8() const;

  bool read(const cpu::CpuState& state, std::uint32_t physical_address,
            std::uint32_t size, std::uint32_t& value,
            cpu::MemoryFault& fault) override;
  bool write(const cpu::CpuState& state, std::uint32_t physical_address,
             std::uint32_t size, std::uint32_t value,
             cpu::MemoryFault& fault) override;
  [[nodiscard]] std::vector<std::uint8_t> checkpoint() const override;

  [[nodiscard]] bool before_barrier(cpu::BarrierReason reason,
                                    cpu::CoreId from, cpu::CoreId to,
                                    std::uint64_t cycle) noexcept override;
  [[nodiscard]] bool before_event_delivery(
      const cpu::ScheduledEvent& event) noexcept override;
  void deliver_event(const cpu::ScheduledEvent& event, cpu::CpuState& main,
                     cpu::CpuState& media_engine) noexcept override;

 private:
  struct PendingCommand final {
    std::uint64_t transaction_id{};
    std::uint64_t deadline{};
    std::uint32_t command{};
    std::uint32_t result{};
    std::uint32_t source{};
    std::uint32_t destination{};
    std::vector<std::uint8_t> input;
    std::vector<std::uint8_t> output;
    std::string mesh_identity;
    std::string mesh_digest;
    std::string curve_parameter_sha256;
    std::string public_key_sha256;
    std::string static_key_profile_identity;
    std::string static_key_evidence_identity;
    std::string command7_key_sha256;
    std::string command1_key_sha256;
    std::string captured_profile_identity;
    std::string captured_evidence_identity;
    std::string captured_seeded_state_identity;
  };

  [[nodiscard]] bool reject(std::uint32_t physical_address,
                            const char* message,
                            cpu::MemoryFault& fault) const noexcept;
  [[nodiscard]] bool can_accept_programming_write(
      std::uint32_t physical_address, cpu::MemoryFault& fault) const noexcept;
  [[nodiscard]] bool read_physical_bytes(std::uint32_t physical_address,
                                         std::uint32_t size,
                                         std::vector<std::uint8_t>& bytes,
                                         cpu::MemoryFault& fault) const;
  [[nodiscard]] bool dma_range(std::uint32_t physical_address,
                               std::uint32_t size,
                               cpu::MemoryFault& fault,
                               memory::DeviceDmaSpanKind span_kind = memory::DeviceDmaSpanKind::Read) const;
  [[nodiscard]] bool start_command(const cpu::CpuState& state,
                                   cpu::MemoryFault& fault);
  [[nodiscard]] bool start_command8(const cpu::CpuState& state,
                                    cpu::MemoryFault& fault);
  [[nodiscard]] bool start_command7(const cpu::CpuState& state,
                                    cpu::MemoryFault& fault);
  [[nodiscard]] bool start_command11(const cpu::CpuState& state,
                                     cpu::MemoryFault& fault);
  [[nodiscard]] bool start_command15(const cpu::CpuState& state,
                                     cpu::MemoryFault& fault);
  [[nodiscard]] bool start_command17(const cpu::CpuState& state,
                                     cpu::MemoryFault& fault);
  [[nodiscard]] bool start_command1(const cpu::CpuState& state,
                                    cpu::MemoryFault& fault);
  [[nodiscard]] bool prepare_pending_command(
      const cpu::CpuState& state, std::uint32_t command,
      std::uint32_t result, std::uint64_t latency,
      std::vector<std::uint8_t> input, std::vector<std::uint8_t> output,
      std::string mesh_identity, std::string mesh_digest,
      std::string curve_parameter_sha256, std::string public_key_sha256,
      std::string static_key_profile_identity,
      std::string static_key_evidence_identity,
      std::string command7_key_sha256, std::string command1_key_sha256,
      cpu::MemoryFault& fault);
  void complete_pending_command() noexcept;
  [[nodiscard]] bool async_interface_enabled() const noexcept;
  [[nodiscard]] bool write_init_async_pattern(std::uint32_t physical_address,
                                              std::uint32_t value,
                                              cpu::MemoryFault& fault);
  [[nodiscard]] bool write_end_async_pattern(std::uint32_t physical_address,
                                             std::uint32_t value,
                                             cpu::MemoryFault& fault);
  [[nodiscard]] bool write_error_register(std::uint32_t physical_address,
                                          std::uint32_t value,
                                          cpu::MemoryFault& fault);
  [[nodiscard]] bool write_command_end(std::uint32_t physical_address,
                                       std::uint32_t value,
                                       cpu::MemoryFault& fault);
  [[nodiscard]] bool model_stop_latched(std::uint32_t physical_address,
                                        cpu::MemoryFault& fault) const noexcept;
  void update_interrupt_line() noexcept;

  KirkDeviceConfig config_;
  cpu::CooperativeScheduler& scheduler_;
  memory::MachineMemory* memory_{};
  std::string mesh_digest_;
  std::string command7_key_digest_;
  std::string command1_key_digest_;
  std::uint32_t command_{};
  std::uint32_t source_{};
  std::uint32_t destination_{};
  bool command_valid_{};
  bool source_valid_{};
  bool destination_valid_{};
  std::uint32_t result_{};
  bool result_valid_{};
  std::uint32_t status_pattern_{};
  bool fatal_model_error_{};
  std::uint32_t fatal_model_error_code_{};
  bool command15_captured_profile_consumed_{};
  std::string command15_captured_seeded_state_identity_;
  std::uint64_t next_transaction_id_{1U};
  std::optional<PendingCommand> pending_;
  std::optional<KirkTransactionReport> last_completed_;
  memory::DeviceInterruptSink* interrupt_sink_{};
  KirkAsyncStage async_stage_{KirkAsyncStage::Idle};
  std::uint32_t arm_pattern_{};
  bool arm_pattern_valid_{};
  std::uint32_t last_completion_status_{};
  bool interrupt_line_{};
  // A scheduled completion has no fault channel (deliver_event is void and
  // noexcept), so a rejected interrupt-sink update is latched here and reported
  // on the next KIRK register access.
  bool interrupt_sink_error_{};
  std::uint32_t error_signal_{};
  bool error_signal_valid_{};
};

}  // namespace psprecomp::devices
