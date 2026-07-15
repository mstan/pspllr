#include "interpreter.hpp"

#include <cstdint>
#include <string>

namespace psprecomp::cpu {
namespace {

std::uint32_t branch_target(const std::uint32_t next_pc,
                            const std::int32_t immediate) {
  return next_pc + static_cast<std::uint32_t>(immediate) * 4U;
}

void linear_advance(CpuState& state, const std::uint32_t old_next_pc) {
  state.pc = old_next_pc;
  state.next_pc = old_next_pc + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
}

void delayed_transfer(CpuState& state, const std::uint32_t current_pc,
                      const std::uint32_t old_next_pc,
                      const std::uint32_t after_delay_pc) {
  state.pc = old_next_pc;
  state.next_pc = after_delay_pc;
  state.in_delay_slot = true;
  state.delay_slot_owner_pc = current_pc;
}

StepResult fault(CpuState& state, const FaultKind kind,
                 const std::uint32_t raw_word, const std::uint32_t address,
                 const std::string& message,
                 const allegrex::Diagnostic& diagnostic = {}) {
  state.fault = {kind, state.pc, address, raw_word, diagnostic, message};
  state.runnable = false;
  return {StepStatus::Faulted, raw_word, nullptr};
}

StepResult address_exception(CpuState& state, const ExceptionCode code,
                             const std::uint32_t raw_word,
                             const std::uint32_t address,
                             const allegrex::InstructionInfo* instruction) {
  constexpr std::uint32_t kExceptionLevel = 1U << 1U;
  constexpr std::uint32_t kCauseCodeMask = 0x1fU << 2U;
  constexpr std::uint32_t kBranchDelay = 1U << 31U;
  state.cop0.bad_virtual_address = address;
  const bool already_in_exception = (state.cop0.status & kExceptionLevel) != 0U;
  state.cop0.cause &= ~kCauseCodeMask;
  state.cop0.cause |= static_cast<std::uint32_t>(code) << 2U;
  if (!already_in_exception) {
    state.cop0.cause &= ~kBranchDelay;
    state.cop0.epc =
        state.in_delay_slot ? state.delay_slot_owner_pc : state.pc;
    if (state.in_delay_slot) state.cop0.cause |= kBranchDelay;
  }
  state.cop0.status |= kExceptionLevel;
  state.privilege = PrivilegeMode::Kernel;
  state.pending_exception = true;
  constexpr std::uint32_t kBootExceptionVectors = 1U << 22U;
  // Allegrex EBase is the direct handler address. With BEV set, the PSP
  // pre-IPL exception vector is 0xBFC00200.
  const auto vector = (state.cop0.status & kBootExceptionVectors) != 0U
                          ? 0xbfc00200U
                          : state.cop0.exception_base;
  state.pc = vector;
  state.next_pc = vector + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
  state.fault = {};
  return {StepStatus::ExceptionEntered, raw_word, instruction};
}

allegrex::DecodeContext decode_context(const CpuState& state) {
  return {state.pc,
          state.provenance.module,
          state.provenance.segment,
          state.provenance.edge,
          state.provenance.post_relocation_digest,
          state.provenance.last_executable_writer,
          state.provenance.instruction_visibility_epoch};
}

}  // namespace

bool Interpreter::supports(const allegrex::InstructionId id) const noexcept {
  switch (id) {
    case allegrex::InstructionId::kSll:
    case allegrex::InstructionId::kJr:
    case allegrex::InstructionId::kJalr:
    case allegrex::InstructionId::kAddu:
    case allegrex::InstructionId::kSubu:
    case allegrex::InstructionId::kJ:
    case allegrex::InstructionId::kJal:
    case allegrex::InstructionId::kBeq:
    case allegrex::InstructionId::kBne:
    case allegrex::InstructionId::kAddiu:
    case allegrex::InstructionId::kLui:
    case allegrex::InstructionId::kLw:
    case allegrex::InstructionId::kSw:
      return true;
    default:
      return false;
  }
}

StepResult Interpreter::step(CpuState& state, Memory& memory) const {
  std::uint32_t word = 0U;
  MemoryFault memory_fault;
  if ((state.pc & 3U) != 0U) {
    return address_exception(state, ExceptionCode::AddressErrorLoad, 0U,
                             state.pc, nullptr);
  }
  if (!memory.fetch_u32(state, state.pc, word, memory_fault)) {
    const auto code = memory_fault.kind == MemoryFaultKind::BusError
                          ? ExceptionCode::InstructionBusError
                          : ExceptionCode::AddressErrorLoad;
    return address_exception(state, code, 0U, state.pc, nullptr);
  }

  const auto decoded =
      allegrex::decode(word, state.profile(), decode_context(state));
  if (decoded.status != allegrex::DecodeStatus::kDecoded ||
      decoded.instruction == nullptr) {
    const auto kind = decoded.status == allegrex::DecodeStatus::kProfileViolation
                          ? FaultKind::ProfileViolation
                          : FaultKind::UnknownInstruction;
    return fault(state, kind, word, state.pc,
                 decoded.diagnostic.message, decoded.diagnostic);
  }
  allegrex::Diagnostic gate_diagnostic;
  if (!allegrex::execution_gate(decoded, gate_diagnostic)) {
    return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                 gate_diagnostic.message, gate_diagnostic);
  }
  if (!supports(decoded.instruction->id)) {
    return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                 "execution gate authorized an instruction absent from the interpreter",
                 decoded.diagnostic);
  }
  const auto id = decoded.instruction->id;
  const bool control = decoded.instruction->control != allegrex::ControlFlow::kLinear;
  if (state.in_delay_slot && control) {
    return fault(state, FaultKind::ControlTransferInDelaySlot, word, state.pc,
                 "control transfer in an Allegrex delay slot is unsupported",
                 decoded.diagnostic);
  }

  const std::uint32_t current_pc = state.pc;
  const std::uint32_t old_next_pc = state.next_pc;
  switch (id) {
    case allegrex::InstructionId::kSll:
      state.write_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw),
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw))
              << decoded.operands[2].raw);
      linear_advance(state, old_next_pc);
      break;
    case allegrex::InstructionId::kAddu:
      state.write_gpr(
          static_cast<std::uint8_t>(decoded.operands[2].raw),
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
              state.read_gpr(
                  static_cast<std::uint8_t>(decoded.operands[1].raw)));
      linear_advance(state, old_next_pc);
      break;
    case allegrex::InstructionId::kSubu:
      state.write_gpr(
          static_cast<std::uint8_t>(decoded.operands[2].raw),
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) -
              state.read_gpr(
                  static_cast<std::uint8_t>(decoded.operands[1].raw)));
      linear_advance(state, old_next_pc);
      break;
    case allegrex::InstructionId::kAddiu:
      state.write_gpr(
          static_cast<std::uint8_t>(decoded.operands[1].raw),
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
              static_cast<std::uint32_t>(decoded.operands[2].signed_value));
      linear_advance(state, old_next_pc);
      break;
    case allegrex::InstructionId::kLui:
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw),
                      decoded.operands[1].raw << 16U);
      linear_advance(state, old_next_pc);
      break;
    case allegrex::InstructionId::kLw: {
      const std::uint32_t address =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
          static_cast<std::uint32_t>(decoded.operands[2].signed_value);
      std::uint32_t value = 0U;
      if ((address & 3U) != 0U) {
        return address_exception(state, ExceptionCode::AddressErrorLoad, word,
                                 address, decoded.instruction);
      }
      if (!memory.load_u32(state, address, value, memory_fault)) {
        const auto code = memory_fault.kind == MemoryFaultKind::BusError
                              ? ExceptionCode::DataBusError
                              : ExceptionCode::AddressErrorLoad;
        return address_exception(state, code, word, address,
                                 decoded.instruction);
      }
      state.write_gpr(static_cast<std::uint8_t>(decoded.operands[1].raw),
                      value);
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kSw: {
      const std::uint32_t address =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) +
          static_cast<std::uint32_t>(decoded.operands[2].signed_value);
      if ((address & 3U) != 0U) {
        return address_exception(state, ExceptionCode::AddressErrorStore,
                                 word, address, decoded.instruction);
      }
      if (!memory.store_u32(
              state, address,
              state.read_gpr(
                  static_cast<std::uint8_t>(decoded.operands[1].raw)),
              memory_fault)) {
        const auto code = memory_fault.kind == MemoryFaultKind::BusError
                              ? ExceptionCode::DataBusError
                              : ExceptionCode::AddressErrorStore;
        return address_exception(state, code, word, address,
                                 decoded.instruction);
      }
      linear_advance(state, old_next_pc);
      break;
    }
    case allegrex::InstructionId::kBeq:
    case allegrex::InstructionId::kBne: {
      const bool equal =
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[0].raw)) ==
          state.read_gpr(static_cast<std::uint8_t>(decoded.operands[1].raw));
      const bool taken = id == allegrex::InstructionId::kBeq ? equal : !equal;
      const auto destination =
          taken ? branch_target(old_next_pc, decoded.operands[2].signed_value)
                : old_next_pc + 4U;
      delayed_transfer(state, current_pc, old_next_pc, destination);
      break;
    }
    case allegrex::InstructionId::kJ:
    case allegrex::InstructionId::kJal: {
      if (id == allegrex::InstructionId::kJal) {
        state.write_gpr(31U, old_next_pc + 4U);
      }
      const auto destination =
          (old_next_pc & 0xf0000000U) | (decoded.operands[0].raw << 2U);
      delayed_transfer(state, current_pc, old_next_pc, destination);
      break;
    }
    case allegrex::InstructionId::kJr:
    case allegrex::InstructionId::kJalr: {
      const auto destination = state.read_gpr(
          static_cast<std::uint8_t>(decoded.operands[0].raw));
      if (id == allegrex::InstructionId::kJalr) {
        state.write_gpr(static_cast<std::uint8_t>(decoded.operands[1].raw),
                        old_next_pc + 4U);
      }
      delayed_transfer(state, current_pc, old_next_pc, destination);
      break;
    }
    default:
      return fault(state, FaultKind::UnimplementedInstruction, word, state.pc,
                   "execution binding reached an unimplemented interpreter case",
                   decoded.diagnostic);
  }
  state.gpr[0] = 0U;
  state.fault = {};
  return {StepStatus::Retired, word, decoded.instruction};
}

}  // namespace psprecomp::cpu
