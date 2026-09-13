#include "checkpoint.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace psprecomp::cosim {
namespace {

Comparison cpu_difference(const Checkpoint& interpreter,
                          const Checkpoint& compiled,
                          const cpu::CpuState& left,
                          const cpu::CpuState& right,
                          const std::string& prefix) {
  Comparison result;
  result.kind = DifferenceKind::CpuField;
  result.sequence = interpreter.sequence;
  result.cycle = interpreter.cycle;
  for (std::size_t index = 0U; index < left.gpr.size(); ++index) {
    if (left.gpr[index] != right.gpr[index]) {
      result.field = prefix + ".gpr[" + std::to_string(index) + "]";
      return result;
    }
  }
  for (std::size_t index = 0U; index < left.cop1.fpr.size(); ++index) {
    if (left.cop1.fpr[index] != right.cop1.fpr[index]) {
      result.field = prefix + ".cop1.fpr[" + std::to_string(index) + "]";
      return result;
    }
  }
  for (std::size_t index = 0U; index < left.vfpu.vpr.size(); ++index) {
    if (left.vfpu.vpr[index] != right.vfpu.vpr[index]) {
      result.field = prefix + ".vfpu.vpr[" + std::to_string(index) + "]";
      return result;
    }
    if (left.vfpu.valid[index] != right.vfpu.valid[index]) {
      result.field = prefix + ".vfpu.valid[" + std::to_string(index) + "]";
      return result;
    }
  }
  if (left.pc != right.pc) {
    result.field = prefix + ".pc";
  } else if (left.next_pc != right.next_pc) {
    result.field = prefix + ".next_pc";
  } else if (left.hi != right.hi) {
    result.field = prefix + ".hi";
  } else if (left.lo != right.lo) {
    result.field = prefix + ".lo";
  } else if (left.in_delay_slot != right.in_delay_slot) {
    result.field = prefix + ".in_delay_slot";
  } else if (left.delay_slot_owner_pc != right.delay_slot_owner_pc) {
    result.field = prefix + ".delay_slot_owner_pc";
  } else if (left.ll_valid != right.ll_valid) {
    result.field = prefix + ".ll_valid";
  } else if (left.ll_address != right.ll_address) {
    result.field = prefix + ".ll_address";
  } else if (left.cp0_status_readback_hazard !=
             right.cp0_status_readback_hazard) {
    result.field = prefix + ".cp0_status_readback_hazard";
  } else if (left.interrupt_control_valid !=
             right.interrupt_control_valid) {
    result.field = prefix + ".interrupt_control_valid";
  } else if (left.interrupt_control_enabled !=
             right.interrupt_control_enabled) {
    result.field = prefix + ".interrupt_control_enabled";
  } else if (left.cop0.status != right.cop0.status) {
    result.field = prefix + ".cop0.status";
  } else if (left.cop0.cause != right.cop0.cause) {
    result.field = prefix + ".cop0.cause";
  } else if (left.cop0.status_profile != right.cop0.status_profile) {
    result.field = prefix + ".cop0.status_profile";
  } else if (left.cop0.interrupt_latch_profile !=
             right.cop0.interrupt_latch_profile) {
    result.field = prefix + ".cop0.interrupt_latch_profile";
  } else if (left.cop0.config != right.cop0.config) {
    result.field = prefix + ".cop0.config";
  } else if (left.cop0.config_valid != right.cop0.config_valid) {
    result.field = prefix + ".cop0.config_valid";
  } else if (left.cop0.register24 != right.cop0.register24) {
    result.field = prefix + ".cop0.register24";
  } else if (left.cop0.register24_valid != right.cop0.register24_valid) {
    result.field = prefix + ".cop0.register24_valid";
  } else if (left.cop0.epc != right.cop0.epc) {
    result.field = prefix + ".cop0.epc";
  } else if (left.cop0.error_epc != right.cop0.error_epc) {
    result.field = prefix + ".cop0.error_epc";
  } else if (left.cop0.tag_lo != right.cop0.tag_lo) {
    result.field = prefix + ".cop0.tag_lo";
  } else if (left.cop0.tag_lo_valid != right.cop0.tag_lo_valid) {
    result.field = prefix + ".cop0.tag_lo_valid";
  } else if (left.cop0.tag_hi != right.cop0.tag_hi) {
    result.field = prefix + ".cop0.tag_hi";
  } else if (left.cop0.tag_hi_valid != right.cop0.tag_hi_valid) {
    result.field = prefix + ".cop0.tag_hi_valid";
  } else if (left.cop0.bad_virtual_address !=
             right.cop0.bad_virtual_address) {
    result.field = prefix + ".cop0.bad_virtual_address";
  } else if (left.cop0.exception_base != right.cop0.exception_base) {
    result.field = prefix + ".cop0.exception_base";
  } else if (left.cop0.exception_base_valid != right.cop0.exception_base_valid) {
    result.field = prefix + ".cop0.exception_base_valid";
  } else if (left.cop0.exception_control_profile !=
             right.cop0.exception_control_profile) {
    result.field = prefix + ".cop0.exception_control_profile";
  } else if (left.cop0.sccode != right.cop0.sccode) {
    result.field = prefix + ".cop0.sccode";
  } else if (left.cop0.control8 != right.cop0.control8) {
    result.field = prefix + ".cop0.control8";
  } else if (left.cop0.control8_valid != right.cop0.control8_valid) {
    result.field = prefix + ".cop0.control8_valid";
  } else if (left.cop0.control9 != right.cop0.control9) {
    result.field = prefix + ".cop0.control9";
  } else if (left.cop0.control9_valid != right.cop0.control9_valid) {
    result.field = prefix + ".cop0.control9_valid";
  } else if (left.cop0.control18 != right.cop0.control18) {
    result.field = prefix + ".cop0.control18";
  } else if (left.cop0.control18_valid != right.cop0.control18_valid) {
    result.field = prefix + ".cop0.control18_valid";
  } else if (left.cop0.control25 != right.cop0.control25) {
    result.field = prefix + ".cop0.control25";
  } else if (left.cop0.control25_valid != right.cop0.control25_valid) {
    result.field = prefix + ".cop0.control25_valid";
  } else if (left.cop0.interrupt_control_profile !=
             right.cop0.interrupt_control_profile) {
    result.field = prefix + ".cop0.interrupt_control_profile";
  } else if (left.cop0.control12 != right.cop0.control12) {
    result.field = prefix + ".cop0.control12";
  } else if (left.cop0.control12_valid != right.cop0.control12_valid) {
    result.field = prefix + ".cop0.control12_valid";
  } else if (left.cop0.control14 != right.cop0.control14) {
    result.field = prefix + ".cop0.control14";
  } else if (left.cop0.control14_valid != right.cop0.control14_valid) {
    result.field = prefix + ".cop0.control14_valid";
  } else if (left.cop0.control15 != right.cop0.control15) {
    result.field = prefix + ".cop0.control15";
  } else if (left.cop0.control15_valid != right.cop0.control15_valid) {
    result.field = prefix + ".cop0.control15_valid";
  } else if (left.cop0.control16 != right.cop0.control16) {
    result.field = prefix + ".cop0.control16";
  } else if (left.cop0.control16_valid != right.cop0.control16_valid) {
    result.field = prefix + ".cop0.control16_valid";
  } else if (left.cop0.interrupt_dispatch_profile !=
             right.cop0.interrupt_dispatch_profile) {
    result.field = prefix + ".cop0.interrupt_dispatch_profile";
  } else if (left.cop0.control0 != right.cop0.control0) {
    result.field = prefix + ".cop0.control0";
  } else if (left.cop0.control0_valid != right.cop0.control0_valid) {
    result.field = prefix + ".cop0.control0_valid";
  } else if (left.cop0.control2 != right.cop0.control2) {
    result.field = prefix + ".cop0.control2";
  } else if (left.cop0.control2_valid != right.cop0.control2_valid) {
    result.field = prefix + ".cop0.control2_valid";
  } else if (left.cop0.control3 != right.cop0.control3) {
    result.field = prefix + ".cop0.control3";
  } else if (left.cop0.control3_valid != right.cop0.control3_valid) {
    result.field = prefix + ".cop0.control3_valid";
  } else if (left.cop0.control4 != right.cop0.control4) {
    result.field = prefix + ".cop0.control4";
  } else if (left.cop0.control4_valid != right.cop0.control4_valid) {
    result.field = prefix + ".cop0.control4_valid";
  } else if (left.cop0.control5 != right.cop0.control5) {
    result.field = prefix + ".cop0.control5";
  } else if (left.cop0.control5_valid != right.cop0.control5_valid) {
    result.field = prefix + ".cop0.control5_valid";
  } else if (left.cop0.control23 != right.cop0.control23) {
    result.field = prefix + ".cop0.control23";
  } else if (left.cop0.control23_valid != right.cop0.control23_valid) {
    result.field = prefix + ".cop0.control23_valid";
  } else if (left.cop0.interrupt_context != right.cop0.interrupt_context) {
    result.field = prefix + ".cop0.interrupt_context";
  } else if (left.cop0.count_compare_profile !=
             right.cop0.count_compare_profile) {
    result.field = prefix + ".cop0.count_compare_profile";
  } else if (left.cop0.count_epoch_valid !=
             right.cop0.count_epoch_valid) {
    result.field = prefix + ".cop0.count_epoch_valid";
  } else if (left.cop0.count_epoch_value != right.cop0.count_epoch_value) {
    result.field = prefix + ".cop0.count_epoch_value";
  } else if (left.cop0.count_epoch_active_cycle !=
             right.cop0.count_epoch_active_cycle) {
    result.field = prefix + ".cop0.count_epoch_active_cycle";
  } else if (left.cop0.count_epoch_phase_numerator !=
             right.cop0.count_epoch_phase_numerator) {
    result.field = prefix + ".cop0.count_epoch_phase_numerator";
  } else if (left.cop0.compare_valid != right.cop0.compare_valid) {
    result.field = prefix + ".cop0.compare_valid";
  } else if (left.cop0.compare != right.cop0.compare) {
    result.field = prefix + ".cop0.compare";
  } else if (left.cop0.timer_pending_valid !=
             right.cop0.timer_pending_valid) {
    result.field = prefix + ".cop0.timer_pending_valid";
  } else if (left.cop0.timer_pending != right.cop0.timer_pending) {
    result.field = prefix + ".cop0.timer_pending";
  } else if (left.cop0.timer_deadline_valid !=
             right.cop0.timer_deadline_valid) {
    result.field = prefix + ".cop0.timer_deadline_valid";
  } else if (left.cop0.timer_deadline_active_cycle !=
             right.cop0.timer_deadline_active_cycle) {
    result.field = prefix + ".cop0.timer_deadline_active_cycle";
  } else if (left.cop1.fcr31 != right.cop1.fcr31) {
    result.field = prefix + ".cop1.fcr31";
  } else if (left.vfpu.source_prefix.raw != right.vfpu.source_prefix.raw) {
    result.field = prefix + ".vfpu.source_prefix.raw";
  } else if (left.vfpu.source_prefix.valid !=
             right.vfpu.source_prefix.valid) {
    result.field = prefix + ".vfpu.source_prefix.valid";
  } else if (left.vfpu.source_prefix.pending !=
             right.vfpu.source_prefix.pending) {
    result.field = prefix + ".vfpu.source_prefix.pending";
  } else if (left.vfpu.target_prefix.raw != right.vfpu.target_prefix.raw) {
    result.field = prefix + ".vfpu.target_prefix.raw";
  } else if (left.vfpu.target_prefix.valid !=
             right.vfpu.target_prefix.valid) {
    result.field = prefix + ".vfpu.target_prefix.valid";
  } else if (left.vfpu.target_prefix.pending !=
             right.vfpu.target_prefix.pending) {
    result.field = prefix + ".vfpu.target_prefix.pending";
  } else if (left.vfpu.destination_prefix.raw !=
             right.vfpu.destination_prefix.raw) {
    result.field = prefix + ".vfpu.destination_prefix.raw";
  } else if (left.vfpu.destination_prefix.valid !=
             right.vfpu.destination_prefix.valid) {
    result.field = prefix + ".vfpu.destination_prefix.valid";
  } else if (left.vfpu.destination_prefix.pending !=
             right.vfpu.destination_prefix.pending) {
    result.field = prefix + ".vfpu.destination_prefix.pending";
  } else if (left.pending_exception != right.pending_exception) {
    result.field = prefix + ".pending_exception";
  } else if (left.count_active_cycles_valid !=
             right.count_active_cycles_valid) {
    result.field = prefix + ".count_active_cycles_valid";
  } else if (left.count_active_cycles != right.count_active_cycles) {
    result.field = prefix + ".count_active_cycles";
  } else if (left.retired_cycles != right.retired_cycles) {
    result.field = prefix + ".retired_cycles";
  } else if (left.next_event_deadline != right.next_event_deadline) {
    result.field = prefix + ".next_event_deadline";
  } else if (left.runnable != right.runnable) {
    result.field = prefix + ".runnable";
  } else if (left.fault.kind != right.fault.kind) {
    result.field = prefix + ".fault.kind";
  } else if (left.fault.pc != right.fault.pc) {
    result.field = prefix + ".fault.pc";
  } else if (left.fault.address != right.fault.address) {
    result.field = prefix + ".fault.address";
  } else if (left.fault.raw_word != right.fault.raw_word) {
    result.field = prefix + ".fault.raw_word";
  } else if (left.fault.decode.status != right.fault.decode.status) {
    result.field = prefix + ".fault.decode.status";
  } else if (left.fault.decode.pc != right.fault.decode.pc) {
    result.field = prefix + ".fault.decode.pc";
  } else if (left.fault.decode.raw_word != right.fault.decode.raw_word) {
    result.field = prefix + ".fault.decode.raw_word";
  } else if (left.fault.decode.profile != right.fault.decode.profile) {
    result.field = prefix + ".fault.decode.profile";
  } else if (left.fault.decode.module != right.fault.decode.module) {
    result.field = prefix + ".fault.decode.module";
  } else if (left.fault.decode.segment != right.fault.decode.segment) {
    result.field = prefix + ".fault.decode.segment";
  } else if (left.fault.decode.edge_provenance !=
             right.fault.decode.edge_provenance) {
    result.field = prefix + ".fault.decode.edge_provenance";
  } else if (left.fault.decode.post_relocation_digest !=
             right.fault.decode.post_relocation_digest) {
    result.field = prefix + ".fault.decode.post_relocation_digest";
  } else if (left.fault.decode.last_executable_writer !=
             right.fault.decode.last_executable_writer) {
    result.field = prefix + ".fault.decode.last_executable_writer";
  } else if (left.fault.decode.instruction_visibility_epoch !=
             right.fault.decode.instruction_visibility_epoch) {
    result.field = prefix + ".fault.decode.instruction_visibility_epoch";
  } else if (left.fault.decode.message != right.fault.decode.message) {
    result.field = prefix + ".fault.decode.message";
  } else if (left.fault.message != right.fault.message) {
    result.field = prefix + ".fault.message";
  } else if (left.provenance.module != right.provenance.module) {
    result.field = prefix + ".provenance.module";
  } else if (left.provenance.segment != right.provenance.segment) {
    result.field = prefix + ".provenance.segment";
  } else if (left.provenance.edge != right.provenance.edge) {
    result.field = prefix + ".provenance.edge";
  } else if (left.provenance.post_relocation_digest !=
             right.provenance.post_relocation_digest) {
    result.field = prefix + ".provenance.post_relocation_digest";
  } else if (left.provenance.last_executable_writer !=
             right.provenance.last_executable_writer) {
    result.field = prefix + ".provenance.last_executable_writer";
  } else if (left.provenance.instruction_visibility_epoch !=
             right.provenance.instruction_visibility_epoch) {
    result.field = prefix + ".provenance.instruction_visibility_epoch";
  } else {
    result.field = prefix + ".cpu_state";
  }
  static_cast<void>(compiled);
  return result;
}

Comparison first_byte_difference(
    const Checkpoint& interpreter, const Checkpoint& compiled,
    const std::vector<std::uint8_t>& left,
    const std::vector<std::uint8_t>& right, std::string field,
    const std::optional<std::uint32_t> base_address) {
  static_cast<void>(compiled);
  Comparison result;
  result.kind = DifferenceKind::MemoryRegion;
  result.sequence = interpreter.sequence;
  result.cycle = interpreter.cycle;
  result.field = std::move(field);
  result.interpreter_size = left.size();
  result.compiled_size = right.size();
  const auto count = std::min(left.size(), right.size());
  for (std::size_t index = 0U; index < count; ++index) {
    if (left[index] == right[index]) continue;
    result.kind = DifferenceKind::MemoryByte;
    result.serialized_offset = index;
    result.interpreter_byte = left[index];
    result.compiled_byte = right[index];
    if (base_address.has_value() &&
        index <= static_cast<std::size_t>(
                     std::numeric_limits<std::uint32_t>::max() -
                     *base_address)) {
      result.physical_address =
          *base_address + static_cast<std::uint32_t>(index);
    }
    return result;
  }
  if (left.size() != right.size()) result.serialized_offset = count;
  return result;
}

Comparison compare_memory(const Checkpoint& interpreter,
                          const Checkpoint& compiled) {
  const auto& left = interpreter.memory;
  const auto& right = compiled.memory;
  if (left.physical_ram_digest != right.physical_ram_digest ||
      left.physical_ram != right.physical_ram) {
    return first_byte_difference(interpreter, compiled, left.physical_ram,
                                 right.physical_ram, "memory.physical_ram",
                                 memory::kMainRamPhysicalBase);
  }
  if (left.physical_vram_digest != right.physical_vram_digest ||
      left.physical_vram != right.physical_vram) {
    return first_byte_difference(interpreter, compiled, left.physical_vram,
                                 right.physical_vram, "memory.physical_vram",
                                 memory::kVramPhysicalBase);
  }
  const auto compare_cache = [&](const crypto::Sha256Digest& left_digest,
                                 const crypto::Sha256Digest& right_digest,
                                 const std::vector<std::uint8_t>& left_bytes,
                                 const std::vector<std::uint8_t>& right_bytes,
                                 const char* field) -> std::optional<Comparison> {
    if (left_digest == right_digest && left_bytes == right_bytes) {
      return std::nullopt;
    }
    return first_byte_difference(interpreter, compiled, left_bytes,
                                 right_bytes, field, std::nullopt);
  };
  if (const auto difference = compare_cache(
          left.main_data_cache_digest, right.main_data_cache_digest,
          left.main_data_cache, right.main_data_cache,
          "memory.main_data_cache")) {
    return *difference;
  }
  if (const auto difference = compare_cache(
          left.main_instruction_cache_digest,
          right.main_instruction_cache_digest, left.main_instruction_cache,
          right.main_instruction_cache, "memory.main_instruction_cache")) {
    return *difference;
  }
  if (left.media_engine_present != right.media_engine_present) {
    Comparison result;
    result.kind = DifferenceKind::MemoryRegion;
    result.sequence = interpreter.sequence;
    result.cycle = interpreter.cycle;
    result.field = "memory.media_engine_presence";
    return result;
  }
  if (left.media_engine_present) {
    if (const auto difference = compare_cache(
            left.media_engine_data_cache_digest,
            right.media_engine_data_cache_digest, left.media_engine_data_cache,
            right.media_engine_data_cache, "memory.media_engine_data_cache")) {
      return *difference;
    }
    if (const auto difference = compare_cache(
            left.media_engine_instruction_cache_digest,
            right.media_engine_instruction_cache_digest,
            left.media_engine_instruction_cache,
            right.media_engine_instruction_cache,
            "memory.media_engine_instruction_cache")) {
      return *difference;
    }
  }
  if (const auto difference = compare_cache(
          left.control_state_digest, right.control_state_digest,
          left.control_state, right.control_state, "memory.control_state")) {
    return *difference;
  }
  Comparison result;
  result.kind = DifferenceKind::MemoryRegion;
  result.sequence = interpreter.sequence;
  result.cycle = interpreter.cycle;
  result.field = "memory.aggregate";
  return result;
}

std::optional<std::string> checkpoint_profile_error(
    const Checkpoint& checkpoint) {
  if (checkpoint.media_engine.count_active_cycles_valid) {
    return "Media Engine active Count checkpoints are unsupported";
  }
  if (checkpoint.main.count_active_cycles_valid !=
      checkpoint.count_clock_profile.has_value()) {
    return "checkpoint Count active state/profile binding is inconsistent";
  }
  if (checkpoint.count_clock_profile.has_value()) {
    try {
      const cpu::CountClock clock(*checkpoint.count_clock_profile);
      if (!clock.read_count32(cpu::CoreId::Main,
                              checkpoint.main.count_active_cycles)
               .ok()) {
        return "checkpoint Count active cycle is outside the Count profile";
      }
    } catch (const std::invalid_argument&) {
      return "checkpoint Count clock profile is invalid";
    }
  }
  return std::nullopt;
}

Comparison compare(const Checkpoint& interpreter,
                   const Checkpoint& compiled) {
  if (!cpu::same_cpu_state(interpreter.main, compiled.main)) {
    return cpu_difference(interpreter, compiled, interpreter.main,
                          compiled.main, "main");
  }
  if (!cpu::same_cpu_state(interpreter.media_engine,
                           compiled.media_engine)) {
    return cpu_difference(interpreter, compiled, interpreter.media_engine,
                          compiled.media_engine, "media_engine");
  }
  if (interpreter.count_clock_profile != compiled.count_clock_profile) {
    Comparison result;
    result.kind = DifferenceKind::CpuField;
    result.sequence = interpreter.sequence;
    result.cycle = interpreter.cycle;
    result.field = "count_clock_profile";
    return result;
  }
  if (interpreter.memory.aggregate_digest !=
          compiled.memory.aggregate_digest ||
      interpreter.memory != compiled.memory) {
    return compare_memory(interpreter, compiled);
  }
  Comparison result;
  result.sequence = interpreter.sequence;
  result.cycle = interpreter.cycle;
  return result;
}

}  // namespace

Checkpoint make_checkpoint(const std::uint64_t sequence,
                           const std::uint64_t cycle,
                           const cpu::CpuState& main,
                           const cpu::CpuState& media_engine,
                           const memory::MachineMemory& memory,
                           const cpu::CountClock* count_clock) {
  if (main.core != cpu::CoreId::Main ||
      media_engine.core != cpu::CoreId::MediaEngine ||
      main.retired_cycles != cycle) {
    throw std::invalid_argument(
        "cosim checkpoint requires an exact single-Main cycle frontier");
  }
  if (media_engine.count_active_cycles_valid) {
    throw std::invalid_argument(
        "cosim checkpoint does not support Media Engine active Count state");
  }
  const bool has_count_profile =
      count_clock != nullptr && count_clock->available();
  if (main.count_active_cycles_valid != has_count_profile) {
    throw std::invalid_argument(
        "cosim checkpoint requires Count clock profile exactly when Main active-cycle state is bound");
  }
  if (has_count_profile &&
      !count_clock->read_count32(cpu::CoreId::Main, main.count_active_cycles)
           .ok()) {
    throw std::invalid_argument(
        "cosim checkpoint Count active cycle is outside the Count profile");
  }
  Checkpoint result;
  result.sequence = sequence;
  result.cycle = cycle;
  result.main = main;
  result.media_engine = media_engine;
  if (has_count_profile) {
    result.count_clock_profile = *count_clock->profile();
  }
  result.memory = memory.cosim_checkpoint();
  return result;
}

Comparison Protocol::reject(const Checkpoint& checkpoint, std::string detail) {
  if (first_failure_.has_value()) return *first_failure_;
  failed_ = true;
  Comparison result;
  result.kind = DifferenceKind::Protocol;
  result.sequence = checkpoint.sequence;
  result.cycle = checkpoint.cycle;
  result.field = std::move(detail);
  first_failure_ = result;
  return result;
}

Comparison Protocol::submit(const Engine engine, Checkpoint checkpoint) {
  if (failed_) return reject(checkpoint, "protocol already failed");
  if (const auto profile_error = checkpoint_profile_error(checkpoint)) {
    return reject(checkpoint, *profile_error);
  }
  if (checkpoint.main.core != cpu::CoreId::Main ||
      checkpoint.media_engine.core != cpu::CoreId::MediaEngine ||
      checkpoint.main.retired_cycles != checkpoint.cycle) {
    return reject(checkpoint, "checkpoint has an invalid cycle/core frontier");
  }
  if (checkpoint.sequence != next_sequence_) {
    return reject(checkpoint, "checkpoint sequence is out of order");
  }
  if (engine == Engine::Interpreter) {
    if (pending_interpreter_.has_value()) {
      return reject(checkpoint, "duplicate interpreter checkpoint");
    }
    if (have_cycle_ && checkpoint.cycle <= last_cycle_) {
      return reject(checkpoint, "checkpoint cycle did not advance");
    }
    pending_interpreter_ = std::move(checkpoint);
    Comparison result;
    result.sequence = pending_interpreter_->sequence;
    result.cycle = pending_interpreter_->cycle;
    result.pending = true;
    return result;
  }
  if (!pending_interpreter_.has_value()) {
    return reject(checkpoint, "compiled checkpoint preceded interpreter");
  }
  if (checkpoint.cycle != pending_interpreter_->cycle) {
    return reject(checkpoint, "checkpoint cycles do not match");
  }
  auto result = compare(*pending_interpreter_, checkpoint);
  if (!result.equal()) {
    failed_ = true;
    first_failure_ = result;
    return result;
  }
  last_cycle_ = checkpoint.cycle;
  have_cycle_ = true;
  pending_interpreter_.reset();
  ++next_sequence_;
  return result;
}

bool Protocol::failed() const noexcept { return failed_; }

std::uint64_t Protocol::next_sequence() const noexcept {
  return next_sequence_;
}

}  // namespace psprecomp::cosim
