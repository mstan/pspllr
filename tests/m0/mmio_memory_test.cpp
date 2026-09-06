#include "machine_memory.hpp"
#include "boot_memory_controller.hpp"

#include <array>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <utility>

namespace {
namespace cpu = psprecomp::cpu;
namespace mem = psprecomp::memory;
constexpr std::uint32_t kRegister = 0x1c800100U;

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

// A test peripheral, not a claimed PSP register model. Its destructive read
// exposes accidental duplicate observations or fetches through the device bus.
class ReadClearDevice final : public mem::MmioDevice {
 public:
  std::uint32_t pending{};
  std::uint32_t transactions{};
  bool read(const cpu::CpuState&, std::uint32_t address, std::uint32_t size,
            std::uint32_t& value, cpu::MemoryFault& fault) override {
    if (address != kRegister || size != 4U) {
      fault = {cpu::MemoryFaultKind::BusError, address, "test register rejected"};
      return false;
    }
    value = pending;
    pending = 0U;
    ++transactions;
    return true;
  }
  bool write(const cpu::CpuState&, std::uint32_t address, std::uint32_t size,
             std::uint32_t value, cpu::MemoryFault& fault) override {
    if (address != kRegister || size != 4U) {
      fault = {cpu::MemoryFaultKind::BusError, address, "test register rejected"};
      return false;
    }
    pending = value;
    ++transactions;
    return true;
  }
  std::vector<std::uint8_t> checkpoint() const override {
    std::vector<std::uint8_t> result{'R', 'C', 'D', 1U};
    for (const auto word : {pending, transactions}) {
      for (unsigned int shift = 0U; shift < 32U; shift += 8U) {
        result.push_back(static_cast<std::uint8_t>(word >> shift));
      }
    }
    return result;
  }
};

void run() {
  auto device = std::make_unique<ReadClearDevice>();
  auto& peripheral = *device;
  mem::MachineMemory memory(psprecomp::machine::MachineProfile::locked_01g_661(0U),
                            {}, std::move(device));
  cpu::CpuState state(cpu::CoreId::Main, 0x88000000U);
  cpu::MemoryFault fault;
  const std::array<std::uint32_t, 5> code{
      0x3c08bc80U, 0xad090100U, 0x8d0a0100U, 0x8d0b0100U, 0x8d0a0000U};
  for (std::size_t i = 0; i < code.size(); ++i) {
    require(memory.device_write(0x08000000U + static_cast<std::uint32_t>(i * 4U),
                                code[i], 4U, fault), "install instruction");
  }
  state.gpr[9] = 0x12345678U;
  cpu::Interpreter interpreter;
  require(interpreter.step(state, memory).status == cpu::StepStatus::Retired,
          "LUI did not retire");
  const auto before = memory.cosim_checkpoint();
  require(interpreter.step(state, memory).status == cpu::StepStatus::Retired,
          "guest MMIO store did not retire");
  const auto written = memory.cosim_checkpoint();
  require(before.control_state_digest != written.control_state_digest,
          "device mutation absent from checkpoint");
  require(written == memory.cosim_checkpoint() && peripheral.transactions == 1U,
          "checkpoint performed a device read");
  require(interpreter.step(state, memory).status == cpu::StepStatus::Retired &&
          state.gpr[10] == 0x12345678U && peripheral.transactions == 2U,
          "guest read did not observe the register exactly once");
  require(interpreter.step(state, memory).status == cpu::StepStatus::Retired &&
          state.gpr[11] == 0U && peripheral.transactions == 3U,
          "read-to-clear was cached or repeated");

  std::uint32_t value = 0xfeedfaceU;
  const auto accepted = peripheral.transactions;
  for (const auto address : {0x9c800100U, 0xbc800101U, 0xbc800104U}) {
    require(!memory.load(state, address, 4U, value, fault) &&
            value == 0xfeedfaceU, "unsupported address read succeeded");
  }
  require(!memory.load(state, 0xbc800100U, 2U, value, fault),
          "unsupported register width succeeded");
  require(!memory.fetch_u32(state, 0xbc800100U, value, fault),
          "instruction fetch read a device register");
  std::array<std::uint32_t, 4> quad{};
  require(!memory.load_u32x4(state, 0xbc800100U, quad, fault),
          "quad read reached the scalar device");
  require(!memory.load_u32x4_masked(state, 0xbc800100U, 1U, quad, fault),
          "single-lane quad read reached the scalar device");
  require(!memory.store_u32x4_masked(state, 0xbc800100U, 1U, quad, fault),
          "single-lane quad store reached the scalar device");
  state.set_base_privilege(cpu::PrivilegeMode::User);
  require(!memory.load(state, 0x5c800100U, 4U, value, fault),
          "user uncached alias reached kernel peripheral");
  require(peripheral.transactions == accepted,
          "rejected access had a peripheral side effect");

  state.set_base_privilege(cpu::PrivilegeMode::Kernel);
  require(memory.store(state, 0x88002000U, 0xaabbccddU, 4U, fault),
          "cached RAM store rejected");
  require(memory.device_read(0x08002000U, 4U, value, fault) && value == 0U,
          "MMIO integration made dirty RAM coherent");
  require(memory.cache_operation(state, mem::CacheOperation::DataWriteback,
                                  0x88002000U, 4U, fault), "RAM writeback rejected");
  require(memory.device_read(0x08002000U, 4U, value, fault) && value == 0xaabbccddU,
          "writeback failed to reach physical RAM");

  // Real guest exception state must retain the faulting PC and virtual bus
  // address; the endpoint's physical register address must not replace it.
  state.pc = 0x88000010U;
  state.next_pc = state.pc + 4U;
  state.gpr[8] = 0xbc800104U;
  const auto result = interpreter.step(state, memory);
  require(result.status == cpu::StepStatus::ExceptionEntered &&
          state.cop0.epc == 0x88000010U && state.cop0.cause == 0x1cU,
          "unknown peripheral access did not enter guest bus exception");
  require(peripheral.transactions == accepted,
          "rejected guest load changed the device");
}

void ram_configuration() {
  auto device = std::make_unique<mem::BootMemoryController>(0x101U);
  const auto identity = device->checkpoint();
  mem::BootMemoryController other(1U);
  require(identity != other.checkpoint(), "RAM configuration missing from identity");
  mem::MachineMemory memory(psprecomp::machine::MachineProfile::locked_01g_661(0U),
                            {}, std::move(device));
  cpu::CpuState state(cpu::CoreId::Main, 0x88000000U);
  cpu::MemoryFault fault;
  std::uint32_t value{};
  require(memory.store(state, 0x88002000U, 0xaabbccddU, 4U, fault), "RAM store");
  require(memory.load(state, 0xbc100040U, 4U, value, fault) && value == 0x101U,
          "explicit configuration not readable");
  require(memory.store(state, 0xbc100040U, value, 4U, fault), "mode reassertion failed");
  require(memory.device_read(0x08002000U, 4U, value, fault) && value == 0U,
          "configuration reassertion flushed dirty RAM");
  for (auto rejected : {0x100U, 0x102U, 0x103U, 1U}) {
    require(!memory.store(state, 0xbc100040U, rejected, 4U, fault),
            "unsupported configuration transition accepted");
  }
  require(memory.load(state, 0xbc100040U, 4U, value, fault) && value == 0x101U,
          "rejected write changed configuration");
  require(!memory.store(state, 0xbc000000U, 0xccccccccU, 4U, fault),
          "unimplemented memory protection silently accepted");
  require(!memory.load(state, 0xbc100040U, 2U, value, fault), "partial config read accepted");
}
}  // namespace

int main() {
  try {
    run();
    ram_configuration();
    std::cout << "MMIO memory routing tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "MMIO memory routing failed: " << error.what() << '\n';
    return 1;
  }
}
