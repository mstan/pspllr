#include "checkpoint.hpp"
#include "compiled_dispatcher.hpp"
#include "compiled_program.hpp"
#include "machine_memory.hpp"
#include "sha256.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

extern "C" const PspCompiledProgramManifestV1
    psprecomp_generated_fixture_manifest;
extern "C" std::uint32_t psprecomp_generated_fixture_invoke(
    std::uint32_t implementation_id, PspCompiledRuntime* runtime,
    PspCompiledExitV1* exit, int* generated_result);

namespace {

namespace pcosim = psprecomp::cosim;
namespace pcrypto = psprecomp::crypto;
namespace pcpu = psprecomp::cpu;
namespace pdispatch = psprecomp::dispatch;
namespace pmachine = psprecomp::machine;
namespace pmemory = psprecomp::memory;

constexpr std::uint32_t kProgramAddress =
    pmemory::kMainRamPhysicalBase + 0x1000U;
constexpr std::uint32_t kUncachedVramAddress =
    pmemory::kVramPhysicalBase | 0x40000000U;
constexpr std::uint32_t kCachedCode = 0x88004000U;
constexpr std::uint32_t kCachedData = 0x88008000U;

void require(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

constexpr std::uint32_t addiu(const std::uint8_t rt,
                              const std::uint8_t rs,
                              const std::int16_t immediate) {
  return UINT32_C(0x24000000) |
         (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t sw(const std::uint8_t rt, const std::uint8_t rs,
                           const std::int16_t immediate) {
  return UINT32_C(0xac000000) |
         (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t bne(const std::uint8_t rs, const std::uint8_t rt,
                            const std::int16_t immediate) {
  return UINT32_C(0x14000000) |
         (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

void append_word(std::vector<std::uint8_t>& bytes,
                 const std::uint32_t word) {
  for (std::uint32_t shift = 0U; shift < 32U; shift += 8U) {
    bytes.push_back(static_cast<std::uint8_t>(word >> shift));
  }
}

std::vector<std::uint8_t> framebuffer_program() {
  std::vector<std::uint8_t> bytes;
  for (const auto word :
       {sw(9U, 8U, 0), addiu(8U, 8U, 4), addiu(9U, 9U, 0x0101),
        addiu(10U, 10U, -1), bne(10U, 0U, -5), 0U}) {
    append_word(bytes, word);
  }
  return bytes;
}

pcpu::CpuState framebuffer_state(const std::uint32_t pixels) {
  pcpu::CpuState state(pcpu::CoreId::Main, kProgramAddress);
  state.write_gpr(8U, kUncachedVramAddress);
  state.write_gpr(9U, UINT32_C(0xff000000));
  state.write_gpr(10U, pixels);
  return state;
}

void install_framebuffer_program(pmemory::MachineMemory& memory) {
  pcpu::MemoryFault fault;
  require(memory.device_write_bytes(kProgramAddress, framebuffer_program(),
                                    fault),
          fault.message);
}

class GeneratedAdapter final : public pdispatch::CompiledProgramAdapter {
 public:
  const PspCompiledProgramManifestV1* manifest() const noexcept override {
    return &psprecomp_generated_fixture_manifest;
  }

  pdispatch::CompiledInvocationResult invoke(
      const pdispatch::CompiledImplementationId implementation_id,
      PspCompiledRuntime& runtime,
      PspCompiledExitV1& output) noexcept override {
    int generated_result = 0;
    const auto status = psprecomp_generated_fixture_invoke(
        implementation_id, &runtime, &output, &generated_result);
    return {static_cast<PspCompiledInvokeStatus>(status), generated_result};
  }
};

struct EnginePair final {
  explicit EnginePair(const std::uint32_t pixels)
      : profile(pmachine::MachineProfile::locked_01g_661(0U)),
        interpreted_memory(profile),
        compiled_memory(profile),
        interpreted(framebuffer_state(pixels)),
        compiled(framebuffer_state(pixels)),
        registry(pdispatch::import_compiled_program_manifest(
            psprecomp_generated_fixture_manifest)),
        dispatcher(registry, adapter) {
    install_framebuffer_program(interpreted_memory);
    install_framebuffer_program(compiled_memory);
    interpreted_me.runnable = false;
    compiled_me.runnable = false;
  }

  pmachine::MachineProfile profile;
  pmemory::MachineMemory interpreted_memory;
  pmemory::MachineMemory compiled_memory;
  pcpu::CpuState interpreted;
  pcpu::CpuState compiled;
  pcpu::CpuState interpreted_me{pcpu::CoreId::MediaEngine};
  pcpu::CpuState compiled_me{pcpu::CoreId::MediaEngine};
  pdispatch::CompiledBlockRegistry registry;
  GeneratedAdapter adapter;
  pdispatch::SingleMainCompiledDispatcher dispatcher;
  pcpu::CooperativeScheduler interpreted_scheduler;
  pcpu::CooperativeScheduler compiled_scheduler;
};

void run_pair(EnginePair& pair, const std::size_t budget) {
  const pcpu::Interpreter interpreter;
  const pcpu::InstructionTiming timing;
  const auto interpreted = pair.interpreted_scheduler.run(
      pair.interpreted, pair.interpreted_me, pair.interpreted_memory,
      interpreter, budget, timing);
  const auto compiled = pair.dispatcher.run(
      pair.compiled, pair.compiled_me, pair.compiled_memory, interpreter,
      pair.compiled_scheduler, budget, timing);
  require(interpreted.reason == pcpu::StopReason::InstructionBudget &&
              interpreted.instructions == budget &&
              compiled.reason ==
                  pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              compiled.instructions == budget &&
              interpreted.cycle == compiled.cycle,
          "engines did not reach the same exact cycle frontier");
}

void sha256_known_vectors_and_chunking() {
  const std::vector<std::uint8_t> empty;
  const std::vector<std::uint8_t> abc{'a', 'b', 'c'};
  require(pcrypto::sha256(empty).lower_hex() ==
              "e3b0c44298fc1c149afbf4c8996fb924"
              "27ae41e4649b934ca495991b7852b855",
          "SHA-256 empty vector changed");
  require(pcrypto::sha256(abc).lower_hex() ==
              "ba7816bf8f01cfea414140de5dae2223"
              "b00361a396177a9cb410ff61f20015ad",
          "SHA-256 abc vector changed");
  pcrypto::Sha256 chunked;
  chunked.update(abc.data(), 1U);
  chunked.update(abc.data() + 1U, 2U);
  require(chunked.finish() == pcrypto::sha256(abc) &&
              chunked.finish() == chunked.finish(),
          "streaming SHA-256 is not stable or chunk-independent");

  const std::array<std::pair<std::size_t, const char*>, 5> boundaries{{
      {55U, "463eb28e72f82e0a96c0a4cc53690c571281131f672aa229e0d45ae59b598b59"},
      {56U, "da2ae4d6b36748f2a318f23e7ab1dfdf45acdc9d049bd80e59de82a60895f562"},
      {63U, "29af2686fd53374a36b0846694cc342177e428d1647515f078784d69cdb9e488"},
      {64U, "fdeab9acf3710362bd2658cdc9a29e8f9c757fcf9811603a8c447cd1d9151108"},
      {65U, "4bfd2c8b6f1eec7a2afeb48b934ee4b2694182027e6d0fc075074f2fabb31781"},
  }};
  for (const auto& boundary : boundaries) {
    std::vector<std::uint8_t> bytes(boundary.first);
    for (std::size_t index = 0U; index < bytes.size(); ++index) {
      bytes[index] = static_cast<std::uint8_t>(index);
    }
    require(pcrypto::sha256(bytes).lower_hex() == boundary.second,
            "SHA-256 padding-boundary vector changed");
  }
}

void known_equal_and_register_injection_gate() {
  EnginePair pair(4U);
  run_pair(pair, 24U);
  auto interpreted = pcosim::make_checkpoint(
      0U, pair.interpreted.retired_cycles, pair.interpreted,
      pair.interpreted_me, pair.interpreted_memory);
  auto compiled = pcosim::make_checkpoint(
      0U, pair.compiled.retired_cycles, pair.compiled, pair.compiled_me,
      pair.compiled_memory);

  pcosim::Protocol equal_protocol;
  require(equal_protocol.submit(pcosim::Engine::Interpreter, interpreted)
              .waiting(),
          "interpreter half-checkpoint was not pending");
  require(equal_protocol.submit(pcosim::Engine::Compiled, compiled).equal() &&
              !equal_protocol.failed() &&
              equal_protocol.next_sequence() == 1U,
          "known-equal generated framebuffer checkpoint diverged");

  compiled.main.gpr[7] ^= 1U;
  pcosim::Protocol injected_protocol;
  static_cast<void>(injected_protocol.submit(pcosim::Engine::Interpreter,
                                             std::move(interpreted)));
  const auto difference = injected_protocol.submit(
      pcosim::Engine::Compiled, std::move(compiled));
  require(difference.kind == pcosim::DifferenceKind::CpuField &&
              difference.field == "main.gpr[7]" &&
              injected_protocol.failed(),
          "register injection did not identify the exact CPU field");

  const auto profile = pmachine::MachineProfile::locked_01g_661(0U);
  pmemory::MachineMemory latch_left_memory(profile);
  pmemory::MachineMemory latch_right_memory(profile);
  pcpu::CpuState latch_left(pcpu::CoreId::Main);
  pcpu::CpuState latch_right(latch_left);
  pcpu::CpuState latch_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState latch_right_me(latch_left_me);
  latch_right.interrupt_control_valid = true;
  pcosim::Protocol latch_protocol;
  static_cast<void>(latch_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, latch_left, latch_left_me,
                              latch_left_memory)));
  const auto latch_difference = latch_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, latch_right, latch_right_me,
                              latch_right_memory));
  require(latch_difference.kind == pcosim::DifferenceKind::CpuField &&
              latch_difference.field == "main.interrupt_control_valid",
          "interrupt-control mismatch was absent from checkpoint reports");

  pcosim::Protocol config_protocol;
  pcpu::CpuState config_left(pcpu::CoreId::Main);
  pcpu::CpuState config_right(config_left);
  pcpu::CpuState config_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState config_right_me(config_left_me);
  config_right.cop0.config_valid = true;
  static_cast<void>(config_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, config_left, config_left_me,
                              latch_left_memory)));
  const auto config_difference = config_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, config_right, config_right_me,
                              latch_right_memory));
  require(config_difference.kind == pcosim::DifferenceKind::CpuField &&
              config_difference.field == "main.cop0.config_valid",
          "Config seed validity mismatch was absent from checkpoint reports");

  pcosim::Protocol register24_protocol;
  pcpu::CpuState register24_left(pcpu::CoreId::Main);
  pcpu::CpuState register24_right(register24_left);
  pcpu::CpuState register24_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState register24_right_me(register24_left_me);
  register24_right.cop0.register24_valid = true;
  static_cast<void>(register24_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, register24_left,
                              register24_left_me, latch_left_memory)));
  const auto register24_difference = register24_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, register24_right,
                              register24_right_me, latch_right_memory));
  require(register24_difference.kind == pcosim::DifferenceKind::CpuField &&
              register24_difference.field ==
                  "main.cop0.register24_valid",
          "CP0 register 24 seed validity mismatch was absent from "
          "checkpoint reports");

  pcosim::Protocol register24_value_protocol;
  register24_left.cop0.register24 = 0xec400000U;
  register24_left.cop0.register24_valid = true;
  register24_right.cop0.register24 = 0xec400001U;
  register24_right.cop0.register24_valid = true;
  static_cast<void>(register24_value_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, register24_left,
                              register24_left_me, latch_left_memory)));
  const auto register24_value_difference = register24_value_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, register24_right,
                              register24_right_me, latch_right_memory));
  require(register24_value_difference.kind ==
                  pcosim::DifferenceKind::CpuField &&
              register24_value_difference.field == "main.cop0.register24",
          "CP0 register 24 value mismatch was absent from checkpoint "
          "reports");

  pcosim::Protocol exception_base_valid_protocol;
  pcpu::CpuState exception_base_valid_left(pcpu::CoreId::Main);
  pcpu::CpuState exception_base_valid_right(exception_base_valid_left);
  pcpu::CpuState exception_base_valid_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState exception_base_valid_right_me(exception_base_valid_left_me);
  exception_base_valid_right.cop0.exception_base_valid = true;
  static_cast<void>(exception_base_valid_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, exception_base_valid_left,
                              exception_base_valid_left_me, latch_left_memory)));
  const auto exception_base_valid_difference =
      exception_base_valid_protocol.submit(
          pcosim::Engine::Compiled,
          pcosim::make_checkpoint(0U, 0U, exception_base_valid_right,
                                  exception_base_valid_right_me,
                                  latch_right_memory));
  require(exception_base_valid_difference.kind ==
                  pcosim::DifferenceKind::CpuField &&
              exception_base_valid_difference.field ==
                  "main.cop0.exception_base_valid",
          "Exception base validity mismatch was absent from checkpoint reports");

  pcosim::Protocol exception_profile_protocol;
  pcpu::CpuState exception_profile_left(pcpu::CoreId::Main);
  pcpu::CpuState exception_profile_right(exception_profile_left);
  pcpu::CpuState exception_profile_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState exception_profile_right_me(exception_profile_left_me);
  exception_profile_right.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  static_cast<void>(exception_profile_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, exception_profile_left,
                              exception_profile_left_me, latch_left_memory)));
  const auto exception_profile_difference = exception_profile_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, exception_profile_right,
                              exception_profile_right_me, latch_right_memory));
  require(exception_profile_difference.kind ==
                  pcosim::DifferenceKind::CpuField &&
              exception_profile_difference.field ==
                  "main.cop0.exception_control_profile",
          "Exception control profile mismatch was absent from checkpoint reports");

  pcosim::Protocol control9_protocol;
  pcpu::CpuState control9_left(pcpu::CoreId::Main);
  pcpu::CpuState control9_right(control9_left);
  pcpu::CpuState control9_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState control9_right_me(control9_left_me);
  control9_right.cop0.control9_valid = true;
  static_cast<void>(control9_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, control9_left, control9_left_me,
                              latch_left_memory)));
  const auto control9_difference = control9_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, control9_right, control9_right_me,
                              latch_right_memory));
  require(control9_difference.kind == pcosim::DifferenceKind::CpuField &&
              control9_difference.field == "main.cop0.control9_valid",
          "ExceptionMan control9 validity mismatch was absent from checkpoint reports");

  pcosim::Protocol control8_protocol;
  pcpu::CpuState control8_left(pcpu::CoreId::Main);
  pcpu::CpuState control8_right(control8_left);
  pcpu::CpuState control8_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState control8_right_me(control8_left_me);
  control8_right.cop0.control8_valid = true;
  static_cast<void>(control8_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, control8_left, control8_left_me,
                              latch_left_memory)));
  const auto control8_difference = control8_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, control8_right, control8_right_me,
                              latch_right_memory));
  require(control8_difference.kind == pcosim::DifferenceKind::CpuField &&
              control8_difference.field == "main.cop0.control8_valid",
          "Exception-table control8 validity mismatch was absent from checkpoint reports");

  pcosim::Protocol control18_protocol;
  pcpu::CpuState control18_left(pcpu::CoreId::Main);
  pcpu::CpuState control18_right(control18_left);
  pcpu::CpuState control18_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState control18_right_me(control18_left_me);
  control18_left.cop0.control18 = 0x88022c48U;
  control18_left.cop0.control18_valid = true;
  control18_right.cop0.control18 = 0x88022c4cU;
  control18_right.cop0.control18_valid = true;
  static_cast<void>(control18_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, control18_left, control18_left_me,
                              latch_left_memory)));
  const auto control18_difference = control18_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, control18_right, control18_right_me,
                              latch_right_memory));
  require(control18_difference.kind == pcosim::DifferenceKind::CpuField &&
              control18_difference.field == "main.cop0.control18",
          "ExceptionMan control18 value mismatch was absent from checkpoint reports");

  pcosim::Protocol control25_protocol;
  pcpu::CpuState control25_left(pcpu::CoreId::Main);
  pcpu::CpuState control25_right(control25_left);
  pcpu::CpuState control25_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState control25_right_me(control25_left_me);
  control25_right.cop0.control25_valid = true;
  static_cast<void>(control25_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, control25_left, control25_left_me,
                              latch_left_memory)));
  const auto control25_difference = control25_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, control25_right, control25_right_me,
                              latch_right_memory));
  require(control25_difference.kind == pcosim::DifferenceKind::CpuField &&
              control25_difference.field == "main.cop0.control25_valid",
          "ExceptionMan control25 validity mismatch was absent from checkpoint reports");

  pcosim::Protocol interrupt_profile_protocol;
  pcpu::CpuState interrupt_profile_left(pcpu::CoreId::Main);
  pcpu::CpuState interrupt_profile_right(interrupt_profile_left);
  pcpu::CpuState interrupt_profile_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState interrupt_profile_right_me(interrupt_profile_left_me);
  interrupt_profile_right.cop0.interrupt_control_profile =
      pcpu::Cop0InterruptControlProfile::InterruptManInit;
  static_cast<void>(interrupt_profile_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, interrupt_profile_left,
                              interrupt_profile_left_me, latch_left_memory)));
  const auto interrupt_profile_difference = interrupt_profile_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, interrupt_profile_right,
                              interrupt_profile_right_me, latch_right_memory));
  require(interrupt_profile_difference.kind ==
                  pcosim::DifferenceKind::CpuField &&
              interrupt_profile_difference.field ==
                  "main.cop0.interrupt_control_profile",
          "InterruptMan control profile mismatch was absent from checkpoint reports");

  pcosim::Protocol status_profile_protocol;
  pcpu::CpuState status_profile_left(pcpu::CoreId::Main);
  pcpu::CpuState status_profile_right(status_profile_left);
  pcpu::CpuState status_profile_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState status_profile_right_me(status_profile_left_me);
  status_profile_right.cop0.status_profile =
      pcpu::Cop0StatusProfile::InterruptManImInit;
  static_cast<void>(status_profile_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, status_profile_left,
                              status_profile_left_me, latch_left_memory)));
  const auto status_profile_difference = status_profile_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, status_profile_right,
                              status_profile_right_me, latch_right_memory));
  require(status_profile_difference.kind ==
                  pcosim::DifferenceKind::CpuField &&
              status_profile_difference.field ==
                  "main.cop0.status_profile",
          "Status IM profile mismatch was absent from checkpoint reports");

  pcosim::Protocol latch_profile_protocol;
  pcpu::CpuState latch_profile_left(pcpu::CoreId::Main);
  pcpu::CpuState latch_profile_right(latch_profile_left);
  pcpu::CpuState latch_profile_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState latch_profile_right_me(latch_profile_left_me);
  latch_profile_right.cop0.interrupt_latch_profile =
      pcpu::Cop0InterruptLatchProfile::StatusIeIsLatch;
  static_cast<void>(latch_profile_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, latch_profile_left,
                              latch_profile_left_me, latch_left_memory)));
  const auto latch_profile_difference = latch_profile_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, latch_profile_right,
                              latch_profile_right_me, latch_right_memory));
  require(latch_profile_difference.kind ==
                  pcosim::DifferenceKind::CpuField &&
              latch_profile_difference.field ==
                  "main.cop0.interrupt_latch_profile",
          "MTIC/Status.IE latch profile mismatch was absent from checkpoint reports");

  const auto expect_count_compare_difference = [&](const auto& mutate,
                                                  const char* field,
                                                  const char* message) {
    pcosim::Protocol protocol;
    pcpu::CpuState left(pcpu::CoreId::Main);
    pcpu::CpuState right(left);
    pcpu::CpuState left_me(pcpu::CoreId::MediaEngine);
    pcpu::CpuState right_me(left_me);
    mutate(right);
    static_cast<void>(protocol.submit(
        pcosim::Engine::Interpreter,
        pcosim::make_checkpoint(0U, 0U, left, left_me, latch_left_memory)));
    const auto difference = protocol.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 0U, right, right_me, latch_right_memory));
    require(difference.kind == pcosim::DifferenceKind::CpuField &&
                difference.field == field,
            message);
  };
  expect_count_compare_difference(
      [](auto& state) {
        state.cop0.count_compare_profile =
            pcpu::Cop0CountCompareProfile::InterruptManInit;
      },
      "main.cop0.count_compare_profile",
      "Count/Compare profile mismatch was absent from checkpoint reports");
  expect_count_compare_difference(
      [](auto& state) { state.cop0.count_epoch_valid = true; },
      "main.cop0.count_epoch_valid",
      "Count epoch validity mismatch was absent from checkpoint reports");
  expect_count_compare_difference(
      [](auto& state) { state.cop0.count_epoch_value = 1U; },
      "main.cop0.count_epoch_value",
      "Count epoch value mismatch was absent from checkpoint reports");
  expect_count_compare_difference(
      [](auto& state) { state.cop0.count_epoch_active_cycle = 1U; },
      "main.cop0.count_epoch_active_cycle",
      "Count epoch active-cycle mismatch was absent from checkpoint reports");
  expect_count_compare_difference(
      [](auto& state) { state.cop0.count_epoch_phase_numerator = 1U; },
      "main.cop0.count_epoch_phase_numerator",
      "Count epoch phase mismatch was absent from checkpoint reports");
  expect_count_compare_difference(
      [](auto& state) { state.cop0.compare_valid = true; },
      "main.cop0.compare_valid",
      "Compare validity mismatch was absent from checkpoint reports");
  expect_count_compare_difference(
      [](auto& state) { state.cop0.compare = 1U; },
      "main.cop0.compare",
      "Compare value mismatch was absent from checkpoint reports");
  expect_count_compare_difference(
      [](auto& state) { state.cop0.timer_pending_valid = true; },
      "main.cop0.timer_pending_valid",
      "timer pending validity mismatch was absent from checkpoint reports");
  expect_count_compare_difference(
      [](auto& state) { state.cop0.timer_pending = true; },
      "main.cop0.timer_pending",
      "timer pending value mismatch was absent from checkpoint reports");
  expect_count_compare_difference(
      [](auto& state) { state.cop0.timer_deadline_valid = true; },
      "main.cop0.timer_deadline_valid",
      "timer deadline validity mismatch was absent from checkpoint reports");
  expect_count_compare_difference(
      [](auto& state) { state.cop0.timer_deadline_active_cycle = 1U; },
      "main.cop0.timer_deadline_active_cycle",
      "timer deadline value mismatch was absent from checkpoint reports");

  pcosim::Protocol control12_protocol;
  pcpu::CpuState control12_left(pcpu::CoreId::Main);
  pcpu::CpuState control12_right(control12_left);
  pcpu::CpuState control12_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState control12_right_me(control12_left_me);
  control12_left.cop0.control12 = 0x8802a720U;
  control12_left.cop0.control12_valid = true;
  control12_right.cop0.control12 = 0x8802a724U;
  control12_right.cop0.control12_valid = true;
  static_cast<void>(control12_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, control12_left, control12_left_me,
                              latch_left_memory)));
  const auto control12_difference = control12_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, control12_right, control12_right_me,
                              latch_right_memory));
  require(control12_difference.kind == pcosim::DifferenceKind::CpuField &&
              control12_difference.field == "main.cop0.control12",
          "InterruptMan control12 value mismatch was absent from checkpoint reports");

  pcosim::Protocol control16_protocol;
  pcpu::CpuState control16_left(pcpu::CoreId::Main);
  pcpu::CpuState control16_right(control16_left);
  pcpu::CpuState control16_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState control16_right_me(control16_left_me);
  control16_left.cop0.control16 = 0x8804b7dcU;
  control16_left.cop0.control16_valid = true;
  control16_right.cop0.control16 = 0x8804b7e0U;
  control16_right.cop0.control16_valid = true;
  static_cast<void>(control16_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, control16_left, control16_left_me,
                              latch_left_memory)));
  const auto control16_difference = control16_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, control16_right, control16_right_me,
                              latch_right_memory));
  require(control16_difference.kind == pcosim::DifferenceKind::CpuField &&
              control16_difference.field == "main.cop0.control16",
          "InterruptMan control16 value mismatch was absent from checkpoint reports");

  pcosim::Protocol control14_protocol;
  pcpu::CpuState control14_left(pcpu::CoreId::Main);
  pcpu::CpuState control14_right(control14_left);
  pcpu::CpuState control14_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState control14_right_me(control14_left_me);
  control14_left.cop0.control14 = 0x88028400U;
  control14_left.cop0.control14_valid = true;
  control14_right.cop0.control14 = 0x88028404U;
  control14_right.cop0.control14_valid = true;
  static_cast<void>(control14_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, control14_left, control14_left_me,
                              latch_left_memory)));
  const auto control14_difference = control14_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, control14_right, control14_right_me,
                              latch_right_memory));
  require(control14_difference.kind == pcosim::DifferenceKind::CpuField &&
              control14_difference.field == "main.cop0.control14",
          "InterruptMan control14 value mismatch was absent from checkpoint reports");

  pcosim::Protocol control15_protocol;
  pcpu::CpuState control15_left(pcpu::CoreId::Main);
  pcpu::CpuState control15_right(control15_left);
  pcpu::CpuState control15_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState control15_right_me(control15_left_me);
  control15_right.cop0.control15_valid = true;
  static_cast<void>(control15_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, control15_left, control15_left_me,
                              latch_left_memory)));
  const auto control15_difference = control15_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, control15_right, control15_right_me,
                              latch_right_memory));
  require(control15_difference.kind == pcosim::DifferenceKind::CpuField &&
              control15_difference.field == "main.cop0.control15_valid",
          "InterruptMan control15 validity mismatch was absent from checkpoint reports");

  pcosim::Protocol tag_protocol;
  pcosim::Protocol active_count_valid_protocol;
  pcpu::CpuState active_count_left(pcpu::CoreId::Main);
  pcpu::CpuState active_count_right(active_count_left);
  pcpu::CpuState active_count_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState active_count_right_me(active_count_left_me);
  active_count_right.count_active_cycles_valid = true;
  active_count_right.count_active_cycles = 9U;
  pcpu::CountClock active_count_clock(pcpu::CountClockProfile{
      0U, 0U, 1U, 1U, "cosim-count-clock",
      "synthetic unit-test profile; no PSP timing admission"});
  static_cast<void>(active_count_valid_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, active_count_left,
                              active_count_left_me, latch_left_memory)));
  const auto active_count_valid_difference =
      active_count_valid_protocol.submit(
          pcosim::Engine::Compiled,
          pcosim::make_checkpoint(0U, 0U, active_count_right,
                                  active_count_right_me, latch_right_memory,
                                  &active_count_clock));
  require(active_count_valid_difference.kind ==
                  pcosim::DifferenceKind::CpuField &&
              active_count_valid_difference.field ==
                  "main.count_active_cycles_valid",
          "Main Count active-cycle validity mismatch was absent from "
          "checkpoint reports");

  pcosim::Protocol active_count_value_protocol;
  active_count_left.count_active_cycles_valid = true;
  active_count_right.count_active_cycles_valid = true;
  active_count_left.count_active_cycles = 8U;
  active_count_right.count_active_cycles = 9U;
  static_cast<void>(active_count_value_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, active_count_left,
                              active_count_left_me, latch_left_memory,
                              &active_count_clock)));
  const auto active_count_value_difference = active_count_value_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, active_count_right,
                              active_count_right_me, latch_right_memory,
                              &active_count_clock));
  require(active_count_value_difference.kind == pcosim::DifferenceKind::CpuField &&
              active_count_value_difference.field == "main.count_active_cycles",
          "Main Count active-cycle value mismatch was absent from checkpoint reports");

  pcosim::Protocol count_profile_protocol;
  pcpu::CountClock different_count_clock(pcpu::CountClockProfile{
      0U, 0U, 1U, 2U, "cosim-count-clock-different",
      "different synthetic unit-test profile; no PSP timing admission"});
  static_cast<void>(count_profile_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, active_count_left,
                              active_count_left_me, latch_left_memory,
                              &active_count_clock)));
  const auto count_profile_difference = count_profile_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, active_count_left,
                              active_count_left_me, latch_right_memory,
                              &different_count_clock));
  require(count_profile_difference.kind == pcosim::DifferenceKind::CpuField &&
              count_profile_difference.field == "count_clock_profile",
          "Count clock profile identity mismatch was absent from checkpoint reports");

  bool rejected_missing_count_profile = false;
  try {
    static_cast<void>(pcosim::make_checkpoint(
        0U, 0U, active_count_left, active_count_left_me, latch_left_memory));
  } catch (const std::invalid_argument&) {
    rejected_missing_count_profile = true;
  }
  require(rejected_missing_count_profile,
          "bound Main Count state checkpoint did not require a Count profile");

  pcosim::Checkpoint manual_missing_profile;
  manual_missing_profile.main.count_active_cycles_valid = true;
  pcosim::Protocol manual_missing_profile_protocol;
  const auto manual_missing_profile_difference =
      manual_missing_profile_protocol.submit(pcosim::Engine::Interpreter,
                                             manual_missing_profile);
  require(manual_missing_profile_difference.kind ==
                  pcosim::DifferenceKind::Protocol &&
              manual_missing_profile_protocol.failed(),
          "manually constructed bound Count checkpoint bypassed profile validation");

  pcosim::Checkpoint manual_me_active;
  manual_me_active.media_engine.count_active_cycles_valid = true;
  pcosim::Protocol manual_me_active_protocol;
  const auto manual_me_active_difference = manual_me_active_protocol.submit(
      pcosim::Engine::Interpreter, manual_me_active);
  require(manual_me_active_difference.kind == pcosim::DifferenceKind::Protocol &&
              manual_me_active_protocol.failed(),
          "manually constructed ME active Count checkpoint was accepted");

  pcosim::Checkpoint manual_invalid_profile;
  manual_invalid_profile.main.count_active_cycles_valid = true;
  manual_invalid_profile.count_clock_profile = pcpu::CountClockProfile{
      0U, 0U, 0U, 1U, "manual-invalid-count-clock",
      "synthetic invalid protocol profile"};
  pcosim::Protocol manual_invalid_profile_protocol;
  const auto manual_invalid_profile_difference =
      manual_invalid_profile_protocol.submit(pcosim::Engine::Interpreter,
                                             manual_invalid_profile);
  require(manual_invalid_profile_difference.kind ==
                  pcosim::DifferenceKind::Protocol &&
              manual_invalid_profile_protocol.failed(),
          "manually constructed invalid Count profile was accepted");

  pcosim::Checkpoint manual_before_epoch;
  manual_before_epoch.main.count_active_cycles_valid = true;
  manual_before_epoch.main.count_active_cycles = 3U;
  manual_before_epoch.count_clock_profile = pcpu::CountClockProfile{
      0U, 4U, 1U, 1U, "manual-before-epoch-count-clock",
      "synthetic before-epoch protocol profile"};
  pcosim::Protocol manual_before_epoch_protocol;
  const auto manual_before_epoch_difference =
      manual_before_epoch_protocol.submit(pcosim::Engine::Interpreter,
                                          manual_before_epoch);
  require(manual_before_epoch_difference.kind ==
                  pcosim::DifferenceKind::Protocol &&
              manual_before_epoch_protocol.failed(),
          "manually constructed before-epoch Count checkpoint was accepted");

  bool rejected_before_epoch_checkpoint = false;
  active_count_left.count_active_cycles = 3U;
  pcpu::CountClock before_epoch_clock(pcpu::CountClockProfile{
      0U, 4U, 1U, 1U, "before-epoch-count-clock",
      "synthetic before-epoch make-checkpoint profile"});
  try {
    static_cast<void>(pcosim::make_checkpoint(
        0U, 0U, active_count_left, active_count_left_me, latch_left_memory,
        &before_epoch_clock));
  } catch (const std::invalid_argument&) {
    rejected_before_epoch_checkpoint = true;
  }
  require(rejected_before_epoch_checkpoint,
          "make_checkpoint accepted Count active state before the profile epoch");

  pcpu::CpuState tag_left(pcpu::CoreId::Main);
  pcpu::CpuState tag_right(tag_left);
  pcpu::CpuState tag_left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState tag_right_me(tag_left_me);
  tag_right.cop0.tag_lo_valid = true;
  static_cast<void>(tag_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, tag_left, tag_left_me,
                              latch_left_memory)));
  const auto tag_difference = tag_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, tag_right, tag_right_me,
                              latch_right_memory));
  require(tag_difference.kind == pcosim::DifferenceKind::CpuField &&
              tag_difference.field == "main.cop0.tag_lo_valid",
          "TagLo validity mismatch was absent from checkpoint reports");

  pcosim::Protocol tag_value_protocol;
  tag_left.cop0.tag_lo = 0x12345678U;
  tag_left.cop0.tag_lo_valid = true;
  tag_right.cop0.tag_lo = 0x12345679U;
  tag_right.cop0.tag_lo_valid = true;
  static_cast<void>(tag_value_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, tag_left, tag_left_me,
                              latch_left_memory)));
  const auto tag_value_difference = tag_value_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, tag_right, tag_right_me,
                              latch_right_memory));
  require(tag_value_difference.kind == pcosim::DifferenceKind::CpuField &&
              tag_value_difference.field == "main.cop0.tag_lo",
          "TagLo value mismatch was absent from checkpoint reports");

  pcosim::Protocol tag_hi_protocol;
  pcpu::CpuState tag_hi_left(pcpu::CoreId::Main);
  pcpu::CpuState tag_hi_right(tag_hi_left);
  tag_hi_right.cop0.tag_hi_valid = true;
  static_cast<void>(tag_hi_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, tag_hi_left, tag_left_me,
                              latch_left_memory)));
  const auto tag_hi_difference = tag_hi_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, tag_hi_right, tag_right_me,
                              latch_right_memory));
  require(tag_hi_difference.kind == pcosim::DifferenceKind::CpuField &&
              tag_hi_difference.field == "main.cop0.tag_hi_valid",
          "TagHi validity mismatch was absent from checkpoint reports");

  pcosim::Protocol tag_hi_value_protocol;
  tag_hi_left.cop0.tag_hi = 0x23456789U;
  tag_hi_left.cop0.tag_hi_valid = true;
  tag_hi_right.cop0.tag_hi = 0x2345678aU;
  tag_hi_right.cop0.tag_hi_valid = true;
  static_cast<void>(tag_hi_value_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, tag_hi_left, tag_left_me,
                              latch_left_memory)));
  const auto tag_hi_value_difference = tag_hi_value_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, tag_hi_right, tag_right_me,
                              latch_right_memory));
  require(tag_hi_value_difference.kind == pcosim::DifferenceKind::CpuField &&
              tag_hi_value_difference.field == "main.cop0.tag_hi",
          "TagHi value mismatch was absent from checkpoint reports");
}

void interrupt_dispatch_profile_checkpoint_fields() {
  const auto expect_field = [](const auto& mutate, const char* field,
                               const char* message) {
    const auto profile = pmachine::MachineProfile::locked_01g_661(0U);
    pmemory::MachineMemory left_memory(profile);
    pmemory::MachineMemory right_memory(profile);
    pcpu::CpuState left(pcpu::CoreId::Main);
    pcpu::CpuState right(left);
    pcpu::CpuState left_me(pcpu::CoreId::MediaEngine);
    pcpu::CpuState right_me(left_me);
    mutate(right);
    pcosim::Protocol protocol;
    static_cast<void>(protocol.submit(
        pcosim::Engine::Interpreter,
        pcosim::make_checkpoint(0U, 0U, left, left_me, left_memory)));
    const auto difference = protocol.submit(
        pcosim::Engine::Compiled,
        pcosim::make_checkpoint(0U, 0U, right, right_me, right_memory));
    require(difference.kind == pcosim::DifferenceKind::CpuField &&
                difference.field == field,
            message);
  };

  expect_field(
      [](auto& state) {
        state.cop0.interrupt_dispatch_profile =
            pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
      },
      "main.cop0.interrupt_dispatch_profile",
      "InterruptMan dispatch profile mismatch was absent from checkpoint reports");

  expect_field(
      [](auto& state) { state.cop0.control0 = 0x88025e78U; },
      "main.cop0.control0",
      "InterruptMan control0 value mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control0_valid = true; },
      "main.cop0.control0_valid",
      "InterruptMan control0 validity mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control2 = 0x00088601U; },
      "main.cop0.control2",
      "InterruptMan control2 value mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control2_valid = true; },
      "main.cop0.control2_valid",
      "InterruptMan control2 validity mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control3 = 0x80000400U; },
      "main.cop0.control3",
      "InterruptMan control3 value mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control3_valid = true; },
      "main.cop0.control3_valid",
      "InterruptMan control3 validity mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control4 = 0x88021440U; },
      "main.cop0.control4",
      "InterruptMan control4 value mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control4_valid = true; },
      "main.cop0.control4_valid",
      "InterruptMan control4 validity mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control5 = 0x88021444U; },
      "main.cop0.control5",
      "InterruptMan control5 value mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control5_valid = true; },
      "main.cop0.control5_valid",
      "InterruptMan control5 validity mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control23 = 0x12345678U; },
      "main.cop0.control23",
      "InterruptMan control23 value mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control23_valid = true; },
      "main.cop0.control23_valid",
      "InterruptMan control23 validity mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control8 = 0x88028400U; },
      "main.cop0.control8",
      "InterruptMan control8 value mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control8_valid = true; },
      "main.cop0.control8_valid",
      "InterruptMan control8 validity mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control14 = 0x88028400U; },
      "main.cop0.control14",
      "InterruptMan control14 value mismatch was absent from checkpoint reports");
  expect_field(
      [](auto& state) { state.cop0.control14_valid = true; },
      "main.cop0.control14_valid",
      "InterruptMan control14 validity mismatch was absent from checkpoint reports");
}

void memory_injection_and_profile_gate() {
  const auto profile = pmachine::MachineProfile::locked_01g_661(0U);
  pmemory::MachineMemory left_memory(profile);
  pmemory::MachineMemory right_memory(profile);
  pcpu::CpuState left(pcpu::CoreId::Main);
  pcpu::CpuState right(left);
  pcpu::CpuState left_me(pcpu::CoreId::MediaEngine);
  pcpu::CpuState right_me(left_me);
  pcpu::MemoryFault fault;
  require(right_memory.device_write(pmemory::kVramPhysicalBase + 19U,
                                    0x5aU, 1U, fault),
          fault.message);
  pcosim::Protocol protocol;
  static_cast<void>(protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, left, left_me, left_memory)));
  const auto difference = protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, right, right_me, right_memory));
  require(difference.kind == pcosim::DifferenceKind::MemoryByte &&
              difference.field == "memory.physical_vram" &&
              difference.physical_address ==
                  pmemory::kVramPhysicalBase + 19U &&
              difference.interpreter_byte == 0U &&
              difference.compiled_byte == 0x5aU,
          "memory injection did not identify the exact VRAM byte");

  pmemory::MachineMemory zero_boot(profile);
  pmemory::MachineMemory boot_rom(
      pmachine::MachineProfile::locked_01g_661(4096U));
  pcosim::Protocol profile_protocol;
  static_cast<void>(profile_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, left, left_me, zero_boot)));
  const auto profile_difference = profile_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, right, right_me, boot_rom));
  require(profile_difference.kind == pcosim::DifferenceKind::MemoryByte &&
              profile_difference.field == "memory.control_state" &&
              profile_difference.serialized_offset.has_value(),
          "immutable machine-profile mismatch escaped cosim");


  pmemory::CacheProfile cache14_profile;
  cache14_profile.main_index_writeback_invalidate_policy =
      pmemory::CacheIndexWritebackInvalidatePolicy::OldestValidResident01g;
  pmemory::MachineMemory default_cache14(profile);
  pmemory::MachineMemory active_cache14(profile, cache14_profile);
  pcosim::Protocol cache14_profile_protocol;
  static_cast<void>(cache14_profile_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, left, left_me, default_cache14)));
  const auto cache14_profile_difference = cache14_profile_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, right, right_me, active_cache14));
  require(cache14_profile_difference.kind == pcosim::DifferenceKind::MemoryRegion &&
              cache14_profile_difference.field == "memory.control_state" &&
              cache14_profile_difference.serialized_offset.has_value() &&
              cache14_profile_difference.interpreter_size <
                  cache14_profile_difference.compiled_size,
          "CACHE14 policy mismatch escaped cosim control-state comparison");

  pmemory::MachineMemory cold_cache(profile);
  pmemory::MachineMemory populated_cache(profile);
  require(cold_cache.device_write(pmemory::kMainRamPhysicalBase + 0x8000U,
                                  UINT32_C(0x11223344), 4U, fault) &&
              populated_cache.device_write(
                  pmemory::kMainRamPhysicalBase + 0x8000U,
                  UINT32_C(0x11223344), 4U, fault),
          fault.message);
  std::uint32_t cached = 0U;
  require(populated_cache.cpu_read(right, pmemory::CpuReadKind::Data,
                                   kCachedData, 4U, cached, fault) &&
              cached == UINT32_C(0x11223344),
          "cache divergence setup failed");
  pcosim::Protocol cache_protocol;
  static_cast<void>(cache_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, left, left_me, cold_cache)));
  const auto cache_difference = cache_protocol.submit(
      pcosim::Engine::Compiled,
      pcosim::make_checkpoint(0U, 0U, right, right_me, populated_cache));
  require(cache_difference.kind == pcosim::DifferenceKind::MemoryByte &&
              cache_difference.field == "memory.main_data_cache" &&
              cache_difference.serialized_offset.has_value() &&
              cache_difference.interpreter_size ==
                  cache_difference.compiled_size,
          "cache divergence lost its canonical byte offset");

  auto short_checkpoint =
      pcosim::make_checkpoint(0U, 0U, right, right_me, cold_cache);
  short_checkpoint.memory.main_instruction_cache.pop_back();
  pcosim::Protocol size_protocol;
  static_cast<void>(size_protocol.submit(
      pcosim::Engine::Interpreter,
      pcosim::make_checkpoint(0U, 0U, left, left_me, cold_cache)));
  const auto size_difference = size_protocol.submit(
      pcosim::Engine::Compiled, std::move(short_checkpoint));
  require(size_difference.kind == pcosim::DifferenceKind::MemoryRegion &&
              size_difference.field == "memory.main_instruction_cache" &&
              size_difference.serialized_offset.has_value() &&
              size_difference.interpreter_size ==
                  size_difference.compiled_size + 1U,
          "cache size divergence lost its canonical boundary");
}

void protocol_order_and_first_failure_gate() {
  const auto profile = pmachine::MachineProfile::locked_01g_661(0U);
  pmemory::MachineMemory memory(profile);
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::CpuState media(pcpu::CoreId::MediaEngine);
  auto checkpoint = pcosim::make_checkpoint(0U, 0U, main, media, memory);

  pcosim::Protocol protocol;
  const auto first = protocol.submit(pcosim::Engine::Compiled, checkpoint);
  require(first.kind == pcosim::DifferenceKind::Protocol &&
              first.field == "compiled checkpoint preceded interpreter",
          "compiled-first protocol violation was accepted");
  checkpoint.sequence = 99U;
  checkpoint.cycle = 77U;
  checkpoint.main.retired_cycles = 77U;
  const auto latched = protocol.submit(pcosim::Engine::Interpreter,
                                       std::move(checkpoint));
  require(latched.kind == first.kind && latched.field == first.field &&
              latched.sequence == first.sequence &&
              latched.cycle == first.cycle,
          "later submission overwrote the first protocol failure");

  auto malformed = pcosim::make_checkpoint(0U, 0U, main, media, memory);
  malformed.cycle = 1U;
  pcosim::Protocol malformed_protocol;
  const auto rejected = malformed_protocol.submit(
      pcosim::Engine::Interpreter, std::move(malformed));
  require(rejected.kind == pcosim::DifferenceKind::Protocol &&
              rejected.field ==
                  "checkpoint has an invalid cycle/core frontier",
          "manually malformed checkpoint bypassed frontier validation");
}

void observation_is_non_destructive_and_requires_quiescence() {
  const auto profile = pmachine::MachineProfile::locked_01g_661(0U);
  pmemory::MachineMemory observed(profile);
  pmemory::MachineMemory control(profile);
  pcpu::CpuState observed_cpu(pcpu::CoreId::Main, kCachedCode);
  pcpu::CpuState control_cpu(observed_cpu);
  pcpu::MemoryFault fault;
  std::vector<std::uint8_t> code(128U, 0U);
  for (auto* memory : {&observed, &control}) {
    require(memory->device_write_bytes(pmemory::kMainRamPhysicalBase + 0x4000U,
                                       code, fault),
            fault.message);
    require(memory->device_write(pmemory::kMainRamPhysicalBase + 0x8000U,
                                 UINT32_C(0x11223344), 4U, fault),
            fault.message);
  }

  const auto prime = [&](pmemory::MachineMemory& memory,
                         pcpu::CpuState& state) {
    std::uint32_t value = 0U;
    require(memory.fetch_u32(state, kCachedCode, value, fault) &&
                memory.cpu_read(state, pmemory::CpuReadKind::Data,
                                kCachedData, 4U, value, fault) &&
                memory.cpu_write(state, kCachedData,
                                 UINT32_C(0xaabbccdd), 4U, fault),
            fault.message);
  };
  prime(observed, observed_cpu);
  prime(control, control_cpu);

  std::uint32_t backing = 0U;
  require(observed.device_read(pmemory::kMainRamPhysicalBase + 0x8000U, 4U,
                               backing, fault) &&
              backing == UINT32_C(0x11223344),
          "dirty D-cache unexpectedly reached backing before observation");
  const auto before = observed.cosim_checkpoint();
  const auto repeated = observed.cosim_checkpoint();
  require(before == repeated,
          "repeated cosim observation mutated authoritative memory");

  const auto continue_execution = [&](pmemory::MachineMemory& memory,
                                      pcpu::CpuState& state) {
    std::uint32_t value = 0U;
    require(memory.fetch_u32(state, kCachedCode + 64U, value, fault) &&
                memory.cpu_read(state, pmemory::CpuReadKind::Data,
                                kCachedData, 4U, value, fault) &&
                value == UINT32_C(0xaabbccdd),
            fault.message);
  };
  continue_execution(observed, observed_cpu);
  continue_execution(control, control_cpu);
  require(observed.cosim_checkpoint() == control.cosim_checkpoint(),
          "cosim observation changed later cache replacement/visibility");
  require(observed.device_read(pmemory::kMainRamPhysicalBase + 0x8000U, 4U,
                               backing, fault) &&
              backing == UINT32_C(0x11223344),
          "cosim observation wrote a dirty line back to physical RAM");

  pcpu::MemoryDispatchToken token;
  const int owner = 1;
  require(observed.begin_dispatch(&owner, 1U, observed_cpu, token) ==
              pcpu::MemoryCapabilityStatus::Success,
          "active-authority rejection setup failed");
  bool rejected = false;
  try {
    static_cast<void>(observed.cosim_checkpoint());
  } catch (const std::logic_error&) {
    rejected = true;
  }
  require(rejected,
          "cosim observation revoked or ignored active dispatch authority");
  require(observed.release_dispatch(&owner, token) ==
              pcpu::MemoryCapabilityStatus::Success,
          "active dispatch was not preserved for explicit release");

  pmemory::MachineMemory installing(profile);
  const int installation_owner = 2;
  require(installing.claim_installation(&installation_owner),
          "open-installation rejection setup failed");
  rejected = false;
  try {
    static_cast<void>(installing.cosim_checkpoint());
  } catch (const std::logic_error&) {
    rejected = true;
  }
  require(rejected,
          "cosim observation accepted a partially installed image");
  installing.abandon_installation(&installation_owner);
  static_cast<void>(installing.cosim_checkpoint());
}

}  // namespace

int main() {
  try {
    sha256_known_vectors_and_chunking();
    known_equal_and_register_injection_gate();
    interrupt_dispatch_profile_checkpoint_fields();
    memory_injection_and_profile_gate();
    protocol_order_and_first_failure_gate();
    observation_is_non_destructive_and_requires_quiescence();
    std::cout << "cycle-keyed cosim checkpoint gates passed\n";
    return EXIT_SUCCESS;
  } catch (const std::exception& exception) {
    std::cerr << "cycle-keyed cosim checkpoint gates failed: "
              << exception.what() << '\n';
    return EXIT_FAILURE;
  }
}
