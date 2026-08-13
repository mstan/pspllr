#include "runtime_host.hpp"

#include <limits>
#include <utility>
#include <vector>

namespace psprecomp::runtime {
namespace {

constexpr std::uint32_t kGeneratedEntry = 0x08800000U;
constexpr std::uint32_t kGeneratedReturnSentinel = 0x0badf00cU;
constexpr std::array<std::uint32_t, 3> kGeneratedWords{{
    0x2402002aU,  // addiu v0, zero, 42
    0x03e00008U,  // jr ra
    0x00000000U,  // nop (jr delay slot)
}};
constexpr std::array<std::uint8_t, 32> kGeneratedIdentity{{
    0xccU, 0xc1U, 0xaeU, 0xa3U, 0x57U, 0x95U, 0xa2U, 0x41U,
    0x03U, 0xc5U, 0xc1U, 0xa2U, 0xb4U, 0x65U, 0x2bU, 0x64U,
    0x26U, 0xc3U, 0x8bU, 0x04U, 0x34U, 0xbcU, 0x8dU, 0x59U,
    0x8dU, 0x31U, 0x88U, 0x82U, 0x57U, 0x46U, 0x7eU, 0x21U,
}};

void append_word(std::vector<std::uint8_t>& bytes, const std::uint32_t word) {
  bytes.push_back(static_cast<std::uint8_t>(word));
  bytes.push_back(static_cast<std::uint8_t>(word >> 8U));
  bytes.push_back(static_cast<std::uint8_t>(word >> 16U));
  bytes.push_back(static_cast<std::uint8_t>(word >> 24U));
}

std::vector<std::uint8_t> encode_input(const GeneratedInput& input) {
  std::vector<std::uint8_t> bytes;
  bytes.reserve(input.id.size() + 1U + (input.words.size() + 2U) * 4U);
  bytes.insert(bytes.end(), input.id.begin(), input.id.end());
  bytes.push_back(0U);
  append_word(bytes, input.entry_pc);
  append_word(bytes, input.return_sentinel);
  for (const auto word : input.words) append_word(bytes, word);
  return bytes;
}

bool valid_generated_input(const GeneratedInput& input) {
  if (input.id.empty() || (input.entry_pc & 3U) != 0U ||
      input.id.find('\0') != std::string::npos ||
      (input.return_sentinel & 3U) != 0U || input.return_sentinel == 0U ||
      input.return_sentinel > std::numeric_limits<std::uint32_t>::max() - 4U) {
    return false;
  }
  const auto extent = static_cast<std::uint64_t>(input.entry_pc) +
                      static_cast<std::uint64_t>(input.words.size() * 4U);
  return extent <= std::numeric_limits<std::uint32_t>::max() &&
         !(input.entry_pc <= input.return_sentinel &&
           input.return_sentinel < extent);
}

bool same_generated_input(const GeneratedInput& left,
                          const GeneratedInput& right) noexcept {
  return left.id == right.id && left.entry_pc == right.entry_pc &&
         left.return_sentinel == right.return_sentinel &&
         left.words == right.words && left.identity == right.identity;
}

}  // namespace

GeneratedInput generated_smoke_input() {
  return {"psprecomp/generated/interpreter-runtime-smoke-v1", kGeneratedEntry,
          kGeneratedReturnSentinel, kGeneratedWords, {kGeneratedIdentity}};
}

InterpreterRuntime::InterpreterRuntime()
    : profile_(machine::MachineProfile::locked_01g_661(0U)),
      memory_(profile_),
      main_(cpu::CoreId::Main),
      media_engine_(cpu::CoreId::MediaEngine) {
  media_engine_.runnable = false;
}

LoadResult InterpreterRuntime::load_generated(const GeneratedInput& input) {
  if (input_loaded_) {
    return {LoadStatus::AlreadyLoaded,
            "runtime accepts one sealed generated input per machine instance"};
  }
  if (!valid_generated_input(input)) {
    return {LoadStatus::Rejected, "generated input geometry is invalid"};
  }
  if (!same_generated_input(input, generated_smoke_input())) {
    return {LoadStatus::Rejected,
            "runtime accepts only its registered generated topology probe"};
  }
  const auto canonical_bytes = encode_input(input);
  if (crypto::sha256(canonical_bytes) != input.identity) {
    return {LoadStatus::Rejected, "generated input identity does not match bytes"};
  }
  std::vector<std::uint8_t> bytes;
  bytes.reserve(input.words.size() * 4U);
  for (const auto word : input.words) append_word(bytes, word);

  cpu::MemoryFault fault;
  const auto* const owner = static_cast<const void*>(this);
  if (!memory_.claim_installation(owner)) {
    return {LoadStatus::Rejected, "runtime could not claim machine installation"};
  }
  if (!memory_.install_bytes(owner, input.entry_pc, bytes, fault)) {
    memory_.abandon_installation(owner);
    return {LoadStatus::Rejected,
            "runtime input install failed: " + fault.message};
  }
  if (!memory_.seal_installation(owner)) {
    memory_.abandon_installation(owner);
    return {LoadStatus::Rejected, "runtime input installation could not seal"};
  }

  main_ = cpu::CpuState(cpu::CoreId::Main, input.entry_pc,
                        cpu::EntryContext::PspProcess);
  main_.write_gpr(31U, input.return_sentinel);
  main_.provenance = {input.id,
                      ".text",
                      "sealed generated runtime input",
                      "sha256:generated-runtime-v1:" + input.identity.lower_hex(),
                      "InterpreterRuntime",
                      1U};
  media_engine_ = cpu::CpuState(cpu::CoreId::MediaEngine);
  media_engine_.runnable = false;
  return_sentinel_ = input.return_sentinel;
  input_loaded_ = true;
  return {LoadStatus::Ready, {}};
}

RunReport InterpreterRuntime::report(const RunStatus status, std::string detail) {
  RunReport result;
  result.status = status;
  result.retired_instructions = retired_instructions_;
  result.cycle = scheduler_.cycle();
  result.pc = main_.pc;
  result.v0 = main_.read_gpr(2U);
  result.profile_digest = profile_.identity().machine_profile_digest.lower_hex();
  result.memory_digest =
      memory_.cosim_checkpoint().aggregate_digest.lower_hex();
  result.detail = std::move(detail);
  return result;
}

bool InterpreterRuntime::completed_frontier() const noexcept {
  return input_loaded_ && main_.pc == return_sentinel_ &&
         main_.next_pc == return_sentinel_ + 4U && !main_.in_delay_slot &&
         main_.delay_slot_owner_pc == 0U;
}

RunReport InterpreterRuntime::run(const std::size_t instruction_watchdog) {
  if (!input_loaded_) return report(RunStatus::NoInput, "no sealed input loaded");
  if (shutdown_) return report(RunStatus::AlreadyShutdown, "runtime is shut down");
  if (completed_frontier()) {
    shutdown_ = true;
    main_.runnable = false;
    return report(RunStatus::Completed, "sealed input reached its return sentinel");
  }

  if (instruction_watchdog >
      std::numeric_limits<std::size_t>::max() - retired_instructions_) {
    return report(RunStatus::WatchdogRejected,
                  "instruction watchdog would overflow the retirement count");
  }
  const auto limit = retired_instructions_ + instruction_watchdog;
  while (retired_instructions_ < limit) {
    const auto summary = scheduler_.run(main_, media_engine_, memory_,
                                        interpreter_, 1U, timing_);
    retired_instructions_ += summary.instructions;
    if (summary.reason == cpu::StopReason::CpuFault) {
      return report(RunStatus::CpuFault, main_.fault.message);
    }
    if (summary.reason == cpu::StopReason::BarrierRejected) {
      return report(RunStatus::SchedulerRejected,
                    "scheduler rejected an unhandled barrier");
    }
    if (summary.reason == cpu::StopReason::NoRunnableCpu) {
      return report(RunStatus::NoRunnableCpu, "main CPU became unrunnable");
    }
    if (completed_frontier()) {
      shutdown_ = true;
      main_.runnable = false;
      return report(RunStatus::Completed,
                    "sealed input reached its return sentinel");
    }
  }
  return report(RunStatus::WatchdogExpired,
                "deterministic instruction watchdog expired");
}

const machine::MachineProfile& InterpreterRuntime::profile() const noexcept {
  return profile_;
}

const cpu::CpuState& InterpreterRuntime::main_state() const noexcept {
  return main_;
}

const cpu::CpuState& InterpreterRuntime::media_engine_state() const noexcept {
  return media_engine_;
}

}  // namespace psprecomp::runtime
