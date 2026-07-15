#include "cpu_state.hpp"
#include "interpreter.hpp"
#include "machine_memory.hpp"
#include "prx_loader.hpp"
#include "scheduler.hpp"

#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

namespace pcpu = psprecomp::cpu;
using psprecomp::baremetal::PrxImage;

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

class SparseMemory final : public pcpu::Memory {
 public:
  void map(std::uint32_t address, const std::vector<std::uint8_t>& bytes) {
    for (const auto byte : bytes) bytes_[address++] = byte;
  }

  void map_zero(std::uint32_t address, const std::size_t size) {
    for (std::size_t index = 0; index < size; ++index) bytes_[address++] = 0U;
  }

  void put_word(const std::uint32_t address, const std::uint32_t value) {
    for (std::uint32_t index = 0; index < 4U; ++index) {
      bytes_[address + index] =
          static_cast<std::uint8_t>(value >> (index * 8U));
    }
  }

  [[nodiscard]] std::uint32_t word(const std::uint32_t address) const {
    std::uint32_t value = 0U;
    for (std::uint32_t index = 0; index < 4U; ++index) {
      const auto found = bytes_.find(address + index);
      if (found == bytes_.end()) throw std::runtime_error("test word is unmapped");
      value |= static_cast<std::uint32_t>(found->second) << (index * 8U);
    }
    return value;
  }

  bool fetch_u32(const pcpu::CpuState&, const std::uint32_t address,
                 std::uint32_t& value, pcpu::MemoryFault& fault) override {
    return read_word(address, value, fault, "instruction fetch is unmapped");
  }

  bool load_u32(const pcpu::CpuState&, const std::uint32_t address,
                std::uint32_t& value, pcpu::MemoryFault& fault) override {
    return read_word(address, value, fault, "word load is unmapped");
  }

  bool store_u32(const pcpu::CpuState&, const std::uint32_t address,
                 const std::uint32_t value,
                 pcpu::MemoryFault& fault) override {
    for (std::uint32_t index = 0; index < 4U; ++index) {
      if (bytes_.find(address + index) == bytes_.end()) {
        fault = {pcpu::MemoryFaultKind::AddressError, address,
                 "word store is unmapped"};
        return false;
      }
    }
    put_word(address, value);
    return true;
  }

 private:
  bool read_word(const std::uint32_t address, std::uint32_t& value,
                 pcpu::MemoryFault& fault, const char* message) const {
    value = 0U;
    for (std::uint32_t index = 0; index < 4U; ++index) {
      const auto found = bytes_.find(address + index);
      if (found == bytes_.end()) {
        fault = {pcpu::MemoryFaultKind::AddressError, address, message};
        return false;
      }
      value |= static_cast<std::uint32_t>(found->second) << (index * 8U);
    }
    return true;
  }

  std::unordered_map<std::uint32_t, std::uint8_t> bytes_;
};

class BusFaultMemory final : public pcpu::Memory {
 public:
  explicit BusFaultMemory(const std::uint32_t instruction)
      : instruction_(instruction) {}

  bool fetch_u32(const pcpu::CpuState&, const std::uint32_t address,
                 std::uint32_t& value, pcpu::MemoryFault& fault) override {
    if (fetch_fault_) {
      fault = {pcpu::MemoryFaultKind::BusError, address,
               "synthetic instruction bus error"};
      return false;
    }
    value = instruction_;
    return true;
  }

  bool load_u32(const pcpu::CpuState&, const std::uint32_t address,
                std::uint32_t&,
                pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, address,
             "synthetic data bus load error"};
    return false;
  }

  bool store_u32(const pcpu::CpuState&, const std::uint32_t address,
                 std::uint32_t,
                 pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, address,
             "synthetic data bus store error"};
    return false;
  }

  bool fetch_fault_{};

 private:
  std::uint32_t instruction_{};
};

constexpr std::uint32_t addiu(const std::uint8_t rt, const std::uint8_t rs,
                              const std::int16_t immediate) {
  return 0x24000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t addu(const std::uint8_t rd, const std::uint8_t rs,
                             const std::uint8_t rt) {
  return (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U) | 0x21U;
}

constexpr std::uint32_t beq(const std::uint8_t rs, const std::uint8_t rt,
                            const std::int16_t immediate) {
  return 0x10000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t lw(const std::uint8_t rt, const std::uint8_t rs,
                           const std::int16_t immediate) {
  return 0x8c000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t sw(const std::uint8_t rt, const std::uint8_t rs,
                           const std::int16_t immediate) {
  return 0xac000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t jr(const std::uint8_t rs) {
  return (static_cast<std::uint32_t>(rs) << 21U) | 0x08U;
}

void test_integer_memory_and_delay_slot() {
  constexpr std::uint32_t base = 0x1000U;
  SparseMemory memory;
  memory.map_zero(base, 0x100U);
  memory.map_zero(0x100U, 4U);
  const std::vector<std::uint32_t> program = {
      addiu(8U, 0U, 5),       addiu(9U, 0U, 5),
      beq(8U, 9U, 2),         addiu(10U, 0U, 7),
      addiu(10U, 0U, 99),     addu(11U, 8U, 10U),
      sw(11U, 0U, 0x100),     lw(12U, 0U, 0x100),
      jr(31U),                 addiu(2U, 0U, 1),
  };
  for (std::size_t index = 0; index < program.size(); ++index) {
    memory.put_word(base + static_cast<std::uint32_t>(index * 4U),
                    program[index]);
  }
  pcpu::CpuState state(pcpu::CoreId::Main, base);
  state.write_gpr(31U, 0x2000U);
  pcpu::Interpreter interpreter;
  for (std::size_t step = 0; step < 9U; ++step) {
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired,
          "synthetic integer program faulted");
  }
  check(state.pc == 0x2000U && !state.in_delay_slot,
        "jump-register delay slot did not retire to the target");
  check(state.read_gpr(10U) == 7U && state.read_gpr(11U) == 12U &&
            state.read_gpr(12U) == 12U && state.read_gpr(2U) == 1U,
        "integer/delay-slot state diverged");
  check(memory.word(0x100U) == 12U, "word store/load did not round trip");
  check(state.read_gpr(0U) == 0U, "zero register was mutable");
}

void test_fail_closed_decode_and_delay_control() {
  SparseMemory memory;
  memory.map_zero(0x3000U, 0x20U);
  pcpu::Interpreter interpreter;

  memory.put_word(0x3000U, 0xffffffffU);
  pcpu::CpuState unknown(pcpu::CoreId::Main, 0x3000U);
  unknown.provenance = {"fixture.prx", ".text", "authoritative test entry",
                        "sha256:fixture", "loader", 9U};
  check(interpreter.step(unknown, memory).status == pcpu::StepStatus::Faulted &&
            unknown.fault.kind == pcpu::FaultKind::UnknownInstruction &&
            unknown.fault.decode.module == "fixture.prx" &&
            unknown.pc == 0x3000U,
        "unknown instruction was not a pre-effect structured fault");

  memory.put_word(0x3004U, 0x01095024U);  // and t2,t0,t1: metadata only.
  pcpu::CpuState metadata(pcpu::CoreId::Main, 0x3004U);
  check(interpreter.step(metadata, memory).status == pcpu::StepStatus::Faulted &&
            metadata.fault.kind == pcpu::FaultKind::UnimplementedInstruction,
        "metadata-only instruction passed the execution gate");

  memory.put_word(0x3010U, 0x68e20001U);
  pcpu::CpuState profile(pcpu::CoreId::Main, 0x3010U);
  check(interpreter.step(profile, memory).status == pcpu::StepStatus::Faulted &&
            profile.fault.kind == pcpu::FaultKind::ProfileViolation &&
            profile.fault.decode.raw_word == 0x68e20001U,
        "main CPU did not reject an ME-only instruction with provenance");

  memory.put_word(0x3008U, beq(0U, 0U, 1));
  memory.put_word(0x300cU, 0x08000c00U);  // jump in a delay slot.
  pcpu::CpuState nested(pcpu::CoreId::Main, 0x3008U);
  check(interpreter.step(nested, memory).status == pcpu::StepStatus::Retired &&
            interpreter.step(nested, memory).status == pcpu::StepStatus::Faulted &&
            nested.fault.kind == pcpu::FaultKind::ControlTransferInDelaySlot &&
            nested.pc == 0x300cU && nested.in_delay_slot,
        "control transfer in a delay slot did not fail before effects");
}

void test_executable_inventory_and_address_exceptions() {
  pcpu::Interpreter interpreter;
  std::size_t executable = 0U;
  for (std::size_t index = 0;
       index < psprecomp::allegrex::instruction_count(); ++index) {
    const auto& info = psprecomp::allegrex::instruction_table()[index];
    if (info.readiness == psprecomp::allegrex::ExecutionReadiness::kExecutable) {
      ++executable;
      psprecomp::allegrex::Diagnostic diagnostic;
      const auto decoded = psprecomp::allegrex::decode(
          info.match, psprecomp::allegrex::CpuProfile::kMain);
      check(psprecomp::allegrex::execution_gate(decoded, diagnostic) &&
                interpreter.supports(info.id),
            "generated executable row has no interpreter case");
    }
  }
  check(executable == 13U &&
            !interpreter.supports(psprecomp::allegrex::InstructionId::kAnd),
        "executable semantics inventory drifted");

  SparseMemory memory;
  memory.map_zero(0x3800U, 0x20U);
  memory.put_word(0x3800U, lw(8U, 0U, 3));
  memory.put_word(0x3804U, sw(8U, 0U, 3));
  pcpu::CpuState load_state(pcpu::CoreId::Main, 0x3800U);
  load_state.privilege = pcpu::PrivilegeMode::User;
  load_state.cop0.exception_base = 0x81234200U;
  const auto load_result = interpreter.step(load_state, memory);
  check(load_result.status == pcpu::StepStatus::ExceptionEntered &&
            load_state.cop0.epc == 0x3800U &&
            load_state.cop0.bad_virtual_address == 3U &&
            ((load_state.cop0.cause >> 2U) & 0x1fU) == 4U &&
            (load_state.cop0.status & 2U) != 0U &&
            load_state.privilege == pcpu::PrivilegeMode::Kernel &&
            load_state.pc == load_state.cop0.exception_base,
        "unaligned load did not enter COP0 AdEL");

  pcpu::CpuState store_state(pcpu::CoreId::Main, 0x3804U);
  store_state.in_delay_slot = true;
  store_state.delay_slot_owner_pc = 0x37fcU;
  const auto store_result = interpreter.step(store_state, memory);
  check(store_result.status == pcpu::StepStatus::ExceptionEntered &&
            store_state.cop0.epc == 0x37fcU &&
            store_state.cop0.bad_virtual_address == 3U &&
            ((store_state.cop0.cause >> 2U) & 0x1fU) == 5U &&
            (store_state.cop0.cause & 0x80000000U) != 0U,
        "delay-slot store did not enter COP0 AdES with Cause.BD/EPC");

  BusFaultMemory fetch_bus(0U);
  fetch_bus.fetch_fault_ = true;
  pcpu::CpuState fetch_bus_state(pcpu::CoreId::Main, 0x3900U);
  check(interpreter.step(fetch_bus_state, fetch_bus).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((fetch_bus_state.cop0.cause >> 2U) & 0x1fU) == 6U &&
            fetch_bus_state.cop0.bad_virtual_address == 0x3900U,
        "instruction bus error was collapsed into AdEL");

  BusFaultMemory load_bus(lw(8U, 0U, 0x100));
  pcpu::CpuState load_bus_state(pcpu::CoreId::Main, 0x3904U);
  check(interpreter.step(load_bus_state, load_bus).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((load_bus_state.cop0.cause >> 2U) & 0x1fU) == 7U,
        "data bus load error was collapsed into AdEL");

  BusFaultMemory store_bus(sw(8U, 0U, 0x100));
  pcpu::CpuState store_bus_state(pcpu::CoreId::Main, 0x3908U);
  check(interpreter.step(store_bus_state, store_bus).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((store_bus_state.cop0.cause >> 2U) & 0x1fU) == 7U,
        "data bus store error was collapsed into AdES");

  pcpu::CpuState nested_exception(pcpu::CoreId::Main, 0x3800U);
  nested_exception.cop0.status = (1U << 1U) | (1U << 22U);
  nested_exception.cop0.epc = 0xdeadbeefU;
  nested_exception.cop0.cause = 0x80000000U;
  check(interpreter.step(nested_exception, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            nested_exception.cop0.epc == 0xdeadbeefU &&
            (nested_exception.cop0.cause & 0x80000000U) != 0U &&
            nested_exception.pc == 0xbfc00200U,
        "EXL/BEV exception entry overwrote EPC/BD or chose the wrong vector");
}

void test_jump_and_link_ordering() {
  SparseMemory memory;
  memory.map_zero(0x7000U, 0x200U);
  memory.map_zero(0x81234000U, 8U);
  pcpu::Interpreter interpreter;

  const std::uint32_t jal_target = 0x7020U;
  memory.put_word(0x7000U, 0x0c000000U | (jal_target >> 2U));
  memory.put_word(0x7004U, addiu(2U, 0U, 9));
  pcpu::CpuState jal_state(pcpu::CoreId::Main, 0x7000U);
  check(interpreter.step(jal_state, memory).status == pcpu::StepStatus::Retired &&
            jal_state.read_gpr(31U) == 0x7008U && jal_state.pc == 0x7004U &&
            jal_state.next_pc == jal_target && jal_state.in_delay_slot &&
            interpreter.step(jal_state, memory).status == pcpu::StepStatus::Retired &&
            jal_state.pc == jal_target && jal_state.read_gpr(2U) == 9U,
        "jal link/target/delay ordering diverged");

  memory.put_word(0x7100U, 0x0c000000U | (0x7120U >> 2U));
  memory.put_word(0x7104U, addiu(31U, 0U, 0x1234));
  pcpu::CpuState delay_link(pcpu::CoreId::Main, 0x7100U);
  check(interpreter.step(delay_link, memory).status == pcpu::StepStatus::Retired &&
            delay_link.read_gpr(31U) == 0x7108U &&
            interpreter.step(delay_link, memory).status == pcpu::StepStatus::Retired &&
            delay_link.read_gpr(31U) == 0x1234U,
        "jal delay slot did not observe and overwrite the link register");

  const std::uint32_t jalr = (8U << 21U) | (8U << 11U) | 0x09U;
  memory.put_word(0x7040U, jalr);
  pcpu::CpuState jalr_state(pcpu::CoreId::Main, 0x7040U);
  jalr_state.write_gpr(8U, 0x7080U);
  check(interpreter.step(jalr_state, memory).status == pcpu::StepStatus::Retired &&
            jalr_state.next_pc == 0x7080U &&
            jalr_state.read_gpr(8U) == 0x7048U,
        "jalr rd==rs did not read target before writing the link");

  memory.put_word(0x81234000U, 0x08000004U);
  pcpu::CpuState jump_state(pcpu::CoreId::Main, 0x81234000U);
  check(interpreter.step(jump_state, memory).status == pcpu::StepStatus::Retired &&
            jump_state.next_pc == 0x80000010U,
        "jump target did not take its high bits from PC+4");
}

class RecordingHooks final : public pcpu::SchedulerHooks {
 public:
  void before_barrier(const pcpu::BarrierReason reason, const pcpu::CoreId,
                      const pcpu::CoreId,
                      const std::uint64_t cycle) noexcept override {
    barriers.emplace_back(reason, cycle);
  }

  void deliver_event(const pcpu::ScheduledEvent& event, pcpu::CpuState& main,
                     pcpu::CpuState& media_engine) noexcept override {
    delivered.push_back(event);
    if (event.kind == 7U) media_engine.runnable = false;
    if (event.kind == 10U) {
      saw_delay_slot = main.in_delay_slot &&
                       main.delay_slot_owner_pc == 0x6000U;
    }
    if (event.kind == 11U) main.runnable = true;
  }

  std::vector<std::pair<pcpu::BarrierReason, std::uint64_t>> barriers;
  std::vector<pcpu::ScheduledEvent> delivered;
  bool saw_delay_slot{};
};

void test_dual_cpu_scheduler_events() {
  SparseMemory memory;
  memory.map_zero(0x4000U, 0x40U);
  memory.map_zero(0x5000U, 0x40U);
  for (std::uint32_t index = 0; index < 4U; ++index) {
    memory.put_word(0x4000U + index * 4U, addiu(8U, 8U, 1));
    memory.put_word(0x5000U + index * 4U, addiu(9U, 9U, 1));
  }
  pcpu::CpuState main(pcpu::CoreId::Main, 0x4000U);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine, 0x5000U);
  pcpu::CooperativeScheduler scheduler;
  scheduler.schedule(2U, pcpu::CoreId::MediaEngine, 7U, 0x11U);
  scheduler.schedule(2U, pcpu::CoreId::Main, 8U, 0x22U);
  scheduler.schedule(4U, pcpu::CoreId::Main, 9U, 0x33U);
  RecordingHooks hooks;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                    6U, timing, &hooks);
  check(result.reason == pcpu::StopReason::InstructionBudget &&
            result.instructions == 6U && result.events == 3U &&
            result.cycle == 4U,
        "scheduler did not stop on its exact instruction budget");
  check(main.read_gpr(8U) == 4U && media_engine.read_gpr(9U) == 2U,
        "dual-CPU cooperative order diverged");
  check(hooks.delivered.size() == 3U && hooks.delivered[0].kind == 7U &&
            hooks.delivered[1].kind == 8U &&
            hooks.delivered[0].deadline == 2U &&
            hooks.delivered[2].deadline == 4U,
        "same-cycle event ordering was not stable");
  check(hooks.barriers.size() == 3U &&
            hooks.barriers[0].first == pcpu::BarrierReason::ScheduledEvent &&
            hooks.barriers[0].second == 2U &&
            hooks.barriers[2].second == 4U,
        "event barriers were not observed at exact boundaries");
  bool rejected_past = false;
  try {
    scheduler.schedule(3U, pcpu::CoreId::Main, 9U);
  } catch (const std::invalid_argument&) {
    rejected_past = true;
  }
  check(rejected_past, "scheduler accepted an event in guest-cycle history");

  pcpu::CooperativeScheduler no_sink;
  no_sink.schedule(0U, pcpu::CoreId::Main, 1U);
  bool rejected_drop = false;
  try {
    static_cast<void>(
        no_sink.run(main, media_engine, memory, interpreter, 1U, timing));
  } catch (const std::invalid_argument&) {
    rejected_drop = true;
  }
  check(rejected_drop, "scheduler silently dropped an event without a sink");
}

void test_event_observes_delay_boundary() {
  SparseMemory memory;
  memory.map_zero(0x6000U, 0x20U);
  memory.put_word(0x6000U, beq(0U, 0U, 1));
  memory.put_word(0x6004U, addiu(2U, 0U, 3));
  pcpu::CpuState main(pcpu::CoreId::Main, 0x6000U);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  pcpu::CooperativeScheduler scheduler;
  scheduler.schedule(1U, pcpu::CoreId::Main, 10U);
  RecordingHooks hooks;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                    2U, timing, &hooks);
  check(result.instructions == 2U && result.events == 1U &&
            hooks.saw_delay_slot && main.pc == 0x6008U &&
            main.read_gpr(2U) == 3U,
        "event did not observe architected state between branch and delay slot");
}

void test_halted_core_wakes_at_future_event() {
  SparseMemory memory;
  memory.map_zero(0x6800U, 4U);
  memory.put_word(0x6800U, addiu(2U, 0U, 6));
  pcpu::CpuState main(pcpu::CoreId::Main, 0x6800U);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  main.runnable = false;
  media_engine.runnable = false;
  pcpu::CooperativeScheduler scheduler;
  scheduler.schedule(5U, pcpu::CoreId::Main, 11U);
  RecordingHooks hooks;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                    1U, timing, &hooks);
  check(result.instructions == 1U && result.events == 1U &&
            result.cycle == 6U && main.retired_cycles == 6U &&
            main.read_gpr(2U) == 6U,
        "halted CPU did not wake on the exact future event timeline");
}

void test_scheduler_rejects_retired_history_and_overflow() {
  SparseMemory memory;
  memory.map_zero(0x6c00U, 8U);
  memory.put_word(0x6c00U, addiu(2U, 2U, 1));
  memory.put_word(0x6c04U, addiu(2U, 2U, 1));
  pcpu::CpuState main(pcpu::CoreId::Main, 0x6c00U);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  pcpu::CooperativeScheduler scheduler;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto first = scheduler.run(main, media_engine, memory, interpreter,
                                   1U, timing);
  check(first.instructions == 1U && main.retired_cycles == 1U &&
            media_engine.retired_cycles == 0U && scheduler.cycle() == 0U,
        "causality setup did not leave independent CPU timelines");
  bool rejected_retired_history = false;
  try {
    scheduler.schedule(0U, pcpu::CoreId::Main, 12U);
  } catch (const std::invalid_argument&) {
    rejected_retired_history = true;
  }
  check(rejected_retired_history,
        "scheduler accepted an event before an already-retired CPU timeline");

  pcpu::CpuState overflow_main(pcpu::CoreId::Main, 0x6c00U);
  pcpu::CpuState halted_me(pcpu::CoreId::MediaEngine);
  halted_me.runnable = false;
  overflow_main.retired_cycles =
      std::numeric_limits<std::uint64_t>::max();
  pcpu::CooperativeScheduler overflow_scheduler;
  bool rejected_overflow = false;
  try {
    static_cast<void>(overflow_scheduler.run(
        overflow_main, halted_me, memory, interpreter, 1U, timing));
  } catch (const std::overflow_error&) {
    rejected_overflow = true;
  }
  check(rejected_overflow && overflow_main.pc == 0x6c00U &&
            overflow_main.read_gpr(2U) == 0U,
        "cycle overflow was not rejected before architectural effects");
}

void test_zero_budget_pumps_due_events() {
  SparseMemory memory;
  pcpu::CpuState main(pcpu::CoreId::Main);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  pcpu::CooperativeScheduler scheduler;
  scheduler.schedule(0U, pcpu::CoreId::Main, 8U);
  RecordingHooks hooks;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                    0U, timing, &hooks);
  check(result.reason == pcpu::StopReason::InstructionBudget &&
            result.instructions == 0U && result.events == 1U &&
            hooks.delivered.size() == 1U && hooks.delivered[0].kind == 8U,
        "zero-budget scheduler run did not pump an already-due event");
}

void test_authoritative_icache_entry_slice() {
  constexpr std::uint32_t load_address = 0x08804000U;
  const auto image = PrxImage::from_file(PSP_ICACHE_PRX);
  const auto loaded = image.load(load_address);
  psprecomp::memory::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  pcpu::MemoryFault memory_fault;
  for (const auto& segment : loaded.segments) {
    check(memory.device_write_bytes(segment.runtime_address, segment.bytes,
                                    memory_fault),
          "failed to place relocated corpus segment in physical main RAM");
  }
  constexpr std::uint32_t initial_sp = 0x09fff000U;
  pcpu::CpuState main(pcpu::CoreId::Main, loaded.entry);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  main.write_gpr(4U, 0x11112222U);
  main.write_gpr(5U, 0x33334444U);
  main.write_gpr(29U, initial_sp);
  main.write_gpr(31U, 0x0badf00dU);
  main.provenance = {
      "pspautotests/cpu/icache/icache.prx", ".text",
      "ELF entry e_entry=0xac",
      "sha256:f150010b2994f22f764fac703dc8ad7271bdff798344ba4c177a532bd4598f11",
      "SHT_PSPREL loader", 1U};
  pcpu::Interpreter interpreter;
  pcpu::CooperativeScheduler scheduler;
  pcpu::InstructionTiming timing;
  const auto result =
      scheduler.run(main, media_engine, memory, interpreter, 9U, timing);
  check(result.reason == pcpu::StopReason::InstructionBudget &&
            result.instructions == 9U,
        "authoritative icache entry slice faulted");
  check(main.pc == load_address + 0xf0U && !main.in_delay_slot,
        "icache entry did not reach its first unresolved call boundary: pc=" +
            std::to_string(main.pc) + " delay=" +
            std::to_string(main.in_delay_slot));
  check(main.read_gpr(29U) == initial_sp - 16U &&
            main.read_gpr(16U) == 0x11112222U &&
            main.read_gpr(17U) == 0x33334444U,
        "icache entry prologue register state diverged");
  std::uint32_t saved_ra = 0U;
  std::uint32_t saved_s1 = 0U;
  std::uint32_t saved_s0 = 0U;
  check(memory.cpu_read(main, psprecomp::memory::CpuReadKind::Data,
                        initial_sp - 4U, 4U, saved_ra, memory_fault) &&
            memory.cpu_read(main, psprecomp::memory::CpuReadKind::Data,
                            initial_sp - 8U, 4U, saved_s1, memory_fault) &&
            memory.cpu_read(main, psprecomp::memory::CpuReadKind::Data,
                            initial_sp - 12U, 4U, saved_s0, memory_fault) &&
            saved_ra == 0x0badf00dU && saved_s1 == 0U && saved_s0 == 0U,
        "icache entry prologue stack state diverged");
  check(main.provenance.instruction_visibility_epoch == 1U,
        "corpus execution provenance was not preserved");
}

}  // namespace

int main() {
  try {
    test_integer_memory_and_delay_slot();
    test_fail_closed_decode_and_delay_control();
    test_executable_inventory_and_address_exceptions();
    test_jump_and_link_ordering();
    test_dual_cpu_scheduler_events();
    test_event_observes_delay_boundary();
    test_halted_core_wakes_at_future_event();
    test_scheduler_rejects_retired_history_and_overflow();
    test_zero_budget_pumps_due_events();
    test_authoritative_icache_entry_slice();
    std::cout << "CPU executor tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
