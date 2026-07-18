#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace psprecomp::recompiler {

enum class CEmitStatus : std::uint8_t {
  Success,
  InvalidRequest,
  DecodeRejected,
  UnsupportedInstruction,
  InvalidControlFlow,
};

struct CEmitDiagnostic final {
  CEmitStatus status{CEmitStatus::InvalidRequest};
  std::uint32_t pc{};
  std::uint32_t raw_word{};
  std::string message;
};

struct CEmitResult final {
  CEmitStatus status{CEmitStatus::InvalidRequest};
  std::string source;
  CEmitDiagnostic diagnostic;

  [[nodiscard]] bool succeeded() const noexcept {
    return status == CEmitStatus::Success;
  }
};

struct CBlockIdentity final {
  std::string symbol_stem;
  std::string module;
  std::string segment;
  std::string edge;
  std::string post_relocation_digest;
  std::string last_executable_writer;
  std::uint64_t instruction_visibility_epoch{};
};

struct CMainCallBlockRequest final {
  std::vector<std::uint32_t> words;
  std::uint32_t base_pc{};
  CBlockIdentity identity;
};

// Emits one ordinary Main-CPU basic block whose decoded body consists of
// linear ADDIU, SW, LW, LUI, and ADDU instructions followed by one terminal
// direct JAL and either its canonical zero-word NOP or one linear ADDIU/ADDU
// delay slot.
// LW is emitted through the combined load-and-retire runtime operation. The generated descriptor
// carries the caller-supplied immutable artifact identity verbatim, and the C
// body uses only the authoritative compiled-runtime ABI. The direct call is a
// guest transfer back to dispatch; generated C never calls another generated
// host function directly.
CEmitResult emit_main_call_block_c(const CMainCallBlockRequest& request);

// Emits one closed Main-CPU code region. This first compiled-tier slice admits
// only ADDIU, SW, and BNE with an architectural NOP delay slot. All branch
// targets must remain inside the region and may not enter a delay slot.
CEmitResult emit_closed_main_c(const std::vector<std::uint32_t>& words,
                               std::uint32_t base_pc);

// Emits one exact linear Main-CPU store burst: four canonical aligned SW
// instructions using one base GPR and the contiguous displacements 0, 4, 8,
// and 12. The deliberately narrow entry is a proof workload for compiled
// cached-store paths; requests outside that topology are rejected atomically.
CEmitResult emit_main_store_burst_c(
    const std::vector<std::uint32_t>& words, std::uint32_t base_pc);

}  // namespace psprecomp::recompiler
