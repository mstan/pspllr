#include "c_emitter.hpp"

#include "allegrex_isa.generated.h"

#include <array>
#include <cstddef>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace psprecomp::recompiler {
namespace {

namespace pisa = psprecomp::allegrex;

struct ValidatedInstruction final {
  pisa::InstructionId id{};
  std::uint8_t rs{};
  std::uint8_t rt{};
  std::int32_t immediate{};
  std::size_t branch_target{};
};

CEmitResult reject(const CEmitStatus status, const std::uint32_t pc,
                   const std::uint32_t word, std::string message) {
  CEmitResult result;
  result.status = status;
  result.diagnostic = {status, pc, word, std::move(message)};
  return result;
}

std::string hex32(const std::uint32_t value) {
  std::ostringstream output;
  output << "UINT32_C(0x" << std::hex << std::setfill('0')
         << std::setw(8) << value << ')';
  return output.str();
}

}  // namespace

CEmitResult emit_closed_main_c(const std::vector<std::uint32_t>& words,
                               const std::uint32_t base_pc) {
  if (words.empty()) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "closed C emission requires at least one instruction");
  }
  if ((base_pc & 3U) != 0U ||
      words.size() >
          (static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()) -
           base_pc) /
              4U +
              1U) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "instruction region is unaligned or wraps the guest address space");
  }

  std::vector<ValidatedInstruction> instructions(words.size());
  std::vector<bool> delay_slots(words.size(), false);
  for (std::size_t index = 0; index < words.size(); ++index) {
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    pisa::DecodeContext context;
    context.pc = pc;
    context.module = "compiled-framebuffer-slice";
    context.segment = "closed-region";
    const auto decoded = pisa::decode_main(words[index], context);
    if (decoded.status != pisa::DecodeStatus::kDecoded ||
        decoded.instruction == nullptr) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "Main-profile decode rejected instruction before C emission");
    }
    pisa::Diagnostic gate_diagnostic;
    if (!pisa::execution_gate(decoded, gate_diagnostic) ||
        pisa::canonical_encoding(decoded) != words[index]) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "instruction failed the executable canonical decode gate");
    }

    auto& instruction = instructions[index];
    instruction.id = decoded.instruction->id;
    switch (instruction.id) {
      case pisa::InstructionId::kAddiu:
      case pisa::InstructionId::kSw:
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        instruction.immediate = decoded.operands[2].signed_value;
        break;
      case pisa::InstructionId::kBne: {
        if (index + 1U >= words.size()) {
          return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                        "BNE has no in-region architectural delay slot");
        }
        instruction.rs =
            static_cast<std::uint8_t>(decoded.operands[0].raw);
        instruction.rt =
            static_cast<std::uint8_t>(decoded.operands[1].raw);
        instruction.immediate = decoded.operands[2].signed_value;
        const auto target_pc =
            pc + 4U + static_cast<std::uint32_t>(instruction.immediate) * 4U;
        if (target_pc < base_pc || ((target_pc - base_pc) & 3U) != 0U) {
          return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                        "BNE target leaves the closed emitted region");
        }
        const auto target =
            static_cast<std::size_t>((target_pc - base_pc) / 4U);
        if (target >= words.size()) {
          return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                        "BNE target leaves the closed emitted region");
        }
        instruction.branch_target = target;
        delay_slots[index + 1U] = true;
        break;
      }
      case pisa::InstructionId::kSll:
        if (words[index] != 0U) {
          return reject(CEmitStatus::UnsupportedInstruction, pc, words[index],
                        "only the canonical zero word is admitted as a NOP");
        }
        break;
      default:
        return reject(CEmitStatus::UnsupportedInstruction, pc, words[index],
                      "instruction is outside the compiled framebuffer slice");
    }
  }

  for (std::size_t index = 0; index < words.size(); ++index) {
    if (!delay_slots[index]) continue;
    if (words[index] != 0U) {
      return reject(CEmitStatus::InvalidControlFlow,
                    base_pc + static_cast<std::uint32_t>(index * 4U),
                    words[index],
                    "control transfer delay slot must be the canonical NOP");
    }
  }
  for (const auto& instruction : instructions) {
    if (instruction.id == pisa::InstructionId::kBne &&
        delay_slots[instruction.branch_target]) {
      return reject(CEmitStatus::InvalidControlFlow, base_pc, 0U,
                    "branch target enters another control transfer's delay slot");
    }
  }
  for (std::size_t index = 0; index < words.size(); ++index) {
    if (instructions[index].id == pisa::InstructionId::kSll &&
        !delay_slots[index]) {
      return reject(CEmitStatus::UnsupportedInstruction,
                    base_pc + static_cast<std::uint32_t>(index * 4U),
                    words[index],
                    "NOP is admitted only as a proven BNE delay slot");
    }
  }

  if (instructions.size() != 6U ||
      instructions[0].id != pisa::InstructionId::kSw ||
      instructions[1].id != pisa::InstructionId::kAddiu ||
      instructions[2].id != pisa::InstructionId::kAddiu ||
      instructions[3].id != pisa::InstructionId::kAddiu ||
      instructions[4].id != pisa::InstructionId::kBne ||
      instructions[4].branch_target != 0U ||
      instructions[5].id != pisa::InstructionId::kSll ||
      !delay_slots[5]) {
    return reject(CEmitStatus::InvalidControlFlow, base_pc, 0U,
                  "compiled runtime framebuffer slice requires SW, three "
                  "ADDIU, backward BNE, and its canonical NOP delay slot");
  }

  std::ostringstream source;
  const auto branch_pc = base_pc + 16U;
  const auto delay_pc = base_pc + 20U;
  const auto fallthrough_pc = base_pc + 24U;
  source << "/* Deterministically generated by PSPrecomp; do not edit. */\n"
         << "#include <stdint.h>\n"
         << "#include \"compiled_runtime.h\"\n\n"
         << "static const PspCompiledBlockV1 psprecomp_framebuffer_block = {\n"
         << "  PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,\n"
         << "  (uint32_t)sizeof(PspCompiledBlockV1),\n"
         << "  " << hex32(base_pc) << ", " << hex32(base_pc + 4U)
         << ", UINT32_C(0),\n"
         << "  PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(0), UINT32_C(0),\n"
         << "  UINT64_C(0), \"\", \"\", \"\", \"\", \"\"\n"
         << "};\n"
         << "static const PspCompiledBlockV1 psprecomp_framebuffer_delay_taken = {\n"
         << "  PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,\n"
         << "  (uint32_t)sizeof(PspCompiledBlockV1),\n"
         << "  " << hex32(delay_pc) << ", " << hex32(base_pc) << ", "
         << hex32(branch_pc) << ",\n"
         << "  PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(1), UINT32_C(0),\n"
         << "  UINT64_C(0), \"\", \"\", \"\", \"\", \"\"\n"
         << "};\n"
         << "static const PspCompiledBlockV1 psprecomp_framebuffer_delay_fallthrough = {\n"
         << "  PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,\n"
         << "  (uint32_t)sizeof(PspCompiledBlockV1),\n"
         << "  " << hex32(delay_pc) << ", " << hex32(fallthrough_pc)
         << ", " << hex32(branch_pc) << ",\n"
         << "  PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(1), UINT32_C(0),\n"
         << "  UINT64_C(0), \"\", \"\", \"\", \"\", \"\"\n"
         << "};\n\n"
         << "int psprecomp_generated_framebuffer_block(\n"
         << "    PspCompiledRuntime *runtime, PspCompiledExitV1 *exit) {\n"
         << "  uint32_t left = UINT32_C(0);\n"
         << "  uint32_t right = UINT32_C(0);\n"
         << "  uint32_t destination = UINT32_C(0);\n"
         << "  if (!psprecomp_compiled_enter(\n"
         << "          runtime, &psprecomp_framebuffer_block, exit)) return 0;\n";

  for (std::size_t index = 0U; index < 4U; ++index) {
    const auto& instruction = instructions[index];
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    source << "  if (!psprecomp_compiled_begin_instruction(\n"
           << "          runtime, " << hex32(pc) << ", "
           << hex32(words[index]) << ", exit)) return 0;\n";
    if (instruction.id == pisa::InstructionId::kSw) {
      source << "  if (!psprecomp_compiled_read_gpr(runtime, "
             << static_cast<unsigned>(instruction.rs)
             << "U, &left, exit)) return 0;\n"
             << "  if (!psprecomp_compiled_read_gpr(runtime, "
             << static_cast<unsigned>(instruction.rt)
             << "U, &right, exit)) return 0;\n"
             << "  if (!psprecomp_compiled_store(\n"
             << "          runtime, left + "
             << hex32(static_cast<std::uint32_t>(instruction.immediate))
             << ", right, UINT32_C(4), exit)) return 0;\n";
    } else {
      source << "  if (!psprecomp_compiled_read_gpr(runtime, "
             << static_cast<unsigned>(instruction.rs)
             << "U, &left, exit)) return 0;\n"
             << "  if (!psprecomp_compiled_write_gpr(\n"
             << "          runtime, "
             << static_cast<unsigned>(instruction.rt)
             << "U, left + "
             << hex32(static_cast<std::uint32_t>(instruction.immediate))
             << ", exit)) return 0;\n";
    }
    source << "  if (!psprecomp_compiled_retire_linear(runtime, exit)) "
              "return 0;\n";
  }

  const auto& branch = instructions[4];
  source << "  if (!psprecomp_compiled_begin_instruction(\n"
         << "          runtime, " << hex32(branch_pc) << ", "
         << hex32(words[4]) << ", exit)) return 0;\n"
         << "  if (!psprecomp_compiled_read_gpr(runtime, "
         << static_cast<unsigned>(branch.rs)
         << "U, &left, exit)) return 0;\n"
         << "  if (!psprecomp_compiled_read_gpr(runtime, "
         << static_cast<unsigned>(branch.rt)
         << "U, &right, exit)) return 0;\n"
         << "  destination = left != right ? " << hex32(base_pc) << " : "
         << hex32(fallthrough_pc) << ";\n"
         << "  if (!psprecomp_compiled_retire_delayed_transfer(\n"
         << "          runtime, destination, exit)) return 0;\n"
         << "  if (!psprecomp_compiled_begin_instruction(\n"
         << "          runtime, " << hex32(delay_pc) << ", "
         << hex32(words[5]) << ", exit)) return 0;\n"
         << "  if (!psprecomp_compiled_retire_linear(runtime, exit)) return 0;\n"
         << "  return psprecomp_compiled_leave(runtime, exit);\n"
         << "}\n\n"
         << "int psprecomp_generated_framebuffer_delay_taken(\n"
         << "    PspCompiledRuntime *runtime, PspCompiledExitV1 *exit) {\n"
         << "  if (!psprecomp_compiled_enter(\n"
         << "          runtime, &psprecomp_framebuffer_delay_taken, exit)) "
            "return 0;\n"
         << "  if (!psprecomp_compiled_begin_instruction(\n"
         << "          runtime, " << hex32(delay_pc) << ", "
         << hex32(words[5]) << ", exit)) return 0;\n"
         << "  if (!psprecomp_compiled_retire_linear(runtime, exit)) return 0;\n"
         << "  return psprecomp_compiled_leave(runtime, exit);\n"
         << "}\n\n"
         << "int psprecomp_generated_framebuffer_delay_fallthrough(\n"
         << "    PspCompiledRuntime *runtime, PspCompiledExitV1 *exit) {\n"
         << "  if (!psprecomp_compiled_enter(\n"
         << "          runtime, &psprecomp_framebuffer_delay_fallthrough, exit)) "
            "return 0;\n"
         << "  if (!psprecomp_compiled_begin_instruction(\n"
         << "          runtime, " << hex32(delay_pc) << ", "
         << hex32(words[5]) << ", exit)) return 0;\n"
         << "  if (!psprecomp_compiled_retire_linear(runtime, exit)) return 0;\n"
         << "  return psprecomp_compiled_leave(runtime, exit);\n"
         << "}\n";

  CEmitResult result;
  result.status = CEmitStatus::Success;
  result.source = source.str();
  result.diagnostic = {CEmitStatus::Success, base_pc, 0U,
                       "closed Main C region emitted"};
  return result;
}

CEmitResult emit_main_store_burst_c(
    const std::vector<std::uint32_t>& words, const std::uint32_t base_pc) {
  constexpr std::size_t kInstructionCount = 4U;
  constexpr std::uint32_t kBlockSize =
      static_cast<std::uint32_t>(kInstructionCount * 4U);
  if (words.size() != kInstructionCount) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "store-burst C emission requires exactly four instructions");
  }
  if ((base_pc & 3U) != 0U ||
      base_pc > std::numeric_limits<std::uint32_t>::max() - kBlockSize) {
    return reject(CEmitStatus::InvalidRequest, base_pc, 0U,
                  "store-burst region is unaligned or its linear "
                  "fallthrough wraps");
  }

  std::array<ValidatedInstruction, kInstructionCount> instructions{};
  for (std::size_t index = 0U; index < words.size(); ++index) {
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    pisa::DecodeContext context;
    context.pc = pc;
    context.module = "compiled-store-burst-slice";
    context.segment = "linear-region";
    const auto decoded = pisa::decode_main(words[index], context);
    if (decoded.status != pisa::DecodeStatus::kDecoded ||
        decoded.instruction == nullptr) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "Main-profile decode rejected store-burst instruction");
    }
    pisa::Diagnostic gate_diagnostic;
    if (!pisa::execution_gate(decoded, gate_diagnostic) ||
        pisa::canonical_encoding(decoded) != words[index]) {
      return reject(CEmitStatus::DecodeRejected, pc, words[index],
                    "store-burst instruction failed the executable canonical "
                    "decode gate");
    }
    if (decoded.instruction->id != pisa::InstructionId::kSw) {
      return reject(CEmitStatus::UnsupportedInstruction, pc, words[index],
                    "store-burst topology admits only canonical SW "
                    "instructions");
    }

    auto& instruction = instructions[index];
    instruction.id = decoded.instruction->id;
    instruction.rs = static_cast<std::uint8_t>(decoded.operands[0].raw);
    instruction.rt = static_cast<std::uint8_t>(decoded.operands[1].raw);
    instruction.immediate = decoded.operands[2].signed_value;
    if (instruction.immediate != static_cast<std::int32_t>(index * 4U)) {
      return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                    "store-burst offsets must be exactly 0, 4, 8, and 12");
    }
    if (index != 0U && instruction.rs != instructions[0].rs) {
      return reject(CEmitStatus::InvalidControlFlow, pc, words[index],
                    "store-burst instructions must use one base GPR");
    }
  }

  std::ostringstream source;
  source << "/* Deterministically generated store burst by PSPrecomp; do not "
            "edit. */\n"
         << "#include <stdint.h>\n"
         << "#include \"compiled_runtime.h\"\n\n"
         << "static const PspCompiledBlockV1 psprecomp_store_burst_block = {\n"
         << "  PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,\n"
         << "  (uint32_t)sizeof(PspCompiledBlockV1),\n"
         << "  " << hex32(base_pc) << ", " << hex32(base_pc + 4U)
         << ", UINT32_C(0),\n"
         << "  PSPRECOMP_COMPILED_PROFILE_MAIN, UINT32_C(0), UINT32_C(0),\n"
         << "  UINT64_C(0), \"\", \"\", \"\", \"\", \"\"\n"
         << "};\n\n"
         << "int psprecomp_generated_store_burst(\n"
         << "    PspCompiledRuntime *runtime, PspCompiledExitV1 *exit) {\n"
         << "  uint32_t base = UINT32_C(0);\n"
         << "  uint32_t value = UINT32_C(0);\n"
         << "  if (!psprecomp_compiled_enter(\n"
         << "          runtime, &psprecomp_store_burst_block, exit)) return 0;\n";

  for (std::size_t index = 0U; index < instructions.size(); ++index) {
    const auto& instruction = instructions[index];
    const auto pc = base_pc + static_cast<std::uint32_t>(index * 4U);
    source << "  if (!psprecomp_compiled_begin_instruction(\n"
           << "          runtime, " << hex32(pc) << ", "
           << hex32(words[index]) << ", exit)) return 0;\n"
           << "  if (!psprecomp_compiled_read_gpr(runtime, "
           << static_cast<unsigned>(instruction.rs)
           << "U, &base, exit)) return 0;\n"
           << "  if (!psprecomp_compiled_read_gpr(runtime, "
           << static_cast<unsigned>(instruction.rt)
           << "U, &value, exit)) return 0;\n"
           << "  if (!psprecomp_compiled_store(\n"
           << "          runtime, base + "
           << hex32(static_cast<std::uint32_t>(instruction.immediate))
           << ", value, UINT32_C(4), exit)) return 0;\n"
           << "  if (!psprecomp_compiled_retire_linear(runtime, exit)) return 0;\n";
  }

  source << "  return psprecomp_compiled_leave(runtime, exit);\n"
         << "}\n";

  CEmitResult result;
  result.status = CEmitStatus::Success;
  result.source = source.str();
  result.diagnostic = {CEmitStatus::Success, base_pc, 0U,
                       "linear Main store burst emitted"};
  return result;
}

}  // namespace psprecomp::recompiler
