#include "compiled_dispatcher.hpp"
#include "compiled_program.h"
#include "compiled_program.hpp"
#include "compiled_registry.hpp"
#include "compiled_runtime.hpp"

#include "interpreter.hpp"
#include "scheduler.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
#include <unordered_map>

namespace pcpu = psprecomp::cpu;
namespace pdispatch = psprecomp::dispatch;

extern "C" int psprecomp_generated_general_main_mixed_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_beql_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_bnel_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_lui_delay_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_sll_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_sltu_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_sw_delay_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_lbu_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_subu_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_lw_delay_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_slti_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_sltiu_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_andi_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_sb_delay_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_sllv_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_bltz_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_or_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_likely_lw_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_ext_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_seb_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_nor_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_srl_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_lh_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_lb_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_bgez_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_bgtz_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_blez_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_ori_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_and_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_lbu_delay_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_xor_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_lhu_delay_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_movz_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_movn_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_slt_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_sh_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_max_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_min_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_bgtzl_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_blezl_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_sra_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_lwl_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_lwr_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_swl_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_swr_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_lwc1_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_swc1_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_mfc1_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_mtc1_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_movs_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_cfc1_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_sync_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_rotr_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_wsbw_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_cop0_read_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_ins_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_ins_full_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_ins_single_bit_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_ins_same_reg_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_ins_mask_discard_compiled(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_shared_host(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_shared_suffix(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" int psprecomp_generated_general_main_shared_terminal(
    PspCompiledRuntime* runtime, PspCompiledExitV1* exit);
extern "C" const PspCompiledProgramManifestV1*
psprecomp_generated_general_main_shared_program_manifest(void);
extern "C" const PspCompiledSuccessorManifestV1*
psprecomp_generated_general_main_shared_program_successors(void);
extern "C" std::uint32_t
psprecomp_generated_general_main_shared_program_invoke(
    std::uint32_t implementation_id, PspCompiledRuntime* runtime,
    PspCompiledExitV1* exit, int* generated_result);
extern "C" const PspCompiledProgramManifestV1*
psprecomp_general_main_mixed_manifest(void);
extern "C" std::uint32_t psprecomp_general_main_mixed_invoke(
    std::uint32_t implementation_id, PspCompiledRuntime* runtime,
    PspCompiledExitV1* exit, int* generated_result);

namespace {

constexpr std::uint32_t kBasePc = UINT32_C(0x00001000);
constexpr std::uint32_t kDataAddress = UINT32_C(0x00002000);
constexpr std::array<std::uint32_t, 8> kWords{
    UINT32_C(0x3c080000), UINT32_C(0x25082000),
    UINT32_C(0x24091234), UINT32_C(0xad090000),
    UINT32_C(0x8d0a0000), UINT32_C(0x012a5821),
    UINT32_C(0x112a0002), UINT32_C(0x240c0007),
};

[[noreturn]] void fail(const std::string& message) {
  std::cerr << message << '\n';
  std::exit(1);
}

void check(const bool condition, const std::string& message) {
  if (!condition) fail(message);
}

class TestMemory final : public pcpu::Memory {
 public:
  bool fetch_u32(const pcpu::CpuState&, const std::uint32_t address,
                 std::uint32_t& value, pcpu::MemoryFault& fault) override {
    ++fetches;
    return read(address, value, fault);
  }

  bool load(const pcpu::CpuState&, const std::uint32_t address,
            const std::uint32_t size, std::uint32_t& value,
            pcpu::MemoryFault& fault) override {
    ++loads;
    // Size 3 is a valid LWR access width (4 - byte_offset for
    // byte_offset == 1): both the interpreter and the compiled runtime
    // issue it at an unaligned address, so this fake must accept it. Only
    // the 2- and 4-byte scalar accesses carry a hardware alignment
    // requirement; a 3-byte access is inherently unaligned by
    // construction and has none.
    if ((size < 1U || size > 4U) ||
        (size == 2U && (address & 1U) != 0U) ||
        (size == 4U && (address & 3U) != 0U)) {
      fault = {pcpu::MemoryFaultKind::AddressError, address,
               "invalid scalar load"};
      return false;
    }
    if (!read(address, value, fault)) return false;
    if (size == 1U) value &= UINT32_C(0xff);
    if (size == 2U) value &= UINT32_C(0xffff);
    if (size == 3U) value &= UINT32_C(0xffffff);
    last_load_address = address;
    last_load_size = size;
    return true;
  }

  bool store(const pcpu::CpuState&, const std::uint32_t address,
             const std::uint32_t value, const std::uint32_t size,
             pcpu::MemoryFault& fault) override {
    ++stores;
    // Size 3 is the ExactPartial store width SWL/SWR derive for
    // byte_offset == 2 (SWL) or byte_offset == 1 (SWR): both the
    // interpreter and the compiled runtime issue it at an inherently
    // unaligned address by construction, so this fake must accept it with
    // no alignment check, mirroring the runtime's ExactPartial store
    // contract. Only the 2- and 4-byte aligned-scalar stores (SH/SW) carry
    // a hardware alignment requirement on this path; that rejection is
    // unchanged.
    if ((size < 1U || size > 4U) ||
        (size == 2U && (address & 1U) != 0U) ||
        (size == 4U && (address & 3U) != 0U)) {
      fault = {pcpu::MemoryFaultKind::AddressError, address,
               "invalid scalar store"};
      return false;
    }
    const std::uint32_t stored =
        size == 1U ? value & UINT32_C(0xff)
                   : size == 2U ? value & UINT32_C(0xffff)
                                : size == 3U ? value & UINT32_C(0xffffff)
                                             : value;
    words[address] = stored;
    last_store_address = address;
    last_store_size = size;
    last_store_value = stored;
    return true;
  }

  bool load_u32x4(const pcpu::CpuState&, std::uint32_t,
                  std::array<std::uint32_t, 4>&,
                  pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, 0U, "unused quad load"};
    return false;
  }

  bool store_u32x4(const pcpu::CpuState&, std::uint32_t,
                   const std::array<std::uint32_t, 4>&,
                   pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, 0U, "unused quad store"};
    return false;
  }

  // This fake carries no dispatch capability, so a barrier has nothing to
  // revoke; it succeeds and is counted. The base default returns Unsupported,
  // which SYNC's guarded operation and the interpreter alike would treat as a
  // rejected barrier, so a differential over SYNC needs this override to
  // compare two retirements rather than two refusals.
  [[nodiscard]] pcpu::MemoryCapabilityStatus dispatch_barrier(
      pcpu::MemoryBarrierReason) noexcept override {
    ++dispatch_barriers;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  std::unordered_map<std::uint32_t, std::uint32_t> words;
  std::uint32_t fetches{};
  std::uint32_t loads{};
  std::uint32_t stores{};
  std::uint32_t dispatch_barriers{};
  std::uint32_t last_load_address{};
  std::uint32_t last_load_size{};
  std::uint32_t last_store_address{};
  std::uint32_t last_store_size{};
  std::uint32_t last_store_value{};

 private:
  bool read(const std::uint32_t address, std::uint32_t& value,
            pcpu::MemoryFault& fault) const {
    const auto found = words.find(address);
    if (found == words.end()) {
      fault = {pcpu::MemoryFaultKind::BusError, address, "missing word"};
      return false;
    }
    value = found->second;
    return true;
  }
};

class GeneratedProgram final : public pdispatch::CompiledProgramAdapter {
 public:
  const PspCompiledProgramManifestV1* manifest() const noexcept override {
    return psprecomp_general_main_mixed_manifest();
  }

  pdispatch::CompiledInvocationResult invoke(
      const pdispatch::CompiledImplementationId implementation_id,
      PspCompiledRuntime& runtime,
      PspCompiledExitV1& output) noexcept override {
    ++calls;
    last_id = implementation_id;
    int generated_result = 0;
    const auto status = psprecomp_general_main_mixed_invoke(
        implementation_id, &runtime, &output, &generated_result);
    return {static_cast<PspCompiledInvokeStatus>(status), generated_result};
  }

  std::size_t calls{};
  pdispatch::CompiledImplementationId last_id{};
};

class SharedGeneratedProgram final
    : public pdispatch::CompiledProgramAdapter {
 public:
  const PspCompiledProgramManifestV1* manifest() const noexcept override {
    return psprecomp_generated_general_main_shared_program_manifest();
  }

  pdispatch::CompiledInvocationResult invoke(
      const pdispatch::CompiledImplementationId implementation_id,
      PspCompiledRuntime& runtime,
      PspCompiledExitV1& output) noexcept override {
    ++calls;
    last_id = implementation_id;
    int generated_result = 0;
    const auto status =
        psprecomp_generated_general_main_shared_program_invoke(
            implementation_id, &runtime, &output, &generated_result);
    return {static_cast<PspCompiledInvokeStatus>(status), generated_result};
  }

  std::size_t calls{};
  pdispatch::CompiledImplementationId last_id{};
};

pcpu::CpuState initial_state() {
  pcpu::CpuState state(pcpu::CoreId::Main);
  state.pc = kBasePc;
  state.next_pc = kBasePc + 4U;
  state.next_event_deadline = std::numeric_limits<std::uint64_t>::max();
  state.provenance.module = "synthetic/general-main-mixed";
  state.provenance.segment = ".text";
  state.provenance.edge = "ordinary-entry";
  state.provenance.post_relocation_digest =
      "sha256:relocated-image-v1:synthetic-general-main-mixed";
  state.provenance.last_executable_writer =
      "general-block-c-emitter-generate";
  state.provenance.instruction_visibility_epoch = 1U;
  return state;
}

TestMemory initial_memory() {
  TestMemory memory;
  for (std::size_t index = 0; index < kWords.size(); ++index) {
    memory.words[kBasePc + static_cast<std::uint32_t>(index * 4U)] =
        kWords[index];
  }
  return memory;
}

pdispatch::CompiledArtifactSpec registered_artifact() {
  return {
      "general-main-mixed-artifact",
      pcpu::CoreId::Main,
      initial_state().provenance,
      {{kBasePc, kBasePc + static_cast<std::uint32_t>(kWords.size() * 4U)}},
      {{901U, kBasePc, kBasePc + 4U, 0U, false}},
  };
}

using GeneratedBlock =
    int (*)(PspCompiledRuntime*, PspCompiledExitV1*);

pcpu::CpuState likely_state(const std::uint32_t pc,
                            const std::string& stem) {
  pcpu::CpuState state(pcpu::CoreId::Main);
  state.pc = pc;
  state.next_pc = pc + 4U;
  state.next_event_deadline = std::numeric_limits<std::uint64_t>::max();
  state.provenance.module = "synthetic/general-main-likely";
  state.provenance.segment = ".text";
  state.provenance.edge = stem;
  state.provenance.post_relocation_digest =
      "sha256:relocated-image-v1:synthetic-general-main-likely";
  state.provenance.last_executable_writer =
      "general-block-c-emitter-generate";
  state.provenance.instruction_visibility_epoch = 1U;
  return state;
}

void generated_likely_branch_differential() {
  constexpr std::uint32_t kDelay = UINT32_C(0x24030009);
  struct Case final {
    std::uint32_t pc;
    std::uint32_t word;
    GeneratedBlock generated;
    const char* stem;
    std::uint32_t left;
    std::uint32_t right;
    bool taken;
    const char* label;
  };
  const std::array<Case, 4U> cases{{
      {UINT32_C(0x3000), UINT32_C(0x50220002),
       psprecomp_generated_general_main_beql_compiled,
       "general_main_beql_compiled", 7U, 7U, true, "taken BEQL"},
      {UINT32_C(0x3000), UINT32_C(0x50220002),
       psprecomp_generated_general_main_beql_compiled,
       "general_main_beql_compiled", 7U, 8U, false, "annulled BEQL"},
      {UINT32_C(0x3100), UINT32_C(0x5422fffe),
       psprecomp_generated_general_main_bnel_compiled,
       "general_main_bnel_compiled", 7U, 8U, true, "taken BNEL"},
      {UINT32_C(0x3100), UINT32_C(0x5422fffe),
       psprecomp_generated_general_main_bnel_compiled,
       "general_main_bnel_compiled", 7U, 7U, false, "annulled BNEL"},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& test : cases) {
    auto expected = likely_state(test.pc, test.stem);
    expected.write_gpr(1U, test.left);
    expected.write_gpr(2U, test.right);
    TestMemory expected_memory;
    expected_memory.words[test.pc] = test.word;
    if (test.taken) {
      expected_memory.words[test.pc + 4U] = kDelay;
    }
    const std::size_t expected_steps = test.taken ? 2U : 1U;
    for (std::size_t index = 0U; index < expected_steps; ++index) {
      const auto step = interpreter.step(expected, expected_memory);
      check(step.status == pcpu::StepStatus::Retired,
            std::string(test.label) +
                " interpreter reference did not retire");
      expected.retired_cycles += timing.cost(step.instruction);
    }

    auto compiled = likely_state(test.pc, test.stem);
    compiled.write_gpr(1U, test.left);
    compiled.write_gpr(2U, test.right);
    TestMemory memory;
    memory.words[test.pc] = test.word;
    if (test.taken) {
      memory.words[test.pc + 4U] = kDelay;
    }
    PspCompiledRuntime runtime(compiled, memory, timing, 2U);
    PspCompiledExitV1 output{};
    check(test.generated(&runtime, &output) != 0,
          std::string(test.label) + " generated block did not complete");
    check(output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == expected_steps &&
              memory.fetches == expected_steps &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          std::string(test.label) +
              " generated likely branch diverged from the interpreter");
  }

  {
    constexpr std::uint32_t kPc = UINT32_C(0x3000);
    auto expected = likely_state(kPc, "general_main_beql_compiled");
    expected.write_gpr(1U, 7U);
    expected.write_gpr(2U, 7U);
    TestMemory expected_memory;
    expected_memory.words[kPc] = UINT32_C(0x50220002);
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "one-budget BEQL reference did not reach its delay");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_beql_compiled");
    compiled.write_gpr(1U, 7U);
    compiled.write_gpr(2U, 7U);
    TestMemory memory;
    memory.words[kPc] = UINT32_C(0x50220002);
    memory.words[kPc + 4U] = kDelay;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_beql_compiled(
              &runtime, &output) == 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
              output.retired_instructions == 1U &&
              memory.fetches == 1U &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "one-budget generated BEQL crossed or lost its delay frontier");
  }

  {
    constexpr std::uint32_t kPc = UINT32_C(0x3000);
    auto compiled = likely_state(kPc, "general_main_beql_compiled");
    compiled.write_gpr(1U, 7U);
    compiled.write_gpr(2U, 7U);
    TestMemory memory;
    memory.words[kPc] = UINT32_C(0x50220002);
    memory.words[kPc + 4U] = kDelay ^ 1U;
    PspCompiledRuntime runtime(compiled, memory, timing, 2U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_beql_compiled(
              &runtime, &output) == 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
              output.retired_instructions == 1U &&
              output.raw_word == (kDelay ^ 1U) &&
              output.expected_word == kDelay &&
              compiled.pc == kPc + 4U && compiled.in_delay_slot &&
              compiled.delay_slot_owner_pc == kPc &&
              memory.fetches == 2U &&
              runtime.quiescent_for_handoff(),
          "taken generated BEQL did not guard its live delay");
  }
}

void generated_shared_entry_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00004800);
  constexpr std::array<std::uint32_t, 4U> words{
      UINT32_C(0x24080001), UINT32_C(0x24090002),
      UINT32_C(0x11090002), UINT32_C(0x240a0003)};
  struct Case final {
    std::uint32_t word_offset;
    GeneratedBlock generated;
    const char* label;
  };
  const std::array<Case, 3U> cases{{
      {0U, psprecomp_generated_general_main_shared_host, "shared host"},
      {1U, psprecomp_generated_general_main_shared_suffix, "shared suffix"},
      {2U, psprecomp_generated_general_main_shared_terminal,
       "shared terminal"},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  const auto* manifest =
      psprecomp_generated_general_main_shared_program_manifest();
  check(
      manifest != nullptr &&
          manifest->abi_version ==
              PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION &&
          manifest->artifact_count == 4U &&
          manifest->artifacts != nullptr &&
          manifest->artifacts[0].profile ==
              PSPRECOMP_COMPILED_PROFILE_MAIN &&
          manifest->artifacts[0].span_count == 1U &&
          manifest->artifacts[0].spans[0].begin == kPc &&
          manifest->artifacts[0].spans[0].end == kPc + 16U &&
          manifest->artifacts[0].entry_count == cases.size() &&
          manifest->artifacts[0].entries[0].implementation_id == 1U &&
          manifest->artifacts[0].entries[1].implementation_id == 2U &&
          manifest->artifacts[0].entries[2].implementation_id == 3U &&
          manifest->artifacts[0].entries[0].block->entry_pc == kPc &&
          manifest->artifacts[0].entries[1].block->entry_pc == kPc + 4U &&
          manifest->artifacts[0].entries[2].block->entry_pc == kPc + 8U &&
          manifest->artifacts[1].entry_count == 1U &&
          manifest->artifacts[1].entries[0].implementation_id == 4U &&
          manifest->artifacts[1].entries[0].block->entry_pc == kPc + 16U &&
          manifest->artifacts[2].entries[0].implementation_id == 5U &&
          manifest->artifacts[2].entries[0].block->entry_pc ==
              UINT32_C(0x00004900) &&
          manifest->artifacts[3].entries[0].implementation_id == 6U &&
          manifest->artifacts[3].entries[0].block->entry_pc ==
              UINT32_C(0x00004a00),
      "shared generated program manifest lost exact artifact geometry");
  const auto* successor_manifest =
      psprecomp_generated_general_main_shared_program_successors();
  check(
      successor_manifest != nullptr &&
          successor_manifest->abi_version ==
              PSPRECOMP_COMPILED_SUCCESSOR_ABI_VERSION &&
          successor_manifest->binding_count == 4U &&
          successor_manifest->bindings != nullptr &&
          successor_manifest->bindings[0].source_implementation_id == 1U &&
          successor_manifest->bindings[0].target_implementation_id == 4U &&
          successor_manifest->bindings[1].source_implementation_id == 2U &&
          successor_manifest->bindings[1].target_implementation_id == 4U &&
          successor_manifest->bindings[2].source_implementation_id == 3U &&
          successor_manifest->bindings[2].target_implementation_id == 4U &&
          successor_manifest->bindings[3].source_implementation_id == 5U &&
          successor_manifest->bindings[3].target_implementation_id == 6U,
      "shared generated successor manifest lost canonical ID pairs");
  check(
      psprecomp_generated_general_main_shared_program_invoke(
          7U, nullptr, nullptr, nullptr) ==
              PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID &&
          psprecomp_generated_general_main_shared_program_invoke(
              2U, nullptr, nullptr, nullptr) ==
              PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT,
      "shared generated invocation switch lost ID-first rejection");

  for (const auto& test : cases) {
    const auto entry_pc = kPc + test.word_offset * 4U;
    auto make_state = [&] {
      auto state = likely_state(entry_pc, "general_main_shared_body");
      if (test.word_offset >= 1U) state.write_gpr(8U, 1U);
      if (test.word_offset >= 2U) state.write_gpr(9U, 2U);
      return state;
    };
    auto make_memory = [&] {
      TestMemory memory;
      for (std::size_t index = 0U; index < words.size(); ++index) {
        memory.words[kPc + static_cast<std::uint32_t>(index * 4U)] =
            words[index];
      }
      return memory;
    };
    const auto retire_count = words.size() - test.word_offset;
    auto expected = make_state();
    auto expected_memory = make_memory();
    for (std::size_t index = 0U; index < retire_count; ++index) {
      const auto step = interpreter.step(expected, expected_memory);
      check(step.status == pcpu::StepStatus::Retired,
            std::string(test.label) +
                " interpreter reference did not retire");
      expected.retired_cycles += timing.cost(step.instruction);
    }

    auto compiled = make_state();
    auto memory = make_memory();
    PspCompiledRuntime runtime(
        compiled, memory, timing, retire_count);
    PspCompiledExitV1 output{};
    int generated_result = 0;
    const bool invoked =
        test.word_offset == 1U
            ? psprecomp_generated_general_main_shared_program_invoke(
                  2U, &runtime, &output, &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_DISPATCHED
            : (generated_result =
                   test.generated(&runtime, &output),
               true);
    check(invoked && generated_result != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == retire_count &&
              memory.fetches == retire_count &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          std::string(test.label) +
              " diverged through the shared generated body");
  }

  auto expected = likely_state(kPc + 4U, "general_main_shared_body");
  expected.write_gpr(8U, 1U);
  TestMemory expected_memory;
  for (std::size_t index = 0U; index < words.size(); ++index) {
    expected_memory.words[kPc + static_cast<std::uint32_t>(index * 4U)] =
        words[index];
  }
  for (std::size_t index = 0U; index < 3U; ++index) {
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "shared dispatcher reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);
  }
  expected.provenance =
      likely_state(kPc + 16U, "general_main_shared_target_body")
          .provenance;
  auto dispatched = likely_state(kPc + 4U, "general_main_shared_body");
  dispatched.write_gpr(8U, 1U);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  TestMemory dispatched_memory;
  for (std::size_t index = 0U; index < words.size(); ++index) {
    dispatched_memory
        .words[kPc + static_cast<std::uint32_t>(index * 4U)] =
        words[index];
  }
  pdispatch::CompiledBlockRegistry registry(
      pdispatch::import_compiled_program_manifest(*manifest));
  pdispatch::CompiledSuccessorBindings successors(
      registry,
      pdispatch::import_compiled_successor_manifest(
          *successor_manifest));
  SharedGeneratedProgram program;
  pdispatch::SingleMainCompiledDispatcher dispatcher(
      registry, program, &successors);
  pcpu::CooperativeScheduler scheduler;
  const auto summary = dispatcher.run(
      dispatched, media_engine, dispatched_memory, interpreter, scheduler,
      3U, timing);
  check(
      summary.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
          summary.instructions == 3U &&
          summary.successor_bindings == 1U &&
          summary.implementation_id == 2U && program.calls == 1U &&
          program.last_id == 2U &&
          pcpu::same_cpu_state(dispatched, expected) &&
          dispatched_memory.words == expected_memory.words,
      "shared suffix manifest did not bind and execute through dispatch");

  constexpr std::uint32_t indirect_pc = UINT32_C(0x00004900);
  constexpr std::uint32_t indirect_target = UINT32_C(0x00004a00);
  auto indirect_expected =
      likely_state(indirect_pc, "general_main_indirect_source_body");
  indirect_expected.write_gpr(31U, indirect_target);
  TestMemory indirect_expected_memory;
  indirect_expected_memory.words[indirect_pc] = UINT32_C(0x03e00008);
  indirect_expected_memory.words[indirect_pc + 4U] = UINT32_C(0);
  indirect_expected_memory.words[indirect_target] = UINT32_C(0);
  for (std::size_t index = 0U; index < 2U; ++index) {
    const auto step =
        interpreter.step(indirect_expected, indirect_expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "indirect dispatcher reference did not retire");
    indirect_expected.retired_cycles += timing.cost(step.instruction);
  }
  indirect_expected.provenance =
      likely_state(
          indirect_target, "general_main_indirect_target_body")
          .provenance;
  auto indirect =
      likely_state(indirect_pc, "general_main_indirect_source_body");
  indirect.write_gpr(31U, indirect_target);
  TestMemory indirect_memory;
  indirect_memory.words = indirect_expected_memory.words;
  pcpu::CpuState indirect_media(pcpu::CoreId::MediaEngine);
  indirect_media.runnable = false;
  pdispatch::CompiledBlockRegistry indirect_registry(
      pdispatch::import_compiled_program_manifest(*manifest));
  pdispatch::CompiledSuccessorBindings indirect_successors(
      indirect_registry,
      pdispatch::import_compiled_successor_manifest(
          *successor_manifest));
  SharedGeneratedProgram indirect_program;
  pdispatch::SingleMainCompiledDispatcher indirect_dispatcher(
      indirect_registry, indirect_program, &indirect_successors);
  pcpu::CooperativeScheduler indirect_scheduler;
  const auto indirect_summary = indirect_dispatcher.run(
      indirect, indirect_media, indirect_memory, interpreter,
      indirect_scheduler, 2U, timing);
  check(
      indirect_summary.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
          indirect_summary.instructions == 2U &&
          indirect_summary.successor_bindings == 1U &&
          indirect_summary.implementation_id == 5U &&
          indirect_program.calls == 1U &&
          indirect_program.last_id == 5U &&
          pcpu::same_cpu_state(indirect, indirect_expected) &&
          indirect_memory.words == indirect_expected_memory.words,
      "generated JR did not bind its register-selected compiled target");
}

void generated_lui_delay_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x08804120);
  constexpr std::uint32_t kBranch = UINT32_C(0x10400003);
  constexpr std::uint32_t kDelay = UINT32_C(0x3c070004);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value : {UINT32_C(0), UINT32_C(1)}) {
    auto expected =
        likely_state(kPc, "general_main_lui_delay_compiled");
    expected.write_gpr(2U, value);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kBranch;
    expected_memory.words[kPc + 4U] = kDelay;
    for (std::size_t index = 0U; index < 2U; ++index) {
      const auto step = interpreter.step(expected, expected_memory);
      check(step.status == pcpu::StepStatus::Retired,
            "LUI-delay interpreter reference did not retire");
      expected.retired_cycles += timing.cost(step.instruction);
    }

    auto compiled =
        likely_state(kPc, "general_main_lui_delay_compiled");
    compiled.write_gpr(2U, value);
    TestMemory memory;
    memory.words[kPc] = kBranch;
    memory.words[kPc + 4U] = kDelay;
    PspCompiledRuntime runtime(compiled, memory, timing, 2U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_lui_delay_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 2U &&
              memory.fetches == 2U &&
              compiled.read_gpr(7U) == UINT32_C(0x00040000) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          value == 0U
              ? "taken generated BEQ+LUI diverged from the interpreter"
              : "untaken generated BEQ+LUI diverged from the interpreter");
  }

  auto compiled =
      likely_state(kPc, "general_main_lui_delay_compiled");
  compiled.write_gpr(2U, 0U);
  TestMemory memory;
  memory.words[kPc] = kBranch;
  memory.words[kPc + 4U] = kDelay ^ 1U;
  PspCompiledRuntime runtime(compiled, memory, timing, 2U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_lui_delay_compiled(
            &runtime, &output) == 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
            output.retired_instructions == 1U &&
            output.raw_word == (kDelay ^ 1U) &&
            output.expected_word == kDelay &&
            compiled.pc == kPc + 4U && compiled.in_delay_slot &&
            compiled.delay_slot_owner_pc == kPc &&
            compiled.read_gpr(7U) == 0U && memory.fetches == 2U &&
            runtime.quiescent_for_handoff(),
        "generated BEQ+LUI did not guard its live delay");
}

void generated_sll_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003200);
  constexpr std::uint32_t kWord = UINT32_C(0x00023a80);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(1), UINT32_C(0x00400001),
        UINT32_C(0xffffffff)}) {
    auto expected = likely_state(kPc, "general_main_sll_compiled");
    expected.write_gpr(2U, value);
    expected.write_gpr(7U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SLL interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_sll_compiled");
    compiled.write_gpr(2U, value);
    compiled.write_gpr(7U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_sll_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U &&
              memory.fetches == 1U &&
              compiled.read_gpr(7U) == (value << 10U) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SLL diverged from the interpreter");
  }

  auto compiled = likely_state(kPc, "general_main_sll_compiled");
  compiled.write_gpr(2U, UINT32_C(0x12345678));
  compiled.write_gpr(7U, UINT32_C(0xfeedface));
  const auto before = compiled;
  TestMemory memory;
  memory.words[kPc] = kWord ^ UINT32_C(0x00000040);
  PspCompiledRuntime runtime(compiled, memory, timing, 1U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_sll_compiled(
            &runtime, &output) == 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
            output.retired_instructions == 0U &&
            output.raw_word == (kWord ^ UINT32_C(0x00000040)) &&
            output.expected_word == kWord && memory.fetches == 1U &&
            pcpu::same_cpu_state(compiled, before) &&
            runtime.quiescent_for_handoff(),
        "generated SLL mutation crossed its guarded live word");
}

void generated_sltu_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003300);
  constexpr std::uint32_t kWord = UINT32_C(0x0214102b);
  struct Case final {
    std::uint32_t left;
    std::uint32_t right;
  };
  const std::array<Case, 6U> cases{{
      {UINT32_C(0), UINT32_C(0)},
      {UINT32_C(0), UINT32_C(1)},
      {UINT32_C(1), UINT32_C(0)},
      {UINT32_C(0x7fffffff), UINT32_C(0x80000000)},
      {UINT32_C(0x80000000), UINT32_C(0x7fffffff)},
      {UINT32_C(0xffffffff), UINT32_C(0xffffffff)},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& test : cases) {
    auto expected = likely_state(kPc, "general_main_sltu_compiled");
    expected.write_gpr(16U, test.left);
    expected.write_gpr(20U, test.right);
    expected.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SLTU interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_sltu_compiled");
    compiled.write_gpr(16U, test.left);
    compiled.write_gpr(20U, test.right);
    compiled.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_sltu_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U &&
              memory.fetches == 1U &&
              compiled.read_gpr(2U) ==
                  (test.left < test.right ? 1U : 0U) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SLTU diverged from the interpreter");
  }

  auto compiled = likely_state(kPc, "general_main_sltu_compiled");
  compiled.write_gpr(16U, UINT32_C(1));
  compiled.write_gpr(20U, UINT32_C(2));
  compiled.write_gpr(2U, UINT32_C(0xfeedface));
  const auto before = compiled;
  TestMemory memory;
  memory.words[kPc] = kWord ^ UINT32_C(0x00000800);
  PspCompiledRuntime runtime(compiled, memory, timing, 1U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_sltu_compiled(
            &runtime, &output) == 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
            output.retired_instructions == 0U &&
            output.raw_word == (kWord ^ UINT32_C(0x00000800)) &&
            output.expected_word == kWord && memory.fetches == 1U &&
            pcpu::same_cpu_state(compiled, before) &&
            runtime.quiescent_for_handoff(),
        "generated SLTU mutation crossed its guarded live word");
}

void generated_slti_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003900);
  constexpr std::uint32_t kWord = UINT32_C(0x28620020);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(31), UINT32_C(32),
        UINT32_C(0x7fffffff), UINT32_C(0x80000000),
        UINT32_C(0xffffffff)}) {
    auto expected = likely_state(kPc, "general_main_slti_compiled");
    expected.write_gpr(3U, value);
    expected.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SLTI interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_slti_compiled");
    compiled.write_gpr(3U, value);
    compiled.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    const auto signed_less =
        (value ^ UINT32_C(0x80000000)) <
        (UINT32_C(32) ^ UINT32_C(0x80000000));
    check(psprecomp_generated_general_main_slti_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U &&
              memory.fetches == 1U &&
              compiled.read_gpr(2U) == (signed_less ? 1U : 0U) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SLTI diverged from the interpreter");
  }

  auto compiled = likely_state(kPc, "general_main_slti_compiled");
  compiled.write_gpr(3U, UINT32_C(31));
  compiled.write_gpr(2U, UINT32_C(0xfeedface));
  const auto before = compiled;
  TestMemory memory;
  memory.words[kPc] = kWord ^ UINT32_C(1);
  PspCompiledRuntime runtime(compiled, memory, timing, 1U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_slti_compiled(
            &runtime, &output) == 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
            output.retired_instructions == 0U &&
            output.raw_word == (kWord ^ UINT32_C(1)) &&
            output.expected_word == kWord && memory.fetches == 1U &&
            pcpu::same_cpu_state(compiled, before) &&
            runtime.quiescent_for_handoff(),
        "generated SLTI mutation crossed its guarded live word");
}

void generated_sltiu_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003a00);
  constexpr std::uint32_t kWord = UINT32_C(0x2c62ffff);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(0x7fffffff),
        UINT32_C(0xfffffffe), UINT32_C(0xffffffff)}) {
    auto expected = likely_state(kPc, "general_main_sltiu_compiled");
    expected.write_gpr(3U, value);
    expected.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SLTIU interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_sltiu_compiled");
    compiled.write_gpr(3U, value);
    compiled.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_sltiu_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U &&
              compiled.read_gpr(2U) ==
                  (value < UINT32_C(0xffffffff) ? 1U : 0U) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SLTIU diverged from the interpreter");
  }
}

void generated_andi_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003b00);
  constexpr std::uint32_t kWord = UINT32_C(0x30628001);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(0xffffffff),
        UINT32_C(0x12345678), UINT32_C(0x00008001)}) {
    auto expected = likely_state(kPc, "general_main_andi_compiled");
    expected.write_gpr(3U, value);
    expected.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "ANDI interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_andi_compiled");
    compiled.write_gpr(3U, value);
    compiled.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_andi_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U &&
              compiled.read_gpr(2U) ==
                  (value & UINT32_C(0x00008001)) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated ANDI diverged from the interpreter");
  }
}

void generated_ori_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00004d00);
  constexpr std::uint32_t kWord = UINT32_C(0x3449feff);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(0xffffffff),
        UINT32_C(0x12340000), UINT32_C(0x00000100)}) {
    auto expected = likely_state(kPc, "general_main_ori_compiled");
    expected.write_gpr(2U, value);
    expected.write_gpr(9U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "ORI interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_ori_compiled");
    compiled.write_gpr(2U, value);
    compiled.write_gpr(9U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_ori_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U &&
              compiled.read_gpr(9U) ==
                  (value | UINT32_C(0x0000feff)) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated ORI diverged from the interpreter");
  }
}

void generated_and_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00004e00);
  constexpr std::uint32_t kWord = UINT32_C(0x00621824);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  struct Case final {
    std::uint32_t left;
    std::uint32_t right;
  };
  const std::array<Case, 4U> cases{{
      {UINT32_C(0), UINT32_C(0xffffffff)},
      {UINT32_C(0x0f0f0f0f), UINT32_C(0xf0f0f0f0)},
      {UINT32_C(0x80000001), UINT32_C(0x80000000)},
      {UINT32_C(0xffffffff), UINT32_C(0x12345678)},
  }};

  for (const auto& test : cases) {
    auto expected = likely_state(kPc, "general_main_and_compiled");
    expected.write_gpr(3U, test.left);
    expected.write_gpr(2U, test.right);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "AND interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_and_compiled");
    compiled.write_gpr(3U, test.left);
    compiled.write_gpr(2U, test.right);
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_and_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              compiled.read_gpr(3U) == (test.left & test.right) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated AND diverged from the interpreter");
  }
}

void generated_lbu_delay_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00004f00);
  constexpr std::uint32_t kJal = UINT32_C(0x0c001400);
  constexpr std::uint32_t kDelay = UINT32_C(0x90a20000);
  constexpr std::uint32_t kAddress = UINT32_C(0x00006001);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  auto make_state = [=] {
    auto state = likely_state(kPc, "general_main_lbu_delay_compiled");
    state.write_gpr(5U, kAddress);
    state.write_gpr(2U, UINT32_C(0xfeedface));
    return state;
  };
  auto make_memory = [=] {
    TestMemory memory;
    memory.words[kPc] = kJal;
    memory.words[kPc + 4U] = kDelay;
    memory.words[kAddress] = UINT32_C(0x123456ab);
    return memory;
  };

  auto expected = make_state();
  auto expected_memory = make_memory();
  for (std::size_t index = 0U; index < 2U; ++index) {
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "LBU-delay interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);
  }

  auto compiled = make_state();
  auto memory = make_memory();
  PspCompiledRuntime runtime(compiled, memory, timing, 2U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_lbu_delay_compiled(
            &runtime, &output) != 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
            output.retired_instructions == 2U &&
            memory.loads == 1U &&
            compiled.read_gpr(2U) == UINT32_C(0xab) &&
            pcpu::same_cpu_state(compiled, expected) &&
            runtime.quiescent_for_handoff(),
        "generated JAL+LBU delay diverged from the interpreter");
}

void generated_xor_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00005100);
  constexpr std::uint32_t kWord = UINT32_C(0x01451026);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  struct Case final {
    std::uint32_t left;
    std::uint32_t right;
  };
  const std::array<Case, 4U> cases{{
      {UINT32_C(0), UINT32_C(0)},
      {UINT32_C(0x0f0f0f0f), UINT32_C(0xf0f0f0f0)},
      {UINT32_C(0x80000001), UINT32_C(0x80000000)},
      {UINT32_C(0xffffffff), UINT32_C(0x12345678)},
  }};

  for (const auto& test : cases) {
    auto expected = likely_state(kPc, "general_main_xor_compiled");
    expected.write_gpr(10U, test.left);
    expected.write_gpr(5U, test.right);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "XOR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_xor_compiled");
    compiled.write_gpr(10U, test.left);
    compiled.write_gpr(5U, test.right);
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_xor_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              compiled.read_gpr(2U) == (test.left ^ test.right) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated XOR diverged from the interpreter");
  }
}

void generated_lhu_delay_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00005200);
  constexpr std::uint32_t kJal = UINT32_C(0x0c0014c0);
  constexpr std::uint32_t kDelay = UINT32_C(0x9602000c);
  constexpr std::uint32_t kBase = UINT32_C(0x00006000);
  constexpr std::uint32_t kAddress = kBase + UINT32_C(12);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(0x7fff), UINT32_C(0x8000),
        UINT32_C(0xffff), UINT32_C(0x1234a5c3)}) {
    auto make_state = [=] {
      auto state =
          likely_state(kPc, "general_main_lhu_delay_compiled");
      state.write_gpr(16U, kBase);
      state.write_gpr(2U, UINT32_C(0xfeedface));
      return state;
    };
    auto make_memory = [=] {
      TestMemory memory;
      memory.words[kPc] = kJal;
      memory.words[kPc + 4U] = kDelay;
      memory.words[kAddress] = value;
      return memory;
    };
    auto expected = make_state();
    auto expected_memory = make_memory();
    for (std::size_t index = 0U; index < 2U; ++index) {
      const auto step = interpreter.step(expected, expected_memory);
      check(step.status == pcpu::StepStatus::Retired,
            "LHU-delay interpreter reference did not retire");
      expected.retired_cycles += timing.cost(step.instruction);
    }

    auto compiled = make_state();
    auto memory = make_memory();
    PspCompiledRuntime runtime(compiled, memory, timing, 2U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_lhu_delay_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              compiled.read_gpr(2U) == (value & UINT32_C(0xffff)) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated JAL+LHU delay diverged from the interpreter");
  }
}

void generated_conditional_move_differential() {
  struct MoveCase final {
    std::uint32_t pc;
    std::uint32_t word;
    const char* symbol;
    int (*generated)(PspCompiledRuntime*, PspCompiledExitV1*);
  };
  const std::array<MoveCase, 2U> moves{{
      {UINT32_C(0x00005400), UINT32_C(0x0044800a),
       "general_main_movz_compiled",
       psprecomp_generated_general_main_movz_compiled},
      {UINT32_C(0x00005500), UINT32_C(0x0044800b),
       "general_main_movn_compiled",
       psprecomp_generated_general_main_movn_compiled},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& move : moves) {
    for (const auto condition :
         {UINT32_C(0), UINT32_C(1), UINT32_C(0xffffffff)}) {
      auto expected = likely_state(move.pc, move.symbol);
      expected.write_gpr(2U, UINT32_C(0x12345678));
      expected.write_gpr(4U, condition);
      expected.write_gpr(16U, UINT32_C(0xfeedface));
      TestMemory expected_memory;
      expected_memory.words[move.pc] = move.word;
      const auto step = interpreter.step(expected, expected_memory);
      check(step.status == pcpu::StepStatus::Retired,
            "conditional-move interpreter reference did not retire");
      expected.retired_cycles += timing.cost(step.instruction);

      auto compiled = likely_state(move.pc, move.symbol);
      compiled.write_gpr(2U, UINT32_C(0x12345678));
      compiled.write_gpr(4U, condition);
      compiled.write_gpr(16U, UINT32_C(0xfeedface));
      TestMemory memory;
      memory.words[move.pc] = move.word;
      PspCompiledRuntime runtime(compiled, memory, timing, 1U);
      PspCompiledExitV1 output{};
      check(move.generated(&runtime, &output) != 0 &&
                output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                pcpu::same_cpu_state(compiled, expected) &&
                runtime.quiescent_for_handoff(),
            "generated conditional move diverged from the interpreter");
    }
  }
}

void generated_slt_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00005600);
  constexpr std::uint32_t kWord = UINT32_C(0x0043102a);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  struct Case final {
    std::uint32_t left;
    std::uint32_t right;
  };
  const std::array<Case, 6U> cases{{
      {UINT32_C(0), UINT32_C(0)},
      {UINT32_C(0), UINT32_C(1)},
      {UINT32_C(1), UINT32_C(0)},
      {UINT32_C(0xffffffff), UINT32_C(0)},
      {UINT32_C(0x80000000), UINT32_C(0x7fffffff)},
      {UINT32_C(0x7fffffff), UINT32_C(0x80000000)},
  }};

  for (const auto& test : cases) {
    auto expected = likely_state(kPc, "general_main_slt_compiled");
    expected.write_gpr(2U, test.left);
    expected.write_gpr(3U, test.right);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SLT interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_slt_compiled");
    compiled.write_gpr(2U, test.left);
    compiled.write_gpr(3U, test.right);
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_slt_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SLT diverged from the interpreter");
  }
}

void generated_sh_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00005700);
  constexpr std::uint32_t kWord = UINT32_C(0xa5050000);
  constexpr std::uint32_t kAddress = UINT32_C(0x00006000);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(0x7fff), UINT32_C(0x8000),
        UINT32_C(0xffff), UINT32_C(0x1234a5c3)}) {
    auto expected = likely_state(kPc, "general_main_sh_compiled");
    expected.write_gpr(8U, kAddress);
    expected.write_gpr(5U, value);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SH interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_sh_compiled");
    compiled.write_gpr(8U, kAddress);
    compiled.write_gpr(5U, value);
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_sh_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              memory.stores == 1U &&
              memory.words[kAddress] == (value & UINT32_C(0xffff)) &&
              memory.words == expected_memory.words &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SH diverged from the interpreter");
  }
}

void generated_minmax_differential() {
  struct Operation final {
    std::uint32_t pc;
    std::uint32_t word;
    const char* symbol;
    int (*generated)(PspCompiledRuntime*, PspCompiledExitV1*);
  };
  const std::array<Operation, 2U> operations{{
      {UINT32_C(0x00005800), UINT32_C(0x0043102c),
       "general_main_max_compiled",
       psprecomp_generated_general_main_max_compiled},
      {UINT32_C(0x00005900), UINT32_C(0x0043102d),
       "general_main_min_compiled",
       psprecomp_generated_general_main_min_compiled},
  }};
  struct Case final {
    std::uint32_t left;
    std::uint32_t right;
  };
  const std::array<Case, 6U> cases{{
      {UINT32_C(0), UINT32_C(0)},
      {UINT32_C(0), UINT32_C(1)},
      {UINT32_C(1), UINT32_C(0)},
      {UINT32_C(0xffffffff), UINT32_C(0)},
      {UINT32_C(0x80000000), UINT32_C(0x7fffffff)},
      {UINT32_C(0x7fffffff), UINT32_C(0x80000000)},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& operation : operations) {
    for (const auto& test : cases) {
      auto expected = likely_state(operation.pc, operation.symbol);
      expected.write_gpr(2U, test.left);
      expected.write_gpr(3U, test.right);
      TestMemory expected_memory;
      expected_memory.words[operation.pc] = operation.word;
      const auto step = interpreter.step(expected, expected_memory);
      check(step.status == pcpu::StepStatus::Retired,
            "MIN/MAX interpreter reference did not retire");
      expected.retired_cycles += timing.cost(step.instruction);

      auto compiled = likely_state(operation.pc, operation.symbol);
      compiled.write_gpr(2U, test.left);
      compiled.write_gpr(3U, test.right);
      TestMemory memory;
      memory.words[operation.pc] = operation.word;
      PspCompiledRuntime runtime(compiled, memory, timing, 1U);
      PspCompiledExitV1 output{};
      check(operation.generated(&runtime, &output) != 0 &&
                output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                pcpu::same_cpu_state(compiled, expected) &&
                runtime.quiescent_for_handoff(),
            "generated MIN/MAX diverged from the interpreter");
    }
  }
}

void generated_signed_likely_branch_differential() {
  struct Branch final {
    std::uint32_t pc;
    std::uint32_t word;
    const char* symbol;
    int (*generated)(PspCompiledRuntime*, PspCompiledExitV1*);
  };
  const std::array<Branch, 2U> branches{{
      {UINT32_C(0x00005a00), UINT32_C(0x5c400002),
       "general_main_bgtzl_compiled",
       psprecomp_generated_general_main_bgtzl_compiled},
      {UINT32_C(0x00005b00), UINT32_C(0x58400002),
       "general_main_blezl_compiled",
       psprecomp_generated_general_main_blezl_compiled},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& branch : branches) {
    for (const auto value :
         {UINT32_C(0), UINT32_C(1), UINT32_C(0x7fffffff),
          UINT32_C(0x80000000), UINT32_C(0xffffffff)}) {
      auto make_state = [&] {
        auto state = likely_state(branch.pc, branch.symbol);
        state.write_gpr(2U, value);
        return state;
      };
      auto make_memory = [&] {
        TestMemory memory;
        memory.words[branch.pc] = branch.word;
        memory.words[branch.pc + 4U] = UINT32_C(0);
        return memory;
      };
      auto expected = make_state();
      auto expected_memory = make_memory();
      const auto branch_step =
          interpreter.step(expected, expected_memory);
      check(branch_step.status == pcpu::StepStatus::Retired,
            "signed likely branch reference did not retire control");
      expected.retired_cycles += timing.cost(branch_step.instruction);
      const bool delay_executes = expected.in_delay_slot;
      if (delay_executes) {
        const auto delay_step =
            interpreter.step(expected, expected_memory);
        check(delay_step.status == pcpu::StepStatus::Retired,
              "signed likely branch reference did not retire delay");
        expected.retired_cycles += timing.cost(delay_step.instruction);
      }

      auto compiled = make_state();
      auto memory = make_memory();
      PspCompiledRuntime runtime(
          compiled, memory, timing, delay_executes ? 2U : 1U);
      PspCompiledExitV1 output{};
      check(branch.generated(&runtime, &output) != 0 &&
                output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                output.retired_instructions ==
                    (delay_executes ? 2U : 1U) &&
                pcpu::same_cpu_state(compiled, expected) &&
                runtime.quiescent_for_handoff(),
            "generated signed likely branch diverged from the interpreter");
    }
  }
}

void generated_sra_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00005c00);
  constexpr std::uint32_t kWord = UINT32_C(0x00021083);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(1), UINT32_C(0x7fffffff),
        UINT32_C(0x80000000), UINT32_C(0xffffffff)}) {
    auto expected = likely_state(kPc, "general_main_sra_compiled");
    expected.write_gpr(2U, value);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SRA interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_sra_compiled");
    compiled.write_gpr(2U, value);
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_sra_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SRA diverged from the interpreter");
  }
}

void generated_sb_delay_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003c00);
  constexpr std::uint32_t kJal = UINT32_C(0x0c000f40);
  constexpr std::uint32_t kDelay = UINT32_C(0xa3a40400);
  constexpr std::uint32_t kStack = UINT32_C(0x00004003);
  constexpr std::uint32_t kAddress = kStack + UINT32_C(0x400);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  auto make_state = [=] {
    auto state = likely_state(kPc, "general_main_sb_delay_compiled");
    state.write_gpr(29U, kStack);
    state.write_gpr(4U, UINT32_C(0x123456a5));
    return state;
  };
  auto make_memory = [=] {
    TestMemory memory;
    memory.words[kPc] = kJal;
    memory.words[kPc + 4U] = kDelay;
    return memory;
  };

  auto expected = make_state();
  auto expected_memory = make_memory();
  for (std::size_t index = 0U; index < 2U; ++index) {
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SB-delay interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);
  }

  auto compiled = make_state();
  auto memory = make_memory();
  PspCompiledRuntime runtime(compiled, memory, timing, 2U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_sb_delay_compiled(
            &runtime, &output) != 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
            output.retired_instructions == 2U &&
            memory.stores == 1U &&
            memory.words[kAddress] == UINT32_C(0xa5) &&
            memory.words == expected_memory.words &&
            pcpu::same_cpu_state(compiled, expected) &&
            runtime.quiescent_for_handoff(),
        "generated JAL+SB diverged from the interpreter");

  auto mutated = make_state();
  auto mutated_memory = make_memory();
  mutated_memory.words[kPc + 4U] ^= UINT32_C(1);
  PspCompiledRuntime mutated_runtime(mutated, mutated_memory, timing, 2U);
  PspCompiledExitV1 mutated_output{};
  check(psprecomp_generated_general_main_sb_delay_compiled(
            &mutated_runtime, &mutated_output) == 0 &&
            mutated_output.reason ==
                PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
            mutated_output.retired_instructions == 1U &&
            mutated_memory.stores == 0U &&
            mutated_memory.words.find(kAddress) ==
                mutated_memory.words.end() &&
            mutated_runtime.quiescent_for_handoff(),
        "generated JAL+SB mutation crossed its guarded delay word");
}

void generated_sllv_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003d00);
  constexpr std::uint32_t kWord = UINT32_C(0x00c23804);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  struct Case final {
    std::uint32_t value;
    std::uint32_t amount;
  };
  const std::array<Case, 5U> cases{{
      {UINT32_C(1), UINT32_C(0)},
      {UINT32_C(1), UINT32_C(31)},
      {UINT32_C(1), UINT32_C(32)},
      {UINT32_C(0x80000001), UINT32_C(33)},
      {UINT32_C(0xffffffff), UINT32_C(63)},
  }};

  for (const auto& test : cases) {
    auto expected = likely_state(kPc, "general_main_sllv_compiled");
    expected.write_gpr(2U, test.value);
    expected.write_gpr(6U, test.amount);
    expected.write_gpr(7U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SLLV interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_sllv_compiled");
    compiled.write_gpr(2U, test.value);
    compiled.write_gpr(6U, test.amount);
    compiled.write_gpr(7U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_sllv_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              compiled.read_gpr(7U) ==
                  (test.value << (test.amount & 31U)) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SLLV diverged from the interpreter");
  }
}

void generated_bltz_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003e00);
  constexpr std::uint32_t kBranch = UINT32_C(0x06200002);
  constexpr std::uint32_t kDelay = UINT32_C(0x00000000);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(0x7fffffff),
        UINT32_C(0x80000000), UINT32_C(0xffffffff)}) {
    auto expected = likely_state(kPc, "general_main_bltz_compiled");
    expected.write_gpr(17U, value);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kBranch;
    expected_memory.words[kPc + 4U] = kDelay;
    for (std::size_t index = 0U; index < 2U; ++index) {
      const auto step = interpreter.step(expected, expected_memory);
      check(step.status == pcpu::StepStatus::Retired,
            "BLTZ interpreter reference did not retire");
      expected.retired_cycles += timing.cost(step.instruction);
    }

    auto compiled = likely_state(kPc, "general_main_bltz_compiled");
    compiled.write_gpr(17U, value);
    TestMemory memory;
    memory.words[kPc] = kBranch;
    memory.words[kPc + 4U] = kDelay;
    PspCompiledRuntime runtime(compiled, memory, timing, 2U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_bltz_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 2U &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated BLTZ diverged from the interpreter");
  }
}

void generated_or_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003f00);
  constexpr std::uint32_t kWord = UINT32_C(0x00a72825);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  struct Case final {
    std::uint32_t left;
    std::uint32_t right;
  };
  const std::array<Case, 4U> cases{{
      {UINT32_C(0), UINT32_C(0)},
      {UINT32_C(0x0f0f0f0f), UINT32_C(0xf0f0f0f0)},
      {UINT32_C(0x80000000), UINT32_C(1)},
      {UINT32_C(0xffffffff), UINT32_C(0x12345678)},
  }};

  for (const auto& test : cases) {
    auto expected = likely_state(kPc, "general_main_or_compiled");
    expected.write_gpr(5U, test.left);
    expected.write_gpr(7U, test.right);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "OR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_or_compiled");
    compiled.write_gpr(5U, test.left);
    compiled.write_gpr(7U, test.right);
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_or_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              compiled.read_gpr(5U) == (test.left | test.right) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated OR diverged from the interpreter");
  }
}

void generated_likely_lw_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00004000);
  constexpr std::uint32_t kBranch = UINT32_C(0x50220002);
  constexpr std::uint32_t kDelay = UINT32_C(0x8c830000);
  constexpr std::uint32_t kAddress = UINT32_C(0x00005000);
  constexpr std::uint32_t kValue = UINT32_C(0x89abcdef);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const bool taken : {false, true}) {
    auto make_state = [=] {
      auto state =
          likely_state(kPc, "general_main_likely_lw_compiled");
      state.write_gpr(1U, UINT32_C(7));
      state.write_gpr(2U, taken ? UINT32_C(7) : UINT32_C(8));
      state.write_gpr(3U, UINT32_C(0xfeedface));
      state.write_gpr(4U, kAddress);
      return state;
    };
    auto make_memory = [=] {
      TestMemory memory;
      memory.words[kPc] = kBranch;
      memory.words[kPc + 4U] = kDelay;
      memory.words[kAddress] = kValue;
      return memory;
    };

    auto expected = make_state();
    auto expected_memory = make_memory();
    const auto step_count = taken ? 2U : 1U;
    for (std::size_t index = 0U; index < step_count; ++index) {
      const auto step = interpreter.step(expected, expected_memory);
      check(step.status == pcpu::StepStatus::Retired,
            "likely-LW interpreter reference did not retire");
      expected.retired_cycles += timing.cost(step.instruction);
    }

    auto compiled = make_state();
    auto memory = make_memory();
    PspCompiledRuntime runtime(compiled, memory, timing, step_count);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_likely_lw_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == step_count &&
              memory.loads == (taken ? 1U : 0U) &&
              compiled.read_gpr(3U) ==
                  (taken ? kValue : UINT32_C(0xfeedface)) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated BEQL+LW diverged from the interpreter");
  }
}

void generated_ext_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00004100);
  constexpr std::uint32_t kWord = UINT32_C(0x7c622100);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(0xffffffff),
        UINT32_C(0x12345678), UINT32_C(0x000001f0)}) {
    auto expected = likely_state(kPc, "general_main_ext_compiled");
    expected.write_gpr(3U, value);
    expected.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "EXT interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_ext_compiled");
    compiled.write_gpr(3U, value);
    compiled.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_ext_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              compiled.read_gpr(2U) == ((value >> 4U) & 31U) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated EXT diverged from the interpreter");
  }
}

void generated_seb_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00004200);
  constexpr std::uint32_t kWord = UINT32_C(0x7c052420);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(0x7f), UINT32_C(0x80),
        UINT32_C(0xff), UINT32_C(0x123456a5)}) {
    auto expected = likely_state(kPc, "general_main_seb_compiled");
    expected.write_gpr(5U, value);
    expected.write_gpr(4U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SEB interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_seb_compiled");
    compiled.write_gpr(5U, value);
    compiled.write_gpr(4U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    const auto expected_value =
        ((value & UINT32_C(0xff)) ^ UINT32_C(0x80)) -
        UINT32_C(0x80);
    check(psprecomp_generated_general_main_seb_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              compiled.read_gpr(4U) == expected_value &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SEB diverged from the interpreter");
  }
}

void generated_nor_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00004300);
  constexpr std::uint32_t kWord = UINT32_C(0x00071027);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(1), UINT32_C(0x80000000),
        UINT32_C(0xffffffff)}) {
    auto expected = likely_state(kPc, "general_main_nor_compiled");
    expected.write_gpr(7U, value);
    expected.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "NOR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_nor_compiled");
    compiled.write_gpr(7U, value);
    compiled.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_nor_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              compiled.read_gpr(2U) == ~value &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated NOR diverged from the interpreter");
  }
}

void generated_srl_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00004400);
  constexpr std::uint32_t kWord = UINT32_C(0x000610c2);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(1), UINT32_C(0x80000000),
        UINT32_C(0xffffffff)}) {
    auto expected = likely_state(kPc, "general_main_srl_compiled");
    expected.write_gpr(6U, value);
    expected.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SRL interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_srl_compiled");
    compiled.write_gpr(6U, value);
    compiled.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_srl_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              compiled.read_gpr(2U) == (value >> 3U) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SRL diverged from the interpreter");
  }
}

void generated_lh_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00004500);
  constexpr std::uint32_t kWord = UINT32_C(0x8482000c);
  constexpr std::uint32_t kBase = UINT32_C(0x00005000);
  constexpr std::uint32_t kAddress = kBase + UINT32_C(12);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(0x7fff), UINT32_C(0x8000),
        UINT32_C(0xffff), UINT32_C(0x1234a5c3)}) {
    auto expected = likely_state(kPc, "general_main_lh_compiled");
    expected.write_gpr(4U, kBase);
    expected.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    expected_memory.words[kAddress] = value;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "LH interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_lh_compiled");
    compiled.write_gpr(4U, kBase);
    compiled.write_gpr(2U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    memory.words[kAddress] = value;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    const auto low = value & UINT32_C(0xffff);
    const auto signed_value =
        (low ^ UINT32_C(0x8000)) - UINT32_C(0x8000);
    check(psprecomp_generated_general_main_lh_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              memory.loads == 1U &&
              compiled.read_gpr(2U) == signed_value &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated LH diverged from the interpreter");
  }
}

void generated_signed_branch_differential() {
  struct BranchCase final {
    std::uint32_t pc;
    std::uint32_t word;
    const char* symbol;
    int (*generated)(PspCompiledRuntime*, PspCompiledExitV1*);
  };
  const std::array<BranchCase, 3U> branches{{
      {UINT32_C(0x00004600), UINT32_C(0x04610002),
       "general_main_bgez_compiled",
       psprecomp_generated_general_main_bgez_compiled},
      {UINT32_C(0x00004700), UINT32_C(0x1c600002),
       "general_main_bgtz_compiled",
       psprecomp_generated_general_main_bgtz_compiled},
      {UINT32_C(0x00004c00), UINT32_C(0x18600002),
       "general_main_blez_compiled",
       psprecomp_generated_general_main_blez_compiled},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& branch : branches) {
    for (const auto value :
         {UINT32_C(0), UINT32_C(1), UINT32_C(0x7fffffff),
          UINT32_C(0x80000000), UINT32_C(0xffffffff)}) {
      auto expected = likely_state(branch.pc, branch.symbol);
      expected.write_gpr(3U, value);
      TestMemory expected_memory;
      expected_memory.words[branch.pc] = branch.word;
      expected_memory.words[branch.pc + 4U] = UINT32_C(0);
      for (std::size_t index = 0U; index < 2U; ++index) {
        const auto step = interpreter.step(expected, expected_memory);
        check(step.status == pcpu::StepStatus::Retired,
              "signed branch interpreter reference did not retire");
        expected.retired_cycles += timing.cost(step.instruction);
      }

      auto compiled = likely_state(branch.pc, branch.symbol);
      compiled.write_gpr(3U, value);
      TestMemory memory;
      memory.words[branch.pc] = branch.word;
      memory.words[branch.pc + 4U] = UINT32_C(0);
      PspCompiledRuntime runtime(compiled, memory, timing, 2U);
      PspCompiledExitV1 output{};
      check(branch.generated(&runtime, &output) != 0 &&
                output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
                output.retired_instructions == 2U &&
                pcpu::same_cpu_state(compiled, expected) &&
                runtime.quiescent_for_handoff(),
            "generated signed branch diverged from the interpreter");
    }
  }
}

void generated_sw_delay_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003400);
  constexpr std::uint32_t kJal = UINT32_C(0x0c000d40);
  constexpr std::uint32_t kDelay = UINT32_C(0xafbf0004);
  constexpr std::uint32_t kTarget = UINT32_C(0x00003500);
  constexpr std::uint32_t kLink = kPc + UINT32_C(8);
  constexpr std::uint32_t kStack = UINT32_C(0x00004000);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  auto make_state = [=] {
    auto state = likely_state(kPc, "general_main_sw_delay_compiled");
    state.write_gpr(29U, kStack);
    state.write_gpr(31U, UINT32_C(0xfeedface));
    return state;
  };
  auto make_memory = [=] {
    TestMemory memory;
    memory.words[kPc] = kJal;
    memory.words[kPc + 4U] = kDelay;
    return memory;
  };

  auto expected = make_state();
  auto expected_memory = make_memory();
  for (std::size_t index = 0U; index < 2U; ++index) {
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SW-delay interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);
  }
  auto compiled = make_state();
  auto memory = make_memory();
  PspCompiledRuntime runtime(compiled, memory, timing, 2U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_sw_delay_compiled(
            &runtime, &output) != 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
            output.retired_instructions == 2U &&
            memory.fetches == 2U && memory.stores == 1U &&
            memory.words[kStack + 4U] == kLink &&
            compiled.pc == kTarget &&
            pcpu::same_cpu_state(compiled, expected) &&
            memory.words == expected_memory.words &&
            runtime.quiescent_for_handoff(),
        "generated JAL+SW delay diverged from the interpreter");

  auto split_expected = make_state();
  auto split_expected_memory = make_memory();
  const auto split_step =
      interpreter.step(split_expected, split_expected_memory);
  check(split_step.status == pcpu::StepStatus::Retired,
        "split SW-delay interpreter did not retire JAL");
  split_expected.retired_cycles += timing.cost(split_step.instruction);
  auto split = make_state();
  auto split_memory = make_memory();
  PspCompiledRuntime split_runtime(split, split_memory, timing, 1U);
  PspCompiledExitV1 split_output{};
  check(psprecomp_generated_general_main_sw_delay_compiled(
            &split_runtime, &split_output) == 0 &&
            split_output.reason ==
                PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
            split_output.retired_instructions == 1U &&
            split_memory.fetches == 1U && split_memory.stores == 0U &&
            pcpu::same_cpu_state(split, split_expected) &&
            split.pc == kPc + 4U && split.next_pc == kTarget &&
            split.in_delay_slot && split.read_gpr(31U) == kLink &&
            split_runtime.quiescent_for_handoff(),
        "generated JAL crossed its exact SW-delay budget frontier");

  auto mutated = make_state();
  auto mutated_memory = make_memory();
  mutated_memory.words[kPc + 4U] = kDelay ^ UINT32_C(1);
  PspCompiledRuntime mutated_runtime(
      mutated, mutated_memory, timing, 2U);
  PspCompiledExitV1 mutated_output{};
  check(psprecomp_generated_general_main_sw_delay_compiled(
            &mutated_runtime, &mutated_output) == 0 &&
            mutated_output.reason ==
                PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
            mutated_output.retired_instructions == 1U &&
            mutated_output.raw_word == (kDelay ^ UINT32_C(1)) &&
            mutated_output.expected_word == kDelay &&
            mutated_memory.fetches == 2U &&
            mutated_memory.stores == 0U &&
            pcpu::same_cpu_state(mutated, split_expected) &&
            mutated_runtime.quiescent_for_handoff(),
        "mutated generated SW delay crossed its guarded live word");
}

void generated_lbu_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003600);
  constexpr std::uint32_t kWord = UINT32_C(0x90830000);
  constexpr std::uint32_t kAddress = UINT32_C(0x00005001);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value :
       {UINT32_C(0), UINT32_C(0x7f), UINT32_C(0x80),
        UINT32_C(0xff), UINT32_C(0x123456ab)}) {
    auto expected = likely_state(kPc, "general_main_lbu_compiled");
    expected.write_gpr(4U, kAddress);
    expected.write_gpr(3U, UINT32_C(0xfeedface));
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    expected_memory.words[kAddress] = value;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "LBU interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_lbu_compiled");
    compiled.write_gpr(4U, kAddress);
    compiled.write_gpr(3U, UINT32_C(0xfeedface));
    TestMemory memory;
    memory.words[kPc] = kWord;
    memory.words[kAddress] = value;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_lbu_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U &&
              memory.fetches == 1U && memory.loads == 1U &&
              compiled.read_gpr(3U) == (value & UINT32_C(0xff)) &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated LBU diverged from the interpreter");
  }

  auto compiled = likely_state(kPc, "general_main_lbu_compiled");
  compiled.write_gpr(4U, kAddress);
  compiled.write_gpr(3U, UINT32_C(0xfeedface));
  const auto before = compiled;
  TestMemory memory;
  memory.words[kPc] = kWord ^ UINT32_C(0x00010000);
  memory.words[kAddress] = UINT32_C(0xab);
  PspCompiledRuntime runtime(compiled, memory, timing, 1U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_lbu_compiled(
            &runtime, &output) == 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
            output.retired_instructions == 0U &&
            output.raw_word == (kWord ^ UINT32_C(0x00010000)) &&
            output.expected_word == kWord && memory.fetches == 1U &&
            memory.loads == 0U &&
            pcpu::same_cpu_state(compiled, before) &&
            runtime.quiescent_for_handoff(),
        "generated LBU mutation reached memory or changed its destination");
}

void generated_lb_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00004b00);
  constexpr std::uint32_t kWord = UINT32_C(0x80850000);
  constexpr std::uint32_t kAddress = UINT32_C(0x00007000);
  constexpr std::array<std::uint32_t, 4U> values{
      UINT32_C(0), UINT32_C(0x7f), UINT32_C(0x80), UINT32_C(0xff)};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto value : values) {
    auto make_state = [] {
      auto state = likely_state(kPc, "general_main_lb_compiled");
      state.write_gpr(4U, kAddress);
      return state;
    };
    auto make_memory = [=] {
      TestMemory memory;
      memory.words[kPc] = kWord;
      memory.words[kAddress] = value;
      return memory;
    };
    auto expected = make_state();
    auto expected_memory = make_memory();
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "LB interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = make_state();
    auto memory = make_memory();
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_lb_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U &&
              memory.fetches == 1U && memory.loads == 1U &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated LB diverged from interpreter sign extension");
  }
}

void generated_subu_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003700);
  constexpr std::uint32_t kWord = UINT32_C(0x00821023);
  struct Case final {
    std::uint32_t left;
    std::uint32_t right;
  };
  const std::array<Case, 5U> cases{{
      {UINT32_C(0), UINT32_C(0)},
      {UINT32_C(1), UINT32_C(2)},
      {UINT32_C(0), UINT32_C(0xffffffff)},
      {UINT32_C(0x80000000), UINT32_C(1)},
      {UINT32_C(0xffffffff), UINT32_C(0x7fffffff)},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& test : cases) {
    auto expected = likely_state(kPc, "general_main_subu_compiled");
    expected.write_gpr(4U, test.left);
    expected.write_gpr(2U, test.right);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "SUBU interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);

    auto compiled = likely_state(kPc, "general_main_subu_compiled");
    compiled.write_gpr(4U, test.left);
    compiled.write_gpr(2U, test.right);
    TestMemory memory;
    memory.words[kPc] = kWord;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_subu_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U &&
              compiled.read_gpr(2U) == test.left - test.right &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SUBU diverged from the interpreter");
  }
}

void generated_lw_delay_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003800);
  constexpr std::uint32_t kJal = UINT32_C(0x0c000e40);
  constexpr std::uint32_t kDelay = UINT32_C(0x8fbf0004);
  constexpr std::uint32_t kTarget = UINT32_C(0x00003900);
  constexpr std::uint32_t kLink = kPc + UINT32_C(8);
  constexpr std::uint32_t kStack = UINT32_C(0x00006000);
  constexpr std::uint32_t kLoadedRa = UINT32_C(0x12345678);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  auto make_state = [=] {
    auto state = likely_state(kPc, "general_main_lw_delay_compiled");
    state.write_gpr(29U, kStack);
    state.write_gpr(31U, UINT32_C(0xfeedface));
    return state;
  };
  auto make_memory = [=] {
    TestMemory memory;
    memory.words[kPc] = kJal;
    memory.words[kPc + 4U] = kDelay;
    memory.words[kStack + 4U] = kLoadedRa;
    return memory;
  };

  auto expected = make_state();
  auto expected_memory = make_memory();
  for (std::size_t index = 0U; index < 2U; ++index) {
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "LW-delay interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);
  }
  auto compiled = make_state();
  auto memory = make_memory();
  PspCompiledRuntime runtime(compiled, memory, timing, 2U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_lw_delay_compiled(
            &runtime, &output) != 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
            output.retired_instructions == 2U &&
            memory.fetches == 2U && memory.loads == 1U &&
            compiled.read_gpr(31U) == kLoadedRa &&
            compiled.pc == kTarget &&
            pcpu::same_cpu_state(compiled, expected) &&
            runtime.quiescent_for_handoff(),
        "generated JAL+LW delay lost delay-after-link ordering");

  auto split_expected = make_state();
  auto split_expected_memory = make_memory();
  const auto split_step =
      interpreter.step(split_expected, split_expected_memory);
  check(split_step.status == pcpu::StepStatus::Retired,
        "split LW-delay interpreter did not retire JAL");
  split_expected.retired_cycles += timing.cost(split_step.instruction);
  auto split = make_state();
  auto split_memory = make_memory();
  PspCompiledRuntime split_runtime(split, split_memory, timing, 1U);
  PspCompiledExitV1 split_output{};
  check(psprecomp_generated_general_main_lw_delay_compiled(
            &split_runtime, &split_output) == 0 &&
            split_output.reason ==
                PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
            split_output.retired_instructions == 1U &&
            split_memory.loads == 0U &&
            split.read_gpr(31U) == kLink &&
            pcpu::same_cpu_state(split, split_expected) &&
            split_runtime.quiescent_for_handoff(),
        "generated JAL crossed its exact LW-delay budget frontier");

  auto mutated = make_state();
  auto mutated_memory = make_memory();
  mutated_memory.words[kPc + 4U] = kDelay ^ UINT32_C(1);
  PspCompiledRuntime mutated_runtime(
      mutated, mutated_memory, timing, 2U);
  PspCompiledExitV1 mutated_output{};
  check(psprecomp_generated_general_main_lw_delay_compiled(
            &mutated_runtime, &mutated_output) == 0 &&
            mutated_output.reason ==
                PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
            mutated_output.retired_instructions == 1U &&
            mutated_memory.loads == 0U &&
            pcpu::same_cpu_state(mutated, split_expected) &&
            mutated_runtime.quiescent_for_handoff(),
        "mutated generated LW delay reached data memory");
}

void generated_lwl_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00003500);
  constexpr std::uint32_t kWord = UINT32_C(0x88820003);
  constexpr std::uint32_t kDataAddress = UINT32_C(0x00006000);
  constexpr std::uint32_t kData = UINT32_C(0xaabbccdd);
  constexpr std::uint32_t kOldValue = UINT32_C(0x11223344);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  auto expected = likely_state(kPc, "general_main_lwl_compiled");
  expected.write_gpr(4U, kDataAddress);
  expected.write_gpr(2U, kOldValue);
  TestMemory expected_memory;
  expected_memory.words[kPc] = kWord;
  expected_memory.words[kDataAddress] = kData;
  const auto expected_step = interpreter.step(expected, expected_memory);
  check(expected_step.status == pcpu::StepStatus::Retired,
        "generated LWL interpreter reference did not retire");
  expected.retired_cycles += timing.cost(expected_step.instruction);

  auto compiled = likely_state(kPc, "general_main_lwl_compiled");
  compiled.write_gpr(4U, kDataAddress);
  compiled.write_gpr(2U, kOldValue);
  TestMemory memory;
  memory.words[kPc] = kWord;
  memory.words[kDataAddress] = kData;
  PspCompiledRuntime runtime(compiled, memory, timing, 1U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_lwl_compiled(
            &runtime, &output) != 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
            output.retired_instructions == 1U && memory.fetches == 1U &&
            memory.loads == 1U && compiled.read_gpr(2U) == kData &&
            pcpu::same_cpu_state(compiled, expected) &&
            runtime.quiescent_for_handoff(),
        "generated LWL diverged from the interpreter");
}

void generated_lwr_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00005d00);
  constexpr std::uint32_t kWord = UINT32_C(0x98820003);  // lwr v0,3(a0)
  constexpr std::uint32_t kWordAddress = UINT32_C(0x00006100);
  constexpr std::uint32_t kWordValue = UINT32_C(0xaabbccdd);
  constexpr std::uint32_t kOldValue = UINT32_C(0x11223344);

  struct Case final {
    std::uint32_t byte_offset;
    std::uint32_t base;
    std::uint32_t access_address;
    std::uint32_t size;
    std::uint32_t expected_merged;
  };
  // LWR reads `size = 4 - byte_offset` bytes starting at the unaligned
  // effective address itself (unlike LWL, which aligns the access down to
  // the containing word). kWordValue == 0xaabbccdd stored little-endian at
  // kWordAddress has bytes dd, cc, bb, aa at +0, +1, +2, +3, so the real
  // memory read starting at kWordAddress + byte_offset is
  // kWordValue >> (8 * byte_offset); that is what each case seeds below.
  // The fixed instruction word is lwr v0,3(a0), so base = access - 3.
  const std::array<Case, 3U> cases{{
      {1U, kWordAddress - 2U, kWordAddress + 1U, 3U, UINT32_C(0x11aabbcc)},
      {2U, kWordAddress - 1U, kWordAddress + 2U, 2U, UINT32_C(0x1122aabb)},
      {3U, kWordAddress, kWordAddress + 3U, 1U, UINT32_C(0x112233aa)},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& test : cases) {
    check((test.base + UINT32_C(3)) == test.access_address,
          "LWR case base/imm(3) did not produce the intended access "
          "address");
    check((test.access_address & 3U) == test.byte_offset,
          "LWR case access address did not carry the intended byte "
          "offset");
    check(test.size == UINT32_C(4) - test.byte_offset,
          "LWR case access size did not match 4 - byte_offset");

    auto expected = likely_state(kPc, "general_main_lwr_compiled");
    expected.write_gpr(4U, test.base);
    expected.write_gpr(2U, kOldValue);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    expected_memory.words[test.access_address] =
        kWordValue >> (8U * test.byte_offset);
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "generated LWR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);
    check(expected.read_gpr(2U) == test.expected_merged,
          "independent LWR merge derivation disagreed with the "
          "interpreter reference");

    auto compiled = likely_state(kPc, "general_main_lwr_compiled");
    compiled.write_gpr(4U, test.base);
    compiled.write_gpr(2U, kOldValue);
    TestMemory memory;
    memory.words[kPc] = kWord;
    memory.words[test.access_address] =
        kWordValue >> (8U * test.byte_offset);
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_lwr_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U && memory.fetches == 1U &&
              memory.loads == 1U &&
              memory.last_load_address == test.access_address &&
              memory.last_load_size == test.size &&
              compiled.read_gpr(2U) == test.expected_merged &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated LWR diverged from the interpreter");
  }
}

void generated_swl_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00005e00);
  constexpr std::uint32_t kWord = UINT32_C(0xa8890003);  // swl t1,3(a0)
  constexpr std::uint32_t kDataAddress = UINT32_C(0x00006200);
  constexpr std::uint32_t kOldMemoryValue = UINT32_C(0x11223344);
  constexpr std::uint32_t kSourceValue = UINT32_C(0xdeadbeef);

  struct Case final {
    std::uint32_t byte_offset;
    std::uint32_t base;
    std::uint32_t access_address;
    std::uint32_t size;
    std::uint32_t expected_stored;
  };
  // SWL aligns its access down to the word containing the effective
  // address and transfers byte_offset + 1 bytes taken from the high end
  // of rt (shift = (3 - byte_offset) * 8), unmasked before the store
  // narrows it. The fixed instruction word is swl t1,3(a0), so
  // base = access_address + byte_offset - 3 places the effective address
  // (base + 3) at access_address + byte_offset.
  const std::array<Case, 4U> cases{{
      {0U, kDataAddress - 3U, kDataAddress, 1U, UINT32_C(0x000000de)},
      {1U, kDataAddress - 2U, kDataAddress, 2U, UINT32_C(0x0000dead)},
      {2U, kDataAddress - 1U, kDataAddress, 3U, UINT32_C(0x00deadbe)},
      {3U, kDataAddress, kDataAddress, 4U, UINT32_C(0xdeadbeef)},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& test : cases) {
    check((test.base + UINT32_C(3)) == kDataAddress + test.byte_offset,
          "SWL case base/imm(3) did not produce the intended effective "
          "address");
    check(((kDataAddress + test.byte_offset) & 3U) == test.byte_offset,
          "SWL case effective address did not carry the intended byte "
          "offset");
    check((kDataAddress + test.byte_offset) - test.byte_offset ==
              test.access_address,
          "SWL case access address was not the word containing the "
          "effective address");
    check(test.size == test.byte_offset + UINT32_C(1),
          "SWL case size did not match byte_offset + 1");
    const auto shift = (UINT32_C(3) - test.byte_offset) * UINT32_C(8);
    const std::uint32_t independent_shifted = kSourceValue >> shift;
    const std::uint32_t independent_stored =
        test.size == 1U ? independent_shifted & UINT32_C(0xff)
        : test.size == 2U ? independent_shifted & UINT32_C(0xffff)
        : test.size == 3U ? independent_shifted & UINT32_C(0xffffff)
                          : independent_shifted;
    check(independent_stored == test.expected_stored,
          "SWL case independent shift/mask derivation disagreed with the "
          "declared expectation");

    auto expected = likely_state(kPc, "general_main_swl_compiled");
    expected.write_gpr(4U, test.base);
    expected.write_gpr(9U, kSourceValue);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    expected_memory.words[test.access_address] = kOldMemoryValue;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "generated SWL interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);
    check(expected_memory.words[test.access_address] ==
              test.expected_stored,
          "independent SWL store derivation disagreed with the "
          "interpreter reference");

    auto compiled = likely_state(kPc, "general_main_swl_compiled");
    compiled.write_gpr(4U, test.base);
    compiled.write_gpr(9U, kSourceValue);
    TestMemory memory;
    memory.words[kPc] = kWord;
    memory.words[test.access_address] = kOldMemoryValue;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_swl_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U && memory.fetches == 1U &&
              memory.stores == 1U &&
              memory.last_store_address == test.access_address &&
              memory.last_store_size == test.size &&
              memory.last_store_value == test.expected_stored &&
              memory.words[test.access_address] == test.expected_stored &&
              memory.words == expected_memory.words &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SWL diverged from the interpreter");
  }
}

void generated_swr_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00005f00);
  constexpr std::uint32_t kWord = UINT32_C(0xb8890003);  // swr t1,3(a0)
  constexpr std::uint32_t kDataAddress = UINT32_C(0x00006300);
  constexpr std::uint32_t kOldMemoryValue = UINT32_C(0x55667788);
  constexpr std::uint32_t kSourceValue = UINT32_C(0xdeadbeef);

  struct Case final {
    std::uint32_t byte_offset;
    std::uint32_t base;
    std::uint32_t access_address;
    std::uint32_t size;
    std::uint32_t expected_stored;
  };
  // SWR accesses the unaligned effective address itself and transfers
  // 4 - byte_offset bytes taken unshifted (and therefore unmasked before
  // the store narrows it) from rt. The fixed instruction word is
  // swr t1,3(a0), so base = access_address - 3 places the effective
  // address (base + 3) at access_address.
  const std::array<Case, 4U> cases{{
      {0U, kDataAddress - 3U, kDataAddress, 4U, UINT32_C(0xdeadbeef)},
      {1U, kDataAddress - 2U, kDataAddress + 1U, 3U,
       UINT32_C(0x00adbeef)},
      {2U, kDataAddress - 1U, kDataAddress + 2U, 2U, UINT32_C(0x0000beef)},
      {3U, kDataAddress, kDataAddress + 3U, 1U, UINT32_C(0x000000ef)},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& test : cases) {
    check((test.base + UINT32_C(3)) == test.access_address,
          "SWR case base/imm(3) did not produce the intended access "
          "address");
    check((test.access_address & 3U) == test.byte_offset,
          "SWR case access address did not carry the intended byte "
          "offset");
    check(test.size == UINT32_C(4) - test.byte_offset,
          "SWR case access size did not match 4 - byte_offset");
    const std::uint32_t independent_stored =
        test.size == 1U ? kSourceValue & UINT32_C(0xff)
        : test.size == 2U ? kSourceValue & UINT32_C(0xffff)
        : test.size == 3U ? kSourceValue & UINT32_C(0xffffff)
                          : kSourceValue;
    check(independent_stored == test.expected_stored,
          "SWR case independent mask derivation disagreed with the "
          "declared expectation");

    auto expected = likely_state(kPc, "general_main_swr_compiled");
    expected.write_gpr(4U, test.base);
    expected.write_gpr(9U, kSourceValue);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    expected_memory.words[test.access_address] = kOldMemoryValue;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "generated SWR interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);
    check(expected_memory.words[test.access_address] ==
              test.expected_stored,
          "independent SWR store derivation disagreed with the "
          "interpreter reference");

    auto compiled = likely_state(kPc, "general_main_swr_compiled");
    compiled.write_gpr(4U, test.base);
    compiled.write_gpr(9U, kSourceValue);
    TestMemory memory;
    memory.words[kPc] = kWord;
    memory.words[test.access_address] = kOldMemoryValue;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_swr_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U && memory.fetches == 1U &&
              memory.stores == 1U &&
              memory.last_store_address == test.access_address &&
              memory.last_store_size == test.size &&
              memory.last_store_value == test.expected_stored &&
              memory.words[test.access_address] == test.expected_stored &&
              memory.words == expected_memory.words &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SWR diverged from the interpreter");
  }
}

void generated_cop1_memory_differential() {
  constexpr std::uint32_t kCoprocessor1Usable = UINT32_C(1) << 29U;
  constexpr std::uint32_t kBase = UINT32_C(0x2100);
  constexpr std::uint32_t kAccessAddress = kBase + 4U;
  // A signaling-NaN payload with the sign bit set: any host floating-point
  // round trip would quiet or renormalize it, so an exact match proves the
  // generated path moved an uninterpreted word.
  constexpr std::uint32_t kPayload = UINT32_C(0xff800001);
  constexpr std::uint32_t kOldMemoryValue = UINT32_C(0x11223344);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  {
    constexpr std::uint32_t kPc = UINT32_C(0x00006000);
    constexpr std::uint32_t kWord = UINT32_C(0xc4820004);
    auto expected = likely_state(kPc, "general_main_lwc1_compiled");
    expected.cop0.status |= kCoprocessor1Usable;
    expected.write_gpr(4U, kBase);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    expected_memory.words[kAccessAddress] = kPayload;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          "generated LWC1 interpreter reference did not retire");
    expected.retired_cycles += timing.cost(expected_step.instruction);
    check(expected.read_fpr(2U) == kPayload,
          "generated LWC1 reference did not land the raw payload in $f2");

    auto compiled = likely_state(kPc, "general_main_lwc1_compiled");
    compiled.cop0.status |= kCoprocessor1Usable;
    compiled.write_gpr(4U, kBase);
    TestMemory memory;
    memory.words[kPc] = kWord;
    memory.words[kAccessAddress] = kPayload;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_lwc1_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U && memory.fetches == 1U &&
              memory.stores == 0U && compiled.read_fpr(2U) == kPayload &&
              memory.words == expected_memory.words &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated LWC1 diverged from the interpreter");
  }

  {
    constexpr std::uint32_t kPc = UINT32_C(0x00006100);
    constexpr std::uint32_t kWord = UINT32_C(0xe4830004);
    auto expected = likely_state(kPc, "general_main_swc1_compiled");
    expected.cop0.status |= kCoprocessor1Usable;
    expected.write_gpr(4U, kBase);
    expected.write_fpr(3U, kPayload);
    TestMemory expected_memory;
    expected_memory.words[kPc] = kWord;
    expected_memory.words[kAccessAddress] = kOldMemoryValue;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired &&
              expected_memory.words[kAccessAddress] == kPayload,
          "generated SWC1 interpreter reference did not store the payload");
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = likely_state(kPc, "general_main_swc1_compiled");
    compiled.cop0.status |= kCoprocessor1Usable;
    compiled.write_gpr(4U, kBase);
    compiled.write_fpr(3U, kPayload);
    TestMemory memory;
    memory.words[kPc] = kWord;
    memory.words[kAccessAddress] = kOldMemoryValue;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_general_main_swc1_compiled(
              &runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U && memory.fetches == 1U &&
              memory.stores == 1U &&
              memory.last_store_address == kAccessAddress &&
              memory.last_store_size == 4U &&
              memory.last_store_value == kPayload &&
              memory.words == expected_memory.words &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          "generated SWC1 diverged from the interpreter");
  }
}

void generated_cop1_transport_differential() {
  constexpr std::uint32_t kCoprocessor1Usable = UINT32_C(1) << 29U;
  // A signaling-NaN payload with the sign bit set: any host floating-point
  // round trip would quiet or renormalize it, so an exact match proves each
  // generated path moved an uninterpreted word.
  constexpr std::uint32_t kPayload = UINT32_C(0xff800001);
  constexpr std::uint32_t kGprSeed = UINT32_C(0x13572468);
  constexpr std::uint32_t kFcr31Value = UINT32_C(0x0100000c);
  struct Case final {
    std::uint32_t pc;
    std::uint32_t word;
    const char* symbol;
    int (*entry)(PspCompiledRuntime*, PspCompiledExitV1*);
  };
  const Case cases[] = {
      {UINT32_C(0x00006200), UINT32_C(0x44021800),
       "general_main_mfc1_compiled",
       &psprecomp_generated_general_main_mfc1_compiled},
      {UINT32_C(0x00006300), UINT32_C(0x44822800),
       "general_main_mtc1_compiled",
       &psprecomp_generated_general_main_mtc1_compiled},
      {UINT32_C(0x00006400), UINT32_C(0x46001906),
       "general_main_movs_compiled",
       &psprecomp_generated_general_main_movs_compiled},
      {UINT32_C(0x00006500), UINT32_C(0x4442f800),
       "general_main_cfc1_compiled",
       &psprecomp_generated_general_main_cfc1_compiled},
  };
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& entry : cases) {
    const auto seed = [&](pcpu::CpuState& state) {
      state.cop0.status |= kCoprocessor1Usable;
      state.write_gpr(2U, kGprSeed);
      state.write_fpr(3U, kPayload);
      state.write_fpr(5U, UINT32_C(0xcafebabe));
      state.cop1.fcr31 = kFcr31Value;
    };

    auto expected = likely_state(entry.pc, entry.symbol);
    seed(expected);
    TestMemory expected_memory;
    expected_memory.words[entry.pc] = entry.word;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          std::string("generated COP1 transport reference did not retire: ") +
              entry.symbol);
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = likely_state(entry.pc, entry.symbol);
    seed(compiled);
    TestMemory memory;
    memory.words[entry.pc] = entry.word;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(entry.entry(&runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U && memory.fetches == 1U &&
              memory.stores == 0U &&
              memory.words == expected_memory.words &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          std::string("generated COP1 transport diverged from the "
                      "interpreter: ") +
              entry.symbol);
  }
}

void generated_scalar_and_cop0_differential() {
  struct Case final {
    std::uint32_t pc;
    std::uint32_t word;
    const char* symbol;
    int (*entry)(PspCompiledRuntime*, PspCompiledExitV1*);
  };
  const Case cases[] = {
      {UINT32_C(0x00006700), UINT32_C(0x00231fc2),
       "general_main_rotr_compiled",
       &psprecomp_generated_general_main_rotr_compiled},
      {UINT32_C(0x00006800), UINT32_C(0x7c0358e0),
       "general_main_wsbw_compiled",
       &psprecomp_generated_general_main_wsbw_compiled},
      {UINT32_C(0x00006900), UINT32_C(0x40026000),
       "general_main_cop0_read_compiled",
       &psprecomp_generated_general_main_cop0_read_compiled},
  };
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& entry : cases) {
    // An asymmetric value: a rotate or byte reversal that got the direction or
    // the shift complement wrong would still produce a plausible-looking word,
    // so the seed must distinguish every byte position.
    const auto seed = [](pcpu::CpuState& state) {
      state.write_gpr(3U, UINT32_C(0x12345678));
      state.write_gpr(11U, UINT32_C(0xdeadbeef));
      state.cop0.cause = UINT32_C(0x00000c00);
      state.cop0.epc = UINT32_C(0x08801234);
    };

    auto expected = likely_state(entry.pc, entry.symbol);
    seed(expected);
    TestMemory expected_memory;
    expected_memory.words[entry.pc] = entry.word;
    const auto expected_step = interpreter.step(expected, expected_memory);
    check(expected_step.status == pcpu::StepStatus::Retired,
          std::string("generated scalar/COP0 reference did not retire: ") +
              entry.symbol);
    expected.retired_cycles += timing.cost(expected_step.instruction);

    auto compiled = likely_state(entry.pc, entry.symbol);
    seed(compiled);
    TestMemory memory;
    memory.words[entry.pc] = entry.word;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    const auto result = entry.entry(&runtime, &output);
    check(result != 0,
          std::string("generated scalar/COP0 block did not complete: ") +
              entry.symbol + " reason " + std::to_string(output.reason));
    check(output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U && memory.fetches == 1U &&
              memory.loads == 0U && memory.stores == 0U,
          std::string("generated scalar/COP0 block miscounted: ") +
              entry.symbol);
    check(memory.words == expected_memory.words &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          std::string("generated scalar/COP0 block diverged from the "
                      "interpreter: ") +
              entry.symbol);
  }
}

void generated_sync_differential() {
  constexpr std::uint32_t kPc = UINT32_C(0x00006600);
  constexpr std::uint32_t kAddiu = UINT32_C(0x24020007);
  constexpr std::uint32_t kSync = UINT32_C(0x0000000f);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  auto expected = likely_state(kPc, "general_main_sync_compiled");
  TestMemory expected_memory;
  expected_memory.words[kPc] = kAddiu;
  expected_memory.words[kPc + 4U] = kSync;
  for (const auto word : {kAddiu, kSync}) {
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          std::string("generated SYNC block reference did not retire word ") +
              std::to_string(word));
    expected.retired_cycles += timing.cost(step.instruction);
  }

  auto compiled = likely_state(kPc, "general_main_sync_compiled");
  TestMemory memory;
  memory.words[kPc] = kAddiu;
  memory.words[kPc + 4U] = kSync;
  PspCompiledRuntime runtime(compiled, memory, timing, 2U);
  PspCompiledExitV1 output{};
  const auto result =
      psprecomp_generated_general_main_sync_compiled(&runtime, &output);
  check(result != 0,
        std::string("generated SYNC block did not complete: reason ") +
            std::to_string(output.reason));
  check(output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
            output.retired_instructions == 2U && memory.fetches == 2U &&
            memory.dispatch_barriers == 1U && memory.stores == 0U,
        "generated SYNC block did not retire both words behind one barrier");
  // The barrier terminal resumes at the instruction after the SYNC.
  check(output.pc == kPc + 8U && output.next_pc == kPc + 12U,
        "generated SYNC block did not report the pc+4 fallthrough resume");
  check(memory.words == expected_memory.words &&
            pcpu::same_cpu_state(compiled, expected) &&
            runtime.quiescent_for_handoff(),
        "generated SYNC block diverged from the interpreter");
}

void generated_ins_differential() {
  struct Case final {
    std::uint32_t pc;
    std::uint32_t word;
    const char* symbol;
    GeneratedBlock generated;
    std::uint8_t rs;
    std::uint8_t rt;
    std::uint32_t left;
    std::uint32_t right;
    std::uint32_t expected;
    const char* label;
  };
  // Each case bakes a different msb/lsb (and, for the same-register case, a
  // different rs/rt pairing) directly into the instruction word, so unlike
  // EXT's single fixed encoding these five cases require five distinct
  // compiled blocks. Expected values are derived independently from the
  // spec (mask = ((size == 32) ? 0xffffffff : (1 << size) - 1) << lsb;
  // rt' = (rt & ~mask) | ((rs << lsb) & mask)), not copied from the
  // interpreter, and are cross-checked against the interpreter's actual
  // result below.
  const std::array<Case, 5U> cases{{
      // rs=t0(8), rt=t1(9), msb=11, lsb=4, size=8, mask=0x00000ff0.
      // A narrow field at a non-zero lsb: both the shift and both masks
      // matter. A wrong shift amount misplaces the 8-bit field entirely; a
      // wrong mask leaks bits of 0x12345678 outside [4,11] into rt or fails
      // to clear rt's prior bits in that range; swapping rs/rt would merge
      // 0x89abcdef's low bits into t1 instead of 0x12345678's, giving a
      // different field value since the two seeds disagree in bits [0,8).
      {UINT32_C(0x00006400), UINT32_C(0x7d095904),
       "general_main_ins_compiled",
       psprecomp_generated_general_main_ins_compiled, 8U, 9U,
       UINT32_C(0x12345678), UINT32_C(0x89abcdef), UINT32_C(0x89abc78f),
       "narrow field at non-zero lsb"},
      // rs=t2(10), rt=t3(11), msb=31, lsb=0, size=32, mask=0xffffffff.
      // Exercises the `size == 32` guard against a `1u << 32` UB shift; the
      // result must be exactly the source, so a mask computed as
      // (1 << 32) - 1 (undefined, frequently evaluating to 0 on this
      // toolchain) would leave rt entirely unchanged (0x11111111) instead
      // of 0xdeadbeef, and a swapped rs/rt would produce 0x11111111 too.
      {UINT32_C(0x00006500), UINT32_C(0x7d4bf804),
       "general_main_ins_full_compiled",
       psprecomp_generated_general_main_ins_full_compiled, 10U, 11U,
       UINT32_C(0xdeadbeef), UINT32_C(0x11111111), UINT32_C(0xdeadbeef),
       "full-width 32-bit field"},
      // rs=t4(12), rt=t5(13), msb=20, lsb=20, size=1, mask=0x00100000.
      // A single-bit field: only bit 0 of rs (here 1) determines the
      // written bit. A wrong shift amount writes some other bit of rt
      // instead of bit 20, leaving bit 20 at its preserved value of 0 and
      // producing 0xffefffff instead of 0xffffffff; a wrong mask (e.g. one
      // bit too wide) also touches bit 19 or 21, corrupting an otherwise
      // all-ones neighbor that would stay ambiguous, so this case pins bit
      // 20 exactly via the independently derived expectation.
      {UINT32_C(0x00006600), UINT32_C(0x7d8da504),
       "general_main_ins_single_bit_compiled",
       psprecomp_generated_general_main_ins_single_bit_compiled, 12U, 13U,
       UINT32_C(0x00000001), UINT32_C(0xffefffff), UINT32_C(0xffffffff),
       "single-bit field"},
      // rs=t6(14), rt=t6(14): the destination is also the source. Both
      // reads (of rs and of rt) happen before the write, so this is
      // well-defined and reads the same pre-write value twice; the
      // computation is otherwise identical to the narrow non-zero-lsb
      // case, just with rs and rt aliased to one register.
      {UINT32_C(0x00006700), UINT32_C(0x7dce7a04),
       "general_main_ins_same_reg_compiled",
       psprecomp_generated_general_main_ins_same_reg_compiled, 14U, 14U,
       UINT32_C(0x89abcdef), UINT32_C(0x89abcdef), UINT32_C(0x89abefef),
       "rs == rt"},
      // rs=t7(15), rt=s0(16), msb=3, lsb=0, size=4, mask=0x0000000f.
      // The source (0xffffffff) has bits far above the 4-bit field width;
      // if the emitted code ORed in the shifted source without ANDing it
      // against the mask, every one-bit of the source above the field
      // would leak into rt, producing 0xffffffff instead of the correctly
      // masked 0x89abcdef. This proves the mask is applied to the shifted
      // source, not just the shift.
      {UINT32_C(0x00006800), UINT32_C(0x7df01804),
       "general_main_ins_mask_discard_compiled",
       psprecomp_generated_general_main_ins_mask_discard_compiled, 15U, 16U,
       UINT32_C(0xffffffff), UINT32_C(0x89abcde0), UINT32_C(0x89abcdef),
       "source bits above field width"},
  }};
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  for (const auto& test : cases) {
    auto expected = likely_state(test.pc, test.symbol);
    expected.write_gpr(test.rs, test.left);
    expected.write_gpr(test.rt, test.right);
    TestMemory expected_memory;
    expected_memory.words[test.pc] = test.word;
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          std::string(test.label) +
              " INS interpreter reference did not retire");
    expected.retired_cycles += timing.cost(step.instruction);
    check(expected.read_gpr(test.rt) == test.expected,
          std::string(test.label) +
              " independent INS derivation disagreed with the interpreter "
              "reference");

    auto compiled = likely_state(test.pc, test.symbol);
    compiled.write_gpr(test.rs, test.left);
    compiled.write_gpr(test.rt, test.right);
    TestMemory memory;
    memory.words[test.pc] = test.word;
    PspCompiledRuntime runtime(compiled, memory, timing, 1U);
    PspCompiledExitV1 output{};
    check(test.generated(&runtime, &output) != 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 1U && memory.fetches == 1U &&
              compiled.read_gpr(test.rt) == test.expected &&
              pcpu::same_cpu_state(compiled, expected) &&
              runtime.quiescent_for_handoff(),
          std::string(test.label) +
              " generated INS diverged from the interpreter");
  }
}

}  // namespace

int main() {
  generated_likely_branch_differential();
  generated_shared_entry_differential();
  generated_lui_delay_differential();
  generated_sll_differential();
  generated_sltu_differential();
  generated_slti_differential();
  generated_sltiu_differential();
  generated_andi_differential();
  generated_ori_differential();
  generated_and_differential();
  generated_lbu_delay_differential();
  generated_xor_differential();
  generated_lhu_delay_differential();
  generated_conditional_move_differential();
  generated_slt_differential();
  generated_sh_differential();
  generated_minmax_differential();
  generated_signed_likely_branch_differential();
  generated_sra_differential();
  generated_sb_delay_differential();
  generated_sllv_differential();
  generated_bltz_differential();
  generated_or_differential();
  generated_likely_lw_differential();
  generated_ext_differential();
  generated_seb_differential();
  generated_nor_differential();
  generated_srl_differential();
  generated_lh_differential();
  generated_signed_branch_differential();
  generated_sw_delay_differential();
  generated_lbu_differential();
  generated_lb_differential();
  generated_subu_differential();
  generated_lw_delay_differential();
  generated_lwl_differential();
  generated_lwr_differential();
  generated_swl_differential();
  generated_swr_differential();
  generated_cop1_memory_differential();
  generated_cop1_transport_differential();
  generated_sync_differential();
  generated_scalar_and_cop0_differential();
  generated_ins_differential();
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;
  auto expected = initial_state();
  auto expected_memory = initial_memory();
  for (std::size_t index = 0; index < kWords.size(); ++index) {
    const auto step = interpreter.step(expected, expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "interpreter reference did not retire the mixed block");
    expected.retired_cycles += timing.cost(step.instruction);
  }

  auto compiled = initial_state();
  auto compiled_memory = initial_memory();
  PspCompiledRuntime runtime(compiled, compiled_memory, timing, kWords.size());
  PspCompiledExitV1 output{};
  check(psprecomp_generated_general_main_mixed_compiled(&runtime, &output) != 0,
        "generated general Main block did not complete");
  check(runtime.quiescent_for_handoff(),
        "generated general Main block retained runtime authority");
  check(pcpu::same_cpu_state(compiled, expected),
        "generated general Main block diverged from the interpreter");
  check(compiled_memory.words == expected_memory.words &&
            compiled_memory.words[kDataAddress] == UINT32_C(0x00001234),
        "generated general Main block diverged in scalar memory");
  check(compiled_memory.fetches == kWords.size() &&
            compiled_memory.loads == 1U && compiled_memory.stores == 1U &&
            output.retired_instructions == kWords.size() &&
            compiled.pc == UINT32_C(0x00001024) &&
            compiled.next_pc == UINT32_C(0x00001028) &&
            !compiled.in_delay_slot &&
            compiled.read_gpr(10U) == UINT32_C(0x00001234) &&
            compiled.read_gpr(11U) == UINT32_C(0x00002468) &&
            compiled.read_gpr(12U) == 7U,
        "generated general Main block lost exact retire/control state");

  auto split_expected = initial_state();
  auto split_expected_memory = initial_memory();
  for (std::size_t index = 0; index + 1U < kWords.size(); ++index) {
    const auto step = interpreter.step(split_expected, split_expected_memory);
    check(step.status == pcpu::StepStatus::Retired,
          "split interpreter reference did not reach the delay frontier");
    split_expected.retired_cycles += timing.cost(step.instruction);
  }
  auto split = initial_state();
  auto split_memory = initial_memory();
  PspCompiledRuntime split_runtime(split, split_memory, timing,
                                   kWords.size() - 1U);
  PspCompiledExitV1 split_output{};
  check(psprecomp_generated_general_main_mixed_compiled(
            &split_runtime, &split_output) == 0,
        "exact budget unexpectedly executed the general-block delay");
  check(split_output.reason ==
            PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
            split_output.retired_instructions == kWords.size() - 1U &&
            split_runtime.quiescent_for_handoff() &&
            pcpu::same_cpu_state(split, split_expected) &&
            split_memory.words == split_expected_memory.words &&
            split.pc == UINT32_C(0x0000101c) &&
            split.next_pc == UINT32_C(0x00001024) &&
            split.in_delay_slot &&
            split.delay_slot_owner_pc == UINT32_C(0x00001018),
        "general block lost its exact control-to-delay budget frontier");
  const auto resumed = interpreter.step(split, split_memory);
  check(resumed.status == pcpu::StepStatus::Retired,
        "interpreter could not resume the generated delay frontier");
  split.retired_cycles += timing.cost(resumed.instruction);
  check(pcpu::same_cpu_state(split, expected) &&
            split_memory.words == expected_memory.words,
        "interpreter resumption from the generated delay diverged");

  auto dispatched = initial_state();
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  auto dispatched_memory = initial_memory();
  pdispatch::CompiledBlockRegistry registry({registered_artifact()});
  GeneratedProgram program;
  pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);
  pcpu::CooperativeScheduler scheduler;
  const auto summary = dispatcher.run(
      dispatched, media_engine, dispatched_memory, interpreter, scheduler,
      kWords.size(), timing);
  check(summary.reason ==
                pdispatch::CompiledDispatchStopReason::InstructionBudget &&
            summary.instructions == kWords.size() &&
            summary.implementation_id == 901U &&
            program.calls == 1U && program.last_id == 901U &&
            pcpu::same_cpu_state(dispatched, expected) &&
            dispatched_memory.words == expected_memory.words,
        "registered generated general block diverged through the dispatcher");
  std::cout << "general compiled block differential passed\n";
  return 0;
}
