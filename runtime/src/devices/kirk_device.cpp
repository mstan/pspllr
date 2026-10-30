#include "kirk_device.hpp"

#include "ec160.hpp"
#include "kirk_ecdsa.hpp"
#include "kirk_sha1.hpp"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <utility>

namespace psprecomp::devices {
namespace {
// Complete CPU-visible register map: refs/uofw/src/kd/memlmd/memlmd_02.c:16-26
// (names) with refs/uofw/include/common/hardware.h:61-95 (partial, bit values).
constexpr std::uint32_t kRegisterError = 0x08U;
constexpr std::uint32_t kRegisterStart = 0x0cU;
constexpr std::uint32_t kRegisterCommand = 0x10U;
constexpr std::uint32_t kRegisterResult = 0x14U;
constexpr std::uint32_t kRegisterStatusPattern = 0x1cU;
constexpr std::uint32_t kRegisterInitAsyncPattern = 0x20U;
constexpr std::uint32_t kRegisterEndAsyncPattern = 0x24U;
constexpr std::uint32_t kRegisterCommandEnd = 0x28U;
constexpr std::uint32_t kRegisterSource = 0x2cU;
constexpr std::uint32_t kRegisterDestination = 0x30U;
constexpr std::uint32_t kCommand1 = 1U;
constexpr std::uint32_t kCommand7 = 7U;
constexpr std::uint32_t kCommand8 = 8U;
constexpr std::uint32_t kCommand11 = 11U;
constexpr std::uint32_t kCommand15 = 15U;
constexpr std::uint32_t kCommand17 = 17U;
constexpr std::uint32_t kStartPhase1 = 1U;
constexpr std::uint32_t kStartPhase2 = 2U;
constexpr std::uint32_t kPhase1Finished = kKirkStatusPhase1Finish;
// memlmd.c:2241 (`s5 = 51`) / memlmd_02.c:1089 arm 0x33 for phase 1;
// memlmd.c:2289 (`s1 = 2`) / memlmd_02.c:1107 arm 2 for phase 2.
constexpr std::uint32_t kArmPatternPhase1 = 0x33U;
constexpr std::uint32_t kArmPatternPhase2 = 0x02U;
constexpr std::uint32_t kErrorClearValue = 1U;
constexpr const char* kUnsupportedRegisterWrite =
    "unsupported KIRK MMIO register write";
constexpr const char* kInterruptSinkRejected =
    "KIRK interrupt output could not reach the INTC bank0 source latch";
constexpr std::uint32_t kOperationSuccess = 0U;
constexpr std::uint32_t kCommand8InputSize = 0xe4U;
constexpr std::uint32_t kCommand8OutputSize = 0xd0U;
constexpr std::uint32_t kCommand11HeaderSize = 4U;
constexpr std::uint32_t kCommand11OutputSize = 0x14U;
constexpr std::uint32_t kCommand15TransactionSize = 0x1cU;
constexpr std::uint32_t kCommand17PublicKeySize = 0x28U;
constexpr std::uint64_t kKirkCheckpointVersion = 5U;

void append_u8(std::vector<std::uint8_t>& output, const std::uint8_t value) {
  output.push_back(value);
}

void append_u32(std::vector<std::uint8_t>& output, std::uint32_t value) {
  for (unsigned int byte = 0U; byte < 4U; ++byte) {
    output.push_back(static_cast<std::uint8_t>(value));
    value >>= 8U;
  }
}

void append_u64(std::vector<std::uint8_t>& output, std::uint64_t value) {
  for (unsigned int byte = 0U; byte < 8U; ++byte) {
    output.push_back(static_cast<std::uint8_t>(value));
    value >>= 8U;
  }
}

void append_string(std::vector<std::uint8_t>& output, const std::string& value) {
  append_u64(output, value.size());
  output.insert(output.end(), value.begin(), value.end());
}

void append_bytes(std::vector<std::uint8_t>& output,
                  const std::vector<std::uint8_t>& bytes) {
  append_u64(output, bytes.size());
  output.insert(output.end(), bytes.begin(), bytes.end());
}

std::uint32_t read_le32(const std::vector<std::uint8_t>& bytes) noexcept {
  return static_cast<std::uint32_t>(bytes[0]) |
         (static_cast<std::uint32_t>(bytes[1]) << 8U) |
         (static_cast<std::uint32_t>(bytes[2]) << 16U) |
         (static_cast<std::uint32_t>(bytes[3]) << 24U);
}

std::string digest_mesh(const crypto::AesBlock& mesh1,
                        const crypto::AesBlock& mesh2) {
  std::vector<std::uint8_t> material;
  material.reserve(mesh1.size() + mesh2.size());
  material.insert(material.end(), mesh1.begin(), mesh1.end());
  material.insert(material.end(), mesh2.begin(), mesh2.end());
  return crypto::sha256(material).lower_hex();
}

std::string digest_block(const crypto::AesBlock& block) {
  return crypto::sha256(block.data(), block.size()).lower_hex();
}

std::string digest_bytes(const std::vector<std::uint8_t>& bytes) {
  return crypto::sha256(bytes).lower_hex();
}

std::string digest_array(const std::array<std::uint8_t, kCommand15TransactionSize>& bytes) {
  return crypto::sha256(bytes.data(), bytes.size()).lower_hex();
}

bool checked_add_u32(const std::uint32_t left,
                     const std::uint32_t right,
                     std::uint32_t& result) noexcept {
  if (left > std::numeric_limits<std::uint32_t>::max() - right) return false;
  result = left + right;
  return true;
}

std::uint32_t align16_u32(const std::uint32_t value) noexcept {
  return (value + 15U) & ~15U;
}

std::uint32_t offset_from_base(const std::uint32_t physical_address) noexcept {
  return physical_address - kKirkMmioPhysicalBase;
}
}  // namespace

KirkDevice::KirkDevice(KirkDeviceConfig config,
                       cpu::CooperativeScheduler& scheduler)
    : config_(std::move(config)), scheduler_(scheduler),
      mesh_digest_(digest_mesh(config_.mesh1, config_.mesh2)) {
  if (config_.static_keys.has_value()) {
    command7_key_digest_ =
        digest_block(config_.static_keys->command7_seed43_key);
    command1_key_digest_ =
        digest_block(config_.static_keys->command1_keyslot2_key);
  }
  if (config_.mesh_identity.empty()) {
    throw std::invalid_argument("KIRK command 8 requires an explicit mesh identity");
  }
  if (config_.command8_latency_cycles == 0U) {
    throw std::invalid_argument("KIRK command 8 latency must be positive");
  }
  if (config_.timing_evidence.empty()) {
    throw std::invalid_argument("KIRK command 8 latency requires evidence text");
  }
  if (!config_.cpu_interface_initialized ||
      config_.initialization_evidence.empty()) {
    throw std::invalid_argument(
        "KIRK command 8 requires an explicit initialized CPU-interface profile");
  }
  if (config_.command11_latency_cycles.has_value() &&
      config_.command11_latency_cycles.value() == 0U) {
    throw std::invalid_argument("KIRK command 11 latency must be positive");
  }
  if (config_.command11_latency_cycles.has_value() &&
      config_.command11_timing_evidence.empty()) {
    throw std::invalid_argument("KIRK command 11 latency requires evidence text");
  }
  if (!config_.command11_latency_cycles.has_value() &&
      !config_.command11_timing_evidence.empty()) {
    throw std::invalid_argument(
        "KIRK command 11 timing evidence requires an explicit latency");
  }
  if (config_.command17_latency_cycles.has_value() &&
      config_.command17_latency_cycles.value() == 0U) {
    throw std::invalid_argument("KIRK command 17 latency must be positive");
  }
  if (config_.command17_latency_cycles.has_value() &&
      config_.command17_timing_evidence.empty()) {
    throw std::invalid_argument("KIRK command 17 latency requires evidence text");
  }
  if (!config_.command17_latency_cycles.has_value() &&
      !config_.command17_timing_evidence.empty()) {
    throw std::invalid_argument(
        "KIRK command 17 timing evidence requires an explicit latency");
  }
  if (config_.static_keys.has_value() &&
      (config_.static_keys->profile_identity.empty() ||
       config_.static_keys->evidence_identity.empty())) {
    throw std::invalid_argument(
        "KIRK command 7/1 static keys require profile and evidence identity");
  }
  if (config_.command7_latency_cycles.has_value() &&
      config_.command7_latency_cycles.value() == 0U) {
    throw std::invalid_argument("KIRK command 7 latency must be positive");
  }
  if (config_.command7_latency_cycles.has_value() &&
      config_.command7_timing_evidence.empty()) {
    throw std::invalid_argument("KIRK command 7 latency requires evidence text");
  }
  if (!config_.command7_latency_cycles.has_value() &&
      !config_.command7_timing_evidence.empty()) {
    throw std::invalid_argument(
        "KIRK command 7 timing evidence requires an explicit latency");
  }
  if (config_.command1_latency_cycles.has_value() &&
      config_.command1_latency_cycles.value() == 0U) {
    throw std::invalid_argument("KIRK command 1 latency must be positive");
  }
  if (config_.command1_latency_cycles.has_value() &&
      config_.command1_timing_evidence.empty()) {
    throw std::invalid_argument("KIRK command 1 latency requires evidence text");
  }
  if (!config_.command1_latency_cycles.has_value() &&
      !config_.command1_timing_evidence.empty()) {
    throw std::invalid_argument(
        "KIRK command 1 timing evidence requires an explicit latency");
  }
  if (config_.command15_captured_profile.has_value()) {
    const auto& profile = *config_.command15_captured_profile;
    if (profile.result != kOperationSuccess || profile.latency_cycles == 0U ||
        profile.profile_identity.empty() || profile.evidence_identity.empty() ||
        profile.timing_evidence.empty()) {
      throw std::invalid_argument(
          "KIRK command 15 captured profile requires success, positive latency and explicit provenance");
    }
  }
  if (config_.async_interface.has_value() &&
      (config_.async_interface->profile_identity.empty() ||
       config_.async_interface->evidence_identity.empty())) {
    throw std::invalid_argument(
        "KIRK async interface profile requires profile and evidence identity");
  }
  if (config_.command17_null_destination_profile.has_value()) {
    const auto& profile = *config_.command17_null_destination_profile;
    if (profile.profile_identity.empty() || profile.evidence_identity.empty()) {
      throw std::invalid_argument(
          "KIRK command 17 null-destination profile requires profile and evidence identity");
    }
    if (!config_.async_interface.has_value() ||
        !config_.command17_latency_cycles.has_value() ||
        config_.command17_timing_evidence.empty()) {
      throw std::invalid_argument(
          "KIRK command 17 null-destination profile requires async interface, latency, and timing evidence");
    }
  }
}

void KirkDevice::bind_memory(memory::MachineMemory& memory) {
  if (memory_ != nullptr && memory_ != &memory) {
    throw std::logic_error("KIRK device cannot be rebound to another MachineMemory");
  }
  memory_ = &memory;
}

void KirkDevice::bind_interrupt_sink(memory::DeviceInterruptSink& sink) {
  if (!config_.async_interface.has_value()) {
    throw std::logic_error(
        "KIRK interrupt output requires the async interface profile");
  }
  if (interrupt_sink_ != nullptr && interrupt_sink_ != &sink) {
    throw std::logic_error("KIRK device cannot be rebound to another interrupt sink");
  }
  interrupt_sink_ = &sink;
}

bool KirkDevice::interrupt_line_asserted() const noexcept {
  return interrupt_line_;
}

bool KirkDevice::async_interface_enabled() const noexcept {
  return config_.async_interface.has_value();
}

const KirkDeviceConfig& KirkDevice::config() const noexcept { return config_; }

const std::string& KirkDevice::mesh_digest() const noexcept {
  return mesh_digest_;
}

KirkDeviceDiagnosticState KirkDevice::diagnostic_state() const noexcept {
  KirkDeviceDiagnosticState state;
  state.bound = memory_ != nullptr;
  state.command_valid = command_valid_;
  state.source_valid = source_valid_;
  state.destination_valid = destination_valid_;
  state.programmed_command = command_;
  state.programmed_source = source_;
  state.programmed_destination = destination_;
  state.fatal_model_error = fatal_model_error_;
  state.fatal_model_error_code = fatal_model_error_code_;
  state.status_pattern = status_pattern_;
  state.result_valid = result_valid_;
  state.result = result_;
  state.pending = pending_.has_value();
  if (pending_.has_value()) {
    state.pending_transaction_id = pending_->transaction_id;
    state.pending_deadline = pending_->deadline;
    state.pending_command = pending_->command;
    state.pending_source = pending_->source;
    state.pending_destination = pending_->destination;
    state.static_key_profile_identity = pending_->static_key_profile_identity;
    state.command7_key_sha256 = pending_->command7_key_sha256;
    state.command1_key_sha256 = pending_->command1_key_sha256;
  }
  state.command15_captured_profile_configured =
      config_.command15_captured_profile.has_value();
  state.command15_captured_profile_consumed =
      command15_captured_profile_consumed_;
  if (config_.command15_captured_profile.has_value()) {
    const auto& profile = *config_.command15_captured_profile;
    state.command15_captured_profile_identity =
        profile.profile_identity;
    state.command15_captured_evidence_identity =
        profile.evidence_identity;
    state.command15_captured_input_sha256 = digest_array(profile.input);
    state.command15_captured_output_sha256 = digest_array(profile.output);
  }
  state.command15_captured_seeded_state_identity =
      command15_captured_seeded_state_identity_;
  state.async_interface_configured = config_.async_interface.has_value();
  if (config_.async_interface.has_value()) {
    const auto& async = *config_.async_interface;
    state.async_profile_identity = async.profile_identity;
    state.async_evidence_identity = async.evidence_identity;
  }
  state.async_stage = async_stage_;
  state.arm_pattern_valid = arm_pattern_valid_;
  state.arm_pattern = arm_pattern_;
  state.last_completion_status = last_completion_status_;
  state.interrupt_line_asserted = interrupt_line_;
  state.interrupt_sink_bound = interrupt_sink_ != nullptr;
  state.error_signal = error_signal_;
  state.error_signal_valid = error_signal_valid_;
  return state;
}

std::optional<KirkTransactionReport>
KirkDevice::last_completed_transaction() const {
  return last_completed_;
}

std::optional<KirkCommand8TransactionReport>
KirkDevice::last_completed_command8() const {
  if (!last_completed_.has_value() || last_completed_->command != kCommand8) {
    return std::nullopt;
  }
  return KirkCommand8TransactionReport{last_completed_->transaction_id,
                                       last_completed_->deadline,
                                       last_completed_->source,
                                       last_completed_->destination,
                                       last_completed_->input_size,
                                       last_completed_->output_size,
                                       last_completed_->input_sha256,
                                       last_completed_->output_sha256,
                                       last_completed_->mesh_identity,
                                       last_completed_->mesh_digest};
}

bool KirkDevice::reject(const std::uint32_t physical_address,
                        const char* const message,
                        cpu::MemoryFault& fault) const noexcept {
  fault = {cpu::MemoryFaultKind::BusError, physical_address, message};
  return false;
}

bool KirkDevice::can_accept_programming_write(
    const std::uint32_t physical_address, cpu::MemoryFault& fault) const noexcept {
  if (fatal_model_error_) {
    return reject(physical_address, "KIRK is latched in a fatal host-model error",
                  fault);
  }
  if (pending_.has_value() || status_pattern_ != 0U) {
    return reject(physical_address,
                  "KIRK register write while command is pending or unacked",
                  fault);
  }
  return true;
}

bool KirkDevice::dma_range(const std::uint32_t physical_address,
                           const std::uint32_t size,
                           cpu::MemoryFault& fault,
                           const memory::DeviceDmaSpanKind span_kind) const {
  if (memory_ == nullptr) {
    return reject(physical_address, "KIRK device is not bound to MachineMemory", fault);
  }
  return memory_->device_dma_span_supported(physical_address, size, fault, memory::DeviceBusMaster::Kirk, span_kind);
}

bool KirkDevice::read_physical_bytes(const std::uint32_t physical_address,
                                     const std::uint32_t size,
                                     std::vector<std::uint8_t>& bytes,
                                     cpu::MemoryFault& fault) const {
  if (!dma_range(physical_address, size, fault)) {
    return false;
  }
  std::vector<std::uint8_t> local(size);
  for (std::uint32_t offset = 0U; offset < size; ++offset) {
    std::uint32_t value = 0U;
    if (!memory_->device_read(physical_address + offset, 1U, value, fault, memory::DeviceBusMaster::Kirk)) {
      return false;
    }
    local[offset] = static_cast<std::uint8_t>(value);
  }
  bytes = std::move(local);
  return true;
}

bool KirkDevice::read(const cpu::CpuState&, const std::uint32_t physical_address,
                      const std::uint32_t size, std::uint32_t& value,
                      cpu::MemoryFault& fault) {
  if (fatal_model_error_) {
    return reject(physical_address,
                  "KIRK is latched in a fatal host-model error", fault);
  }
  if (!model_stop_latched(physical_address, fault)) return false;
  if (size != 4U) {
    return reject(physical_address, "KIRK MMIO accepts only 32-bit reads", fault);
  }
  if (physical_address < kKirkMmioPhysicalBase) {
    return reject(physical_address, "unsupported KIRK MMIO register", fault);
  }
  switch (offset_from_base(physical_address)) {
    case kRegisterResult:
      if (!result_valid_) {
        return reject(physical_address,
                      "KIRK command result is valid only after completed phase1",
                      fault);
      }
      value = result_;
      return true;
    case kRegisterStatusPattern:
      value = status_pattern_;
      return true;
    default:
      return reject(physical_address, "unsupported KIRK MMIO register read", fault);
  }
}

bool KirkDevice::write(const cpu::CpuState& state,
                       const std::uint32_t physical_address,
                       const std::uint32_t size,
                       const std::uint32_t value,
                       cpu::MemoryFault& fault) {
  if (fatal_model_error_) {
    return reject(physical_address,
                  "KIRK is latched in a fatal host-model error", fault);
  }
  if (!model_stop_latched(physical_address, fault)) return false;
  if (size != 4U) {
    return reject(physical_address, "KIRK MMIO accepts only 32-bit writes", fault);
  }
  if (physical_address < kKirkMmioPhysicalBase) {
    return reject(physical_address, "unsupported KIRK MMIO register", fault);
  }
  switch (offset_from_base(physical_address)) {
    case kRegisterCommand:
      if (!can_accept_programming_write(physical_address, fault)) return false;
      if (value != kCommand1 && value != kCommand7 && value != kCommand8 &&
          value != kCommand11 && value != kCommand15 && value != kCommand17) {
        return reject(physical_address, "unsupported KIRK command register value", fault);
      }
      command_ = value;
      command_valid_ = true;
      return true;
    case kRegisterSource:
      if (!can_accept_programming_write(physical_address, fault)) return false;
      // Register programming records an address; it does not read DMA bytes.
      if (!dma_range(value, 1U, fault, memory::DeviceDmaSpanKind::Write)) return false;
      source_ = value;
      source_valid_ = true;
      return true;
    case kRegisterDestination:
      if (!can_accept_programming_write(physical_address, fault)) return false;
      if (value == 0U && config_.command17_null_destination_profile.has_value() &&
          command_valid_ && command_ == kCommand17 &&
          async_stage_ == KirkAsyncStage::Idle && !arm_pattern_valid_) {
        destination_ = 0U;
        destination_valid_ = true;
        return true;
      }
      if (!dma_range(value, 1U, fault, memory::DeviceDmaSpanKind::Write)) return false;
      destination_ = value;
      destination_valid_ = true;
      return true;
    case kRegisterStart:
      if (!can_accept_programming_write(physical_address, fault)) return false;
      if (value == kStartPhase2) {
        // memlmd.c:2288-2296 / memlmd_02.c:1105-1109 only take the phase-2
        // branch when the completed status carried NEEDPHASE2. The dispatch
        // shape is source-backed; what phase 2 computes is not modelled.
        if (!async_interface_enabled()) {
          return reject(physical_address, "unsupported KIRK start phase", fault);
        }
        if ((last_completion_status_ & kKirkStatusNeedPhase2) == 0U) {
          return reject(physical_address,
                        "KIRK phase 2 start requires a completed status with "
                        "NEEDPHASE2 (0x10); the model never produces it "
                        "(hardware capture required)",
                        fault);
        }
        return reject(physical_address,
                      "KIRK phase 2 computation is unmodelled (hardware capture "
                      "required)",
                      fault);
      }
      if (value != kStartPhase1) {
        return reject(physical_address, "unsupported KIRK start phase", fault);
      }
      if (!start_command(state, fault)) return false;
      if (async_interface_enabled()) {
        // HW-KIRK-ASYNC-IRQ-001 h14: every measured row sampled 0x1C == 0
        // between the start write and the completion.
        status_pattern_ = 0U;
        result_valid_ = false;
        update_interrupt_line();
        if (async_stage_ == KirkAsyncStage::Armed) {
          async_stage_ = KirkAsyncStage::Started;
        }
      }
      return true;
    case kRegisterError:
      return write_error_register(physical_address, value, fault);
    case kRegisterInitAsyncPattern:
      return write_init_async_pattern(physical_address, value, fault);
    case kRegisterEndAsyncPattern:
      return write_end_async_pattern(physical_address, value, fault);
    case kRegisterCommandEnd:
      return write_command_end(physical_address, value, fault);
    default:
      return reject(physical_address, kUnsupportedRegisterWrite, fault);
  }
}

// Deferred fail-closed latch. A scheduled completion has no fault channel of
// its own, so a rejected interrupt-sink update is reported on the next KIRK
// register access. On every memlmd path that access is the immediately
// following 0x1C status read (polling, memlmd.c:2126-2130) or 0x14 result read
// (interrupt handler, memlmd_02.c:858).
bool KirkDevice::model_stop_latched(const std::uint32_t physical_address,
                                    cpu::MemoryFault& fault) const noexcept {
  if (interrupt_sink_error_) {
    return reject(physical_address, kInterruptSinkRejected, fault);
  }
  return true;
}

// KIRK_SET_INCOMPLETE_PROCESSING_ERROR, memlmd_02.c:16. Written only on failure
// paths (memlmd_02.c:1053, :1100, :1119; memlmd.c:2318-2319, :2192-2194,
// :2211-2213). The resume-path reset idiom at memlmd.c:1875-1883 writes it with
// no completed command and then reads it back; neither is admitted here.
bool KirkDevice::write_error_register(const std::uint32_t physical_address,
                                      const std::uint32_t value,
                                      cpu::MemoryFault& fault) {
  if (!async_interface_enabled()) {
    return reject(physical_address, kUnsupportedRegisterWrite, fault);
  }
  if (value != kErrorClearValue) {
    return reject(physical_address,
                  "KIRK incomplete-processing error register admits only the "
                  "source-observed value 1",
                  fault);
  }
  if (!last_completed_.has_value() || last_completed_->result == kOperationSuccess) {
    return reject(physical_address,
                  "KIRK error clear requires a completed command with a nonzero "
                  "result",
                  fault);
  }
  error_signal_ = value;
  error_signal_valid_ = true;
  return true;
}

// KIRK_SET_INIT_ASYNC_PROCESSING_PATTERN, memlmd_02.c:22. The firmware arms it
// after command/source/destination and before the phase-1 start
// (memlmd.c:2242-2252; memlmd_02.c:1085-1090), and again with 2 before a
// phase-2 start (memlmd.c:2292-2296; memlmd_02.c:1106-1109).
bool KirkDevice::write_init_async_pattern(const std::uint32_t physical_address,
                                          const std::uint32_t value,
                                          cpu::MemoryFault& fault) {
  if (!async_interface_enabled()) {
    return reject(physical_address, kUnsupportedRegisterWrite, fault);
  }
  if (!can_accept_programming_write(physical_address, fault)) return false;
  if (async_stage_ != KirkAsyncStage::Idle || arm_pattern_valid_) {
    return reject(physical_address,
                  "KIRK init async processing pattern requires an idle, unarmed "
                  "command interface",
                  fault);
  }
  if (value != kArmPatternPhase1 && value != kArmPatternPhase2) {
    return reject(physical_address,
                  "KIRK init async processing pattern admits only the "
                  "source-observed 0x33 and 2",
                  fault);
  }
  arm_pattern_ = value;
  arm_pattern_valid_ = true;
  async_stage_ = KirkAsyncStage::Armed;
  update_interrupt_line();
  return true;
}

// KIRK_SET_END_ASYNC_PROCESSING_PATTERN, memlmd_02.c:23. Written only after the
// wait returns, with the same word that was armed (memlmd.c:2263-2265,
// :2307-2309; memlmd_02.c:1097, :1113). By then the interrupt handler has
// already read the result and status and acknowledged through 0x28
// (memlmd_02.c:858-861).
bool KirkDevice::write_end_async_pattern(const std::uint32_t physical_address,
                                         const std::uint32_t value,
                                         cpu::MemoryFault& fault) {
  if (!async_interface_enabled()) {
    return reject(physical_address, kUnsupportedRegisterWrite, fault);
  }
  if (pending_.has_value()) {
    return reject(physical_address,
                  "KIRK end async processing pattern while a command is pending",
                  fault);
  }
  if (async_stage_ != KirkAsyncStage::Acknowledged || !arm_pattern_valid_) {
    return reject(physical_address,
                  "KIRK end async processing pattern requires a completed and "
                  "acknowledged asynchronous command",
                  fault);
  }
  if (value != arm_pattern_) {
    return reject(physical_address,
                  "KIRK end async processing pattern must repeat the armed "
                  "pattern",
                  fault);
  }
  // Measured as inert: with the status already acknowledged, writing 0x33, 0 or
  // 1 to 0x24 left the status, the INTC pending bits and Cause unchanged. The
  // model keeps the source-backed order and value check and treats the write as
  // the point where the interface returns to idle.
  arm_pattern_ = 0U;
  arm_pattern_valid_ = false;
  async_stage_ = KirkAsyncStage::Idle;
  update_interrupt_line();
  return true;
}

// KIRK_SET_END_PROCESSING_PATTERN, memlmd_02.c:24. Written with the word just
// read from the status register on every exit path of the 01g polling helper
// (memlmd.c:2144-2149) and from the interrupt handler (memlmd_02.c:858-861;
// memlmd.c:1771-1783).
bool KirkDevice::write_command_end(const std::uint32_t physical_address,
                                   const std::uint32_t value,
                                   cpu::MemoryFault& fault) {
  if (pending_.has_value()) {
    return reject(physical_address, "KIRK ack while command is pending", fault);
  }
  if (!async_interface_enabled()) {
    if (status_pattern_ != kPhase1Finished || value != status_pattern_) {
      return reject(physical_address,
                    "KIRK ack requires the completed phase pattern", fault);
    }
    status_pattern_ = 0U;
    result_valid_ = false;
    return true;
  }
  // HW-KIRK-ASYNC-IRQ-001 Q7: the acknowledgement is bitwise. Writing 0x10
  // while the status is 0x01 left the status at 0x01 and the INTC bit 24
  // pending; writing the status back, or the superset 0x33, cleared both. The
  // "ack requires an exact match" reading is disproved.
  if (status_pattern_ == 0U) {
    return reject(physical_address,
                  "KIRK ack requires the completed phase pattern", fault);
  }
  if (value == 0U) {
    return reject(physical_address,
                  "KIRK ack requires a nonzero acknowledgement mask", fault);
  }
  status_pattern_ &= ~value;
  if (status_pattern_ == 0U) {
    result_valid_ = false;
    if (async_stage_ == KirkAsyncStage::Completed) {
      async_stage_ = KirkAsyncStage::Acknowledged;
    }
  }
  // The line follows the same predicate after every acknowledgement, so a
  // non-overlapping mask leaves it asserted and a clearing one drops it.
  update_interrupt_line();
  return true;
}

bool KirkDevice::start_command(const cpu::CpuState& state,
                               cpu::MemoryFault& fault) {
  if (!command_valid_ || !source_valid_) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK start requires command and source registers", fault);
  }
  if (command_ == kCommand1) {
    if (!destination_valid_) {
      return reject(kKirkMmioPhysicalBase + kRegisterStart,
                    "KIRK command 1 start requires a destination register", fault);
    }
    return start_command1(state, fault);
  }
  if (command_ == kCommand7) {
    if (!destination_valid_) {
      return reject(kKirkMmioPhysicalBase + kRegisterStart,
                    "KIRK command 7 start requires a destination register", fault);
    }
    return start_command7(state, fault);
  }
  if (command_ == kCommand8) {
    if (!destination_valid_) {
      return reject(kKirkMmioPhysicalBase + kRegisterStart,
                    "KIRK command 8 start requires a destination register", fault);
    }
    return start_command8(state, fault);
  }
  if (command_ == kCommand11) {
    if (!destination_valid_) {
      return reject(kKirkMmioPhysicalBase + kRegisterStart,
                    "KIRK command 11 start requires a destination register", fault);
    }
    return start_command11(state, fault);
  }
  if (command_ == kCommand15) {
    if (!destination_valid_) {
      return reject(kKirkMmioPhysicalBase + kRegisterStart,
                    "KIRK command 15 start requires a destination register", fault);
    }
    return start_command15(state, fault);
  }
  if (command_ == kCommand17) return start_command17(state, fault);
  return reject(kKirkMmioPhysicalBase + kRegisterStart,
                "unsupported KIRK command at start", fault);
}

bool KirkDevice::prepare_pending_command(
    const cpu::CpuState& state, const std::uint32_t command,
    const std::uint32_t result, const std::uint64_t latency,
    std::vector<std::uint8_t> input, std::vector<std::uint8_t> output,
    std::string mesh_identity, std::string mesh_digest,
    std::string curve_parameter_sha256, std::string public_key_sha256,
    std::string static_key_profile_identity,
    std::string static_key_evidence_identity,
    std::string command7_key_sha256, std::string command1_key_sha256,
    cpu::MemoryFault& fault) {
  if (state.retired_cycles > std::numeric_limits<std::uint64_t>::max() -
                                latency) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK completion deadline overflows guest time", fault);
  }
  if (next_transaction_id_ == std::numeric_limits<std::uint64_t>::max()) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK transaction identity exhausted", fault);
  }

  PendingCommand pending;
  pending.transaction_id = next_transaction_id_;
  pending.deadline = state.retired_cycles + latency;
  pending.command = command;
  pending.result = result;
  pending.source = source_;
  pending.destination = destination_;
  pending.input = std::move(input);
  pending.output = std::move(output);
  pending.mesh_identity = std::move(mesh_identity);
  pending.mesh_digest = std::move(mesh_digest);
  pending.curve_parameter_sha256 = std::move(curve_parameter_sha256);
  pending.public_key_sha256 = std::move(public_key_sha256);
  pending.static_key_profile_identity = std::move(static_key_profile_identity);
  pending.static_key_evidence_identity = std::move(static_key_evidence_identity);
  pending.command7_key_sha256 = std::move(command7_key_sha256);
  pending.command1_key_sha256 = std::move(command1_key_sha256);
  scheduler_.schedule(pending.deadline, cpu::CoreId::Main,
                      kKirkCompleteEventKind, pending.transaction_id);
  ++next_transaction_id_;
  pending_ = std::move(pending);
  result_valid_ = false;
  status_pattern_ = 0U;
  return true;
}

bool KirkDevice::start_command15(const cpu::CpuState& state,
                                 cpu::MemoryFault& fault) {
  if (!config_.command15_captured_profile.has_value()) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "exact captured command-15 trace profile required", fault);
  }
  if (command15_captured_profile_consumed_) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK command 15 captured trace profile already consumed",
                  fault);
  }
  const auto& profile = *config_.command15_captured_profile;
  if (source_ != profile.source || destination_ != profile.destination) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK command 15 captured profile register mismatch", fault);
  }

  std::vector<std::uint8_t> input;
  if (!read_physical_bytes(source_, kCommand15TransactionSize, input, fault)) {
    return false;
  }
  if (!dma_range(destination_, kCommand15TransactionSize, fault, memory::DeviceDmaSpanKind::Write)) return false;
  if (!std::equal(input.begin(), input.end(), profile.input.begin(),
                  profile.input.end())) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK command 15 captured profile input mismatch", fault);
  }

  std::vector<std::uint8_t> output(profile.output.begin(),
                                   profile.output.end());
  const auto input_digest = digest_array(profile.input);
  const auto output_digest = digest_array(profile.output);
  const auto seeded_state_identity =
      profile.profile_identity + ":cmd15-seeded:" + input_digest + ":" +
      output_digest;

  // uOFW command 15 mutates hidden RNG/PRNG state using TRNG and
  // per-console keyseed 6. This path replays only one captured CPU-visible
  // transaction and records an opaque seeded-state identity; it deliberately
  // does not reconstruct or expose a general PRNG state.
  if (!prepare_pending_command(state, kCommand15, profile.result,
                               profile.latency_cycles, std::move(input),
                               std::move(output), {}, {}, {}, {},
                               profile.profile_identity,
                               profile.evidence_identity, {}, {}, fault)) {
    return false;
  }
  pending_->captured_profile_identity = profile.profile_identity;
  pending_->captured_evidence_identity = profile.evidence_identity;
  pending_->captured_seeded_state_identity = seeded_state_identity;
  command15_captured_profile_consumed_ = true;
  return true;
}

bool KirkDevice::start_command8(const cpu::CpuState& state,
                                cpu::MemoryFault& fault) {
  std::vector<std::uint8_t> input;
  if (!read_physical_bytes(source_, kCommand8InputSize, input, fault)) {
    return false;
  }
  if (!dma_range(destination_, kCommand8OutputSize, fault, memory::DeviceDmaSpanKind::Write)) return false;
  const auto result = crypto::decrypt_kirk_command8_personalized(
      input, config_.mesh1, config_.mesh2);
  if (result.status != crypto::KirkCommand8Status::Success) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "unsupported KIRK command 8 input header or size", fault);
  }
  return prepare_pending_command(state, kCommand8, kOperationSuccess,
                                 config_.command8_latency_cycles,
                                 std::move(input), result.output,
                                 config_.mesh_identity, mesh_digest_, {}, {}, {}, {}, {}, {}, fault);
}

bool KirkDevice::start_command7(const cpu::CpuState& state,
                                cpu::MemoryFault& fault) {
  if (!config_.static_keys.has_value() ||
      !config_.command7_latency_cycles.has_value() ||
      config_.command7_timing_evidence.empty()) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK command 7 requires explicit static keys, latency, and timing evidence",
                  fault);
  }

  std::vector<std::uint8_t> header;
  if (!read_physical_bytes(source_, crypto::kKirkCommand7HeaderSize, header,
                           fault)) {
    return false;
  }
  auto result = crypto::kirk_command7_decrypt_static(
      header, config_.static_keys->command7_seed43_key);
  if (result.failure_kind == crypto::KirkCommand7FailureKind::KirkResult) {
    return prepare_pending_command(
        state, kCommand7, result.kirk_result,
        *config_.command7_latency_cycles, std::move(header), {}, {}, {}, {}, {},
        config_.static_keys->profile_identity,
        config_.static_keys->evidence_identity, command7_key_digest_,
        command1_key_digest_, fault);
  }
  if (result.status != crypto::KirkCommand7Status::SourceBodyOutOfBounds) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "unsupported KIRK command 7 input header, seed, or size",
                  fault);
  }

  std::uint32_t input_size = 0U;
  if (!checked_add_u32(static_cast<std::uint32_t>(
                           crypto::kKirkCommand7HeaderSize),
                       result.data_size, input_size)) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK command 7 source size exceeds 32-bit DMA range",
                  fault);
  }
  std::vector<std::uint8_t> input;
  if (!read_physical_bytes(source_, input_size, input, fault)) return false;
  if (!dma_range(destination_, result.data_size, fault, memory::DeviceDmaSpanKind::Write)) return false;

  result = crypto::kirk_command7_decrypt_static(
      input, config_.static_keys->command7_seed43_key);
  if (result.failure_kind == crypto::KirkCommand7FailureKind::UnsupportedModelInput) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "unsupported KIRK command 7 source body", fault);
  }
  return prepare_pending_command(
      state, kCommand7, result.kirk_result, *config_.command7_latency_cycles,
      std::move(input), std::move(result.output), {}, {}, {}, {},
      config_.static_keys->profile_identity,
      config_.static_keys->evidence_identity, command7_key_digest_,
      command1_key_digest_, fault);
}

bool KirkDevice::start_command1(const cpu::CpuState& state,
                                cpu::MemoryFault& fault) {
  if (!config_.static_keys.has_value() ||
      !config_.command1_latency_cycles.has_value() ||
      config_.command1_timing_evidence.empty()) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK command 1 requires explicit static keys, latency, and timing evidence",
                  fault);
  }

  std::vector<std::uint8_t> header;
  if (!read_physical_bytes(source_, crypto::kKirkCommand1HeaderSize, header,
                           fault)) {
    return false;
  }
  auto result = crypto::kirk_command1_decrypt_private_cmac(
      header, config_.static_keys->command1_keyslot2_key);
  if (result.failure_kind == crypto::KirkCommand1FailureKind::KirkResult) {
    return prepare_pending_command(
        state, kCommand1, result.kirk_result,
        *config_.command1_latency_cycles, std::move(header), {}, {}, {}, {}, {},
        config_.static_keys->profile_identity,
        config_.static_keys->evidence_identity, command7_key_digest_,
        command1_key_digest_, fault);
  }
  if (result.failure_kind == crypto::KirkCommand1FailureKind::UnsupportedModelInput &&
      result.status != crypto::KirkCommand1Status::SourceBodyOutOfBounds) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "unsupported KIRK command 1 input header, flags, or offset",
                  fault);
  }

  std::uint32_t rounded_body_size = 0U;
  if (result.body_size > std::numeric_limits<std::uint32_t>::max() - 15U) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK command 1 rounded body size exceeds 32-bit DMA range",
                  fault);
  }
  rounded_body_size = align16_u32(result.body_size);
  std::uint32_t ciphertext_offset = 0U;
  std::uint32_t input_size = 0U;
  if (!checked_add_u32(static_cast<std::uint32_t>(
                           crypto::kKirkCommand1HeaderSize),
                       result.data_offset, ciphertext_offset) ||
      !checked_add_u32(ciphertext_offset, rounded_body_size, input_size)) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK command 1 source size exceeds 32-bit DMA range",
                  fault);
  }

  std::vector<std::uint8_t> input;
  if (!read_physical_bytes(source_, input_size, input, fault)) return false;
  if (!dma_range(destination_, result.body_size, fault, memory::DeviceDmaSpanKind::Write)) return false;

  result = crypto::kirk_command1_decrypt_private_cmac(
      input, config_.static_keys->command1_keyslot2_key);
  if (result.failure_kind == crypto::KirkCommand1FailureKind::UnsupportedModelInput) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "unsupported KIRK command 1 source body", fault);
  }
  return prepare_pending_command(
      state, kCommand1, result.kirk_result, *config_.command1_latency_cycles,
      std::move(input), std::move(result.output), {}, {}, {}, {},
      config_.static_keys->profile_identity,
      config_.static_keys->evidence_identity, command7_key_digest_,
      command1_key_digest_, fault);
}

bool KirkDevice::start_command11(const cpu::CpuState& state,
                                 cpu::MemoryFault& fault) {
  if (!config_.command11_latency_cycles.has_value() ||
      config_.command11_timing_evidence.empty()) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK command 11 requires explicit latency and timing evidence",
                  fault);
  }

  std::vector<std::uint8_t> header;
  if (!read_physical_bytes(source_, kCommand11HeaderSize, header, fault)) {
    return false;
  }
  const auto body_size = read_le32(header);
  std::uint32_t input_size = kCommand11HeaderSize;
  if (body_size != 0U) {
    if (body_size > std::numeric_limits<std::uint32_t>::max() -
                        kCommand11HeaderSize) {
      return reject(kKirkMmioPhysicalBase + kRegisterStart,
                    "KIRK command 11 source size exceeds 32-bit DMA range",
                    fault);
    }
    input_size += body_size;
    if (!dma_range(source_, input_size, fault)) return false;
    if (!dma_range(destination_, kCommand11OutputSize, fault, memory::DeviceDmaSpanKind::Write)) return false;
  }

  std::vector<std::uint8_t> input;
  if (!read_physical_bytes(source_, input_size, input, fault)) {
    return false;
  }
  const auto result = crypto::kirk_command11_sha1(input);
  if (result.status == crypto::KirkCommand11Status::DataSizeZero) {
    return prepare_pending_command(state, kCommand11, crypto::kKirkDataSizeZero,
                                   *config_.command11_latency_cycles,
                                   std::move(input), {}, {}, {}, {}, {}, {}, {}, {}, {}, fault);
  }
  if (result.status != crypto::KirkCommand11Status::Success) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "unsupported KIRK command 11 source header or size", fault);
  }

  std::vector<std::uint8_t> output(result.digest.bytes.begin(),
                                   result.digest.bytes.end());
  return prepare_pending_command(state, kCommand11, crypto::kKirkOperationSuccess,
                                 *config_.command11_latency_cycles,
                                 std::move(input), std::move(output), {}, {}, {}, {}, {}, {}, {}, {}, fault);
}


bool KirkDevice::start_command17(const cpu::CpuState& state,
                                 cpu::MemoryFault& fault) {
  if (!config_.command17_latency_cycles.has_value() ||
      config_.command17_timing_evidence.empty()) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "KIRK command 17 requires explicit latency and timing evidence",
                  fault);
  }

  std::vector<std::uint8_t> input;
  if (!read_physical_bytes(source_, crypto::kKirkCommand17InputSize, input,
                           fault)) {
    return false;
  }
  const auto result = crypto::kirk_command17_verify(input);
  if (result.failure_kind == crypto::KirkCommand17FailureKind::UnsupportedModelInput) {
    return reject(kKirkMmioPhysicalBase + kRegisterStart,
                  "unsupported KIRK command 17 public key, scalar, or input size",
                  fault);
  }

  const auto public_key_sha256 =
      crypto::sha256(input.data(), kCommand17PublicKeySize).lower_hex();
  return prepare_pending_command(
      state, kCommand17, result.kirk_result, *config_.command17_latency_cycles,
      std::move(input), {}, {}, {}, crypto::psp_public_curve_parameter_sha256(),
      public_key_sha256, {}, {}, {}, {}, fault);
}

bool KirkDevice::before_barrier(const cpu::BarrierReason reason,
                                const cpu::CoreId from, const cpu::CoreId to,
                                std::uint64_t) noexcept {
  return !fatal_model_error_ && memory_ != nullptr &&
         reason == cpu::BarrierReason::ScheduledEvent &&
         from == cpu::CoreId::Main && to == cpu::CoreId::Main;
}

bool KirkDevice::before_event_delivery(const cpu::ScheduledEvent& event) noexcept {
  return !fatal_model_error_ && memory_ != nullptr && pending_.has_value() &&
         event.kind == kKirkCompleteEventKind &&
         event.target == cpu::CoreId::Main &&
         event.payload == pending_->transaction_id &&
         event.deadline == pending_->deadline;
}

void KirkDevice::deliver_event(const cpu::ScheduledEvent& event, cpu::CpuState&,
                               cpu::CpuState&) noexcept {
  if (!before_event_delivery(event)) return;
  complete_pending_command();
}

void KirkDevice::complete_pending_command() noexcept {
  if (!pending_.has_value() || memory_ == nullptr) return;
  cpu::MemoryFault fault;
  bool write_ok = true;
  if (!pending_->output.empty()) {
    write_ok = memory_->device_write_bytes(pending_->destination,
                                           pending_->output, fault,
                                           memory::DeviceBusMaster::Kirk);
  }
  if (write_ok) {
    last_completed_ = KirkTransactionReport{pending_->transaction_id,
                                            pending_->deadline,
                                            pending_->command,
                                            pending_->result,
                                            pending_->source,
                                            pending_->destination,
                                            static_cast<std::uint32_t>(
                                                pending_->input.size()),
                                            static_cast<std::uint32_t>(
                                                pending_->output.size()),
                                            digest_bytes(pending_->input),
                                            digest_bytes(pending_->output),
                                            pending_->mesh_identity,
                                            pending_->mesh_digest,
                                            pending_->curve_parameter_sha256,
                                            pending_->public_key_sha256,
                                            pending_->static_key_profile_identity,
                                            pending_->static_key_evidence_identity,
                                            pending_->command7_key_sha256,
                                            pending_->command1_key_sha256,
                                            pending_->captured_profile_identity,
                                            pending_->captured_evidence_identity,
                                            pending_->captured_seeded_state_identity};
    if (!pending_->captured_seeded_state_identity.empty()) {
      command15_captured_seeded_state_identity_ =
          pending_->captured_seeded_state_identity;
    }
    result_ = pending_->result;
    result_valid_ = true;
    status_pattern_ = kPhase1Finished;
    pending_.reset();
    if (async_interface_enabled()) {
      last_completion_status_ = status_pattern_;
      if (async_stage_ == KirkAsyncStage::Started) {
        async_stage_ = KirkAsyncStage::Completed;
      }
      update_interrupt_line();
    }
  } else {
    fatal_model_error_ = true;
    fatal_model_error_code_ = static_cast<std::uint32_t>(fault.kind) + 1U;
  }
}

// HW-KIRK-ASYNC-IRQ-001 Q1. IRQ 24 is asserted exactly when
// (status & init-async-processing-pattern) != 0, measured across four armed
// shapes: 0x33 asserts, 0x01 asserts, 0x00 does not, and the polled shape that
// never writes 0x20 does not. The predicate is level-like — it is re-evaluated
// after every 0x28 write, so an acknowledgement that clears no overlapping bit
// leaves the line up. This also resolves Q8: 01g's polling helper
// (memlmd.c:2082-2204) never arms 0x20, so the InitSys self-test raises no
// interrupt and PSPRecomp's earlier polled KIRK jobs did not silently diverge.
void KirkDevice::update_interrupt_line() noexcept {
  const bool desired =
      arm_pattern_valid_ && (status_pattern_ & arm_pattern_) != 0U;
  if (desired == interrupt_line_) return;
  if (interrupt_sink_ != nullptr) {
    cpu::MemoryFault fault;
    const bool ok =
        desired ? interrupt_sink_->assert_interrupt_source(
                      kKirkInterruptBank, kKirkInterruptSourceBit, fault)
                : interrupt_sink_->acknowledge_interrupt_source(
                      kKirkInterruptBank, kKirkInterruptSourceBit, fault);
    if (!ok) {
      interrupt_sink_error_ = true;
      return;
    }
  }
  interrupt_line_ = desired;
}

std::vector<std::uint8_t> KirkDevice::checkpoint() const {
  std::vector<std::uint8_t> output;
  output.reserve(320U + (pending_.has_value() ? pending_->output.size() : 0U));
  output.insert(output.end(), {'K', 'I', 'R', 'K', 'D', 'E', 'V', '3'});
  append_u64(output, kKirkCheckpointVersion);
  append_string(output, config_.mesh_identity);
  append_string(output, config_.timing_evidence);
  append_u8(output, config_.cpu_interface_initialized ? 1U : 0U);
  append_string(output, config_.initialization_evidence);
  append_u64(output, config_.command8_latency_cycles);
  append_u8(output, config_.command11_latency_cycles.has_value() ? 1U : 0U);
  append_u64(output, config_.command11_latency_cycles.value_or(0U));
  append_string(output, config_.command11_timing_evidence);
  append_u8(output, config_.command17_latency_cycles.has_value() ? 1U : 0U);
  append_u64(output, config_.command17_latency_cycles.value_or(0U));
  append_string(output, config_.command17_timing_evidence);
  append_u8(output, config_.static_keys.has_value() ? 1U : 0U);
  if (config_.static_keys.has_value()) {
    append_string(output, config_.static_keys->profile_identity);
    append_string(output, config_.static_keys->evidence_identity);
  }
  append_string(output, command7_key_digest_);
  append_string(output, command1_key_digest_);
  append_u8(output, config_.command7_latency_cycles.has_value() ? 1U : 0U);
  append_u64(output, config_.command7_latency_cycles.value_or(0U));
  append_string(output, config_.command7_timing_evidence);
  append_u8(output, config_.command1_latency_cycles.has_value() ? 1U : 0U);
  append_u64(output, config_.command1_latency_cycles.value_or(0U));
  append_string(output, config_.command1_timing_evidence);
  append_string(output, crypto::psp_public_curve_parameter_sha256());
  append_string(output, mesh_digest_);
  append_u8(output, memory_ != nullptr ? 1U : 0U);
  append_u8(output, command_valid_ ? 1U : 0U);
  append_u32(output, command_);
  append_u8(output, source_valid_ ? 1U : 0U);
  append_u32(output, source_);
  append_u8(output, destination_valid_ ? 1U : 0U);
  append_u32(output, destination_);
  append_u32(output, result_);
  append_u8(output, result_valid_ ? 1U : 0U);
  append_u32(output, status_pattern_);
  append_u8(output, fatal_model_error_ ? 1U : 0U);
  append_u32(output, fatal_model_error_code_);
  append_u8(output, config_.command15_captured_profile.has_value() ? 1U : 0U);
  if (config_.command15_captured_profile.has_value()) {
    const auto& profile = *config_.command15_captured_profile;
    append_u32(output, profile.source);
    append_u32(output, profile.destination);
    append_string(output, digest_array(profile.input));
    append_string(output, digest_array(profile.output));
    append_u32(output, profile.result);
    append_u64(output, profile.latency_cycles);
    append_string(output, profile.profile_identity);
    append_string(output, profile.evidence_identity);
    append_string(output, profile.timing_evidence);
  }
  append_u8(output, command15_captured_profile_consumed_ ? 1U : 0U);
  append_string(output, command15_captured_seeded_state_identity_);
  append_u64(output, next_transaction_id_);
  append_u8(output, pending_.has_value() ? 1U : 0U);
  if (pending_.has_value()) {
    append_u64(output, pending_->transaction_id);
    append_u64(output, pending_->deadline);
    append_u32(output, pending_->command);
    append_u32(output, pending_->result);
    append_u32(output, pending_->source);
    append_u32(output, pending_->destination);
    append_bytes(output, pending_->input);
    append_bytes(output, pending_->output);
    append_string(output, pending_->mesh_identity);
    append_string(output, pending_->mesh_digest);
    append_string(output, pending_->curve_parameter_sha256);
    append_string(output, pending_->public_key_sha256);
    append_string(output, pending_->static_key_profile_identity);
    append_string(output, pending_->static_key_evidence_identity);
    append_string(output, pending_->command7_key_sha256);
    append_string(output, pending_->command1_key_sha256);
    append_string(output, pending_->captured_profile_identity);
    append_string(output, pending_->captured_evidence_identity);
    append_string(output, pending_->captured_seeded_state_identity);
  }
  append_u8(output, last_completed_.has_value() ? 1U : 0U);
  if (last_completed_.has_value()) {
    append_u64(output, last_completed_->transaction_id);
    append_u64(output, last_completed_->deadline);
    append_u32(output, last_completed_->command);
    append_u32(output, last_completed_->result);
    append_u32(output, last_completed_->source);
    append_u32(output, last_completed_->destination);
    append_u32(output, last_completed_->input_size);
    append_u32(output, last_completed_->output_size);
    append_string(output, last_completed_->input_sha256);
    append_string(output, last_completed_->output_sha256);
    append_string(output, last_completed_->mesh_identity);
    append_string(output, last_completed_->mesh_digest);
    append_string(output, last_completed_->curve_parameter_sha256);
    append_string(output, last_completed_->public_key_sha256);
    append_string(output, last_completed_->static_key_profile_identity);
    append_string(output, last_completed_->static_key_evidence_identity);
    append_string(output, last_completed_->command7_key_sha256);
    append_string(output, last_completed_->command1_key_sha256);
    append_string(output, last_completed_->captured_profile_identity);
    append_string(output, last_completed_->captured_evidence_identity);
    append_string(output, last_completed_->captured_seeded_state_identity);
  }
  // Appended only when the opt-in async interface profile is configured, so a
  // run without it serializes byte-for-byte what it serialized before the async
  // model existed. Without the profile none of this state can change: 0x20,
  // 0x24 and 0x08 reject, no interrupt line exists, and the stage never leaves
  // Idle.
  if (config_.async_interface.has_value()) {
    const auto& async = *config_.async_interface;
    output.insert(output.end(), {'K', 'I', 'R', 'K', 'A', 'S', 'Y', '2'});
    append_string(output, async.profile_identity);
    append_string(output, async.evidence_identity);
    append_u8(output, static_cast<std::uint8_t>(async_stage_));
    append_u8(output, arm_pattern_valid_ ? 1U : 0U);
    append_u32(output, arm_pattern_);
    append_u32(output, last_completion_status_);
    append_u8(output, interrupt_line_ ? 1U : 0U);
    append_u8(output, interrupt_sink_ != nullptr ? 1U : 0U);
    append_u8(output, interrupt_sink_error_ ? 1U : 0U);
    append_u8(output, error_signal_valid_ ? 1U : 0U);
    append_u32(output, error_signal_);
  }
  // This tagged suffix is emitted only for the opt-in command-17 destination
  // profile.  Omitting it when the profile is absent preserves the prior
  // checkpoint bytes exactly.
  if (config_.command17_null_destination_profile.has_value()) {
    const auto& profile = *config_.command17_null_destination_profile;
    output.insert(output.end(), {'K', 'I', 'R', 'K', '1', '7', 'N', '1'});
    append_string(output, profile.profile_identity);
    append_string(output, profile.evidence_identity);
  }
  return output;
}

}  // namespace psprecomp::devices
