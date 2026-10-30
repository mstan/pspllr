#include "cpu_state.hpp"
#include "guest_clock.hpp"
#include "import_boundary.hpp"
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

pcpu::CpuState psp_process_main(const std::uint32_t pc) {
  return pcpu::CpuState(
      pcpu::CoreId::Main, pc, pcpu::EntryContext::PspProcess);
}

void test_exact_cpu_state_equality() {
  const pcpu::CpuState baseline(pcpu::CoreId::Main, 0x1000U);
  check(pcpu::same_cpu_state(baseline, baseline),
        "identical CPU state did not compare equal");

  const auto differs = [&](const auto& mutate, const char* field) {
    auto changed = baseline;
    mutate(changed);
    check(!pcpu::same_cpu_state(baseline, changed),
          std::string("CPU state equality omitted ") + field);
  };

  differs([](auto& state) { state.core = pcpu::CoreId::MediaEngine; }, "core");
  differs([](auto& state) { state.gpr[31] = 1U; }, "gpr");
  differs([](auto& state) { state.hi = 1U; }, "hi");
  differs([](auto& state) { state.lo = 1U; }, "lo");
  differs([](auto& state) { state.pc += 4U; }, "pc");
  differs([](auto& state) { state.next_pc += 4U; }, "next_pc");
  differs([](auto& state) { state.in_delay_slot = true; }, "in_delay_slot");
  differs([](auto& state) { state.delay_slot_owner_pc = 1U; },
          "delay_slot_owner_pc");
  differs([](auto& state) { state.ll_valid = true; }, "ll_valid");
  differs([](auto& state) { state.ll_address = 1U; }, "ll_address");
  differs([](auto& state) { state.cp0_status_readback_hazard = true; },
          "cp0_status_readback_hazard");
  differs([](auto& state) { state.interrupt_control_valid = true; },
          "interrupt_control_valid");
  differs([](auto& state) { state.interrupt_control_enabled = true; },
          "interrupt_control_enabled");

  differs([](auto& state) { state.cop0.status = 1U; }, "cop0.status");
  differs([](auto& state) { state.cop0.cause = 1U; }, "cop0.cause");
  differs([](auto& state) {
    state.cop0.status_profile = pcpu::Cop0StatusProfile::InterruptManImInit;
  }, "cop0.status_profile");
  differs([](auto& state) {
    state.cop0.interrupt_latch_profile =
        pcpu::Cop0InterruptLatchProfile::StatusIeIsLatch;
  }, "cop0.interrupt_latch_profile");
  differs([](auto& state) { state.cop0.config = 1U; }, "cop0.config");
  differs([](auto& state) { state.cop0.config_valid = true; },
          "cop0.config_valid");
  differs([](auto& state) { state.cop0.register24 = 1U; },
          "cop0.register24");
  differs([](auto& state) { state.cop0.register24_valid = true; },
          "cop0.register24_valid");
  differs([](auto& state) { state.cop0.epc = 1U; }, "cop0.epc");
  differs([](auto& state) { state.cop0.error_epc = 1U; }, "cop0.error_epc");
  differs([](auto& state) { state.cop0.tag_lo = 1U; }, "cop0.tag_lo");
  differs([](auto& state) { state.cop0.tag_lo_valid = true; },
          "cop0.tag_lo_valid");
  differs([](auto& state) { state.cop0.tag_hi = 1U; }, "cop0.tag_hi");
  differs([](auto& state) { state.cop0.tag_hi_valid = true; },
          "cop0.tag_hi_valid");
  differs([](auto& state) { state.cop0.bad_virtual_address = 1U; },
          "cop0.bad_virtual_address");
  differs([](auto& state) { state.cop0.exception_base = 1U; },
          "cop0.exception_base");
  differs([](auto& state) { state.cop0.exception_base_valid = true; },
          "cop0.exception_base_valid");
  differs([](auto& state) {
    state.cop0.exception_control_profile =
        pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  }, "cop0.exception_control_profile");
  differs([](auto& state) {
    state.cop0.interrupt_control_profile =
        pcpu::Cop0InterruptControlProfile::InterruptManInit;
  }, "cop0.interrupt_control_profile");
  differs([](auto& state) { state.cop0.sccode = 1U; }, "cop0.sccode");
  differs([](auto& state) { state.cop0.control9 = 1U; }, "cop0.control9");
  differs([](auto& state) { state.cop0.control8 = 1U; }, "cop0.control8");
  differs([](auto& state) { state.cop0.control8_valid = true; },
          "cop0.control8_valid");
  differs([](auto& state) { state.cop0.control9_valid = true; },
          "cop0.control9_valid");
  differs([](auto& state) { state.cop0.control18 = 1U; }, "cop0.control18");
  differs([](auto& state) { state.cop0.control18_valid = true; },
          "cop0.control18_valid");
  differs([](auto& state) { state.cop0.control25 = 1U; }, "cop0.control25");
  differs([](auto& state) { state.cop0.control25_valid = true; },
          "cop0.control25_valid");
  differs([](auto& state) { state.cop0.control14 = 1U; }, "cop0.control14");
  differs([](auto& state) { state.cop0.control14_valid = true; },
          "cop0.control14_valid");
  differs([](auto& state) { state.cop0.control15 = 1U; }, "cop0.control15");
  differs([](auto& state) { state.cop0.control15_valid = true; },
          "cop0.control15_valid");
  differs([](auto& state) { state.cop0.interrupt_context = 1U; },
          "cop0.interrupt_context");
  differs([](auto& state) {
    state.cop0.count_compare_profile =
        pcpu::Cop0CountCompareProfile::InterruptManInit;
  }, "cop0.count_compare_profile");
  differs([](auto& state) { state.cop0.count_epoch_valid = true; },
          "cop0.count_epoch_valid");
  differs([](auto& state) { state.cop0.count_epoch_value = 1U; },
          "cop0.count_epoch_value");
  differs([](auto& state) { state.cop0.count_epoch_active_cycle = 1U; },
          "cop0.count_epoch_active_cycle");
  differs([](auto& state) { state.cop0.count_epoch_phase_numerator = 1U; },
          "cop0.count_epoch_phase_numerator");
  differs([](auto& state) { state.cop0.compare_valid = true; },
          "cop0.compare_valid");
  differs([](auto& state) { state.cop0.compare = 1U; }, "cop0.compare");
  differs([](auto& state) { state.cop0.timer_pending_valid = true; },
          "cop0.timer_pending_valid");
  differs([](auto& state) { state.cop0.timer_pending = true; },
          "cop0.timer_pending");
  differs([](auto& state) { state.cop0.timer_deadline_valid = true; },
          "cop0.timer_deadline_valid");
  differs([](auto& state) { state.cop0.timer_deadline_active_cycle = 1U; },
          "cop0.timer_deadline_active_cycle");

  differs([](auto& state) { state.cop1.fpr[31] = 1U; }, "cop1.fpr");
  differs([](auto& state) { state.cop1.fcr31 = 1U; }, "cop1.fcr31");
  differs([](auto& state) { state.vfpu.vpr[127] = 1U; }, "vfpu.vpr");
  differs([](auto& state) { state.vfpu.valid[127] = true; }, "vfpu.valid");
  differs([](auto& state) { state.vfpu.source_prefix.raw = 1U; },
          "vfpu.source_prefix.raw");
  differs([](auto& state) { state.vfpu.source_prefix.valid = true; },
          "vfpu.source_prefix.valid");
  differs([](auto& state) { state.vfpu.source_prefix.pending = true; },
          "vfpu.source_prefix.pending");
  differs([](auto& state) { state.vfpu.target_prefix.raw = 1U; },
          "vfpu.target_prefix.raw");
  differs([](auto& state) { state.vfpu.target_prefix.valid = true; },
          "vfpu.target_prefix.valid");
  differs([](auto& state) { state.vfpu.target_prefix.pending = true; },
          "vfpu.target_prefix.pending");
  differs([](auto& state) { state.vfpu.destination_prefix.raw = 1U; },
          "vfpu.destination_prefix.raw");
  differs([](auto& state) { state.vfpu.destination_prefix.valid = true; },
          "vfpu.destination_prefix.valid");
  differs([](auto& state) { state.vfpu.destination_prefix.pending = true; },
          "vfpu.destination_prefix.pending");

  differs([](auto& state) { state.pending_exception = true; },
          "pending_exception");
  differs([](auto& state) { state.count_active_cycles_valid = true; },
          "count_active_cycles_valid");
  differs([](auto& state) { state.count_active_cycles = 1U; },
          "count_active_cycles");
  differs([](auto& state) { state.retired_cycles = 1U; }, "retired_cycles");
  differs([](auto& state) { state.next_event_deadline = 1U; },
          "next_event_deadline");
  differs([](auto& state) { state.runnable = false; }, "runnable");

  differs([](auto& state) { state.fault.kind = pcpu::FaultKind::DataLoad; },
          "fault.kind");
  differs([](auto& state) { state.fault.pc = 1U; }, "fault.pc");
  differs([](auto& state) { state.fault.address = 1U; }, "fault.address");
  differs([](auto& state) { state.fault.raw_word = 1U; }, "fault.raw_word");
  differs([](auto& state) { state.fault.message = "fault"; },
          "fault.message");
  differs([](auto& state) {
    state.fault.decode.status = psprecomp::allegrex::DecodeStatus::kDecoded;
  }, "fault.decode.status");
  differs([](auto& state) { state.fault.decode.pc = 1U; }, "fault.decode.pc");
  differs([](auto& state) { state.fault.decode.raw_word = 1U; },
          "fault.decode.raw_word");
  differs([](auto& state) {
    state.fault.decode.profile =
        psprecomp::allegrex::CpuProfile::kMediaEngine;
  }, "fault.decode.profile");
  differs([](auto& state) { state.fault.decode.module = "module"; },
          "fault.decode.module");
  differs([](auto& state) { state.fault.decode.segment = "segment"; },
          "fault.decode.segment");
  differs([](auto& state) { state.fault.decode.edge_provenance = "edge"; },
          "fault.decode.edge_provenance");
  differs([](auto& state) {
    state.fault.decode.post_relocation_digest = "digest";
  }, "fault.decode.post_relocation_digest");
  differs([](auto& state) {
    state.fault.decode.last_executable_writer = "writer";
  }, "fault.decode.last_executable_writer");
  differs([](auto& state) {
    state.fault.decode.instruction_visibility_epoch = 1U;
  }, "fault.decode.instruction_visibility_epoch");
  differs([](auto& state) { state.fault.decode.message = "diagnostic"; },
          "fault.decode.message");

  differs([](auto& state) { state.provenance.module = "module"; },
          "provenance.module");
  differs([](auto& state) { state.provenance.segment = "segment"; },
          "provenance.segment");
  differs([](auto& state) { state.provenance.edge = "edge"; },
          "provenance.edge");
  differs([](auto& state) {
    state.provenance.post_relocation_digest = "digest";
  }, "provenance.post_relocation_digest");
  differs([](auto& state) {
    state.provenance.last_executable_writer = "writer";
  }, "provenance.last_executable_writer");
  differs([](auto& state) {
    state.provenance.instruction_visibility_epoch = 1U;
  }, "provenance.instruction_visibility_epoch");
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

  [[nodiscard]] std::uint8_t byte(const std::uint32_t address) const {
    const auto found = bytes_.find(address);
    if (found == bytes_.end()) throw std::runtime_error("test byte is unmapped");
    return found->second;
  }

  bool fetch_u32(const pcpu::CpuState&, const std::uint32_t address,
                 std::uint32_t& value, pcpu::MemoryFault& fault) override {
    return read(address, 4U, value, fault, "instruction fetch is unmapped");
  }

  bool load(const pcpu::CpuState&, const std::uint32_t address,
            const std::uint32_t size, std::uint32_t& value,
            pcpu::MemoryFault& fault) override {
    return read(address, size, value, fault, "data load is unmapped");
  }

  bool store(const pcpu::CpuState&, const std::uint32_t address,
             const std::uint32_t value, const std::uint32_t size,
             pcpu::MemoryFault& fault) override {
    for (std::uint32_t index = 0; index < size; ++index) {
      if (bytes_.find(address + index) == bytes_.end()) {
        fault = {pcpu::MemoryFaultKind::AddressError, address,
                 "data store is unmapped"};
        return false;
      }
    }
    for (std::uint32_t index = 0; index < size; ++index) {
      bytes_[address + index] =
          static_cast<std::uint8_t>(value >> (index * 8U));
    }
    return true;
  }

  bool load_u32x4(const pcpu::CpuState&, const std::uint32_t address,
                  std::array<std::uint32_t, 4>& values,
                  pcpu::MemoryFault& fault) override {
    std::array<std::uint32_t, 4> loaded{};
    for (std::uint32_t index = 0U; index < 4U; ++index) {
      if (!read(address + index * 4U, 4U, loaded[index], fault,
                "quad data load is unmapped")) {
        return false;
      }
    }
    values = loaded;
    return true;
  }

  bool store_u32x4(const pcpu::CpuState&, const std::uint32_t address,
                   const std::array<std::uint32_t, 4>& values,
                   pcpu::MemoryFault& fault) override {
    for (std::uint32_t byte = 0U; byte < 16U; ++byte) {
      if (bytes_.find(address + byte) == bytes_.end()) {
        fault = {pcpu::MemoryFaultKind::AddressError, address + byte,
                 "quad data store is unmapped"};
        return false;
      }
    }
    for (std::uint32_t index = 0U; index < 4U; ++index) {
      for (std::uint32_t byte = 0U; byte < 4U; ++byte) {
        bytes_[address + index * 4U + byte] =
            static_cast<std::uint8_t>(values[index] >> (byte * 8U));
      }
    }
    return true;
  }

  bool load_u32x4_masked(
      const pcpu::CpuState&, const std::uint32_t address,
      const std::uint8_t word_mask,
      std::array<std::uint32_t, 4>& values,
      pcpu::MemoryFault& fault) override {
    ++masked_load_calls;
    last_masked_address = address;
    last_word_mask = word_mask;
    if (reject_masked) {
      fault = {pcpu::MemoryFaultKind::AddressError, address,
               "synthetic masked load rejection"};
      return false;
    }
    auto loaded = values;
    for (std::uint32_t index = 0U; index < 4U; ++index) {
      if ((word_mask & (1U << index)) == 0U) continue;
      if (!read(address + index * 4U, 4U, loaded[index], fault,
                "masked quad data load is unmapped")) {
        return false;
      }
    }
    values = loaded;
    return true;
  }

  bool store_u32x4_masked(
      const pcpu::CpuState&, const std::uint32_t address,
      const std::uint8_t word_mask,
      const std::array<std::uint32_t, 4>& values,
      pcpu::MemoryFault& fault) override {
    ++masked_store_calls;
    last_masked_address = address;
    last_word_mask = word_mask;
    if (reject_masked) {
      fault = {pcpu::MemoryFaultKind::AddressError, address,
               "synthetic masked store rejection"};
      return false;
    }
    for (std::uint32_t index = 0U; index < 4U; ++index) {
      if ((word_mask & (1U << index)) == 0U) continue;
      for (std::uint32_t byte = 0U; byte < 4U; ++byte) {
        if (bytes_.find(address + index * 4U + byte) ==
            bytes_.end()) {
          fault = {pcpu::MemoryFaultKind::AddressError,
                   address + index * 4U + byte,
                   "masked quad data store is unmapped"};
          return false;
        }
      }
    }
    for (std::uint32_t index = 0U; index < 4U; ++index) {
      if ((word_mask & (1U << index)) == 0U) continue;
      put_word(address + index * 4U, values[index]);
    }
    return true;
  }

  pcpu::MemoryCapabilityStatus dispatch_barrier(
      const pcpu::MemoryBarrierReason reason) noexcept override {
    ++barrier_count;
    last_barrier_reason = reason;
    barrier_reasons.push_back(reason);
    return barrier_result;
  }

  pcpu::MemoryCapabilityStatus execute_cache_instruction(
      const pcpu::CpuState&, const std::uint32_t selector,
      const std::uint32_t address, pcpu::MemoryFault& fault) override {
    ++cache_instruction_calls;
    last_cache_selector = selector;
    last_cache_address = address;
    cache_instruction_saw_preceding_barrier =
        !barrier_reasons.empty() &&
        barrier_reasons.back() == pcpu::MemoryBarrierReason::CacheOperation;
    if (cache_instruction_result == pcpu::MemoryCapabilityStatus::Rejected) {
      fault = {pcpu::MemoryFaultKind::BusError, address,
               cache_instruction_rejection_message};
    } else {
      fault = {};
    }
    return cache_instruction_result;
  }

  pcpu::MemoryCapabilityStatus barrier_result{
      pcpu::MemoryCapabilityStatus::Success};
  std::size_t barrier_count{};
  std::vector<pcpu::MemoryBarrierReason> barrier_reasons;
  pcpu::MemoryCapabilityStatus cache_instruction_result{
      pcpu::MemoryCapabilityStatus::Unsupported};
  std::size_t cache_instruction_calls{};
  std::uint32_t last_cache_selector{};
  std::uint32_t last_cache_address{};
  bool cache_instruction_saw_preceding_barrier{};
  std::string cache_instruction_rejection_message{"synthetic cache rejection"};
  std::size_t masked_load_calls{};
  std::size_t masked_store_calls{};
  std::uint32_t last_masked_address{};
  std::uint8_t last_word_mask{};
  bool reject_masked{};
  pcpu::MemoryBarrierReason last_barrier_reason{
      pcpu::MemoryBarrierReason::Synchronization};

 private:
  bool read(const std::uint32_t address, const std::uint32_t size,
            std::uint32_t& value, pcpu::MemoryFault& fault,
            const char* message) const {
    value = 0U;
    for (std::uint32_t index = 0; index < size; ++index) {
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

  bool load(const pcpu::CpuState&, const std::uint32_t address,
            std::uint32_t, std::uint32_t&,
            pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, address,
             "synthetic data bus load error"};
    return false;
  }

  bool store(const pcpu::CpuState&, const std::uint32_t address,
             std::uint32_t, std::uint32_t,
             pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, address,
             "synthetic data bus store error"};
    return false;
  }

  bool load_u32x4(const pcpu::CpuState&, const std::uint32_t address,
                  std::array<std::uint32_t, 4>&,
                  pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, address,
             "synthetic quad data bus load error"};
    return false;
  }

  bool store_u32x4(const pcpu::CpuState&, const std::uint32_t address,
                   const std::array<std::uint32_t, 4>&,
                   pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, address,
             "synthetic quad data bus store error"};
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

constexpr std::uint32_t bne(const std::uint8_t rs, const std::uint8_t rt,
                            const std::int16_t immediate) {
  return 0x14000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t branch(const std::uint8_t opcode,
                               const std::uint8_t rs,
                               const std::uint8_t rt,
                               const std::int16_t immediate) {
  return (static_cast<std::uint32_t>(opcode) << 26U) |
         (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t r_word(const std::uint8_t function,
                               const std::uint8_t rs,
                               const std::uint8_t rt,
                               const std::uint8_t rd,
                               const std::uint8_t shift = 0U) {
  return (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U) |
         (static_cast<std::uint32_t>(shift) << 6U) | function;
}

constexpr std::uint32_t i_word(const std::uint8_t opcode,
                               const std::uint8_t rs,
                               const std::uint8_t rt,
                               const std::uint16_t immediate) {
  return (static_cast<std::uint32_t>(opcode) << 26U) |
         (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) | immediate;
}

constexpr std::uint32_t special3_word(const std::uint32_t match,
                                      const std::uint8_t rs,
                                      const std::uint8_t rt,
                                      const std::uint8_t field_11,
                                      const std::uint8_t lsb) {
  return match | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         (static_cast<std::uint32_t>(field_11) << 11U) |
         (static_cast<std::uint32_t>(lsb) << 6U);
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

constexpr std::uint32_t ll(const std::uint8_t rt, const std::uint8_t rs,
                           const std::int16_t immediate) {
  return 0xc0000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t sc(const std::uint8_t rt, const std::uint8_t rs,
                           const std::int16_t immediate) {
  return 0xe0000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t jr(const std::uint8_t rs) {
  return (static_cast<std::uint32_t>(rs) << 21U) | 0x08U;
}

constexpr std::uint32_t syscall(const std::uint32_t code20) {
  return ((code20 & 0xfffffU) << 6U) | 0x0cU;
}

constexpr std::uint32_t breakpoint(const std::uint32_t code20) {
  return ((code20 & 0xfffffU) << 6U) | 0x0dU;
}

constexpr std::uint32_t cop1_move(const bool to_cop1,
                                  const std::uint8_t gpr,
                                  const std::uint8_t fpr) {
  return (to_cop1 ? 0x44800000U : 0x44000000U) |
         (static_cast<std::uint32_t>(gpr) << 16U) |
         (static_cast<std::uint32_t>(fpr) << 11U);
}

constexpr std::uint32_t cop0_move(const bool to_cop0,
                                  const std::uint8_t gpr,
                                  const std::uint8_t rd) {
  return (to_cop0 ? 0x40800000U : 0x40000000U) |
         (static_cast<std::uint32_t>(gpr) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U);
}

constexpr std::uint32_t cop0_control(const bool write,
                                     const std::uint8_t gpr,
                                     const std::uint8_t rd) {
  return (write ? 0x40c00000U : 0x40400000U) |
         (static_cast<std::uint32_t>(gpr) << 16U) |
         (static_cast<std::uint32_t>(rd) << 11U);
}

constexpr std::uint32_t cop1_mov_s(const std::uint8_t destination,
                                   const std::uint8_t source) {
  return 0x46000006U | (static_cast<std::uint32_t>(source) << 11U) |
         (static_cast<std::uint32_t>(destination) << 6U);
}

constexpr std::uint32_t cop1_sign_s(const bool negate,
                                    const std::uint8_t destination,
                                    const std::uint8_t source) {
  return (negate ? 0x46000007U : 0x46000005U) |
         (static_cast<std::uint32_t>(source) << 11U) |
         (static_cast<std::uint32_t>(destination) << 6U);
}

constexpr std::uint32_t cop1_compare_s(const std::uint8_t cond,
                                       const std::uint8_t fs,
                                       const std::uint8_t ft) {
  return 0x46000030U | (static_cast<std::uint32_t>(cond) & 0xFU) |
         (static_cast<std::uint32_t>(ft) << 16U) |
         (static_cast<std::uint32_t>(fs) << 11U);
}

// TRUNC.W.S/CEIL.W.S/FLOOR.W.S/CVT.W.S: format-16 (S), same (FS, FD) shape
// as ABS.S/NEG.S, distinguished by the funct field (0x0D/0x0E/0x0F/0x24).
constexpr std::uint32_t cop1_convert_w_s(const std::uint32_t function,
                                         const std::uint8_t destination,
                                         const std::uint8_t source) {
  return 0x46000000U | function |
         (static_cast<std::uint32_t>(source) << 11U) |
         (static_cast<std::uint32_t>(destination) << 6U);
}

// ADD.S/SUB.S/MUL.S/DIV.S: format-16 (S), (FT, FS, FD) operands, functs
// 0x00-0x03. SQRT.S (funct 0x04) shares the (FS, FD) shape with ABS.S/NEG.S/
// the W.S conversions and reuses cop1_convert_w_s below.
constexpr std::uint32_t cop1_arith_s(const std::uint32_t function,
                                     const std::uint8_t destination,
                                     const std::uint8_t source1,
                                     const std::uint8_t source2) {
  return 0x46000000U | function |
         (static_cast<std::uint32_t>(source2) << 16U) |
         (static_cast<std::uint32_t>(source1) << 11U) |
         (static_cast<std::uint32_t>(destination) << 6U);
}

// CVT.S.W: format-20 (W), the only member of the scalar-COP1 convert slice
// with a different fmt field (20 rather than 16).
constexpr std::uint32_t cop1_cvt_s_w(const std::uint8_t destination,
                                     const std::uint8_t source) {
  return 0x46800020U | (static_cast<std::uint32_t>(source) << 11U) |
         (static_cast<std::uint32_t>(destination) << 6U);
}

constexpr std::uint32_t cop1_control(const bool write,
                                     const std::uint8_t gpr,
                                     const std::uint8_t control) {
  return (write ? 0x44c00000U : 0x44400000U) |
         (static_cast<std::uint32_t>(gpr) << 16U) |
         (static_cast<std::uint32_t>(control) << 11U);
}

constexpr std::uint32_t cop1_branch(const std::uint32_t match,
                                    const std::int16_t immediate) {
  return match | static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t cop1_memory(const bool store,
                                    const std::uint8_t ft,
                                    const std::uint8_t base,
                                    const std::int16_t immediate) {
  return (store ? 0xe4000000U : 0xc4000000U) |
         (static_cast<std::uint32_t>(base) << 21U) |
         (static_cast<std::uint32_t>(ft) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t vfpu_move(const bool to_vfpu,
                                  const std::uint8_t gpr,
                                  const std::uint8_t vpr) {
  return (to_vfpu ? 0x48e00000U : 0x48600000U) |
         (static_cast<std::uint32_t>(gpr) << 16U) | (vpr & 0x7fU);
}

constexpr std::uint32_t vfpu_memory(const std::uint32_t match,
                                    const std::uint8_t vector,
                                    const std::uint8_t base,
                                    const std::int16_t word_offset) {
  return match | (static_cast<std::uint32_t>(base) << 21U) |
         (static_cast<std::uint32_t>(vector & 0x1fU) << 16U) |
         ((static_cast<std::uint16_t>(word_offset) & 0x3fffU) << 2U) |
         ((vector >> 5U) & ((match == 0xc8000000U ||
                             match == 0xe8000000U)
                                ? 3U
                                : 1U));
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

  // HW-CPU-002-LLSC-001 observed this exact local intervention: one ordinary
  // same-agent SW to the reserved word did not unconditionally clear the
  // reservation. Keep the regression to that single instruction; the record
  // does not authorize a longer control-flow or scheduling claim.
  memory.put_word(base + 0x30U, sw(11U, 0U, 0x100));
  pcpu::CpuState reservation(pcpu::CoreId::Main, base + 0x30U);
  reservation.write_gpr(11U, 0xa5a55a5aU);
  reservation.ll_valid = true;
  reservation.ll_address = 0x100U;
  check(interpreter.step(reservation, memory).status ==
                pcpu::StepStatus::Retired &&
            memory.word(0x100U) == 0xa5a55a5aU &&
            reservation.ll_valid && reservation.ll_address == 0x100U,
        "one ordinary same-agent word store cleared the LL/SC reservation");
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

  // LL/SC were promoted to executable (HW-CPU-002-LLSC-001/-002). CACHE has
  // only an executable ordering binding here: selector, cache-state, and
  // cross-agent behavior remain HW-gated unless a memory backend explicitly
  // admits one exact operation.
  memory.put_word(0x3004U, i_word(0x2FU, 0U, 8U, 0U));
  pcpu::CpuState metadata(pcpu::CoreId::Main, 0x3004U);
  check(interpreter.step(metadata, memory).status == pcpu::StepStatus::Faulted &&
            metadata.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
            metadata.fault.message.find("HW-CACHE-001/HW-CACHE-002") !=
                std::string::npos,
        "unsupported CACHE instruction lost its historical diagnostic");

  memory.put_word(0x3014U, 0x460208C0U);  // add.s f3,f1,f2: gated.
  pcpu::CpuState blocked_cop1(pcpu::CoreId::Main, 0x3014U);
  blocked_cop1.cop0.status = 1U << 29U;
  blocked_cop1.write_gpr(8U, 0x12345678U);
  blocked_cop1.write_fpr(1U, 0x7FA12345U);
  blocked_cop1.write_fpr(2U, 0x3F800000U);
  blocked_cop1.write_fpr(3U, 0x80000000U);
  blocked_cop1.cop1.fcr31 = 0x0181FFFFU;
  const auto blocked_fprs = blocked_cop1.cop1.fpr;
  check(interpreter.step(blocked_cop1, memory).status ==
                pcpu::StepStatus::Faulted &&
            blocked_cop1.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            blocked_cop1.pc == 0x3014U &&
            blocked_cop1.next_pc == 0x3018U &&
            blocked_cop1.read_gpr(8U) == 0x12345678U &&
            blocked_cop1.cop1.fpr == blocked_fprs &&
            blocked_cop1.cop1.fcr31 == 0x0181FFFFU &&
            blocked_cop1.retired_cycles == 0U,
        "recognized scalar COP1 instruction changed state before its gate");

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

void test_sync_ordering_barrier() {
  constexpr std::uint32_t base = 0x3040U;
  SparseMemory memory;
  memory.map_zero(base, 0x20U);
  memory.put_word(base, 0x0000000fU);
  pcpu::Interpreter interpreter;

  for (const auto core : {pcpu::CoreId::Main, pcpu::CoreId::MediaEngine}) {
    memory.barrier_result = pcpu::MemoryCapabilityStatus::Success;
    memory.barrier_count = 0U;
    pcpu::CpuState state(core, base);
    state.write_gpr(8U, 0x12345678U);
    state.hi = 0x11223344U;
    state.lo = 0x55667788U;
    state.ll_valid = true;
    state.ll_address = 0x08801234U;
    state.cop1.fcr31 = 0x0181ffffU;
    state.vfpu.source_prefix = {0x12345U, true, true};
    state.provenance = {"sync.prx", ".text", "pinned sync vector",
                        "sha256:sync", "loader", 19U};
    const auto before = state;
    auto expected = before;
    expected.pc = base + 4U;
    expected.next_pc = base + 8U;
    const auto result = interpreter.step(state, memory);
    check(result.status == pcpu::StepStatus::Retired &&
              result.instruction != nullptr &&
              result.instruction->id ==
                  psprecomp::allegrex::InstructionId::kSync &&
              memory.barrier_count == 1U &&
              memory.last_barrier_reason ==
                  pcpu::MemoryBarrierReason::Synchronization &&
              pcpu::same_cpu_state(state, expected),
          "SYNC did not retire exactly once after one shared ordering barrier");
  }

  memory.put_word(base, beq(0U, 0U, 2));
  memory.put_word(base + 4U, 0x0000000fU);
  memory.barrier_count = 0U;
  pcpu::CpuState delay(pcpu::CoreId::Main, base);
  check(interpreter.step(delay, memory).status == pcpu::StepStatus::Retired &&
            delay.in_delay_slot &&
            interpreter.step(delay, memory).status ==
                pcpu::StepStatus::Retired &&
            memory.barrier_count == 1U &&
            delay.pc == base + 12U && delay.next_pc == base + 16U &&
            !delay.in_delay_slot && delay.delay_slot_owner_pc == 0U,
        "delay-slot SYNC lost ordering or control-flow retirement");

  memory.put_word(base, 0x0000000fU);
  memory.barrier_result = pcpu::MemoryCapabilityStatus::Rejected;
  memory.barrier_count = 0U;
  pcpu::CpuState rejected(pcpu::CoreId::Main, base);
  rejected.write_gpr(8U, 0x12345678U);
  rejected.hi = 0x11223344U;
  rejected.lo = 0x55667788U;
  rejected.retired_cycles = 23U;
  rejected.provenance = {"sync.prx", ".text", "rejected barrier",
                         "sha256:sync", "loader", 20U};
  const auto before_rejection = rejected;
  const auto rejected_result = interpreter.step(rejected, memory);
  auto architectural_after = rejected;
  architectural_after.fault = before_rejection.fault;
  architectural_after.runnable = before_rejection.runnable;
  check(rejected_result.status == pcpu::StepStatus::Faulted &&
            rejected.fault.kind == pcpu::FaultKind::MemoryBarrierRejected &&
            rejected.fault.raw_word == 0x0000000fU &&
            rejected.pc == base && rejected.next_pc == base + 4U &&
            rejected.retired_cycles == 23U &&
            memory.barrier_count == 1U &&
            memory.last_barrier_reason ==
                pcpu::MemoryBarrierReason::Synchronization &&
            pcpu::same_cpu_state(architectural_after, before_rejection),
        "rejected SYNC barrier exposed guest effects or retired");
}

void test_cache_fail_closed_ordering() {
  constexpr std::uint32_t base = 0x30a0U;
  constexpr std::uint32_t handler = 0x3180U;
  constexpr std::uint32_t ie = 1U << 0U;
  constexpr std::uint32_t ip2 = 1U << 10U;
  // CACHE 0x1f,-4(t0). The selector and address are deliberately not given
  // semantics by this test; only the structural ordering boundary is covered.
  constexpr std::uint32_t cache = i_word(0x2fU, 8U, 0x1fU, -4);
  pcpu::Interpreter interpreter;
  struct BoundaryHooks final : pcpu::SchedulerHooks {
    bool before_barrier(pcpu::BarrierReason, pcpu::CoreId, pcpu::CoreId,
                        std::uint64_t) noexcept override {
      return true;
    }
    void deliver_event(const pcpu::ScheduledEvent&, pcpu::CpuState&,
                       pcpu::CpuState&) noexcept override {}
  };

  {
    SparseMemory memory;
    memory.map_zero(base, 8U);
    memory.put_word(base, cache);
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.write_gpr(8U, 0x08804000U);
    state.retired_cycles = 9U;
    const auto before = state;
    const auto result = interpreter.step(state, memory);
    auto architectural_after = state;
    architectural_after.fault = before.fault;
    architectural_after.runnable = before.runnable;
    check(result.status == pcpu::StepStatus::Faulted &&
              state.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
              state.fault.message.find("HW-CACHE-001/HW-CACHE-002") !=
                  std::string::npos &&
              memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::CacheOperation} &&
              memory.cache_instruction_calls == 1U &&
              memory.cache_instruction_saw_preceding_barrier &&
              memory.last_cache_selector == 0x1fU &&
              memory.last_cache_address == 0x08803ffcU &&
              pcpu::same_cpu_state(architectural_after, before),
          "CACHE did not invoke exactly one pre-effect fail-closed barrier");
  }

  {
    SparseMemory memory;
    memory.map_zero(base, 8U);
    memory.put_word(base, i_word(0x2fU, 8U, 0x14U, -16));
    memory.cache_instruction_result = pcpu::MemoryCapabilityStatus::Success;
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.write_gpr(8U, 8U);
    const auto result = interpreter.step(state, memory);
    check(result.status == pcpu::StepStatus::Retired &&
              state.pc == base + 4U && state.next_pc == base + 8U &&
              memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::CacheOperation} &&
              memory.cache_instruction_calls == 1U &&
              memory.cache_instruction_saw_preceding_barrier &&
              memory.last_cache_selector == 0x14U &&
              memory.last_cache_address == 0xfffffff8U,
          "successful CACHE capability did not retire with raw selector or wrapped EA");
  }

  {
    SparseMemory memory;
    memory.map_zero(base, 8U);
    memory.put_word(base, cache);
    memory.cache_instruction_result = pcpu::MemoryCapabilityStatus::Rejected;
    memory.cache_instruction_rejection_message = "synthetic cache rejection with details";
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.write_gpr(8U, 0x08804000U);
    const auto before = state;
    const auto result = interpreter.step(state, memory);
    auto architectural_after = state;
    architectural_after.fault = before.fault;
    architectural_after.runnable = before.runnable;
    check(result.status == pcpu::StepStatus::Faulted &&
              state.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
              state.fault.message.find("synthetic cache rejection with details") !=
                  std::string::npos &&
              memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::CacheOperation} &&
              memory.cache_instruction_calls == 1U &&
              memory.cache_instruction_saw_preceding_barrier &&
              pcpu::same_cpu_state(architectural_after, before),
          "rejected CACHE capability did not preserve frontier and diagnostic");
  }

  {
    SparseMemory memory;
    memory.map_zero(base, 0x20U);
    memory.put_word(base, beq(0U, 0U, 2));
    memory.put_word(base + 4U, cache);
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
              state.in_delay_slot && state.delay_slot_owner_pc == base,
          "CACHE delay-slot setup did not enter the delay frontier");
    const auto before = state;
    const auto result = interpreter.step(state, memory);
    auto architectural_after = state;
    architectural_after.fault = before.fault;
    architectural_after.runnable = before.runnable;
    check(result.status == pcpu::StepStatus::Faulted &&
              state.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
              memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::CacheOperation} &&
              memory.cache_instruction_calls == 1U &&
              memory.cache_instruction_saw_preceding_barrier &&
              state.pc == base + 4U && state.next_pc == base + 12U &&
              state.in_delay_slot && state.delay_slot_owner_pc == base &&
              pcpu::same_cpu_state(architectural_after, before),
          "delay-slot CACHE unsupported path damaged its coherent frontier");
  }

  {
    SparseMemory memory;
    memory.map_zero(base, 0x20U);
    memory.put_word(base, beq(0U, 0U, 2));
    memory.put_word(base + 4U, cache);
    memory.cache_instruction_result = pcpu::MemoryCapabilityStatus::Success;
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
              state.in_delay_slot && state.delay_slot_owner_pc == base,
          "successful CACHE delay-slot setup did not enter the delay frontier");
    const auto result = interpreter.step(state, memory);
    check(result.status == pcpu::StepStatus::Retired &&
              memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::CacheOperation} &&
              memory.cache_instruction_calls == 1U &&
              memory.cache_instruction_saw_preceding_barrier &&
              state.pc == base + 12U && state.next_pc == base + 16U &&
              !state.in_delay_slot && state.delay_slot_owner_pc == 0U,
          "successful delay-slot CACHE did not retire through the branch frontier");
  }

  {
    SparseMemory memory;
    memory.map_zero(base, 4U);
    memory.put_word(base, cache);
    memory.barrier_result = pcpu::MemoryCapabilityStatus::Rejected;
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    const auto before = state;
    const auto rejected = interpreter.step(state, memory);
    auto architectural_after = state;
    architectural_after.fault = before.fault;
    architectural_after.runnable = before.runnable;
    check(rejected.status == pcpu::StepStatus::Faulted &&
              state.fault.kind == pcpu::FaultKind::MemoryBarrierRejected &&
              memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::CacheOperation} &&
              memory.cache_instruction_calls == 0U &&
              pcpu::same_cpu_state(architectural_after, before),
          "rejected CACHE barrier changed guest state or called the operation");
    memory.barrier_result = pcpu::MemoryCapabilityStatus::Success;
    state.runnable = true;
    state.fault = {};
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Faulted &&
              state.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
              memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::CacheOperation,
                              pcpu::MemoryBarrierReason::CacheOperation},
          "CACHE barrier rejection was not retryable at the same instruction");
  }

  {
    SparseMemory memory;
    memory.map_zero(base, 4U);
    memory.put_word(base, cache);
    memory.barrier_result = pcpu::MemoryCapabilityStatus::Rejected;
    auto main = psp_process_main(base);
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    scheduler.schedule(0U, pcpu::CoreId::Main, 90U);
    BoundaryHooks hooks;
    pcpu::InstructionTiming timing;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing, &hooks);
    check(result.reason == pcpu::StopReason::BarrierRejected &&
              result.events == 0U && result.instructions == 0U &&
              main.pc == base && main.retired_cycles == 0U &&
              memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::ScheduledEvent} &&
              memory.cache_instruction_calls == 0U,
          "rejected due-event barrier reached the CACHE operation");
  }

  {
    SparseMemory memory;
    memory.map_zero(base, 4U);
    memory.put_word(base, cache);
    auto main = psp_process_main(base);
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    scheduler.schedule(0U, pcpu::CoreId::Main, 90U);
    BoundaryHooks hooks;
    pcpu::InstructionTiming timing;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing, &hooks);
    check(result.reason == pcpu::StopReason::CpuFault && result.events == 1U &&
              result.instructions == 0U && main.pc == base &&
              main.retired_cycles == 0U &&
              memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::ScheduledEvent,
                              pcpu::MemoryBarrierReason::CacheOperation} &&
              memory.cache_instruction_calls == 1U &&
              memory.cache_instruction_saw_preceding_barrier,
          "due event did not preempt CACHE before its ordering barrier");
  }

  {
    SparseMemory memory;
    memory.map_zero(base, 4U);
    memory.map_zero(handler, 4U);
    memory.put_word(base, cache);
    memory.put_word(handler, addiu(2U, 0U, 7));
    auto main = psp_process_main(base);
    main.cop0.status = ie | ip2;
    main.cop0.cause = ip2;
    main.cop0.exception_base = handler;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    BoundaryHooks hooks;
    pcpu::InstructionTiming timing;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing, &hooks);
    check(result.reason == pcpu::StopReason::InstructionBudget &&
              result.interrupts == 1U && result.instructions == 1U &&
              main.cop0.epc == base && main.pc == handler + 4U &&
              main.read_gpr(2U) == 7U &&
              memory.barrier_reasons ==
                  std::vector{pcpu::MemoryBarrierReason::InterruptAdmission} &&
              memory.cache_instruction_calls == 0U,
          "eligible interrupt did not preempt CACHE before its barrier");
  }
}

void test_main_interrupt_control_family() {
  constexpr std::uint32_t base = 0x30c0U;
  constexpr std::uint32_t ip2 = 1U << 10U;
  SparseMemory memory;
  memory.map_zero(base, 0x40U);
  memory.put_word(base + 0U, 0x70020024U);   // mfic v0,$0
  memory.put_word(base + 4U, 0x70030026U);   // mtic v1,$0
  memory.put_word(base + 8U, 0x70040024U);   // mfic a0,$0
  memory.put_word(base + 12U, 0x70050026U);  // mtic a1,$0
  memory.put_word(base + 16U, 0x70060024U);  // mfic a2,$0
  pcpu::Interpreter interpreter;

  const pcpu::CpuState reset(pcpu::CoreId::Main, base);
  const auto process = psp_process_main(base);
  const pcpu::CpuState media_process(
      pcpu::CoreId::MediaEngine, base, pcpu::EntryContext::PspProcess);
  check(!reset.interrupt_control_valid &&
            !reset.interrupt_control_enabled &&
            process.interrupt_control_valid &&
            process.interrupt_control_enabled &&
            !media_process.interrupt_control_valid &&
            !media_process.interrupt_control_enabled,
        "HW-IRQ-002 process-entry latch leaked into reset or ME state");

  auto state = process;
  state.write_gpr(3U, 0U);
  state.write_gpr(5U, 1U);
  state.cop0.status = 1U | ip2;
  state.cop0.cause = ip2;
  check(interpreter.interrupt_requested(state) &&
            interpreter.step(state, memory).status ==
                pcpu::StepStatus::Retired &&
            state.read_gpr(2U) == 1U &&
            interpreter.step(state, memory).status ==
                pcpu::StepStatus::Retired &&
            state.interrupt_control_valid &&
            !state.interrupt_control_enabled &&
            !interpreter.interrupt_requested(state) &&
            interpreter.step(state, memory).status ==
                pcpu::StepStatus::Retired &&
            state.read_gpr(4U) == 0U &&
            interpreter.step(state, memory).status ==
                pcpu::StepStatus::Retired &&
            state.interrupt_control_enabled &&
            interpreter.interrupt_requested(state) &&
            interpreter.step(state, memory).status ==
                pcpu::StepStatus::Retired &&
            state.read_gpr(6U) == 1U &&
            state.pc == base + 20U,
        "Main kernel MFIC/MTIC did not expose the hardware-pinned immediate "
        "0/1 latch");

  memory.put_word(base + 20U, 0x70070026U);  // mtic a3,$0
  auto non_boolean = psp_process_main(base + 20U);
  non_boolean.write_gpr(7U, 2U);
  const auto non_boolean_before = non_boolean;
  check(interpreter.step(non_boolean, memory).status ==
                pcpu::StepStatus::Faulted &&
            non_boolean.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            non_boolean.pc == non_boolean_before.pc &&
            non_boolean.next_pc == non_boolean_before.next_pc &&
            non_boolean.interrupt_control_valid &&
            non_boolean.interrupt_control_enabled,
        "unproven non-boolean MTIC input exposed architectural effects");

  auto unseeded = reset;
  check(interpreter.step(unseeded, memory).status ==
                pcpu::StepStatus::Faulted &&
            unseeded.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            !unseeded.interrupt_control_valid &&
            unseeded.read_gpr(2U) == 0U,
        "unproven MFIC reset value was invented");

  auto user = process;
  user.set_base_privilege(pcpu::PrivilegeMode::User);
  const auto user_before = user;
  check(interpreter.step(user, memory).status ==
                pcpu::StepStatus::Faulted &&
            user.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
            user.pc == user_before.pc &&
            user.read_gpr(2U) == user_before.read_gpr(2U) &&
            user.interrupt_control_enabled,
        "unproven user-mode MFIC behavior was invented");

  pcpu::CpuState media(pcpu::CoreId::MediaEngine, base);
  const auto media_before = media;
  check(interpreter.step(media, memory).status ==
                pcpu::StepStatus::Faulted &&
            media.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
            media.pc == media_before.pc &&
            !media.interrupt_control_valid,
        "Main-only HW-IRQ-002 evidence leaked into the Media Engine");
}

// HW-MTIC-STATUS-IE-001: under the opt-in latch profile the MFIC/MTIC latch is
// CP0 Status bit 0. Without the profile the HW-IRQ-002 separate-latch model
// above is unchanged.
void test_main_interrupt_latch_profile_status_ie() {
  constexpr std::uint32_t base = 0x3100U;
  constexpr std::uint32_t ip2 = 1U << 10U;
  constexpr std::uint32_t entry_status = 0x00088601U;  // CU0, IM7, IM2, IM1, IE
  SparseMemory memory;
  memory.map_zero(base, 0x40U);
  memory.put_word(base + 0U, 0x70000026U);   // mtic zero,$0
  memory.put_word(base + 4U, 0x40026000U);   // mfc0 v0,Status
  memory.put_word(base + 8U, 0x70030024U);   // mfic v1,$0
  memory.put_word(base + 12U, 0x70050026U);  // mtic a1,$0   (a1 == 1)
  memory.put_word(base + 16U, 0x40066000U);  // mfc0 a2,Status
  memory.put_word(base + 20U, 0x70070024U);  // mfic a3,$0
  memory.put_word(base + 24U, 0x408E6000U);  // mtc0 t6,Status (reboot-mask form)
  memory.put_word(base + 28U, 0x70080024U);  // mfic t0,$0
  pcpu::Interpreter interpreter;

  auto state = psp_process_main(base);
  state.cop0.interrupt_latch_profile =
      pcpu::Cop0InterruptLatchProfile::StatusIeIsLatch;
  state.cop0.status = entry_status;
  state.cop0.cause = 0U;
  state.write_gpr(5U, 1U);
  state.write_gpr(14U, entry_status & 0xffbffff9U);
  const auto requested_with_ip2 = [&](pcpu::CpuState& probe) {
    probe.cop0.cause = ip2;
    const bool requested = interpreter.interrupt_requested(probe);
    probe.cop0.cause = 0U;
    return requested;
  };

  check(requested_with_ip2(state) &&
            interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            state.cop0.status == (entry_status & ~1U) &&
            state.interrupt_control_valid && !state.interrupt_control_enabled &&
            !requested_with_ip2(state) &&
            interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            state.read_gpr(2U) == (entry_status & ~1U) &&
            interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            state.read_gpr(3U) == 0U &&
            interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            state.cop0.status == entry_status &&
            state.interrupt_control_enabled && requested_with_ip2(state) &&
            interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            state.read_gpr(6U) == entry_status &&
            interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            state.read_gpr(7U) == 1U &&
            state.pc == base + 24U,
        "HW-MTIC-STATUS-IE-001 profile did not make MTIC write and MFIC read "
        "CP0 Status bit 0");

  // An admitted MTC0 Status keeps the mirror exact and leaves mfic readable.
  check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            state.cop0.status == entry_status &&
            state.interrupt_control_valid && state.interrupt_control_enabled &&
            !state.cp0_status_readback_hazard &&
            interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            state.read_gpr(8U) == 1U &&
            state.pc == base + 32U,
        "HW-MTIC-STATUS-IE-001 profile lost the latch mirror across an "
        "admitted MTC0 Status");

  // mfic under the profile reads Status bit 0 even while the MFC0 Status
  // readback hazard is set: hardware showed the value at zero distance.
  auto hazard = psp_process_main(base + 8U);
  hazard.cop0.interrupt_latch_profile =
      pcpu::Cop0InterruptLatchProfile::StatusIeIsLatch;
  hazard.cop0.status = entry_status;
  hazard.cp0_status_readback_hazard = true;
  check(interpreter.step(hazard, memory).status == pcpu::StepStatus::Retired &&
            hazard.read_gpr(3U) == 1U,
        "HW-MTIC-STATUS-IE-001 mfic was blocked by the MFC0 Status hazard");

  // Without a seeded latch Status bit 0 is the authority under the profile.
  pcpu::CpuState unseeded(pcpu::CoreId::Main, base + 8U);
  unseeded.cop0.interrupt_latch_profile =
      pcpu::Cop0InterruptLatchProfile::StatusIeIsLatch;
  unseeded.cop0.status = entry_status;
  check(!unseeded.interrupt_control_valid &&
            interpreter.step(unseeded, memory).status == pcpu::StepStatus::Retired &&
            unseeded.read_gpr(3U) == 1U,
        "HW-MTIC-STATUS-IE-001 mfic did not read Status bit 0 without a latch seed");

  // A mirror that disagrees with Status is a model inconsistency, not a guess.
  auto mismatch = psp_process_main(base);
  mismatch.cop0.interrupt_latch_profile =
      pcpu::Cop0InterruptLatchProfile::StatusIeIsLatch;
  mismatch.cop0.status = entry_status & ~1U;  // IE clear, mirror says enabled
  const auto mismatch_before = mismatch;
  check(interpreter.step(mismatch, memory).status == pcpu::StepStatus::Faulted &&
            mismatch.fault.kind == pcpu::FaultKind::InvalidCpuState &&
            mismatch.pc == mismatch_before.pc &&
            mismatch.cop0.status == mismatch_before.cop0.status &&
            mismatch.interrupt_control_enabled,
        "HW-MTIC-STATUS-IE-001 mirror mismatch was silently repaired");

  // Profile off: the separate HW-IRQ-002 latch, Status bit 0 untouched.
  auto separate = psp_process_main(base);
  separate.cop0.status = entry_status;
  check(interpreter.step(separate, memory).status == pcpu::StepStatus::Retired &&
            separate.cop0.status == entry_status &&
            !separate.interrupt_control_enabled &&
            interpreter.step(separate, memory).status == pcpu::StepStatus::Retired &&
            separate.read_gpr(2U) == entry_status &&
            interpreter.step(separate, memory).status == pcpu::StepStatus::Retired &&
            separate.read_gpr(3U) == 0U,
        "the profile-off MTIC path changed Status bit 0");
}

void test_software_cause_rmw_profile() {
  constexpr std::uint32_t base = 0x3340U;
  SparseMemory memory;
  // Original ThreadMan sequence; this is a synthetic-state contract test.
  memory.put_word(base, 0x40026800U);
  memory.put_word(base + 4U, 0x34420200U);
  memory.put_word(base + 8U, 0x40826800U);
  pcpu::Interpreter interpreter;
  const auto ready = [&]() {
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.cop0.interrupt_dispatch_profile =
        pcpu::Cop0InterruptDispatchProfile::InterruptMan01gSoftwareCauseRmw;
    state.cop0.interrupt_latch_profile =
        pcpu::Cop0InterruptLatchProfile::StatusIeIsLatch;
    state.cop0.config = 0x480U;
    state.cop0.config_valid = true;
    state.cop0.status = 0x8600U;
    state.cop0.cause = 0x80000000U;
    state.interrupt_control_valid = true;
    state.interrupt_control_enabled = false;
    return state;
  };
  auto original = ready();
  for (unsigned i = 0; i < 3U; ++i) {
    check(interpreter.step(original, memory).status == pcpu::StepStatus::Retired,
          "original ThreadMan software Cause RMW did not retire");
  }
  check(original.pc == base + 12U && original.cop0.cause == 0x80000200U &&
            original.read_gpr(2U) == 0x80000200U &&
            original.cop0.status == 0x8600U && !original.interrupt_control_enabled,
        "software IP1 RMW changed unrelated Cause/Status/latch state");

  // Timer IP7 is synthesized, and INTC IP2 is device-owned. Software writes
  // must neither copy the former into raw Cause nor acknowledge the latter.
  auto timer = ready();
  timer.pc = base + 8U;
  timer.next_pc = base + 12U;
  timer.cop0.cause = 0x80000400U;
  timer.cop0.count_compare_profile = pcpu::Cop0CountCompareProfile::InterruptManInit;
  timer.cop0.timer_pending_valid = true;
  timer.cop0.timer_pending = true;
  timer.write_gpr(2U, 0x80008700U);
  check(interpreter.step(timer, memory).status == pcpu::StepStatus::Retired &&
            timer.cop0.cause == 0x80000700U && timer.cop0.timer_pending &&
            pcpu::cop0_effective_cause(timer.cop0) == 0x80008700U,
        "software Cause RMW corrupted independent timer or device pending");
  timer.pc = base + 8U;
  timer.next_pc = base + 12U;
  timer.write_gpr(2U, 0x80008400U);
  check(interpreter.step(timer, memory).status == pcpu::StepStatus::Retired &&
            timer.cop0.cause == 0x80000400U && timer.cop0.timer_pending,
        "software Cause acknowledgement cleared a device/timer pending source");

  for (unsigned trial = 0; trial < 18U; ++trial) {
    auto state = ready();
    state.pc = base + 8U;
    state.next_pc = base + 12U;
    state.write_gpr(2U, 0x80000200U);
    switch (trial) {
      case 0: state.cop0.interrupt_dispatch_profile = pcpu::Cop0InterruptDispatchProfile::Unsupported; break;
      case 1: state.cop0.interrupt_dispatch_profile = pcpu::Cop0InterruptDispatchProfile::InterruptMan01g; break;
      case 2: state.core = pcpu::CoreId::MediaEngine; break;
      case 3: state.set_base_privilege(pcpu::PrivilegeMode::User); break;
      case 4: state.cop0.config_valid = false; break;
      case 5: state.cop0.config = 0U; break;
      case 6: state.cop0.status |= 1U; state.interrupt_control_enabled = true; break;
      case 7: state.cop0.status |= 2U; break;
      case 8: state.cop0.status |= 4U; break;
      case 9: state.pending_exception = true; break;
      case 10: state.in_delay_slot = true; state.delay_slot_owner_pc = base + 4U; break;
      case 11: state.ll_valid = true; break;
      case 12: state.cp0_status_readback_hazard = true; break;
      case 13: state.cop0.interrupt_latch_profile = pcpu::Cop0InterruptLatchProfile::Unsupported; break;
      case 14: state.interrupt_control_valid = false; break;
      case 15: state.interrupt_control_enabled = true; break;
      case 16: state.cop0.count_compare_profile = pcpu::Cop0CountCompareProfile::InterruptManInit; break;
      case 17: state.cop0.cause |= 0x400U; break;
    }
    const auto before = state;
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Faulted &&
              state.fault.kind == pcpu::FaultKind::UnimplementedInstruction,
          "unsupported software Cause RMW context did not reject: trial " +
              std::to_string(trial));
    state.fault = before.fault;
    state.runnable = before.runnable;
    check(pcpu::same_cpu_state(state, before),
          "rejected software Cause RMW changed CPU state before admission");
  }
}

// Group B: the firmware-owned COP0 context words and Status writes used by
// ExceptionMan/InterruptMan are opt-in.  Reset values stay unknown until a
// guest write (or an explicit seed for control 14), and every accepted Status
// form must be immediately readable without creating the generic CP0 hazard.
void test_interrupt_dispatch_profile_context_and_status() {
  constexpr std::uint32_t base = 0x3300U;
  constexpr std::uint8_t gpr_source = 8U;
  constexpr std::uint8_t gpr_result = 9U;
  constexpr std::uint8_t context_indices[] = {0U, 2U, 3U, 4U, 5U, 23U, 8U};
  constexpr std::uint32_t context_values[] = {
      0x88025e78U, 0x8603U, 0x80000400U, 0x88021440U,
      0x88021444U, 0x12345678U, 0x88028400U};
  SparseMemory memory;
  memory.map_zero(base, 0x100U);
  pcpu::Interpreter interpreter;

  // A CFC0 before a write is not allowed to observe host-zeroed storage.
  for (const auto index : {0U, 2U, 3U, 4U, 5U, 23U, 8U, 14U}) {
    memory.put_word(base, cop0_control(false, gpr_result,
                                       static_cast<std::uint8_t>(index)));
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.cop0.interrupt_dispatch_profile =
        pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
    state.write_gpr(gpr_result, 0xdeadbeefU);
    const auto result = interpreter.step(state, memory);
    check(result.status == pcpu::StepStatus::Faulted &&
              state.pc == base && state.read_gpr(gpr_result) == 0xdeadbeefU,
          "InterruptMan CFC0 exposed an unseeded context register");
  }

  // CTC0/CFC0 round trips cover each context word and the exception-table
  // context pointer.  The profile deliberately treats these as plain storage.
  for (std::size_t index = 0U; index < sizeof(context_indices); ++index) {
    const auto control = context_indices[index];
    memory.put_word(base, cop0_control(true, gpr_source, control));
    memory.put_word(base + 4U, cop0_control(false, gpr_result, control));
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.cop0.interrupt_dispatch_profile =
        pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
    state.write_gpr(gpr_source, context_values[index]);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
              interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
              state.read_gpr(gpr_result) == context_values[index],
          "InterruptMan context CTC0/CFC0 round trip diverged");
  }
  pcpu::CpuState context(pcpu::CoreId::Main, base);
  context.cop0.interrupt_dispatch_profile =
      pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
  for (std::size_t index = 0U; index < sizeof(context_indices); ++index) {
    memory.put_word(base, cop0_control(true, gpr_source, context_indices[index]));
    context.pc = base;
    context.next_pc = base + 4U;
    context.in_delay_slot = false;
    context.write_gpr(gpr_source, context_values[index]);
    check(interpreter.step(context, memory).status == pcpu::StepStatus::Retired,
          "InterruptMan context CTC0 did not retire");
  }
  check(context.cop0.control0_valid && context.cop0.control0 == context_values[0] &&
            context.cop0.control2_valid && context.cop0.control2 == context_values[1] &&
            context.cop0.control3_valid && context.cop0.control3 == context_values[2] &&
            context.cop0.control4_valid && context.cop0.control4 == context_values[3] &&
            context.cop0.control5_valid && context.cop0.control5 == context_values[4] &&
            context.cop0.control23_valid && context.cop0.control23 == context_values[5] &&
            context.cop0.control8_valid && context.cop0.control8 == context_values[6],
        "InterruptMan context CTC0 writes lost value or knownness");

  // Control 8 is the interrupt context frame pointer.  The source-backed
  // startup/clear path writes zero; a live frame pointer must be nonzero and
  // word-aligned.  Every rejected form must leave the prior known value intact.
  const auto control8_write = [&](const std::uint32_t requested,
                                  const bool accepted, const char* message) {
    memory.put_word(base, cop0_control(true, gpr_source, 8U));
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.cop0.interrupt_dispatch_profile =
        pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
    state.cop0.control8 = 0x88028400U;
    state.cop0.control8_valid = true;
    state.write_gpr(gpr_source, requested);
    const auto result = interpreter.step(state, memory);
    if (accepted) {
      check(result.status == pcpu::StepStatus::Retired &&
                state.cop0.control8 == requested &&
                state.cop0.control8_valid,
            message);
    } else {
      check(result.status == pcpu::StepStatus::Faulted && state.pc == base &&
                state.cop0.control8 == 0x88028400U &&
                state.cop0.control8_valid,
            message);
    }
  };
  control8_write(0U, true,
                 "InterruptMan control 8 zero startup/clear was rejected");
  control8_write(0x88028400U, true,
                 "InterruptMan control 8 aligned context pointer was rejected");
  control8_write(1U, false,
                 "InterruptMan control 8 value 1 was admitted");
  control8_write(2U, false,
                 "InterruptMan control 8 value 2 was admitted");
  control8_write(3U, false,
                 "InterruptMan control 8 value 3 was admitted");
  control8_write(0x88028402U, false,
                 "InterruptMan control 8 misaligned context pointer was admitted");

  // Control 14 is a read-only dispatch observation in this profile.  Its
  // validity is an explicit seed, so a real context value can be consumed
  // without inventing a reset value.
  memory.put_word(base, cop0_control(false, gpr_result, 14U));
  context.pc = base;
  context.next_pc = base + 4U;
  context.in_delay_slot = false;
  context.write_gpr(gpr_result, 0U);
  context.cop0.control14 = 0xfeedc0deU;
  context.cop0.control14_valid = true;
  check(interpreter.step(context, memory).status == pcpu::StepStatus::Retired &&
            context.read_gpr(gpr_result) == 0xfeedc0deU,
        "InterruptMan dispatch CFC0 control 14 did not read its seed");

  // Profile-off is a negative control for both storage and readback.
  memory.put_word(base, cop0_control(true, gpr_source, 0U));
  pcpu::CpuState off(pcpu::CoreId::Main, base);
  off.write_gpr(gpr_source, context_values[0]);
  const auto off_before = off;
  check(interpreter.step(off, memory).status == pcpu::StepStatus::Faulted &&
            off.pc == off_before.pc && !off.cop0.control0_valid,
        "profile-off CTC0 control 0 was admitted");
  memory.put_word(base, cop0_control(false, gpr_result, 0U));
  off.pc = base;
  off.next_pc = base + 4U;
  off.fault = {};
  check(interpreter.step(off, memory).status == pcpu::StepStatus::Faulted &&
            off.pc == base && off.read_gpr(gpr_result) == 0U,
        "profile-off CFC0 control 0 was admitted");

  // Dispatch context storage is Main-kernel-only.  User-mode Main and the
  // Media Engine must fail before mutating the guest-owned latch.
  memory.put_word(base, cop0_control(true, gpr_source, 0U));
  pcpu::CpuState user_context(pcpu::CoreId::Main, base);
  user_context.cop0.interrupt_dispatch_profile =
      pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
  user_context.set_base_privilege(pcpu::PrivilegeMode::User);
  user_context.write_gpr(gpr_source, context_values[0]);
  check(interpreter.step(user_context, memory).status == pcpu::StepStatus::Faulted &&
            user_context.pc == base && !user_context.cop0.control0_valid,
        "InterruptMan dispatch context escaped the Main-kernel guard");
  pcpu::CpuState media_context(pcpu::CoreId::MediaEngine, base);
  media_context.cop0.interrupt_dispatch_profile =
      pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
  media_context.write_gpr(gpr_source, context_values[0]);
  check(interpreter.step(media_context, memory).status == pcpu::StepStatus::Faulted &&
            media_context.pc == base && !media_context.cop0.control0_valid,
        "InterruptMan dispatch context escaped the Main-core guard");

  const auto status_form = [&](const std::uint32_t old_status,
                               const std::uint32_t cause,
                               const std::uint32_t requested,
                               const std::uint32_t saved,
                               const bool saved_valid, const char* message) {
    constexpr std::uint32_t status_base = base + 0x40U;
    memory.put_word(status_base, cop0_move(true, gpr_source, 12U));
    memory.put_word(status_base + 4U, cop0_move(false, gpr_result, 12U));
    pcpu::CpuState state(pcpu::CoreId::Main, status_base);
    state.cop0.interrupt_dispatch_profile =
        pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
    state.cop0.status = old_status;
    state.cop0.cause = cause;
    state.cop0.interrupt_latch_profile =
        pcpu::Cop0InterruptLatchProfile::StatusIeIsLatch;
    state.interrupt_control_valid = true;
    state.interrupt_control_enabled = (old_status & 1U) != 0U;
    state.cop0.control2 = saved;
    state.cop0.control2_valid = saved_valid;
    state.write_gpr(gpr_source, requested);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
              state.cop0.status == requested &&
              !state.cp0_status_readback_hazard &&
              interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
              state.read_gpr(gpr_result) == requested,
          message);
  };
  constexpr std::uint32_t entry_status = 0x00088601U;
  status_form(entry_status, 0U, entry_status | 0x20000000U, 0U, false,
              "InterruptMan Status CU1 entry form failed immediate readback");
  status_form(entry_status, 0U, entry_status & 0x0fffffe0U, 0U, false,
              "InterruptMan Status interrupt-context clear form failed immediate readback");
  status_form(entry_status, 1U << 10U, entry_status | 0x20000000U,
              0U, false,
              "InterruptMan pending-IP entry Status form was rejected");

  constexpr std::uint32_t saved_status = 0x00080201U;
  constexpr std::uint32_t current_status = 0x00000401U;
  constexpr std::uint32_t current_merge_restore =
      (saved_status & ~0x0008ff00U) | (current_status & 0x0008ff00U) |
      0x00000002U;
  status_form(current_status, 1U << 10U, saved_status | 0x20000000U,
              saved_status, true,
              "InterruptMan saved-IM/bit19 restore with CU1 set failed");
  status_form(current_status, 0U, current_merge_restore, saved_status, true,
              "InterruptMan current-IM/bit19 restore with CU1 clear failed");
  status_form(entry_status, 1U << 10U, 0x20088603U, entry_status, true,
              "InterruptMan Status restore form failed immediate readback");

  // A dispatch profile cannot turn an arbitrary Status write into a broad
  // hardware claim, and a pending IP bit still rejects a nonmatching write.
  const auto reject_status = [&](const std::uint32_t old_status,
                                 const std::uint32_t cause,
                                 const std::uint32_t requested,
                                 const char* message) {
    constexpr std::uint32_t reject_base = base + 0x60U;
    memory.put_word(reject_base, cop0_move(true, gpr_source, 12U));
    pcpu::CpuState state(pcpu::CoreId::Main, reject_base);
    state.cop0.interrupt_dispatch_profile =
        pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
    state.cop0.status = old_status;
    state.cop0.cause = cause;
    state.write_gpr(gpr_source, requested);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Faulted &&
              state.pc == reject_base && state.cop0.status == old_status,
          message);
  };
  reject_status(0U, 0U, 0x00010000U,
                "nonmatching InterruptMan Status write was admitted");
  reject_status(1U, 1U << 10U, 0x00010001U,
                "pending-IP nonmatching Status write was admitted");

  const auto reject_restore = [&](const std::uint32_t saved,
                                  const bool saved_valid,
                                  const std::uint32_t requested,
                                  const char* message) {
    constexpr std::uint32_t restore_base = base + 0x70U;
    memory.put_word(restore_base, cop0_move(true, gpr_source, 12U));
    pcpu::CpuState state(pcpu::CoreId::Main, restore_base);
    state.cop0.interrupt_dispatch_profile =
        pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
    state.cop0.status = current_status;
    state.cop0.cause = 0U;
    state.cop0.control2 = saved;
    state.cop0.control2_valid = saved_valid;
    state.write_gpr(gpr_source, requested);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Faulted &&
              state.pc == restore_base && state.cop0.status == current_status,
          message);
  };
  reject_restore(saved_status, false, current_merge_restore,
                 "InterruptMan restore without a valid control2 was admitted");
  reject_restore(saved_status, true, current_merge_restore ^ 0x00000100U,
                 "near-miss InterruptMan Status restore was admitted");

  memory.put_word(base, cop0_move(true, gpr_source, 12U));
  pcpu::CpuState status_off(pcpu::CoreId::Main, base);
  status_off.cop0.status = entry_status;
  status_off.write_gpr(gpr_source, entry_status | 0x20000000U);
  check(interpreter.step(status_off, memory).status == pcpu::StepStatus::Faulted &&
            status_off.cop0.status == entry_status && status_off.pc == base,
        "profile-off InterruptMan Status form was admitted");
}

void test_interrupt_dispatch_jump_alignment_profile() {
  constexpr std::uint32_t base = 0x7000U;
  constexpr std::uint32_t target = 0x7080U;
  SparseMemory memory;
  memory.map_zero(base, 0x100U);
  memory.put_word(base, jr(8U));
  memory.put_word(base + 4U, addiu(10U, 0U, 7));
  memory.put_word(target, addiu(11U, 0U, 9));
  pcpu::Interpreter interpreter;

  pcpu::CpuState aligned(pcpu::CoreId::Main, base);
  aligned.cop0.interrupt_dispatch_profile =
      pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
  aligned.write_gpr(8U, target | 3U);
  check(interpreter.step(aligned, memory).status == pcpu::StepStatus::Retired &&
            aligned.pc == base + 4U && aligned.next_pc == target &&
            aligned.in_delay_slot && aligned.delay_slot_owner_pc == base &&
            interpreter.step(aligned, memory).status == pcpu::StepStatus::Retired &&
            aligned.pc == target && aligned.read_gpr(10U) == 7U &&
            interpreter.step(aligned, memory).status == pcpu::StepStatus::Retired &&
            aligned.read_gpr(11U) == 9U,
        "InterruptMan JR did not mask low target bits or preserve delay order");

  pcpu::CpuState off_jr(pcpu::CoreId::Main, base);
  off_jr.write_gpr(8U, target | 3U);
  check(interpreter.step(off_jr, memory).status == pcpu::StepStatus::Retired &&
            off_jr.next_pc == (target | 3U) && off_jr.in_delay_slot,
        "profile-off JR unexpectedly masked low target bits");
  check(interpreter.step(off_jr, memory).status ==
                pcpu::StepStatus::Retired && off_jr.pc == (target | 3U),
        "profile-off JR delay slot did not retire before target fetch");
  check(interpreter.step(off_jr, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            off_jr.cop0.bad_virtual_address == (target | 3U) &&
            ((off_jr.cop0.cause >> 2U) & 0x1fU) == 4U,
        "profile-off JR did not retain strict misaligned-fetch behavior");

  const auto expect_unmasked_jr_rejection = [&](pcpu::CpuState& state,
                                                const char* message) {
    state.write_gpr(8U, target | 3U);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
              state.next_pc == (target | 3U) && state.in_delay_slot,
          message);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
              state.pc == (target | 3U),
          message);
    check(interpreter.step(state, memory).status ==
                  pcpu::StepStatus::ExceptionEntered &&
              state.cop0.bad_virtual_address == (target | 3U) &&
              ((state.cop0.cause >> 2U) & 0x1fU) == 4U,
          message);
  };
  pcpu::CpuState user_profile_jr(pcpu::CoreId::Main, base);
  user_profile_jr.cop0.interrupt_dispatch_profile =
      pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
  user_profile_jr.set_base_privilege(pcpu::PrivilegeMode::User);
  expect_unmasked_jr_rejection(
      user_profile_jr,
      "dispatch-profile JR masked low bits outside Main-kernel scope");
  pcpu::CpuState media_profile_jr(pcpu::CoreId::MediaEngine, base);
  media_profile_jr.cop0.interrupt_dispatch_profile =
      pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
  expect_unmasked_jr_rejection(
      media_profile_jr,
      "dispatch-profile JR masked low bits on the Media Engine");

  memory.put_word(base + 0x20U, r_word(0x09U, 8U, 0U, 9U));
  memory.put_word(base + 0x24U, addiu(10U, 0U, 5));
  pcpu::CpuState aligned_jalr(pcpu::CoreId::Main, base + 0x20U);
  aligned_jalr.cop0.interrupt_dispatch_profile =
      pcpu::Cop0InterruptDispatchProfile::InterruptMan01g;
  aligned_jalr.write_gpr(8U, target | 1U);
  check(interpreter.step(aligned_jalr, memory).status == pcpu::StepStatus::Retired &&
            aligned_jalr.read_gpr(9U) == base + 0x28U &&
            aligned_jalr.next_pc == target && aligned_jalr.in_delay_slot &&
            interpreter.step(aligned_jalr, memory).status == pcpu::StepStatus::Retired &&
            aligned_jalr.pc == target && aligned_jalr.read_gpr(10U) == 5U,
        "InterruptMan JALR lost link, low-bit masking, or delay semantics");

  pcpu::CpuState off_jalr(pcpu::CoreId::Main, base + 0x20U);
  off_jalr.write_gpr(8U, target | 1U);
  check(interpreter.step(off_jalr, memory).status == pcpu::StepStatus::Retired &&
            off_jalr.read_gpr(9U) == base + 0x28U &&
            off_jalr.next_pc == (target | 1U) && off_jalr.in_delay_slot,
        "profile-off JALR changed link or unexpectedly masked its target");
  check(interpreter.step(off_jalr, memory).status ==
                pcpu::StepStatus::Retired && off_jalr.pc == (target | 1U),
        "profile-off JALR delay slot did not retire before target fetch");
  check(interpreter.step(off_jalr, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            off_jalr.cop0.bad_virtual_address == (target | 1U),
        "profile-off JALR did not retain strict misaligned-fetch behavior");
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
  check(executable == 170U &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kMfc0Cpuid) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kMfc0Count) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kMtc0Count) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kMtc0Compare) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kMfc0Config) &&
            interpreter.supports(
                psprecomp::allegrex::InstructionId::kMfc0Register24) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCfc0) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCtc0) &&
            interpreter.supports(
                psprecomp::allegrex::InstructionId::kMtc0Status) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kMtc0Cause) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kMtc0Ebase) &&
            interpreter.supports(
                psprecomp::allegrex::InstructionId::kMtc0TagLo) &&
            interpreter.supports(
                psprecomp::allegrex::InstructionId::kMtc0TagHi) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kAbss) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kNegs) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kAdds) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kSubs) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kMuls) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kDivs) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kSqrts) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCfs) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCuns) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCeqs) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCueqs) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kColts) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCults) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kColes) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCules) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCsfs) &&
            interpreter.supports(
                psprecomp::allegrex::InstructionId::kCngles) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCseqs) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCngls) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kClts) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCnges) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCles) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCngts) &&
            interpreter.supports(
                psprecomp::allegrex::InstructionId::kTruncws) &&
            interpreter.supports(
                psprecomp::allegrex::InstructionId::kCeilws) &&
            interpreter.supports(
                psprecomp::allegrex::InstructionId::kFloorws) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCvtws) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCvtsw) &&
            interpreter.supports(
                psprecomp::allegrex::InstructionId::kSyscall) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kBreak) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kVpfxs) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kEret) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kAdd) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kAddi) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kSub) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kSync) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCache) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kMfic) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kMtic) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kLvlq) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kLvrq) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kSvlq) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kSvrq) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kLl) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kSc) &&
            interpreter.supports(
                psprecomp::allegrex::InstructionId::kCtc1Fcr31),
        "executable semantics inventory drifted");

  SparseMemory memory;
  memory.map_zero(0x3800U, 0x20U);
  memory.put_word(0x3800U, lw(8U, 0U, 3));
  memory.put_word(0x3804U, sw(8U, 0U, 3));
  memory.put_word(0x3808U, i_word(0x21U, 0U, 8U, 1U));
  memory.put_word(0x380cU, i_word(0x29U, 0U, 8U, 1U));
  pcpu::CpuState load_state(pcpu::CoreId::Main, 0x3800U);
  load_state.set_base_privilege(pcpu::PrivilegeMode::User);
  load_state.cop0.exception_base = 0x81234200U;
  const auto load_result = interpreter.step(load_state, memory);
  check(load_result.status == pcpu::StepStatus::ExceptionEntered &&
            load_state.cop0.epc == 0x3800U &&
            load_state.cop0.bad_virtual_address == 3U &&
            ((load_state.cop0.cause >> 2U) & 0x1fU) == 4U &&
            (load_state.cop0.status & 2U) != 0U &&
            load_state.effective_privilege() == pcpu::PrivilegeMode::Kernel &&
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

  BusFaultMemory odd_half_load(i_word(0x21U, 0U, 8U, 1U));
  pcpu::CpuState half_load_state(pcpu::CoreId::Main, 0x3808U);
  check(interpreter.step(half_load_state, odd_half_load).status ==
                pcpu::StepStatus::ExceptionEntered &&
            half_load_state.cop0.bad_virtual_address == 1U &&
            ((half_load_state.cop0.cause >> 2U) & 0x1fU) == 4U,
        "odd halfword load did not enter COP0 AdEL");

  BusFaultMemory odd_half_store(i_word(0x29U, 0U, 8U, 1U));
  pcpu::CpuState half_store_state(pcpu::CoreId::Main, 0x380cU);
  half_store_state.in_delay_slot = true;
  half_store_state.delay_slot_owner_pc = 0x3808U;
  check(interpreter.step(half_store_state, odd_half_store).status ==
                pcpu::StepStatus::ExceptionEntered &&
            half_store_state.cop0.epc == 0x3808U &&
            half_store_state.cop0.bad_virtual_address == 1U &&
            ((half_store_state.cop0.cause >> 2U) & 0x1fU) == 5U &&
            (half_store_state.cop0.cause & 0x80000000U) != 0U,
        "odd delay-slot halfword store lost AdES EPC/BD ownership");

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
  load_bus_state.cop0.bad_virtual_address = 0xdeadbeefU;
  check(interpreter.step(load_bus_state, load_bus).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((load_bus_state.cop0.cause >> 2U) & 0x1fU) == 7U &&
            load_bus_state.cop0.bad_virtual_address == 0xdeadbeefU,
        "data bus load error changed BadVAddr or collapsed into AdEL");

  BusFaultMemory zero_byte_load(i_word(0x20U, 8U, 0U, 0U));
  pcpu::CpuState zero_byte_load_state(pcpu::CoreId::Main, 0x3904U);
  zero_byte_load_state.cop0.bad_virtual_address = 0x13572468U;
  check(interpreter.step(zero_byte_load_state, zero_byte_load).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((zero_byte_load_state.cop0.cause >> 2U) & 0x1fU) == 7U &&
            zero_byte_load_state.cop0.bad_virtual_address == 0x13572468U,
        "load to $zero skipped the faulting byte access");

  BusFaultMemory store_bus(sw(8U, 0U, 0x100));
  pcpu::CpuState store_bus_state(pcpu::CoreId::Main, 0x3908U);
  store_bus_state.cop0.bad_virtual_address = 0x76543210U;
  check(interpreter.step(store_bus_state, store_bus).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((store_bus_state.cop0.cause >> 2U) & 0x1fU) == 7U &&
            store_bus_state.cop0.bad_virtual_address == 0x76543210U,
        "data bus store error changed BadVAddr or collapsed into AdES");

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

void test_cp0_state_and_exception_return() {
  constexpr std::uint32_t ie = 1U << 0U;
  constexpr std::uint32_t exl = 1U << 1U;
  constexpr std::uint32_t erl = 1U << 2U;
  constexpr std::uint32_t bev = 1U << 22U;
  constexpr std::uint32_t ksu_user = 2U << 3U;
  constexpr std::uint32_t cu0 = 1U << 28U;
  constexpr std::uint32_t ip2 = 1U << 10U;
  constexpr std::uint32_t reboot_status_mask = 0xffbffff9U;
  constexpr std::uint32_t eret = 0x42000018U;
  constexpr std::uint32_t user_pc = 0x5000U;
  constexpr std::uint32_t handler = 0x5200U;
  pcpu::Interpreter interpreter;

  pcpu::CpuState modes(pcpu::CoreId::Main);
  modes.cop0.status = 0x6040ff07U;
  modes.set_base_privilege(pcpu::PrivilegeMode::User);
  check(modes.cop0.status == 0x6040ff17U &&
            modes.effective_privilege() == pcpu::PrivilegeMode::Kernel,
        "base privilege setter changed non-KSU bits or ignored EXL/ERL");
  modes.cop0.status &= ~(exl | erl);
  check(modes.effective_privilege() == pcpu::PrivilegeMode::User,
        "KSU user mode was not exposed after EXL/ERL cleared");
  modes.set_base_privilege(pcpu::PrivilegeMode::Kernel);
  check((modes.cop0.status & 0x18U) == 0U &&
            modes.effective_privilege() == pcpu::PrivilegeMode::Kernel,
        "base privilege setter did not restore KSU kernel mode");
  modes.cop0.status = 1U << 3U;
  check(!modes.effective_privilege().has_value(),
        "Status.KSU Supervisor encoding became an executable privilege");
  modes.cop0.status |= exl;
  check(modes.effective_privilege() == pcpu::PrivilegeMode::Kernel,
        "EXL did not override a latent unsupported KSU encoding");

  SparseMemory memory;
  memory.map_zero(user_pc, 0x20U);
  memory.map_zero(handler, 0x80U);
  memory.put_word(user_pc, syscall(0x12345U));
  memory.put_word(user_pc + 4U, addiu(2U, 0U, 7));
  memory.put_word(handler, cop0_move(false, 8U, 12U));
  memory.put_word(handler + 4U, cop0_move(false, 9U, 13U));
  memory.put_word(handler + 8U, cop0_move(false, 10U, 14U));
  memory.put_word(handler + 12U, addiu(10U, 10U, 4));
  memory.put_word(handler + 16U, cop0_move(true, 10U, 14U));
  memory.put_word(handler + 20U, eret);

  pcpu::CpuState round_trip(pcpu::CoreId::Main, user_pc);
  round_trip.cop0.status = ie | ip2;
  round_trip.set_base_privilege(pcpu::PrivilegeMode::User);
  round_trip.cop0.cause = ip2;
  round_trip.cop0.exception_base = handler;
  round_trip.cop0.bad_virtual_address = 0xdeadbeefU;
  round_trip.ll_valid = true;
  round_trip.ll_address = 0x08801234U;
  round_trip.vfpu.source_prefix = {0xabcdeU, true, true};
  check(interpreter.step(round_trip, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            (round_trip.cop0.status & 0x18U) == ksu_user &&
            round_trip.effective_privilege() == pcpu::PrivilegeMode::Kernel &&
            round_trip.ll_valid &&
            round_trip.ll_address == 0x08801234U,
        "user exception entry changed KSU or cleared the reservation before "
        "the completed return boundary");
  for (std::size_t index = 0U; index < 5U; ++index) {
    check(interpreter.step(round_trip, memory).status ==
              pcpu::StepStatus::Retired,
          "CP0 exception handler transfer sequence faulted");
  }
  check(round_trip.read_gpr(8U) == (ie | exl | ksu_user | ip2) &&
            ((round_trip.read_gpr(9U) >> 2U) & 0x1fU) == 8U &&
            (round_trip.read_gpr(9U) & ip2) != 0U &&
            round_trip.read_gpr(10U) == user_pc + 4U &&
            round_trip.cop0.epc == user_pc + 4U && round_trip.ll_valid &&
            round_trip.ll_address == 0x08801234U,
        "MFC0/MTC0 handler state did not expose or update exact CP0 words");
  check(interpreter.step(round_trip, memory).status ==
                pcpu::StepStatus::Retired &&
            round_trip.pc == user_pc + 4U &&
            round_trip.next_pc == user_pc + 8U &&
            round_trip.cop0.status == (ie | ksu_user | ip2) &&
            round_trip.effective_privilege() == pcpu::PrivilegeMode::User &&
            !round_trip.pending_exception && !round_trip.ll_valid &&
            round_trip.ll_address == 0x08801234U &&
            round_trip.cop0.bad_virtual_address == 0xdeadbeefU &&
            round_trip.vfpu.source_prefix.raw == 0xabcdeU &&
            round_trip.vfpu.source_prefix.pending,
        "ERET did not atomically restore user state and invalidate the "
        "reservation at the completed syscall round-trip boundary");
  check(interpreter.step(round_trip, memory).status ==
                pcpu::StepStatus::Retired &&
            round_trip.read_gpr(2U) == 7U,
        "post-ERET user target did not execute");

  constexpr std::uint32_t transfer = handler + 0x30U;
  memory.put_word(transfer, cop0_move(false, 2U, 25U));
  memory.put_word(transfer + 4U, cop0_move(false, 3U, 30U));
  memory.put_word(transfer + 8U, cop0_move(true, 4U, 30U));
  memory.put_word(transfer + 12U, cop0_move(false, 0U, 12U));
  pcpu::CpuState raw(pcpu::CoreId::Main, transfer);
  raw.cop0.exception_base = 0x88000180U;
  raw.cop0.error_epc = 0x81234560U;
  raw.write_gpr(4U, 0xfedcba98U);
  for (std::size_t index = 0U; index < 4U; ++index) {
    check(interpreter.step(raw, memory).status == pcpu::StepStatus::Retired,
          "raw EBase/ErrorEPC transfer faulted");
  }
  check(raw.read_gpr(2U) == 0x88000180U &&
            raw.read_gpr(3U) == 0x81234560U &&
            raw.cop0.error_epc == 0xfedcba98U && raw.read_gpr(4U) ==
                0xfedcba98U && raw.read_gpr(0U) == 0U,
        "raw CP0 transfer lost bits, source, or GPR0 invariance");

  constexpr std::uint32_t exception_profile_pc = transfer + 0x90U;
  constexpr std::uint32_t exception_profile_return = transfer + 0xe0U;
  memory.put_word(exception_profile_pc, cop0_control(true, 0U, 25U));
  memory.put_word(exception_profile_pc + 4U, cop0_control(false, 2U, 25U));
  memory.put_word(exception_profile_pc + 8U, cop0_control(true, 4U, 9U));
  memory.put_word(exception_profile_pc + 12U, cop0_control(true, 0U, 18U));
  memory.put_word(exception_profile_pc + 16U, cop0_control(true, 5U, 18U));
  memory.put_word(exception_profile_pc + 20U, jr(31U));
  memory.put_word(exception_profile_pc + 24U, cop0_move(true, 6U, 25U));
  memory.put_word(exception_profile_return, syscall(0x51U));
  pcpu::CpuState exception_profile(pcpu::CoreId::Main, exception_profile_pc);
  exception_profile.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  exception_profile.write_gpr(4U, 0x880214f8U);
  exception_profile.write_gpr(5U, 0x88022c48U);
  exception_profile.write_gpr(6U, 0x88021440U);
  exception_profile.write_gpr(31U, exception_profile_return);
  for (std::size_t index = 0U; index < 7U; ++index) {
    check(interpreter.step(exception_profile, memory).status ==
              pcpu::StepStatus::Retired,
          "ExceptionMan COP0 init profile sequence faulted");
  }
  check(exception_profile.cop0.control25_valid &&
            exception_profile.cop0.control25 == 0U &&
            exception_profile.read_gpr(2U) == 0U &&
            exception_profile.cop0.control9_valid &&
            exception_profile.cop0.control9 == 0x880214f8U &&
            exception_profile.cop0.control18_valid &&
            exception_profile.cop0.control18 == 0x88022c48U &&
            exception_profile.cop0.exception_base_valid &&
            exception_profile.cop0.exception_base == 0x88021440U &&
            exception_profile.pc == exception_profile_return &&
            exception_profile.next_pc == exception_profile_return + 4U &&
            !exception_profile.in_delay_slot,
        "ExceptionMan COP0 init profile did not preserve banked latches or delay-slot return");
  check(interpreter.step(exception_profile, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            exception_profile.pc == 0x88021440U,
        "ExceptionMan data register 25 write did not route non-BEV exception entry");

  constexpr std::uint32_t exception_table_pc = transfer + 0x108U;
  memory.put_word(exception_table_pc, cop0_control(true, 0U, 8U));
  memory.put_word(exception_table_pc + 4U, cop0_control(false, 2U, 8U));
  memory.put_word(exception_table_pc + 8U, cop0_control(true, 4U, 8U));
  pcpu::CpuState exception_table_zero(pcpu::CoreId::Main, exception_table_pc);
  exception_table_zero.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  check(interpreter.step(exception_table_zero, memory).status ==
                pcpu::StepStatus::Retired &&
            exception_table_zero.cop0.control8_valid &&
            exception_table_zero.cop0.control8 == 0U,
        "reached zero CTC0 control8 exception-table write was not retained");
  exception_table_zero.write_gpr(2U, 0xccccccccU);
  check(interpreter.step(exception_table_zero, memory).status ==
                pcpu::StepStatus::Faulted &&
            exception_table_zero.fault.message.find("control 8 readback") !=
                std::string::npos &&
            exception_table_zero.read_gpr(2U) == 0xccccccccU,
        "CFC0 control8 read escaped the reached initialization boundary");
  pcpu::CpuState exception_table_nonzero(pcpu::CoreId::Main,
                                         exception_table_pc + 8U);
  exception_table_nonzero.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  exception_table_nonzero.write_gpr(4U, 1U);
  check(interpreter.step(exception_table_nonzero, memory).status ==
                pcpu::StepStatus::Faulted &&
            exception_table_nonzero.fault.message.find("zero exception-table") !=
                std::string::npos &&
            !exception_table_nonzero.cop0.control8_valid,
        "nonzero CTC0 control8 write was admitted");

  constexpr std::uint32_t exception_reject_pc = transfer + 0x110U;
  memory.put_word(exception_reject_pc, cop0_control(true, 4U, 25U));
  memory.put_word(exception_reject_pc + 4U, cop0_control(false, 2U, 25U));
  memory.put_word(exception_reject_pc + 8U, cop0_control(true, 4U, 9U));
  memory.put_word(exception_reject_pc + 12U, cop0_control(true, 4U, 18U));
  memory.put_word(exception_reject_pc + 16U, cop0_move(true, 4U, 25U));
  memory.put_word(exception_reject_pc + 20U, cop0_move(false, 2U, 25U));
  memory.put_word(exception_reject_pc + 24U, syscall(0x52U));

  pcpu::CpuState profile_off_control(pcpu::CoreId::Main, exception_reject_pc);
  check(interpreter.step(profile_off_control, memory).status ==
                pcpu::StepStatus::Faulted &&
            profile_off_control.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            profile_off_control.fault.message.find("interrupt-context latch") !=
                std::string::npos &&
            !profile_off_control.cop0.control25_valid,
        "profile-off CTC0 control 25 changed the legacy fail-closed path");

  pcpu::CpuState read_before_write(pcpu::CoreId::Main,
                                   exception_reject_pc + 4U);
  read_before_write.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  read_before_write.write_gpr(2U, 0xaaaaaaaaU);
  check(interpreter.step(read_before_write, memory).status ==
                pcpu::StepStatus::Faulted &&
            read_before_write.fault.message.find("prior valid") !=
                std::string::npos &&
            read_before_write.read_gpr(2U) == 0xaaaaaaaaU,
        "CFC0 control 25 read before the zero latch escaped pre-effect rejection");

  const auto reject_exception_profile_write = [&](pcpu::CpuState state,
                                                  std::uint32_t pc,
                                                  std::uint32_t gpr_value,
                                                  const char* expected,
                                                  const char* label) {
    state.pc = pc;
    state.next_pc = pc + 4U;
    state.cop0.exception_control_profile =
        pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
    state.write_gpr(4U, gpr_value);
    const auto before = state;
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Faulted &&
              state.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
              state.fault.message.find(expected) != std::string::npos &&
              !state.cop0.control9_valid && !state.cop0.control18_valid &&
              !state.cop0.control25_valid && !state.cop0.exception_base_valid &&
              state.pc == before.pc && state.next_pc == before.next_pc &&
              state.read_gpr(4U) == before.read_gpr(4U),
          label);
  };
  reject_exception_profile_write(pcpu::CpuState(pcpu::CoreId::Main),
                                 exception_reject_pc, 1U,
                                 "zero-profiler",
                                 "nonzero CTC0 control 25 was admitted");
  reject_exception_profile_write(pcpu::CpuState(pcpu::CoreId::Main),
                                 exception_reject_pc + 8U, 0U,
                                 "nonzero word-aligned",
                                 "zero CTC0 control 9 was admitted");
  reject_exception_profile_write(pcpu::CpuState(pcpu::CoreId::Main),
                                 exception_reject_pc + 12U, 3U,
                                 "word-aligned",
                                 "unaligned CTC0 control 18 was admitted");
  reject_exception_profile_write(pcpu::CpuState(pcpu::CoreId::Main),
                                 exception_reject_pc + 16U, 0U,
                                 "nonzero word-aligned",
                                 "zero MTC0 data register 25 was admitted");

  pcpu::CpuState user_exception_control(pcpu::CoreId::Main,
                                        exception_reject_pc + 8U);
  user_exception_control.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  user_exception_control.cop0.status = cu0;
  user_exception_control.set_base_privilege(pcpu::PrivilegeMode::User);
  user_exception_control.write_gpr(4U, 0x880214f8U);
  check(interpreter.step(user_exception_control, memory).status ==
                pcpu::StepStatus::Faulted &&
            user_exception_control.fault.message.find("effective kernel") !=
                std::string::npos &&
            !user_exception_control.cop0.control9_valid,
        "User+CU0 CTC0 control 9 bypassed the ExceptionMan kernel guard");

  // The bounded new operations must reject user mode before the generic CU0
  // exception path can mutate EPC/Cause/Status, even with a valid handler.
  for (const auto offset : {0U, 8U, 12U, 16U}) {
    pcpu::CpuState user_no_cu0(pcpu::CoreId::Main,
                               exception_reject_pc + offset);
    user_no_cu0.cop0.exception_control_profile =
        pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
    user_no_cu0.set_base_privilege(pcpu::PrivilegeMode::User);
    user_no_cu0.cop0.exception_base = 0x88021440U;
    user_no_cu0.cop0.exception_base_valid = true;
    user_no_cu0.cop0.epc = 0x12345678U;
    user_no_cu0.write_gpr(4U, 0x880214f8U);
    const auto before = user_no_cu0;
    check(interpreter.step(user_no_cu0, memory).status == pcpu::StepStatus::Faulted &&
              user_no_cu0.fault.kind == pcpu::FaultKind::UnimplementedInstruction,
          "user ExceptionMan write entered the generic CU0 exception path");
    user_no_cu0.fault = before.fault;
    user_no_cu0.runnable = before.runnable;
    check(pcpu::same_cpu_state(user_no_cu0, before),
          "rejected user ExceptionMan write mutated architectural state");
  }

  pcpu::CpuState live_ll_exception_control(pcpu::CoreId::Main,
                                           exception_reject_pc + 8U);
  live_ll_exception_control.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  live_ll_exception_control.ll_valid = true;
  live_ll_exception_control.ll_address = 0x08801234U;
  live_ll_exception_control.write_gpr(4U, 0x880214f8U);
  check(interpreter.step(live_ll_exception_control, memory).status ==
                pcpu::StepStatus::Faulted &&
            live_ll_exception_control.fault.message.find("live LL") !=
                std::string::npos &&
            live_ll_exception_control.ll_valid &&
            !live_ll_exception_control.cop0.control9_valid,
        "live-LL CTC0 control 9 bypassed the ExceptionMan guard");

  pcpu::CpuState pending_exception_control(pcpu::CoreId::Main,
                                           exception_reject_pc + 8U);
  pending_exception_control.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  pending_exception_control.cop0.status = exl;
  pending_exception_control.write_gpr(4U, 0x880214f8U);
  check(interpreter.step(pending_exception_control, memory).status ==
                pcpu::StepStatus::Faulted &&
            pending_exception_control.fault.message.find("EXL/ERL") !=
                std::string::npos &&
            !pending_exception_control.cop0.control9_valid,
        "raw EXL CTC0 control 9 bypassed the ExceptionMan write guard");

  pcpu::CpuState invalid_exception_base(pcpu::CoreId::Main,
                                        exception_reject_pc + 24U);
  invalid_exception_base.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  invalid_exception_base.cop0.sccode = 0x13579bdfU;
  check(interpreter.step(invalid_exception_base, memory).status ==
                pcpu::StepStatus::Faulted &&
            invalid_exception_base.fault.kind == pcpu::FaultKind::InvalidCpuState &&
            invalid_exception_base.cop0.cause == 0U &&
            invalid_exception_base.cop0.epc == 0U &&
            invalid_exception_base.cop0.status == 0U &&
            invalid_exception_base.cop0.sccode == 0x13579bdfU,
        "profile-enabled exception entry without data25 valid mutated CP0 state");


  pcpu::CpuState bev_exception_without_base(pcpu::CoreId::Main,
                                            exception_reject_pc + 24U);
  bev_exception_without_base.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  bev_exception_without_base.cop0.status = bev;
  check(interpreter.step(bev_exception_without_base, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            bev_exception_without_base.pc == 0xbfc00200U &&
            !bev_exception_without_base.cop0.exception_base_valid &&
            bev_exception_without_base.cop0.sccode == (0x52U << 2U),
        "BEV exception entry unexpectedly required an ExceptionMan data25 write");

  pcpu::CpuState profile_mfc0_before_write(pcpu::CoreId::Main,
                                           exception_reject_pc + 20U);
  profile_mfc0_before_write.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  profile_mfc0_before_write.write_gpr(2U, 0xbbbbbbbbU);
  check(interpreter.step(profile_mfc0_before_write, memory).status ==
                pcpu::StepStatus::Faulted &&
            profile_mfc0_before_write.fault.message.find("prior valid") !=
                std::string::npos &&
            profile_mfc0_before_write.read_gpr(2U) == 0xbbbbbbbbU,
        "profile-enabled MFC0 data register 25 read before write was admitted");

  constexpr std::uint32_t interrupt_profile_pc = transfer + 0x180U;
  constexpr std::uint32_t interrupt_profile_return = transfer + 0x1c0U;
  memory.put_word(interrupt_profile_pc, cop0_control(true, 3U, 14U));
  memory.put_word(interrupt_profile_pc + 4U, cop0_control(true, 0U, 15U));
  memory.put_word(interrupt_profile_pc + 8U, cop0_control(false, 2U, 14U));
  memory.put_word(interrupt_profile_pc + 12U, cop0_control(false, 2U, 15U));
  memory.put_word(interrupt_profile_pc + 16U, cop0_move(false, 7U, 14U));
  memory.put_word(interrupt_profile_pc + 20U, jr(31U));
  memory.put_word(interrupt_profile_pc + 24U, cop0_control(true, 3U, 14U));
  memory.put_word(interrupt_profile_pc + 28U, cop0_control(true, 3U, 15U));
  pcpu::CpuState interrupt_profile(pcpu::CoreId::Main, interrupt_profile_pc);
  interrupt_profile.cop0.interrupt_control_profile =
      pcpu::Cop0InterruptControlProfile::InterruptManInit;
  interrupt_profile.interrupt_control_valid = true;
  interrupt_profile.interrupt_control_enabled = false;
  interrupt_profile.cop0.epc = 0x12345678U;
  interrupt_profile.write_gpr(3U, 0x88028400U);
  interrupt_profile.write_gpr(31U, interrupt_profile_return);
  check(interpreter.step(interrupt_profile, memory).status ==
            pcpu::StepStatus::Retired &&
        interpreter.step(interrupt_profile, memory).status ==
            pcpu::StepStatus::Retired &&
        interrupt_profile.cop0.control14_valid &&
        interrupt_profile.cop0.control14 == 0x88028400U &&
        interrupt_profile.cop0.control15_valid &&
        interrupt_profile.cop0.control15 == 0U &&
        interrupt_profile.cop0.epc == 0x12345678U,
        "InterruptMan control14/control15 startup writes were not isolated from data CP0");
  pcpu::CpuState interrupt_read_after_write = interrupt_profile;
  interrupt_read_after_write.write_gpr(2U, 0xccccccccU);
  check(interpreter.step(interrupt_read_after_write, memory).status ==
                pcpu::StepStatus::Faulted &&
            interrupt_read_after_write.fault.message.find("control 14/15 reads") !=
                std::string::npos &&
            interrupt_read_after_write.read_gpr(2U) == 0xccccccccU,
        "CFC0 control14 readback escaped the InterruptMan startup boundary");
  pcpu::CpuState interrupt_read_control15 = interrupt_profile;
  interrupt_read_control15.pc = interrupt_profile_pc + 12U;
  interrupt_read_control15.next_pc = interrupt_read_control15.pc + 4U;
  interrupt_read_control15.write_gpr(2U, 0xddddddddU);
  check(interpreter.step(interrupt_read_control15, memory).status ==
                pcpu::StepStatus::Faulted &&
            interrupt_read_control15.fault.message.find("control 14/15 reads") !=
                std::string::npos &&
            interrupt_read_control15.read_gpr(2U) == 0xddddddddU,
        "CFC0 control15 readback escaped the InterruptMan startup boundary");
  constexpr std::uint32_t control12_profile_pc = transfer + 0x1e0U;
  memory.put_word(control12_profile_pc, cop0_control(true, 3U, 12U));
  memory.put_word(control12_profile_pc + 4U, cop0_control(false, 2U, 12U));
  memory.put_word(control12_profile_pc + 8U, cop0_control(true, 3U, 16U));
  memory.put_word(control12_profile_pc + 12U, cop0_control(false, 2U, 16U));
  pcpu::CpuState control12_profile(pcpu::CoreId::Main, control12_profile_pc);
  control12_profile.cop0.interrupt_control_profile =
      pcpu::Cop0InterruptControlProfile::InterruptManInit;
  control12_profile.interrupt_control_valid = true;
  control12_profile.interrupt_control_enabled = false;
  control12_profile.write_gpr(3U, 0x8802a720U);
  check(interpreter.step(control12_profile, memory).status ==
            pcpu::StepStatus::Retired &&
        control12_profile.cop0.control12_valid &&
        control12_profile.cop0.control12 == 0x8802a720U &&
        interpreter.step(control12_profile, memory).status ==
            pcpu::StepStatus::Retired &&
        control12_profile.read_gpr(2U) == 0x8802a720U,
        "InterruptMan control12 syscall-table storage/readback was not admitted");

  control12_profile.pc = control12_profile_pc + 8U;
  control12_profile.next_pc = control12_profile.pc + 4U;
  control12_profile.write_gpr(3U, 0x8804b7dcU);
  check(interpreter.step(control12_profile, memory).status ==
            pcpu::StepStatus::Retired &&
        control12_profile.cop0.control16_valid &&
        control12_profile.cop0.control16 == 0x8804b7dcU &&
        interpreter.step(control12_profile, memory).status ==
            pcpu::StepStatus::Retired &&
        control12_profile.read_gpr(2U) == 0x8804b7dcU,
        "InterruptMan control16 TCB storage/readback was not admitted");

  pcpu::CpuState zero_control16(pcpu::CoreId::Main,
                                control12_profile_pc + 8U);
  zero_control16.cop0.interrupt_control_profile =
      pcpu::Cop0InterruptControlProfile::InterruptManInit;
  zero_control16.interrupt_control_valid = true;
  zero_control16.interrupt_control_enabled = false;
  zero_control16.write_gpr(3U, 0U);
  check(interpreter.step(zero_control16, memory).status ==
                pcpu::StepStatus::Faulted &&
            zero_control16.fault.message.find("ThreadMan TCB pointers") !=
                std::string::npos &&
            !zero_control16.cop0.control16_valid,
        "zero CTC0 control16 was admitted");

  pcpu::CpuState unaligned_control16(zero_control16);
  unaligned_control16.write_gpr(3U, 0x8804b7dfU);
  check(interpreter.step(unaligned_control16, memory).status ==
                pcpu::StepStatus::Faulted &&
            unaligned_control16.fault.message.find("ThreadMan TCB pointers") !=
                std::string::npos &&
            !unaligned_control16.cop0.control16_valid,
        "unaligned CTC0 control16 was admitted");

  pcpu::CpuState control12_read_before_write(pcpu::CoreId::Main,
                                              control12_profile_pc + 4U);
  control12_read_before_write.cop0.interrupt_control_profile =
      pcpu::Cop0InterruptControlProfile::InterruptManInit;
  control12_read_before_write.interrupt_control_valid = true;
  control12_read_before_write.interrupt_control_enabled = false;
  control12_read_before_write.write_gpr(2U, 0xaaaaaaaaU);
  check(interpreter.step(control12_read_before_write, memory).status ==
                pcpu::StepStatus::Faulted &&
            control12_read_before_write.fault.message.find("prior valid InterruptMan syscall-table write") !=
                std::string::npos &&
            control12_read_before_write.read_gpr(2U) == 0xaaaaaaaaU,
        "CFC0 control12 before its guest write escaped the InterruptMan boundary");

  pcpu::CpuState no_profile_control12(pcpu::CoreId::Main, control12_profile_pc);
  no_profile_control12.write_gpr(3U, 0x8802a720U);
  check(interpreter.step(no_profile_control12, memory).status ==
                pcpu::StepStatus::Faulted &&
            no_profile_control12.fault.message.find("interrupt-context latch") !=
                std::string::npos &&
            !no_profile_control12.cop0.control12_valid,
        "profile-off control12 did not preserve the legacy generic diagnostic");

  pcpu::CpuState data_bank_read = interrupt_profile;
  data_bank_read.pc = interrupt_profile_pc + 16U;
  data_bank_read.next_pc = data_bank_read.pc + 4U;
  check(interpreter.step(data_bank_read, memory).status ==
            pcpu::StepStatus::Retired &&
        data_bank_read.read_gpr(7U) == 0x12345678U &&
        data_bank_read.cop0.control14 == 0x88028400U,
        "MFC0 data register14 was conflated with CFC0 control14");

  pcpu::CpuState interrupt_delay(pcpu::CoreId::Main, interrupt_profile_pc + 20U);
  interrupt_delay.cop0.interrupt_control_profile =
      pcpu::Cop0InterruptControlProfile::InterruptManInit;
  interrupt_delay.interrupt_control_valid = true;
  interrupt_delay.interrupt_control_enabled = false;
  interrupt_delay.write_gpr(3U, 0x88028400U);
  interrupt_delay.write_gpr(31U, interrupt_profile_return);
  check(interpreter.step(interrupt_delay, memory).status ==
            pcpu::StepStatus::Retired &&
        interpreter.step(interrupt_delay, memory).status ==
            pcpu::StepStatus::Retired &&
        interrupt_delay.cop0.control14_valid &&
        interrupt_delay.pc == interrupt_profile_return &&
        interrupt_delay.next_pc == interrupt_profile_return + 4U &&
        !interrupt_delay.in_delay_slot,
        "InterruptMan control14 delay-slot write corrupted branch retirement");

  pcpu::CpuState no_profile_control14(pcpu::CoreId::Main, interrupt_profile_pc);
  no_profile_control14.write_gpr(3U, 0x88028400U);
  check(interpreter.step(no_profile_control14, memory).status ==
                pcpu::StepStatus::Faulted &&
            no_profile_control14.fault.message.find("interrupt-context latch") !=
                std::string::npos &&
            !no_profile_control14.cop0.control14_valid,
        "profile-off control14 did not preserve the legacy generic diagnostic");

  pcpu::CpuState exception_only_control14(pcpu::CoreId::Main,
                                          interrupt_profile_pc);
  exception_only_control14.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  exception_only_control14.write_gpr(3U, 0x88028400U);
  check(interpreter.step(exception_only_control14, memory).status ==
                pcpu::StepStatus::Faulted &&
            exception_only_control14.fault.message.find(
                "CTC0 control index is outside the ExceptionMan init profile") !=
                std::string::npos &&
            !exception_only_control14.cop0.control14_valid,
        "ExceptionMan-only profile admitted InterruptMan control14");

  const auto reject_interrupt_profile_write =
      [&](pcpu::CpuState state, std::uint32_t pc, std::uint32_t gpr_value,
          const char* expected, const char* label) {
        state.pc = pc;
        state.next_pc = pc + 4U;
        state.cop0.interrupt_control_profile =
            pcpu::Cop0InterruptControlProfile::InterruptManInit;
        state.interrupt_control_valid = true;
        state.interrupt_control_enabled = false;
        state.write_gpr(3U, gpr_value);
        const auto before = state;
        check(interpreter.step(state, memory).status ==
                  pcpu::StepStatus::Faulted &&
              state.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
              state.fault.message.find(expected) != std::string::npos &&
              !state.cop0.control14_valid && !state.cop0.control15_valid &&
              state.pc == before.pc && state.next_pc == before.next_pc &&
              state.read_gpr(3U) == before.read_gpr(3U),
              label);
      };
  reject_interrupt_profile_write(pcpu::CpuState(pcpu::CoreId::Main),
                                 interrupt_profile_pc, 0U,
                                 "nonzero word-aligned",
                                 "zero CTC0 control14 was admitted");
  reject_interrupt_profile_write(pcpu::CpuState(pcpu::CoreId::Main),
                                 interrupt_profile_pc, 3U, "word-aligned",
                                 "unaligned CTC0 control14 was admitted");
  reject_interrupt_profile_write(pcpu::CpuState(pcpu::CoreId::Main),
                                 interrupt_profile_pc + 28U, 1U,
                                 "zero user-stack",
                                 "nonzero CTC0 control15 was admitted");

  auto interrupt_guard = pcpu::CpuState(pcpu::CoreId::Main, interrupt_profile_pc);
  interrupt_guard.cop0.interrupt_control_profile =
      pcpu::Cop0InterruptControlProfile::InterruptManInit;
  interrupt_guard.write_gpr(3U, 0x88028400U);
  const auto reject_guard = [&](pcpu::CpuState state, const char* expected,
                                const char* label) {
    const auto before = state;
    const auto result = interpreter.step(state, memory);
    check(result.status == pcpu::StepStatus::Faulted &&
              state.fault.message.find(expected) != std::string::npos &&
              !state.cop0.control14_valid,
          std::string(label) + ": " + state.fault.message);
    state.fault = before.fault;
    state.runnable = before.runnable;
    check(pcpu::same_cpu_state(state, before), label);
  };
  reject_guard(interrupt_guard, "explicit disabled interrupt latch",
               "InterruptMan write without latch validity was admitted");
  interrupt_guard.interrupt_control_valid = true;
  interrupt_guard.interrupt_control_enabled = true;
  reject_guard(interrupt_guard, "explicit disabled interrupt latch",
               "InterruptMan write with IRQ enabled was admitted");
  interrupt_guard.interrupt_control_enabled = false;
  interrupt_guard.ll_valid = true;
  reject_guard(interrupt_guard, "live LL",
               "InterruptMan write with live LL was admitted");
  interrupt_guard.ll_valid = false;
  interrupt_guard.cop0.status = exl;
  reject_guard(interrupt_guard, "EXL/ERL",
               "InterruptMan write with EXL was admitted");
  interrupt_guard.cop0.status = erl;
  reject_guard(interrupt_guard, "EXL/ERL",
               "InterruptMan write with ERL was admitted");
  interrupt_guard.cop0.status = 0U;
  interrupt_guard.pending_exception = true;
  reject_guard(interrupt_guard, "exception is pending",
               "InterruptMan write with pending exception was admitted");
  auto interrupt_me = pcpu::CpuState(pcpu::CoreId::MediaEngine,
                                     interrupt_profile_pc);
  interrupt_me.cop0.interrupt_control_profile =
      pcpu::Cop0InterruptControlProfile::InterruptManInit;
  interrupt_me.interrupt_control_valid = true;
  interrupt_me.write_gpr(3U, 0x88028400U);
  reject_guard(interrupt_me, "not valid for this CPU profile",
               "ME InterruptMan control14 write escaped the decoder profile gate");
  check(interpreter.step(interrupt_me, memory).status == pcpu::StepStatus::Faulted &&
            interrupt_me.fault.kind == pcpu::FaultKind::ProfileViolation,
        "ME control14 rejection did not retain its decoder profile classification");
  auto interrupt_user = pcpu::CpuState(pcpu::CoreId::Main, interrupt_profile_pc);
  interrupt_user.cop0.interrupt_control_profile =
      pcpu::Cop0InterruptControlProfile::InterruptManInit;
  interrupt_user.interrupt_control_valid = true;
  interrupt_user.set_base_privilege(pcpu::PrivilegeMode::User);
  interrupt_user.write_gpr(3U, 0x88028400U);
  reject_guard(interrupt_user, "effective kernel",
               "User InterruptMan control14 write was admitted");

  for (const auto setup : {0U, 1U, 2U, 3U}) {
    pcpu::CpuState state(pcpu::CoreId::Main, interrupt_profile_pc);
    state.cop0.exception_control_profile =
        pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
    state.write_gpr(3U, 0x88028400U);
    const char* expected = "ExceptionMan init profile";
    if (setup == 1U) {
      state.set_base_privilege(pcpu::PrivilegeMode::User);
      expected = "effective kernel";
    } else if (setup == 2U) {
      state.ll_valid = true;
      expected = "live LL";
    } else if (setup == 3U) {
      state.cop0.status = exl;
      expected = "EXL/ERL";
    }
    const auto before = state;
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Faulted &&
              state.fault.message.find(expected) != std::string::npos &&
              !state.cop0.control14_valid,
          "ExceptionMan-only control14 guard precedence changed with InterruptMan off");
    state.fault = before.fault;
    state.runnable = before.runnable;
    check(pcpu::same_cpu_state(state, before),
          "ExceptionMan-only control14 rejection mutated state");
  }

  constexpr std::uint32_t config_pc = transfer + 0x20U;
  constexpr std::uint32_t mfc0_config = 0x40028000U;  // mfc0 v0,Config
  memory.put_word(config_pc, mfc0_config);
  pcpu::CpuState seeded_config(pcpu::CoreId::Main, config_pc);
  seeded_config.cop0.config = 0x00000480U;
  seeded_config.cop0.config_valid = true;
  check(interpreter.step(seeded_config, memory).status ==
                pcpu::StepStatus::Retired &&
            seeded_config.read_gpr(2U) == 0x00000480U &&
            seeded_config.pc == config_pc + 4U &&
            seeded_config.next_pc == config_pc + 8U,
        "seeded Main/kernel MFC0 Config did not expose the reviewed profile "
        "value");
  pcpu::CpuState unseeded_config(pcpu::CoreId::Main, config_pc);
  unseeded_config.write_gpr(2U, 0xaaaaaaaaU);
  check(interpreter.step(unseeded_config, memory).status ==
                pcpu::StepStatus::Faulted &&
            unseeded_config.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            unseeded_config.fault.message.find("explicit valid profile seed") !=
                std::string::npos &&
            unseeded_config.read_gpr(2U) == 0xaaaaaaaaU,
        "unseeded MFC0 Config did not fail closed before GPR effects");
  pcpu::CpuState user_config(pcpu::CoreId::Main, config_pc);
  user_config.cop0.config = 0x00000480U;
  user_config.cop0.config_valid = true;
  user_config.cop0.status = cu0;
  user_config.set_base_privilege(pcpu::PrivilegeMode::User);
  check(interpreter.step(user_config, memory).status ==
                pcpu::StepStatus::Faulted &&
            user_config.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
            user_config.fault.message.find("effective kernel privilege") !=
                std::string::npos,
        "User+CU0 MFC0 Config bypassed the Main/kernel seed guard");
  pcpu::CpuState media_config(pcpu::CoreId::MediaEngine, config_pc);
  media_config.cop0.config = 0x00000480U;
  media_config.cop0.config_valid = true;
  check(interpreter.step(media_config, memory).status ==
                pcpu::StepStatus::Faulted &&
            media_config.fault.kind == pcpu::FaultKind::ProfileViolation,
        "Media Engine MFC0 Config bypassed the Main-only ISA profile gate");

  constexpr std::uint32_t register24_pc = transfer + 0x60U;
  constexpr std::uint32_t mfc0_register24 =
      0x4018C000U;  // mfc0 t8, CP0 register 24
  memory.put_word(register24_pc, mfc0_register24);
  pcpu::CpuState seeded_register24(pcpu::CoreId::Main, register24_pc);
  seeded_register24.cop0.register24 = 0xec400000U;
  seeded_register24.cop0.register24_valid = true;
  check(interpreter.step(seeded_register24, memory).status ==
                pcpu::StepStatus::Retired &&
            seeded_register24.read_gpr(24U) == 0xec400000U &&
            seeded_register24.pc == register24_pc + 4U &&
            seeded_register24.next_pc == register24_pc + 8U,
        "seeded Main/kernel MFC0 CP0 register 24 did not expose the "
        "reviewed profile value");
  pcpu::CpuState unseeded_register24(pcpu::CoreId::Main, register24_pc);
  unseeded_register24.write_gpr(24U, 0xaaaaaaaaU);
  check(interpreter.step(unseeded_register24, memory).status ==
                pcpu::StepStatus::Faulted &&
            unseeded_register24.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            unseeded_register24.fault.message.find(
                "explicit valid profile seed") != std::string::npos &&
            unseeded_register24.read_gpr(24U) == 0xaaaaaaaaU,
        "unseeded MFC0 CP0 register 24 did not fail closed before GPR "
        "effects");
  pcpu::CpuState user_register24(pcpu::CoreId::Main, register24_pc);
  user_register24.cop0.register24 = 0xec400000U;
  user_register24.cop0.register24_valid = true;
  user_register24.cop0.status = cu0;
  user_register24.set_base_privilege(pcpu::PrivilegeMode::User);
  check(interpreter.step(user_register24, memory).status ==
                pcpu::StepStatus::Faulted &&
            user_register24.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            user_register24.fault.message.find(
                "effective kernel privilege") != std::string::npos,
        "User+CU0 MFC0 CP0 register 24 bypassed the Main/kernel seed "
        "guard");
  pcpu::CpuState media_register24(pcpu::CoreId::MediaEngine,
                                  register24_pc);
  media_register24.cop0.register24 = 0xec400000U;
  media_register24.cop0.register24_valid = true;
  check(interpreter.step(media_register24, memory).status ==
                pcpu::StepStatus::Faulted &&
            media_register24.fault.kind == pcpu::FaultKind::ProfileViolation,
        "Media Engine MFC0 CP0 register 24 bypassed the Main-only ISA "
        "profile gate");

  constexpr std::uint32_t tag_pc = transfer + 0x70U;
  memory.put_word(tag_pc, cop0_move(true, 6U, 28U));
  memory.put_word(tag_pc + 4U, cop0_move(true, 7U, 29U));
  memory.put_word(tag_pc + 8U, cop0_move(false, 8U, 28U));
  pcpu::CpuState tag_zero(pcpu::CoreId::Main, tag_pc);
  tag_zero.cop0.tag_lo = 0x11111111U;
  tag_zero.cop0.tag_hi = 0x22222222U;
  tag_zero.write_gpr(6U, 0U);
  tag_zero.write_gpr(7U, 0U);
  check(interpreter.step(tag_zero, memory).status ==
                pcpu::StepStatus::Retired &&
            tag_zero.cop0.tag_lo == 0U && tag_zero.cop0.tag_lo_valid &&
            tag_zero.cop0.tag_hi == 0x22222222U &&
            !tag_zero.cop0.tag_hi_valid && tag_zero.pc == tag_pc + 4U,
        "zero MTC0 TagLo did not set only the TagLo latch valid");
  check(interpreter.step(tag_zero, memory).status ==
                pcpu::StepStatus::Retired &&
            tag_zero.cop0.tag_lo == 0U && tag_zero.cop0.tag_lo_valid &&
            tag_zero.cop0.tag_hi == 0U && tag_zero.cop0.tag_hi_valid &&
            tag_zero.pc == tag_pc + 8U,
        "zero MTC0 TagHi did not set only the TagHi latch valid");
  check(interpreter.step(tag_zero, memory).status ==
                pcpu::StepStatus::Faulted &&
            tag_zero.fault.kind == pcpu::FaultKind::UnknownInstruction &&
            tag_zero.fault.raw_word == cop0_move(false, 8U, 28U),
        "MFC0 TagLo read was accidentally admitted or given a read row");

  pcpu::CpuState tag_nonzero(pcpu::CoreId::Main, tag_pc);
  tag_nonzero.cop0.tag_lo = 0xaaaaaaaaU;
  tag_nonzero.cop0.tag_lo_valid = true;
  tag_nonzero.write_gpr(6U, 1U);
  check(interpreter.step(tag_nonzero, memory).status ==
                pcpu::StepStatus::Faulted &&
            tag_nonzero.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            tag_nonzero.fault.message.find("source GPR value zero") !=
                std::string::npos &&
            tag_nonzero.cop0.tag_lo == 0xaaaaaaaaU &&
            tag_nonzero.cop0.tag_lo_valid,
        "nonzero MTC0 TagLo did not fail closed before state effects");

  pcpu::CpuState user_tag_cu0(pcpu::CoreId::Main, tag_pc);
  user_tag_cu0.cop0.status = cu0;
  user_tag_cu0.set_base_privilege(pcpu::PrivilegeMode::User);
  user_tag_cu0.write_gpr(6U, 0U);
  check(interpreter.step(user_tag_cu0, memory).status ==
                pcpu::StepStatus::Faulted &&
            user_tag_cu0.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            user_tag_cu0.fault.message.find("effective kernel privilege") !=
                std::string::npos &&
            !user_tag_cu0.cop0.tag_lo_valid,
        "User+CU0 MTC0 TagLo bypassed the Main/kernel zero-write guard");

  pcpu::CpuState user_tag_unusable(pcpu::CoreId::Main, tag_pc);
  user_tag_unusable.set_base_privilege(pcpu::PrivilegeMode::User);
  user_tag_unusable.write_gpr(6U, 0U);
  user_tag_unusable.cop0.cause = 3U << 28U;
  check(interpreter.step(user_tag_unusable, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((user_tag_unusable.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((user_tag_unusable.cop0.cause >> 28U) & 3U) == 0U &&
            !user_tag_unusable.cop0.tag_lo_valid,
        "User MTC0 TagLo did not take CE=0 CpU before zero-write effects");

  pcpu::CpuState media_tag(pcpu::CoreId::MediaEngine, tag_pc);
  media_tag.write_gpr(6U, 0U);
  check(interpreter.step(media_tag, memory).status ==
                pcpu::StepStatus::Faulted &&
            media_tag.fault.kind == pcpu::FaultKind::ProfileViolation &&
            !media_tag.cop0.tag_lo_valid,
        "Media Engine MTC0 TagLo bypassed the Main-only ISA profile gate");

  constexpr std::uint32_t status_pc = transfer + 0x10U;
  constexpr std::uint32_t mtc0_status = 0x40826000U;  // mtc0 v0,Status
  constexpr std::uint32_t mfc0_status = 0x40036000U;  // mfc0 v1,Status
  memory.put_word(status_pc, mtc0_status);
  memory.put_word(status_pc + 4U, mfc0_status);
  constexpr std::uint32_t status_exception_pc = transfer + 0x30U;
  constexpr std::uint32_t status_exception_handler = transfer + 0x3cU;
  memory.put_word(status_pc + 8U, syscall(0x42U));
  memory.put_word(status_pc + 12U, mfc0_status);
  memory.put_word(status_exception_pc, mtc0_status);
  memory.put_word(status_exception_pc + 4U, syscall(0x43U));
  memory.put_word(status_exception_handler, mfc0_status);
  pcpu::CpuState zero_status(pcpu::CoreId::Main, status_pc);
  zero_status.write_gpr(2U, 0U);
  check(interpreter.step(zero_status, memory).status ==
                pcpu::StepStatus::Retired &&
            zero_status.cop0.status == 0U &&
            !zero_status.pending_exception &&
            !zero_status.cp0_status_readback_hazard &&
            zero_status.pc == status_pc + 4U &&
            zero_status.next_pc == status_pc + 8U,
        "bounded MTC0 Status default 0->0 path acquired an unsubstantiated "
        "readback hazard");
  pcpu::CpuState reboot_mask(pcpu::CoreId::Main, status_pc);
  reboot_mask.cop0.status = exl | erl | bev | cu0 | ie;
  reboot_mask.pending_exception = true;
  reboot_mask.write_gpr(2U, reboot_mask.cop0.status & reboot_status_mask);
  check(interpreter.step(reboot_mask, memory).status ==
                pcpu::StepStatus::Retired &&
            reboot_mask.cop0.status == (cu0 | ie) &&
            !reboot_mask.pending_exception && reboot_mask.ll_address == 0U &&
            reboot_mask.cp0_status_readback_hazard &&
            reboot_mask.pc == status_pc + 4U &&
            reboot_mask.next_pc == status_pc + 8U,
        "bounded MTC0 Status did not apply exactly old&0xffbffff9 or clear "
        "EXL/ERL pending state");
  reboot_mask.write_gpr(3U, 0xaaaaaaaaU);
  check(interpreter.step(reboot_mask, memory).status ==
                pcpu::StepStatus::Faulted &&
            reboot_mask.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
            reboot_mask.read_gpr(3U) == 0xaaaaaaaaU &&
            reboot_mask.cop0.status == (cu0 | ie) &&
            reboot_mask.cp0_status_readback_hazard,
        "post-MTC0 Status MFC0 readback was silently treated as "
        "hardware-qualified");

  pcpu::CpuState exception_preserves_hazard(pcpu::CoreId::Main,
                                            status_exception_pc);
  exception_preserves_hazard.cop0.exception_base = status_exception_handler;
  exception_preserves_hazard.cop0.status = bev;
  exception_preserves_hazard.write_gpr(
      2U, exception_preserves_hazard.cop0.status & reboot_status_mask);
  exception_preserves_hazard.write_gpr(3U, 0xccccccccU);
  check(interpreter.step(exception_preserves_hazard, memory).status ==
                pcpu::StepStatus::Retired &&
            exception_preserves_hazard.cp0_status_readback_hazard,
        "bounded MTC0 Status did not mark the unqualified readback hazard");
  check(interpreter.step(exception_preserves_hazard, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            exception_preserves_hazard.cp0_status_readback_hazard,
        "exception entry silently qualified the CP0 Status readback hazard");
  check(interpreter.step(exception_preserves_hazard, memory).status ==
                pcpu::StepStatus::Faulted &&
            exception_preserves_hazard.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            exception_preserves_hazard.read_gpr(3U) == 0xccccccccU &&
            exception_preserves_hazard.cp0_status_readback_hazard,
        "MFC0 Status in an exception handler bypassed the unresolved "
        "hazard-clear requirement");

  const auto reject_status = [&](pcpu::CpuState state,
                                 const char* expected_message,
                                 const char* label) {
    state.pc = status_pc;
    state.next_pc = status_pc + 4U;
    const auto before = state;
    check(interpreter.step(state, memory).status ==
                  pcpu::StepStatus::Faulted &&
              state.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
              state.fault.message.find(expected_message) != std::string::npos &&
              state.pc == before.pc && state.next_pc == before.next_pc &&
              state.cop0.status == before.cop0.status &&
              state.cop0.cause == before.cop0.cause &&
              state.ll_valid == before.ll_valid &&
              state.cp0_status_readback_hazard ==
                  before.cp0_status_readback_hazard,
          label);
  };
  pcpu::CpuState broader_write(pcpu::CoreId::Main, status_pc);
  broader_write.write_gpr(2U, ie);
  reject_status(broader_write, "old & 0xffbffff9",
                "broader MTC0 Status write did not fail closed precisely");
  pcpu::CpuState with_ll(pcpu::CoreId::Main, status_pc);
  with_ll.ll_valid = true;
  with_ll.ll_address = 0x08801234U;
  with_ll.write_gpr(2U, 0U);
  reject_status(with_ll, "live LL reservation",
                "MTC0 Status with live LL reservation was admitted");
  pcpu::CpuState with_prior_hazard(pcpu::CoreId::Main, status_pc);
  with_prior_hazard.cp0_status_readback_hazard = true;
  with_prior_hazard.write_gpr(2U, 0U);
  reject_status(with_prior_hazard, "hazard-clear path",
                "MTC0 Status cleared a prior readback hazard");
  pcpu::CpuState with_ip(pcpu::CoreId::Main, status_pc);
  with_ip.cop0.cause = ip2;
  with_ip.write_gpr(2U, 0U);
  reject_status(with_ip, "pending effective Cause.IP",
                "MTC0 Status with pending interrupt bits was admitted");
  pcpu::CpuState with_ksu(pcpu::CoreId::Main, status_pc);
  with_ksu.cop0.status = exl | ksu_user;
  with_ksu.write_gpr(2U, with_ksu.cop0.status & reboot_status_mask);
  reject_status(with_ksu, "Status.KSU=0",
                "MTC0 Status with nonzero raw KSU was admitted");
  pcpu::CpuState after_ksu(pcpu::CoreId::Main, status_pc);
  after_ksu.write_gpr(2U, ksu_user);
  reject_status(after_ksu, "Status.KSU=0",
                "MTC0 Status writing nonzero raw KSU was admitted");
  pcpu::CpuState me_status(pcpu::CoreId::MediaEngine, status_pc);
  me_status.write_gpr(2U, 0U);
  reject_status(me_status, "Main core reboot mask path",
                "Media Engine MTC0 Status was admitted");
  pcpu::CpuState delay_status(pcpu::CoreId::Main, status_pc);
  delay_status.in_delay_slot = true;
  delay_status.delay_slot_owner_pc = status_pc - 4U;
  delay_status.write_gpr(2U, 0U);
  reject_status(delay_status, "delay slot",
                "delay-slot MTC0 Status was admitted");

  const auto status_im_state = [&](const std::uint32_t status,
                                   const std::uint32_t requested) {
    pcpu::CpuState state(pcpu::CoreId::Main, status_pc);
    state.cop0.status = status;
    state.cop0.status_profile = pcpu::Cop0StatusProfile::InterruptManImInit;
    state.interrupt_control_valid = true;
    state.interrupt_control_enabled = false;
    state.write_gpr(2U, requested);
    state.write_gpr(3U, 0xccccccccU);
    return state;
  };

  const auto pending_timer_status_state = [&](const std::uint32_t status,
                                              const std::uint32_t requested) {
    auto state = status_im_state(status, requested);
    state.cop0.count_compare_profile =
        pcpu::Cop0CountCompareProfile::InterruptManInit;
    state.cop0.timer_pending_valid = false;
    return state;
  };

  auto pending_timer_boot_noop = pending_timer_status_state(0U, 0U);
  {
    const auto before = pending_timer_boot_noop;
    check(interpreter.step(pending_timer_boot_noop, memory).status ==
                  pcpu::StepStatus::Retired &&
              pending_timer_boot_noop.cop0.status == before.cop0.status &&
              !pending_timer_boot_noop.cop0.timer_pending_valid &&
              !pending_timer_boot_noop.pending_exception &&
              !pending_timer_boot_noop.cp0_status_readback_hazard,
          "pending-timer Status no-op did not admit the reached boot form "
          "without resolving timer state");
  }

  auto pending_timer_measured_noop =
      pending_timer_status_state(0x00088600U, 0x00088600U);
  {
    const auto before = pending_timer_measured_noop;
    check(interpreter.step(pending_timer_measured_noop, memory).status ==
                  pcpu::StepStatus::Retired &&
              pending_timer_measured_noop.cop0.status == before.cop0.status &&
              !pending_timer_measured_noop.cop0.timer_pending_valid &&
              !pending_timer_measured_noop.pending_exception &&
              !pending_timer_measured_noop.cp0_status_readback_hazard,
          "measured pending-timer Status no-op changed Status or timer state");
    check(interpreter.step(pending_timer_measured_noop, memory).status ==
                  pcpu::StepStatus::Retired &&
              pending_timer_measured_noop.read_gpr(3U) == before.cop0.status,
          "immediate MFC0 Status did not read back the pending-timer no-op "
          "Status value");
  }

  auto pending_timer_im_init =
      pending_timer_status_state(0x00000000U, 0x00000400U);
  {
    const auto before = pending_timer_im_init;
    check(interpreter.step(pending_timer_im_init, memory).status ==
                  pcpu::StepStatus::Retired &&
              pending_timer_im_init.cop0.status == 0x00000400U &&
              !pending_timer_im_init.cop0.timer_pending_valid &&
              !pending_timer_im_init.pending_exception &&
              !pending_timer_im_init.cp0_status_readback_hazard &&
              before.cop0.status == 0U,
          "reached pending-timer InterruptMan IM-init form was not admitted "
          "without resolving timer state");
    check(interpreter.step(pending_timer_im_init, memory).status ==
                  pcpu::StepStatus::Retired &&
              pending_timer_im_init.read_gpr(3U) == 0x00000400U,
          "immediate MFC0 Status did not read back pending-timer IM-init");
  }

  auto pending_timer_measured_im_init =
      pending_timer_status_state(0x00088600U, 0x00080400U);
  check(interpreter.step(pending_timer_measured_im_init, memory).status ==
                pcpu::StepStatus::Retired &&
            pending_timer_measured_im_init.cop0.status == 0x00080400U &&
            !pending_timer_measured_im_init.cop0.timer_pending_valid &&
            !pending_timer_measured_im_init.cp0_status_readback_hazard,
        "measured pending-timer InterruptMan IM-init form changed timer "
        "state or created a hazard");

  auto pending_timer_im_enable =
      pending_timer_status_state(0x00080400U, 0x00088400U);
  check(interpreter.step(pending_timer_im_enable, memory).status ==
                pcpu::StepStatus::Retired &&
            pending_timer_im_enable.cop0.status == 0x00088400U &&
            !pending_timer_im_enable.cop0.timer_pending_valid &&
            !pending_timer_im_enable.cp0_status_readback_hazard,
        "measured pending-timer InterruptMan IM-enable form changed timer "
        "state or created a hazard");

  auto pending_timer_im_thread_enable =
      pending_timer_status_state(0x00008400U, 0x00008600U);
  check(interpreter.step(pending_timer_im_thread_enable, memory).status ==
                pcpu::StepStatus::Retired &&
            pending_timer_im_thread_enable.cop0.status == 0x00008600U &&
            !pending_timer_im_thread_enable.cop0.timer_pending_valid &&
            !pending_timer_im_thread_enable.cp0_status_readback_hazard,
        "hardware-qualified pending-timer InterruptMan IM1 enable form was "
        "not admitted without inventing timer state");

  auto pending_timer_broader_mutation =
      pending_timer_status_state(0x00088600U, 0x00088601U);
  reject_status(pending_timer_broader_mutation,
                "cannot prove absent Cause.IP bits",
                "pending-timer broader Status mutation was admitted without "
                "measured coverage");
  auto pending_timer_enabled_latch =
      pending_timer_status_state(0x00088600U, 0x00088600U);
  pending_timer_enabled_latch.interrupt_control_enabled = true;
  reject_status(pending_timer_enabled_latch,
                "cannot prove absent Cause.IP bits",
                "pending-timer Status no-op bypassed the disabled latch guard");
  auto pending_timer_missing_latch =
      pending_timer_status_state(0x00088600U, 0x00088600U);
  pending_timer_missing_latch.interrupt_control_valid = false;
  reject_status(pending_timer_missing_latch,
                "cannot prove absent Cause.IP bits",
                "pending-timer Status no-op bypassed the explicit latch guard");
  pcpu::CpuState pending_timer_without_status_profile(pcpu::CoreId::Main,
                                                      status_pc);
  pending_timer_without_status_profile.cop0.count_compare_profile =
      pcpu::Cop0CountCompareProfile::InterruptManInit;
  pending_timer_without_status_profile.cop0.timer_pending_valid = false;
  pending_timer_without_status_profile.interrupt_control_valid = true;
  pending_timer_without_status_profile.interrupt_control_enabled = false;
  pending_timer_without_status_profile.write_gpr(2U, 0U);
  reject_status(pending_timer_without_status_profile,
                "cannot prove absent Cause.IP bits",
                "pending-timer Status no-op was admitted without the Status "
                "evidence profile");

  auto status_init = status_im_state(0x00080000U, 0x00080400U);
  check(interpreter.step(status_init, memory).status ==
                pcpu::StepStatus::Retired &&
            status_init.cop0.status == 0x00080400U &&
            !status_init.pending_exception &&
            !status_init.cp0_status_readback_hazard,
        "Status IM init write did not retire without creating a readback hazard");
  check(interpreter.step(status_init, memory).status ==
                pcpu::StepStatus::Retired &&
            status_init.read_gpr(3U) == 0x00080400U,
        "immediate MFC0 Status did not observe the measured IM init value");

  auto firmware_mask_init = status_im_state(0x00088600U, 0x00080400U);
  check(interpreter.step(firmware_mask_init, memory).status ==
                pcpu::StepStatus::Retired &&
            firmware_mask_init.cop0.status == 0x00080400U &&
            !firmware_mask_init.cp0_status_readback_hazard,
        "InterruptMan first Status IM mask-init form was not admitted exactly");

  auto status_enable = status_im_state(0x00080400U, 0x00088400U);
  check(interpreter.step(status_enable, memory).status ==
                pcpu::StepStatus::Retired &&
            status_enable.cop0.status == 0x00088400U &&
            !status_enable.cp0_status_readback_hazard,
        "InterruptMan Status IM7 enable form was not admitted exactly");
  check(interpreter.step(status_enable, memory).status ==
                pcpu::StepStatus::Retired &&
            status_enable.read_gpr(3U) == 0x00088400U,
        "immediate MFC0 Status did not observe the measured IM enable value");

  auto thread_status_enable = status_im_state(0x00008400U, 0x00008600U);
  check(interpreter.step(thread_status_enable, memory).status ==
                pcpu::StepStatus::Retired &&
            thread_status_enable.cop0.status == 0x00008600U &&
            !thread_status_enable.cp0_status_readback_hazard,
        "InterruptMan Status IM1 enable form was not admitted exactly");
  check(interpreter.step(thread_status_enable, memory).status ==
                pcpu::StepStatus::Retired &&
            thread_status_enable.read_gpr(3U) == 0x00008600U,
        "immediate MFC0 Status did not observe the reached IM1 enable value");

  auto preserves_unrelated = status_im_state(0x30080020U, 0x30080420U);
  check(interpreter.step(preserves_unrelated, memory).status ==
                pcpu::StepStatus::Retired &&
            preserves_unrelated.cop0.status == 0x30080420U &&
            !preserves_unrelated.cp0_status_readback_hazard,
        "Status IM mask-init failed to preserve unrelated Status bits");

  pcpu::CpuState im_without_profile(pcpu::CoreId::Main, status_pc);
  im_without_profile.interrupt_control_valid = true;
  im_without_profile.interrupt_control_enabled = false;
  im_without_profile.write_gpr(2U, 0x00000400U);
  reject_status(im_without_profile, "old & 0xffbffff9",
                "Status IM write was admitted without the explicit profile");
  auto im_unqualified_bit = status_im_state(0x00008400U, 0x00008500U);
  reject_status(im_unqualified_bit, "broader Status writes remain open",
                "unreached Status IM0 enable form was admitted");
  auto im_enabled_latch = status_im_state(0x00080000U, 0x00080400U);
  im_enabled_latch.interrupt_control_enabled = true;
  reject_status(im_enabled_latch, "disabled interrupt latch",
                "Status IM write was admitted with an enabled interrupt latch");
  auto im_missing_latch = status_im_state(0x00080000U, 0x00080400U);
  im_missing_latch.interrupt_control_valid = false;
  reject_status(im_missing_latch, "disabled interrupt latch",
                "Status IM write was admitted without an explicit interrupt latch");
  auto im_pending_exception = status_im_state(0x00080000U, 0x00080400U);
  im_pending_exception.pending_exception = true;
  reject_status(im_pending_exception, "exception is pending",
                "Status IM write was admitted with a pending exception");
  auto im_exl = status_im_state(exl | 0x00080000U, exl | 0x00080400U);
  reject_status(im_exl, "exception is pending or EXL/ERL",
                "Status IM write was admitted while EXL was set");
  auto im_prior_hazard = status_im_state(0x00080000U, 0x00080400U);
  im_prior_hazard.cp0_status_readback_hazard = true;
  reject_status(im_prior_hazard, "hazard-clear path",
                "Status IM write cleared or bypassed a prior Status hazard");
  auto im_user = status_im_state(0x10000000U, 0x10000400U);
  im_user.set_base_privilege(pcpu::PrivilegeMode::User);
  reject_status(im_user, "effective kernel privilege",
                "User+CU0 Status IM write bypassed the kernel guard");
  auto im_me = status_im_state(0x00080000U, 0x00080400U);
  im_me.core = pcpu::CoreId::MediaEngine;
  reject_status(im_me, "Main core reboot mask path",
                "Media Engine Status IM write was admitted");


  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine, transfer);
  media_engine.cop0.exception_base = 0x88400180U;
  check(interpreter.step(media_engine, memory).status ==
                pcpu::StepStatus::Retired &&
            media_engine.read_gpr(2U) == 0x88400180U &&
            raw.read_gpr(2U) == 0x88000180U,
        "shared CP0 transfer cross-contaminated Main/ME state");

  constexpr std::uint32_t gate = handler + 0x40U;
  memory.put_word(gate, cop0_move(false, 5U, 13U));
  pcpu::CpuState cu0_user(pcpu::CoreId::Main, gate);
  cu0_user.cop0.status = cu0;
  cu0_user.set_base_privilege(pcpu::PrivilegeMode::User);
  cu0_user.cop0.cause = 0x8badf00dU;
  check(interpreter.step(cu0_user, memory).status ==
                pcpu::StepStatus::Retired &&
            cu0_user.read_gpr(5U) == 0x8badf00dU,
        "generic User+CU0 CP0 access did not execute");
  pcpu::CpuState unusable(pcpu::CoreId::Main, gate);
  unusable.set_base_privilege(pcpu::PrivilegeMode::User);
  unusable.write_gpr(5U, 0x11223344U);
  unusable.cop0.cause = 3U << 28U;
  check(interpreter.step(unusable, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((unusable.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((unusable.cop0.cause >> 28U) & 3U) == 0U &&
            unusable.read_gpr(5U) == 0x11223344U &&
            (unusable.cop0.status & 0x18U) == ksu_user,
        "User CP0 read did not take CE=0 CpU before GPR effects");

  constexpr std::uint32_t delay_gate = handler + 0x48U;
  memory.put_word(delay_gate, beq(0U, 0U, 1));
  memory.put_word(delay_gate + 4U, cop0_move(true, 6U, 14U));
  pcpu::CpuState delay_unusable(pcpu::CoreId::Main, delay_gate);
  delay_unusable.set_base_privilege(pcpu::PrivilegeMode::User);
  delay_unusable.write_gpr(6U, 0xaaaaaaaaU);
  check(interpreter.step(delay_unusable, memory).status ==
                pcpu::StepStatus::Retired &&
            interpreter.step(delay_unusable, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            delay_unusable.cop0.epc == delay_gate &&
            (delay_unusable.cop0.cause & 0x80000000U) != 0U &&
            delay_unusable.read_gpr(6U) == 0xaaaaaaaaU,
        "delay-slot MTC0 CpU lost EPC/BD or changed its source");

  constexpr std::uint32_t error_handler = handler + 0x60U;
  constexpr std::uint32_t error_target = handler + 0x64U;
  constexpr std::uint32_t exception_target = handler + 0x68U;
  memory.put_word(error_handler, eret);
  memory.put_word(error_target, eret);
  pcpu::CpuState error_return(pcpu::CoreId::Main, error_handler);
  error_return.cop0.status = exl | erl;
  error_return.set_base_privilege(pcpu::PrivilegeMode::User);
  error_return.cop0.epc = exception_target;
  error_return.cop0.error_epc = error_target;
  error_return.cop0.cause = 0x80000420U;
  error_return.cop0.bad_virtual_address = 0xcafebabeU;
  error_return.ll_valid = true;
  error_return.pending_exception = true;
  check(interpreter.step(error_return, memory).status ==
                pcpu::StepStatus::Retired &&
            error_return.pc == error_target &&
            error_return.cop0.status == (exl | ksu_user) &&
            error_return.effective_privilege() ==
                pcpu::PrivilegeMode::Kernel &&
            !error_return.ll_valid && error_return.pending_exception &&
            error_return.cop0.epc == exception_target &&
            error_return.cop0.error_epc == error_target &&
            error_return.cop0.cause == 0x80000420U &&
            error_return.cop0.bad_virtual_address == 0xcafebabeU,
        "ERET did not give ERL/ErrorEPC precedence transactionally");
  check(interpreter.step(error_return, memory).status ==
                pcpu::StepStatus::Retired &&
            error_return.pc == exception_target &&
            error_return.cop0.status == ksu_user &&
            error_return.effective_privilege() == pcpu::PrivilegeMode::User &&
            !error_return.pending_exception,
        "second ERET did not clear preserved EXL and select EPC");
  pcpu::CpuState me_return(pcpu::CoreId::MediaEngine, error_handler);
  me_return.cop0.status = exl;
  me_return.cop0.epc = exception_target;
  me_return.pending_exception = true;
  check(interpreter.step(me_return, memory).status ==
                pcpu::StepStatus::Retired &&
            me_return.pc == exception_target &&
            (me_return.cop0.status & exl) == 0U &&
            !me_return.pending_exception,
        "shared ERET did not execute on independent ME state");

  pcpu::CpuState invalid_return(pcpu::CoreId::Main, error_handler);
  invalid_return.cop0.status = exl | (1U << 3U);
  invalid_return.cop0.epc = 0x12345678U;
  invalid_return.ll_valid = true;
  invalid_return.pending_exception = true;
  check(interpreter.step(invalid_return, memory).status ==
                pcpu::StepStatus::Faulted &&
            invalid_return.fault.kind == pcpu::FaultKind::InvalidCpuState &&
            invalid_return.pc == error_handler &&
            invalid_return.cop0.status == (exl | (1U << 3U)) &&
            invalid_return.cop0.epc == 0x12345678U &&
            invalid_return.ll_valid && invalid_return.pending_exception,
        "ERET partially committed an unsupported post-return KSU");

  pcpu::CpuState delay_eret(pcpu::CoreId::Main, error_handler);
  delay_eret.cop0.status = exl;
  delay_eret.cop0.epc = exception_target;
  delay_eret.in_delay_slot = true;
  delay_eret.delay_slot_owner_pc = error_handler - 4U;
  check(interpreter.step(delay_eret, memory).status ==
                pcpu::StepStatus::Faulted &&
            delay_eret.fault.kind ==
                pcpu::FaultKind::ControlTransferInDelaySlot &&
            delay_eret.pc == error_handler &&
            (delay_eret.cop0.status & exl) != 0U,
        "ERET in a delay slot changed state before fail-closed rejection");

  pcpu::CpuState unaligned(pcpu::CoreId::Main, error_handler);
  unaligned.cop0.status = exl;
  unaligned.cop0.epc = 0x123U;
  check(interpreter.step(unaligned, memory).status ==
                pcpu::StepStatus::Retired &&
            unaligned.pc == 0x123U &&
            interpreter.step(unaligned, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((unaligned.cop0.cause >> 2U) & 0x1fU) == 4U &&
            unaligned.cop0.bad_virtual_address == 0x123U,
        "ERET masked an unaligned target instead of deferring to fetch AdEL");

  pcpu::CpuState invalid_fetch(pcpu::CoreId::Main, handler + 0x70U);
  invalid_fetch.cop0.status = 3U << 3U;
  check(interpreter.step(invalid_fetch, memory).status ==
                pcpu::StepStatus::Faulted &&
            invalid_fetch.fault.kind == pcpu::FaultKind::InvalidCpuState &&
            invalid_fetch.pc == handler + 0x70U,
        "unsupported KSU reached instruction fetch or a guest exception");
}

void test_cop1_raw_transport_and_unusable_exception() {
  constexpr std::uint32_t base = 0x3980U;
  constexpr std::uint32_t data = 0x500U;
  constexpr std::uint32_t ebase = 0x88000180U;
  constexpr std::uint32_t cu1 = 1U << 29U;
  SparseMemory memory;
  memory.map_zero(base, 0x40U);
  memory.map_zero(data, 0x20U);
  memory.map_zero(0U, 4U);
  memory.put_word(base, cop1_move(true, 8U, 3U));
  memory.put_word(base + 4U, cop1_move(false, 9U, 4U));
  memory.put_word(base + 8U, cop1_memory(false, 5U, 10U, -4));
  memory.put_word(base + 12U, cop1_memory(true, 6U, 10U, 4));
  memory.put_word(base + 16U, cop1_memory(false, 7U, 11U, -16));
  memory.put_word(data, 0x7fa12345U);
  memory.put_word(0U, 0x80000000U);

  pcpu::Interpreter interpreter;
  pcpu::CpuState enabled(pcpu::CoreId::Main, base);
  enabled.cop0.status = cu1;
  enabled.write_gpr(8U, 0x7fcabcdeU);
  enabled.write_fpr(4U, 0x80000000U);
  enabled.write_fpr(6U, 0xff800001U);
  enabled.write_gpr(10U, data + 4U);
  enabled.write_gpr(11U, 16U);
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            enabled.read_fpr(3U) == 0x7fcabcdeU,
        "MTC1 did not preserve a raw NaN payload");
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            enabled.read_gpr(9U) == 0x80000000U,
        "MFC1 did not preserve raw signed-zero bits");
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            enabled.read_fpr(5U) == 0x7fa12345U,
        "LWC1 did not load an uninterpreted word");
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            memory.word(data + 8U) == 0xff800001U,
        "SWC1 did not store an uninterpreted word");
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            enabled.read_fpr(7U) == 0x80000000U,
        "LWC1 signed offset did not wrap in the 32-bit address domain");

  memory.put_word(base + 32U, cop1_mov_s(13U, 12U));
  pcpu::CpuState moved(pcpu::CoreId::Main, base + 32U);
  moved.cop0.status = cu1;
  moved.write_fpr(12U, 0x7fa12345U);
  moved.write_fpr(13U, 0x80000000U);
  check(interpreter.step(moved, memory).status == pcpu::StepStatus::Retired &&
            moved.read_fpr(12U) == 0x7fa12345U &&
            moved.read_fpr(13U) == 0x7fa12345U &&
            moved.pc == base + 36U,
        "MOV.S did not preserve a raw signaling-NaN payload");

  memory.put_word(base + 36U, cop1_mov_s(31U, 31U));
  pcpu::CpuState self_move(pcpu::CoreId::Main, base + 36U);
  self_move.cop0.status = cu1;
  self_move.write_fpr(31U, 0x80000000U);
  check(interpreter.step(self_move, memory).status ==
                pcpu::StepStatus::Retired &&
            self_move.read_fpr(31U) == 0x80000000U &&
            self_move.pc == base + 40U,
        "MOV.S self-copy lost signed-zero bits or failed to retire");

  pcpu::CpuState disabled_move(pcpu::CoreId::Main, base + 32U);
  disabled_move.cop0.bad_virtual_address = 0x12345678U;
  disabled_move.cop0.cause = 2U << 28U;
  disabled_move.write_fpr(12U, 0x11223344U);
  disabled_move.write_fpr(13U, 0x55667788U);
  disabled_move.in_delay_slot = true;
  disabled_move.delay_slot_owner_pc = base + 28U;
  check(interpreter.step(disabled_move, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((disabled_move.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled_move.cop0.cause >> 28U) & 3U) == 1U &&
            disabled_move.cop0.bad_virtual_address == 0x12345678U &&
            disabled_move.cop0.epc == base + 28U &&
            (disabled_move.cop0.cause & 0x80000000U) != 0U &&
            disabled_move.read_fpr(12U) == 0x11223344U &&
            disabled_move.read_fpr(13U) == 0x55667788U,
        "delay-slot CU1-disabled MOV.S changed state or missed CpU EPC/BD/CE");

  SparseMemory me_memory;
  me_memory.map_zero(base, 8U);
  me_memory.put_word(base, cop1_move(true, 8U, 31U));
  me_memory.put_word(base + 4U, cop1_mov_s(30U, 31U));
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine, base);
  media_engine.cop0.status = cu1;
  media_engine.write_gpr(8U, 0x7f812345U);
  check(interpreter.step(media_engine, me_memory).status ==
                pcpu::StepStatus::Retired &&
            interpreter.step(media_engine, me_memory).status ==
                pcpu::StepStatus::Retired &&
            media_engine.read_fpr(31U) == 0x7f812345U &&
            media_engine.read_fpr(30U) == 0x7f812345U,
        "shared ME COP1 profile did not execute raw MTC1/MOV.S transport");

  memory.put_word(base + 20U, cop1_memory(false, 8U, 0U, 3));
  pcpu::CpuState disabled(pcpu::CoreId::Main, base + 20U);
  disabled.set_base_privilege(pcpu::PrivilegeMode::User);
  disabled.cop0.exception_base = ebase;
  disabled.cop0.bad_virtual_address = 0xdeadbeefU;
  disabled.cop0.cause = 3U << 28U;
  disabled.write_fpr(8U, 0x11223344U);
  const auto unusable = interpreter.step(disabled, memory);
  check(unusable.status == pcpu::StepStatus::ExceptionEntered &&
            unusable.instruction != nullptr &&
            unusable.instruction->id ==
                psprecomp::allegrex::InstructionId::kLwc1 &&
            ((disabled.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled.cop0.cause >> 28U) & 3U) == 1U &&
            disabled.cop0.epc == base + 20U &&
            disabled.cop0.bad_virtual_address == 0xdeadbeefU &&
            disabled.read_fpr(8U) == 0x11223344U &&
            disabled.effective_privilege() == pcpu::PrivilegeMode::Kernel &&
            disabled.pc == ebase,
        "CU1-disabled LWC1 did not take CpU before address/effect handling");

  pcpu::CpuState unaligned_load(pcpu::CoreId::Main, base + 20U);
  unaligned_load.cop0.status = cu1;
  unaligned_load.cop0.exception_base = ebase;
  unaligned_load.cop0.cause = 2U << 28U;
  unaligned_load.write_fpr(8U, 0xa5a5a5a5U);
  check(interpreter.step(unaligned_load, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((unaligned_load.cop0.cause >> 2U) & 0x1fU) == 4U &&
            ((unaligned_load.cop0.cause >> 28U) & 3U) == 2U &&
            unaligned_load.cop0.bad_virtual_address == 3U &&
            unaligned_load.read_fpr(8U) == 0xa5a5a5a5U,
        "CU1-enabled misaligned LWC1 lost AdEL or changed its destination");

  memory.put_word(base + 24U, cop1_memory(true, 9U, 0U, 3));
  pcpu::CpuState unaligned_store(pcpu::CoreId::Main, base + 24U);
  unaligned_store.cop0.status = cu1;
  unaligned_store.cop0.exception_base = ebase;
  unaligned_store.in_delay_slot = true;
  unaligned_store.delay_slot_owner_pc = base + 20U;
  unaligned_store.write_fpr(9U, 0x55667788U);
  const auto old_zero_word = memory.word(0U);
  check(interpreter.step(unaligned_store, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((unaligned_store.cop0.cause >> 2U) & 0x1fU) == 5U &&
            (unaligned_store.cop0.cause & 0x80000000U) != 0U &&
            unaligned_store.cop0.epc == base + 20U &&
            unaligned_store.cop0.bad_virtual_address == 3U &&
            memory.word(0U) == old_zero_word,
        "delay-slot misaligned SWC1 lost AdES EPC/BD or changed memory");

  BusFaultMemory load_bus(cop1_memory(false, 10U, 0U, 0x100));
  pcpu::CpuState failed_load(pcpu::CoreId::Main, base);
  failed_load.cop0.status = cu1;
  failed_load.cop0.bad_virtual_address = 0xdeadbeefU;
  failed_load.write_fpr(10U, 0xcafebabeU);
  check(interpreter.step(failed_load, load_bus).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((failed_load.cop0.cause >> 2U) & 0x1fU) == 7U &&
            failed_load.cop0.bad_virtual_address == 0xdeadbeefU &&
            failed_load.read_fpr(10U) == 0xcafebabeU,
        "bus-faulted LWC1 changed BadVAddr or its FPR destination");

  BusFaultMemory store_bus(cop1_memory(true, 11U, 0U, 0x100));
  pcpu::CpuState failed_store(pcpu::CoreId::Main, base);
  failed_store.cop0.status = cu1;
  failed_store.cop0.bad_virtual_address = 0x76543210U;
  failed_store.write_fpr(11U, 0x12345678U);
  check(interpreter.step(failed_store, store_bus).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((failed_store.cop0.cause >> 2U) & 0x1fU) == 7U &&
            failed_store.cop0.bad_virtual_address == 0x76543210U &&
            failed_store.read_fpr(11U) == 0x12345678U,
        "bus-faulted SWC1 changed BadVAddr/COP1 state or missed DBE");

  memory.put_word(base + 28U, cop1_move(false, 12U, 12U));
  pcpu::CpuState nested(pcpu::CoreId::Main, base + 28U);
  nested.cop0.status = (1U << 1U) | (1U << 22U);
  nested.cop0.cause = 0x80000000U;
  nested.cop0.epc = 0x81234560U;
  nested.write_gpr(12U, 0x11111111U);
  nested.write_fpr(12U, 0x22222222U);
  check(interpreter.step(nested, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((nested.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((nested.cop0.cause >> 28U) & 3U) == 1U &&
            (nested.cop0.cause & 0x80000000U) != 0U &&
            nested.cop0.epc == 0x81234560U &&
            nested.read_gpr(12U) == 0x11111111U &&
            nested.read_fpr(12U) == 0x22222222U &&
            nested.pc == 0xbfc00200U,
        "nested-EXL MFC1 CpU entry overwrote EPC/BD or transfer state");
}

void test_cop1_scalar_sign_family() {
  // ABS.S/NEG.S are pure sign-bit operations transcribed from
  // refs/pspautotests/tests/cpu/fpu/fpu.expected: abs(-inf) == inf,
  // neg(0.0) == -0.000000, and neg(-inf) == inf. NaN operands are
  // corpus-unrepresented (fpu.c's isOperandOkay skips NaN for every unary
  // op) and must fail closed per HW-FPU-002.
  constexpr std::uint32_t base = 0x4200U;
  constexpr std::uint32_t cu1 = 1U << 29U;
  constexpr std::uint32_t kNegInfinity = 0xff800000U;
  constexpr std::uint32_t kPosInfinity = 0x7f800000U;
  constexpr std::uint32_t kPosZero = 0x00000000U;
  constexpr std::uint32_t kNegZero = 0x80000000U;
  constexpr std::uint32_t kNegOne = 0xbf800000U;
  constexpr std::uint32_t kPosOne = 0x3f800000U;
  constexpr std::uint32_t kQuietNan = 0x7fc00001U;
  constexpr std::uint32_t kSignalingNan = 0x7f800001U;

  SparseMemory memory;
  memory.map_zero(base, 0x40U);
  memory.put_word(base, cop1_sign_s(false, 4U, 3U));       // abs.s f4,f3
  memory.put_word(base + 4U, cop1_sign_s(true, 6U, 5U));   // neg.s f6,f5
  memory.put_word(base + 8U, cop1_sign_s(true, 8U, 7U));   // neg.s f8,f7
  memory.put_word(base + 12U, cop1_sign_s(true, 10U, 9U)); // neg.s f10,f9
  memory.put_word(base + 16U, cop1_sign_s(false, 12U, 11U)); // abs.s f12,f11

  pcpu::Interpreter interpreter;
  pcpu::CpuState exec(pcpu::CoreId::Main, base);
  exec.cop0.status = cu1;
  exec.write_fpr(3U, kNegInfinity);
  exec.write_fpr(5U, kPosZero);
  exec.write_fpr(7U, kNegInfinity);
  exec.write_fpr(9U, kNegOne);
  exec.write_fpr(11U, kNegOne);
  check(interpreter.step(exec, memory).status == pcpu::StepStatus::Retired &&
            exec.read_fpr(4U) == kPosInfinity,
        "ABS.S of -infinity did not clear the sign bit");
  check(interpreter.step(exec, memory).status == pcpu::StepStatus::Retired &&
            exec.read_fpr(6U) == kNegZero,
        "NEG.S of +0.0 did not produce -0.0");
  check(interpreter.step(exec, memory).status == pcpu::StepStatus::Retired &&
            exec.read_fpr(8U) == kPosInfinity,
        "NEG.S of -infinity did not produce +infinity");
  check(interpreter.step(exec, memory).status == pcpu::StepStatus::Retired &&
            exec.read_fpr(10U) == kPosOne,
        "NEG.S of a finite negative operand diverged from the sign flip");
  check(interpreter.step(exec, memory).status == pcpu::StepStatus::Retired &&
            exec.read_fpr(12U) == kPosOne,
        "ABS.S of a finite negative operand diverged from the sign clear");

  // CU1-disabled: both ops take CpU before any transfer/effect, matching the
  // MOV.S/MFC1 idiom (delay-slot EPC/BD/CE preserved, FPR state untouched).
  pcpu::CpuState disabled_abs(pcpu::CoreId::Main, base);
  disabled_abs.cop0.bad_virtual_address = 0x12345678U;
  disabled_abs.cop0.cause = 2U << 28U;
  disabled_abs.write_fpr(3U, 0x11223344U);
  disabled_abs.write_fpr(4U, 0x55667788U);
  disabled_abs.in_delay_slot = true;
  disabled_abs.delay_slot_owner_pc = base - 4U;
  check(interpreter.step(disabled_abs, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((disabled_abs.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled_abs.cop0.cause >> 28U) & 3U) == 1U &&
            disabled_abs.cop0.bad_virtual_address == 0x12345678U &&
            disabled_abs.cop0.epc == base - 4U &&
            (disabled_abs.cop0.cause & 0x80000000U) != 0U &&
            disabled_abs.read_fpr(3U) == 0x11223344U &&
            disabled_abs.read_fpr(4U) == 0x55667788U,
        "delay-slot CU1-disabled ABS.S changed state or missed CpU EPC/BD/CE");

  pcpu::CpuState disabled_neg(pcpu::CoreId::Main, base + 4U);
  disabled_neg.cop0.bad_virtual_address = 0x87654321U;
  disabled_neg.cop0.cause = 1U << 28U;
  disabled_neg.write_fpr(5U, 0xaabbccddU);
  disabled_neg.write_fpr(6U, 0xeeff0011U);
  check(interpreter.step(disabled_neg, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((disabled_neg.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled_neg.cop0.cause >> 28U) & 3U) == 1U &&
            disabled_neg.cop0.bad_virtual_address == 0x87654321U &&
            disabled_neg.cop0.epc == base + 4U &&
            (disabled_neg.cop0.cause & 0x80000000U) == 0U &&
            disabled_neg.read_fpr(5U) == 0xaabbccddU &&
            disabled_neg.read_fpr(6U) == 0xeeff0011U,
        "CU1-disabled NEG.S changed state or missed CpU EPC/BD/CE");

  // NaN operands are corpus-unrepresented; fail closed rather than guess at
  // unmeasured hardware behavior, for both quiet and signaling payloads and
  // both instructions.
  memory.put_word(base + 20U, cop1_sign_s(false, 14U, 13U));  // abs.s
  pcpu::CpuState abs_quiet_nan(pcpu::CoreId::Main, base + 20U);
  abs_quiet_nan.cop0.status = cu1;
  abs_quiet_nan.write_fpr(13U, kQuietNan);
  abs_quiet_nan.write_fpr(14U, 0xdeadbeefU);
  check(interpreter.step(abs_quiet_nan, memory).status ==
                pcpu::StepStatus::Faulted &&
            abs_quiet_nan.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            abs_quiet_nan.pc == base + 20U &&
            abs_quiet_nan.read_fpr(13U) == kQuietNan &&
            abs_quiet_nan.read_fpr(14U) == 0xdeadbeefU &&
            abs_quiet_nan.retired_cycles == 0U,
        "ABS.S executed on a quiet-NaN operand instead of failing closed");

  memory.put_word(base + 24U, cop1_sign_s(false, 16U, 15U));  // abs.s
  pcpu::CpuState abs_signaling_nan(pcpu::CoreId::Main, base + 24U);
  abs_signaling_nan.cop0.status = cu1;
  abs_signaling_nan.write_fpr(15U, kSignalingNan);
  abs_signaling_nan.write_fpr(16U, 0xcafef00dU);
  check(interpreter.step(abs_signaling_nan, memory).status ==
                pcpu::StepStatus::Faulted &&
            abs_signaling_nan.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            abs_signaling_nan.pc == base + 24U &&
            abs_signaling_nan.read_fpr(15U) == kSignalingNan &&
            abs_signaling_nan.read_fpr(16U) == 0xcafef00dU &&
            abs_signaling_nan.retired_cycles == 0U,
        "ABS.S executed on a signaling-NaN operand instead of failing closed");

  memory.put_word(base + 28U, cop1_sign_s(true, 18U, 17U));  // neg.s
  pcpu::CpuState neg_quiet_nan(pcpu::CoreId::Main, base + 28U);
  neg_quiet_nan.cop0.status = cu1;
  neg_quiet_nan.write_fpr(17U, kQuietNan | 0x80000000U);
  neg_quiet_nan.write_fpr(18U, 0x13572468U);
  check(interpreter.step(neg_quiet_nan, memory).status ==
                pcpu::StepStatus::Faulted &&
            neg_quiet_nan.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            neg_quiet_nan.pc == base + 28U &&
            neg_quiet_nan.read_fpr(17U) == (kQuietNan | 0x80000000U) &&
            neg_quiet_nan.read_fpr(18U) == 0x13572468U &&
            neg_quiet_nan.retired_cycles == 0U,
        "NEG.S executed on a quiet-NaN operand instead of failing closed");

  memory.put_word(base + 32U, cop1_sign_s(true, 20U, 19U));  // neg.s
  pcpu::CpuState neg_signaling_nan(pcpu::CoreId::Main, base + 32U);
  neg_signaling_nan.cop0.status = cu1;
  neg_signaling_nan.write_fpr(19U, kSignalingNan);
  neg_signaling_nan.write_fpr(20U, 0x24681357U);
  check(interpreter.step(neg_signaling_nan, memory).status ==
                pcpu::StepStatus::Faulted &&
            neg_signaling_nan.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            neg_signaling_nan.pc == base + 32U &&
            neg_signaling_nan.read_fpr(19U) == kSignalingNan &&
            neg_signaling_nan.read_fpr(20U) == 0x24681357U &&
            neg_signaling_nan.retired_cycles == 0U,
        "NEG.S executed on a signaling-NaN operand instead of failing closed");

  // Shared ME COP1 profile: both rows execute identically off the Main core.
  SparseMemory me_memory;
  me_memory.map_zero(base, 8U);
  me_memory.put_word(base, cop1_sign_s(false, 2U, 1U));      // abs.s f2,f1
  me_memory.put_word(base + 4U, cop1_sign_s(true, 22U, 21U)); // neg.s f22,f21
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine, base);
  media_engine.cop0.status = cu1;
  media_engine.write_fpr(1U, kNegInfinity);
  media_engine.write_fpr(21U, kNegOne);
  check(interpreter.step(media_engine, me_memory).status ==
                pcpu::StepStatus::Retired &&
            interpreter.step(media_engine, me_memory).status ==
                pcpu::StepStatus::Retired &&
            media_engine.read_fpr(2U) == kPosInfinity &&
            media_engine.read_fpr(22U) == kPosOne,
        "shared ME COP1 profile did not execute ABS.S/NEG.S");
}

void test_cop1_scalar_compare_family() {
  // The 16 C.cond.S predicates are the second promoted scalar-COP1 slice.
  // Every expected row below is transcribed verbatim from
  // refs/pspautotests/tests/cpu/fpu/fpu.expected's testCompare matrix (the
  // "=== Comparing a, b ===" blocks), not derived from a formula. Unlike
  // ABS.S/NEG.S, NaN operands ARE corpus-represented for compares, so there
  // is no NaN gate.
  using psprecomp::allegrex::InstructionId;
  constexpr std::uint32_t base = 0x4400U;
  constexpr std::uint32_t cu1 = 1U << 29U;
  constexpr std::uint32_t kFcc0 = 1U << 23U;
  constexpr std::uint32_t kInfinity = 0x7f800000U;
  constexpr std::uint32_t kNegInfinity = 0xff800000U;
  constexpr std::uint32_t kOne = 0x3f800000U;
  constexpr std::uint32_t kTwo = 0x40000000U;
  constexpr std::uint32_t kNegTwo = 0xc0000000U;
  constexpr std::uint32_t kQuietNan = 0x7fc00001U;
  constexpr std::uint32_t kPosZero = 0x00000000U;
  constexpr std::uint32_t kNegZero = 0x80000000U;

  // Predicate order matches funct 0x30..0x3F: cfs, cuns, ceqs, cueqs,
  // colts, cults, coles, cules, csfs, cngles, cseqs, cngls, clts, cnges,
  // cles, cngts.
  constexpr InstructionId kPredicateIds[16] = {
      InstructionId::kCfs,   InstructionId::kCuns,  InstructionId::kCeqs,
      InstructionId::kCueqs, InstructionId::kColts, InstructionId::kCults,
      InstructionId::kColes, InstructionId::kCules, InstructionId::kCsfs,
      InstructionId::kCngles, InstructionId::kCseqs, InstructionId::kCngls,
      InstructionId::kClts,  InstructionId::kCnges, InstructionId::kCles,
      InstructionId::kCngts,
  };

  SparseMemory memory;
  memory.map_zero(base, 0x40U);
  for (std::uint8_t cond = 0U; cond < 16U; ++cond) {
    memory.put_word(base + static_cast<std::uint32_t>(cond) * 4U,
                    cop1_compare_s(cond, 3U, 5U));  // c.<cond>.s f3, f5
  }

  struct CompareCase final {
    std::uint32_t left;
    std::uint32_t right;
    bool expected[16];
  };
  // f, un, eq, ueq, olt, ult, ole, ule, sf, ngle, seq, ngl, lt, nge, le, ngt
  constexpr CompareCase kCases[] = {
      // (0.0, 0.0): equal, ordered.
      {kPosZero, kPosZero,
       {false, false, true, true, false, false, true, true, false, false,
        true, true, false, false, true, true}},
      // (1.0, 1.0): equal, ordered.
      {kOne, kOne,
       {false, false, true, true, false, false, true, true, false, false,
        true, true, false, false, true, true}},
      // (1.0, 2.0): left < right, ordered.
      {kOne, kTwo,
       {false, false, false, false, true, true, true, true, false, false,
        false, false, true, true, true, true}},
      // (1.0, -2.0): left > right, ordered.
      {kOne, kNegTwo,
       {false, false, false, false, false, false, false, false, false,
        false, false, false, false, false, false, false}},
      // (NaN, 1.0): unordered.
      {kQuietNan, kOne,
       {false, true, false, true, false, true, false, true, false, true,
        false, true, false, true, false, true}},
      // (inf, 1.0): left > right, ordered.
      {kInfinity, kOne,
       {false, false, false, false, false, false, false, false, false,
        false, false, false, false, false, false, false}},
      // (1.0, NaN): unordered.
      {kOne, kQuietNan,
       {false, true, false, true, false, true, false, true, false, true,
        false, true, false, true, false, true}},
      // (1.0, inf): left < right, ordered.
      {kOne, kInfinity,
       {false, false, false, false, true, true, true, true, false, false,
        false, false, true, true, true, true}},
      // (+0.0, -0.0): IEEE-754 IEEE numeric equality of signed zeros. Not a
      // corpus row (fpu.c's testCompare only exercises 0.0f, 0.0f), but a
      // standard-conformance case documented alongside the corpus rows:
      // the bit patterns differ (0x00000000 vs 0x80000000) yet must compare
      // equal, exercising compare_s's explicit zero-magnitude special case.
      {kPosZero, kNegZero,
       {false, false, true, true, false, false, true, true, false, false,
        true, true, false, false, true, true}},
  };

  pcpu::Interpreter interpreter;
  for (const auto& compare_case : kCases) {
    for (std::uint8_t cond = 0U; cond < 16U; ++cond) {
      pcpu::CpuState exec(pcpu::CoreId::Main, base + static_cast<std::uint32_t>(cond) * 4U);
      exec.cop0.status = cu1;
      // Seed every bit outside FCC0 with a nonzero pattern so a stray write
      // to another fcr31 bit is caught.
      constexpr std::uint32_t kSeed = 0x0181f9ffU;  // bit 23 clear in seed
      exec.cop1.fcr31 = kSeed;
      exec.write_fpr(3U, compare_case.left);
      exec.write_fpr(5U, compare_case.right);
      const auto result = interpreter.step(exec, memory);
      check(result.status == pcpu::StepStatus::Retired,
            "C.cond.S faulted on a corpus-represented operand pair");
      const bool got = (exec.cop1.fcr31 & kFcc0) != 0U;
      check(got == compare_case.expected[cond],
            "C.cond.S FCC0 diverged from the transcribed corpus predicate "
            "table");
      check((exec.cop1.fcr31 & ~kFcc0) == (kSeed & ~kFcc0),
            "C.cond.S wrote a fcr31 bit outside FCC0");
      check(interpreter.supports(kPredicateIds[cond]),
            "compare predicate missing from interpreter support table");
    }
  }

  // FCC0 must toggle both ways: a true compare followed by a false compare
  // on the same state must clear the bit it set.
  memory.put_word(base + 0x40U, cop1_compare_s(0x2U, 6U, 7U));  // c.eq.s
  memory.put_word(base + 0x44U, cop1_compare_s(0x0U, 6U, 7U));  // c.f.s
  pcpu::CpuState toggle(pcpu::CoreId::Main, base + 0x40U);
  toggle.cop0.status = cu1;
  toggle.cop1.fcr31 = 0U;
  toggle.write_fpr(6U, kOne);
  toggle.write_fpr(7U, kOne);
  check(interpreter.step(toggle, memory).status == pcpu::StepStatus::Retired &&
            (toggle.cop1.fcr31 & kFcc0) != 0U,
        "C.EQ.S on equal operands did not set FCC0");
  check(interpreter.step(toggle, memory).status == pcpu::StepStatus::Retired &&
            (toggle.cop1.fcr31 & kFcc0) == 0U,
        "C.F.S did not clear a previously-set FCC0");

  // CU1-disabled: CpU entry before any FCC0 write, matching the ABS.S/NEG.S
  // and CFC1/CTC1 idiom (delay-slot EPC/BD/CE preserved, fcr31 untouched).
  memory.put_word(base + 0x48U, cop1_compare_s(0x2U, 8U, 9U));  // c.eq.s
  pcpu::CpuState disabled(pcpu::CoreId::Main, base + 0x48U);
  disabled.cop0.bad_virtual_address = 0x12345678U;
  disabled.cop0.cause = 2U << 28U;
  disabled.cop1.fcr31 = 0x0055aa00U;
  disabled.write_fpr(8U, kOne);
  disabled.write_fpr(9U, kOne);
  disabled.in_delay_slot = true;
  disabled.delay_slot_owner_pc = base + 0x44U;
  check(interpreter.step(disabled, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((disabled.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled.cop0.cause >> 28U) & 3U) == 1U &&
            disabled.cop0.bad_virtual_address == 0x12345678U &&
            disabled.cop0.epc == base + 0x44U &&
            (disabled.cop0.cause & 0x80000000U) != 0U &&
            disabled.cop1.fcr31 == 0x0055aa00U,
        "delay-slot CU1-disabled C.cond.S changed fcr31 or missed CpU "
        "EPC/BD/CE");

  // Shared ME COP1 profile: the compare family executes identically off the
  // Main core, like ABS.S/NEG.S/MOV.S.
  SparseMemory me_memory;
  me_memory.map_zero(base, 4U);
  me_memory.put_word(base, cop1_compare_s(0xCU, 1U, 2U));  // c.lt.s f1, f2
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine, base);
  media_engine.cop0.status = cu1;
  media_engine.cop1.fcr31 = 0U;
  media_engine.write_fpr(1U, kNegInfinity);
  media_engine.write_fpr(2U, kOne);
  check(interpreter.step(media_engine, me_memory).status ==
                pcpu::StepStatus::Retired &&
            (media_engine.cop1.fcr31 & kFcc0) != 0U,
        "shared ME COP1 profile did not execute C.cond.S");

  // End-to-end integration: C.cond.S -> BC1T taken / BC1F not-taken. Each
  // case is compare, branch, delay-slot instruction: three interpreter
  // steps land on the final architected PC, mirroring the two-step
  // branch-then-delay-slot idiom used throughout
  // test_cop1_control_and_branch_family.
  constexpr std::uint32_t integration_base = base + 0x80U;
  memory.map_zero(integration_base, 0x60U);

  // Taken case: C.EQ.S on equal operands sets FCC0, so BC1T takes the
  // branch to branch_pc + 16 after its delay slot executes.
  constexpr std::uint32_t taken_compare_pc = integration_base;
  constexpr std::uint32_t taken_branch_pc = taken_compare_pc + 4U;
  constexpr std::uint32_t taken_delay_pc = taken_branch_pc + 4U;
  constexpr std::uint32_t taken_target_pc = taken_branch_pc + 16U;
  memory.put_word(taken_compare_pc, cop1_compare_s(0x2U, 10U, 11U));  // c.eq.s
  memory.put_word(taken_branch_pc, cop1_branch(0x45010000U, 3));      // bc1t
  memory.put_word(taken_delay_pc, addiu(4U, 0U, 7));
  pcpu::CpuState taken(pcpu::CoreId::Main, taken_compare_pc);
  taken.cop0.status = cu1;
  taken.write_fpr(10U, kOne);
  taken.write_fpr(11U, kOne);
  check(interpreter.step(taken, memory).status == pcpu::StepStatus::Retired &&
            (taken.cop1.fcr31 & kFcc0) != 0U && taken.pc == taken_branch_pc,
        "C.EQ.S did not set FCC0 for the BC1T integration case");
  check(interpreter.step(taken, memory).status == pcpu::StepStatus::Retired &&
            taken.pc == taken_delay_pc && taken.in_delay_slot &&
            taken.next_pc == taken_target_pc,
        "BC1T did not schedule its taken target after FCC0 was set");
  check(interpreter.step(taken, memory).status == pcpu::StepStatus::Retired &&
            taken.read_gpr(4U) == 7U && taken.pc == taken_target_pc,
        "compare->BC1T did not take the branch when FCC0 was set");

  // Not-taken case: C.EQ.S on equal operands sets FCC0, so BC1F does NOT
  // take the branch; the delay slot still executes and control falls
  // through to branch_pc + 8.
  constexpr std::uint32_t not_taken_compare_pc = taken_target_pc + 0x10U;
  constexpr std::uint32_t not_taken_branch_pc = not_taken_compare_pc + 4U;
  constexpr std::uint32_t not_taken_delay_pc = not_taken_branch_pc + 4U;
  constexpr std::uint32_t not_taken_fallthrough_pc = not_taken_branch_pc + 8U;
  memory.put_word(not_taken_compare_pc, cop1_compare_s(0x2U, 12U, 13U));
  memory.put_word(not_taken_branch_pc, cop1_branch(0x45000000U, 3));  // bc1f
  memory.put_word(not_taken_delay_pc, addiu(5U, 0U, 9));
  pcpu::CpuState not_taken(pcpu::CoreId::Main, not_taken_compare_pc);
  not_taken.cop0.status = cu1;
  not_taken.write_fpr(12U, kOne);
  not_taken.write_fpr(13U, kOne);
  check(interpreter.step(not_taken, memory).status ==
                pcpu::StepStatus::Retired &&
            (not_taken.cop1.fcr31 & kFcc0) != 0U &&
            not_taken.pc == not_taken_branch_pc,
        "C.EQ.S did not set FCC0 for the BC1F integration case");
  check(interpreter.step(not_taken, memory).status ==
                pcpu::StepStatus::Retired &&
            not_taken.pc == not_taken_delay_pc && not_taken.in_delay_slot &&
            not_taken.next_pc == not_taken_fallthrough_pc,
        "BC1F did not schedule fallthrough after FCC0 was set");
  check(interpreter.step(not_taken, memory).status ==
                pcpu::StepStatus::Retired &&
            not_taken.read_gpr(5U) == 9U &&
            not_taken.pc == not_taken_fallthrough_pc,
        "compare->BC1F took the branch when FCC0 was set");
}

void test_cop1_scalar_convert_family() {
  // TRUNC.W.S/CEIL.W.S/FLOOR.W.S/CVT.W.S/CVT.S.W are the third promoted
  // scalar-COP1 slice. Every W.S expected value below is transcribed
  // verbatim from refs/pspautotests/tests/cpu/fpu/fpu.expected's
  // testConvert corpus (the `cvt.w.s <value>, <RM>: <n>` /
  // `trunc.w.s`/`floor.w.s`/`ceil.w.s` rows over the 28-value corpus).
  // CVT.S.W is not directly exercised by fpu.c; its expected words are
  // computed by hand from the IEEE-754/MIPS-IV CVT.fmt specification (see
  // fpu_math.hpp's convert_w_to_s) and cross-checked against a standalone
  // build of the same fpu_math.hpp helpers.
  constexpr std::uint32_t base = 0x4800U;
  constexpr std::uint32_t cu1 = 1U << 29U;

  // funct 0x0D/0x0E/0x0F/0x24 in format 16 (S); RM only matters for CVT.W.S.
  constexpr std::uint32_t kFunctTrunc = 0x0DU;
  constexpr std::uint32_t kFunctCeil = 0x0EU;
  constexpr std::uint32_t kFunctFloor = 0x0FU;
  constexpr std::uint32_t kFunctCvtWS = 0x24U;

  constexpr std::uint32_t kHalf = 0x3f000000U;         // 0.5
  constexpr std::uint32_t kOneAndHalf = 0x3fc00000U;    // 1.5
  constexpr std::uint32_t kTwoAndHalf = 0x40200000U;    // 2.5
  constexpr std::uint32_t kThreeAndHalf = 0x40600000U;  // 3.5
  constexpr std::uint32_t kNegHalf = 0xbf000000U;       // -0.5
  constexpr std::uint32_t kNegOneAndHalf = 0xbfc00000U; // -1.5
  constexpr std::uint32_t kNegTwoAndHalf = 0xc0200000U; // -2.5
  constexpr std::uint32_t kNegThreeAndHalf = 0xc0600000U;  // -3.5
  constexpr std::uint32_t kPointOne = 0x3dcccccdU;      // 0.1
  constexpr std::uint32_t kNegPointOne = 0xbdcccccdU;   // -0.1
  constexpr std::uint32_t kInfinity = 0x7f800000U;
  constexpr std::uint32_t kNegInfinity = 0xff800000U;
  constexpr std::uint32_t kQuietNan = 0x7fc00000U;
  constexpr std::uint32_t kNegQuietNan = 0xffc00000U;
  constexpr std::int32_t kIntMax = 2147483647;
  constexpr std::int32_t kIntMin = static_cast<std::int32_t>(0x80000000U);

  struct WsCase final {
    std::uint32_t operand;
    // cvt.w.s under RINT_0/CAST_1/CEIL_2/FLOOR_3 (fcr31 RM bits 0..3), then
    // the fixed-rounding trunc/floor/ceil results.
    std::int32_t cvt_rn;
    std::int32_t cvt_rz;
    std::int32_t cvt_rup;
    std::int32_t cvt_rdown;
    std::int32_t trunc;
    std::int32_t floor;
    std::int32_t ceil;
  };
  // Every row transcribed from fpu.expected lines 1682-1877.
  constexpr WsCase kCases[] = {
      // Ties: RN-even evidence (0.5->0 even, 1.5->2 even, 2.5->2 even,
      // 3.5->4 even; negative ties mirror the same even-magnitude rule).
      {kHalf, 0, 0, 1, 0, 0, 0, 1},
      {kOneAndHalf, 2, 1, 2, 1, 1, 1, 2},
      {kTwoAndHalf, 2, 2, 3, 2, 2, 2, 3},
      {kThreeAndHalf, 4, 3, 4, 3, 3, 3, 4},
      {kNegHalf, 0, 0, 0, -1, 0, -1, 0},
      {kNegOneAndHalf, -2, -1, -1, -2, -1, -2, -1},
      {kNegTwoAndHalf, -2, -2, -2, -3, -2, -3, -2},
      {kNegThreeAndHalf, -4, -3, -3, -4, -3, -4, -3},
      // Non-tie fractions, both signs.
      {kPointOne, 0, 0, 1, 0, 0, 0, 1},
      {kNegPointOne, 0, 0, 0, -1, 0, -1, 0},
      // Saturation: NaN (quiet, either sign) matches +infinity; -infinity
      // saturates to INT_MIN. Every rounding mode and every op agrees.
      {kInfinity, kIntMax, kIntMax, kIntMax, kIntMax, kIntMax, kIntMax, kIntMax},
      {kNegInfinity, kIntMin, kIntMin, kIntMin, kIntMin, kIntMin, kIntMin, kIntMin},
      {kQuietNan, kIntMax, kIntMax, kIntMax, kIntMax, kIntMax, kIntMax, kIntMax},
      {kNegQuietNan, kIntMax, kIntMax, kIntMax, kIntMax, kIntMax, kIntMax, kIntMax},
  };
  // fpu.c's 28-value testConvert corpus tops out at 1000.0f; it has no
  // finite-magnitude row that overflows int32 range (the exponent>=31
  // saturation path in convert_s_to_w is a documented generalization from
  // the infinity/NaN corpus rows, not a directly measured corpus value, so
  // it is intentionally not asserted here as a "corpus" row).

  SparseMemory memory;
  memory.map_zero(base, 0x600U);
  std::uint32_t cursor = base;
  pcpu::Interpreter interpreter;
  for (const auto& convert_case : kCases) {
    // cvt.w.s under each of the four RM encodings, seeded directly into
    // fcr31 bits 1..0 for isolated per-RM sweep coverage (CTC1 to FCR31 is
    // executable now -- see test_cop1_fcr31_write_family for the integration
    // proof that a CTC1-written RM is consumed -- but seeding directly here
    // keeps this sweep independent of that instruction's own gate).
    const std::int32_t cvt_expected[4] = {
        convert_case.cvt_rn, convert_case.cvt_rz, convert_case.cvt_rup,
        convert_case.cvt_rdown};
    for (std::uint32_t rm = 0U; rm < 4U; ++rm) {
      memory.put_word(cursor, cop1_convert_w_s(kFunctCvtWS, 5U, 4U));
      pcpu::CpuState exec(pcpu::CoreId::Main, cursor);
      exec.cop0.status = cu1;
      exec.cop1.fcr31 = rm;  // FCC0 and every other bit clear.
      exec.write_fpr(4U, convert_case.operand);
      const auto result = interpreter.step(exec, memory);
      check(result.status == pcpu::StepStatus::Retired &&
                static_cast<std::int32_t>(exec.read_fpr(5U)) ==
                    cvt_expected[rm] &&
                exec.cop1.fcr31 == rm,
            "CVT.W.S diverged from the transcribed corpus rounding table or "
            "wrote fcr31");
      cursor += 4U;
    }
    // TRUNC.W.S/FLOOR.W.S/CEIL.W.S: fixed rounding, insensitive to a seeded
    // nonzero RM (seed the opposite-looking RM, RUP=2, to prove it is
    // ignored) and to a nonzero FCC0/other fcr31 bits.
    constexpr std::uint32_t kSeededFcr31 = 0x00800002U;  // FCC0 set, RM=RUP.
    struct FixedCase final {
      std::uint32_t function;
      std::int32_t expected;
      const char* label;
    };
    const FixedCase fixed_cases[] = {
        {kFunctTrunc, convert_case.trunc, "TRUNC.W.S"},
        {kFunctFloor, convert_case.floor, "FLOOR.W.S"},
        {kFunctCeil, convert_case.ceil, "CEIL.W.S"},
    };
    for (const auto& fixed_case : fixed_cases) {
      memory.put_word(cursor, cop1_convert_w_s(fixed_case.function, 7U, 6U));
      pcpu::CpuState exec(pcpu::CoreId::Main, cursor);
      exec.cop0.status = cu1;
      exec.cop1.fcr31 = kSeededFcr31;
      exec.write_fpr(6U, convert_case.operand);
      const auto result = interpreter.step(exec, memory);
      check(result.status == pcpu::StepStatus::Retired &&
                static_cast<std::int32_t>(exec.read_fpr(7U)) ==
                    fixed_case.expected &&
                exec.cop1.fcr31 == kSeededFcr31,
            std::string(fixed_case.label) +
                " diverged from its fixed-rounding corpus row or was "
                "perturbed by a seeded RM/fcr31 bit");
      cursor += 4U;
    }
  }

  // CVT.S.W: int32 -> single, RM-aware per the MIPS IV CVT.fmt
  // specification (fpu_math.hpp's convert_w_to_s). Expected words computed
  // by hand from IEEE-754: zero and small exact integers need no rounding;
  // INT_MAX/INT_MIN and 0x02000003 exercise the mantissa-overflow and
  // round-to-nearest-even paths beyond the 24-bit exact range.
  struct SwCase final {
    std::uint32_t operand;
    std::uint32_t expected;
    const char* label;
  };
  constexpr SwCase kSwCases[] = {
      {0x00000000U, 0x00000000U, "0"},
      {0x00000001U, 0x3f800000U, "1"},
      {0xffffffffU, 0xbf800000U, "-1"},
      {0x00000005U, 0x40a00000U, "5"},
      {0xfffffffbU, 0xc0a00000U, "-5"},
      {0x7fffffffU, 0x4f000000U, "INT_MAX (rounds up to 2147483648.0)"},
      {0x80000000U, 0xcf000000U, "INT_MIN (exact, -2147483648.0)"},
      {0x02000003U, 0x4c000001U, "0x02000003 RN-even beyond 2^24"},
  };
  for (const auto& sw_case : kSwCases) {
    memory.put_word(cursor, cop1_cvt_s_w(9U, 8U));
    pcpu::CpuState exec(pcpu::CoreId::Main, cursor);
    exec.cop0.status = cu1;
    exec.cop1.fcr31 = 0U;  // RN, the corpus-implied default rounding mode.
    exec.write_fpr(8U, sw_case.operand);
    const auto result = interpreter.step(exec, memory);
    check(result.status == pcpu::StepStatus::Retired &&
              exec.read_fpr(9U) == sw_case.expected && exec.cop1.fcr31 == 0U,
          std::string("CVT.S.W(") + sw_case.label +
              ") diverged from its hand-computed IEEE-754 word or wrote "
              "fcr31");
    cursor += 4U;
  }

  // CU1-disabled: CpU entry before any transfer/effect, matching the
  // ABS.S/NEG.S/C.cond.S idiom, exercised once per row of the five-op
  // family.
  struct DisabledCase final {
    std::uint32_t word;
    const char* label;
  };
  const DisabledCase disabled_cases[] = {
      {cop1_convert_w_s(kFunctTrunc, 11U, 10U), "TRUNC.W.S"},
      {cop1_convert_w_s(kFunctCeil, 11U, 10U), "CEIL.W.S"},
      {cop1_convert_w_s(kFunctFloor, 11U, 10U), "FLOOR.W.S"},
      {cop1_convert_w_s(kFunctCvtWS, 11U, 10U), "CVT.W.S"},
      {cop1_cvt_s_w(11U, 10U), "CVT.S.W"},
  };
  for (const auto& disabled_case : disabled_cases) {
    memory.put_word(cursor, disabled_case.word);
    pcpu::CpuState disabled(pcpu::CoreId::Main, cursor);
    disabled.cop0.bad_virtual_address = 0x12345678U;
    disabled.cop0.cause = 2U << 28U;
    disabled.cop1.fcr31 = 0x0055aa00U;
    disabled.write_fpr(10U, 0x11223344U);
    disabled.write_fpr(11U, 0x55667788U);
    disabled.in_delay_slot = true;
    disabled.delay_slot_owner_pc = cursor - 4U;
    check(interpreter.step(disabled, memory).status ==
                  pcpu::StepStatus::ExceptionEntered &&
              ((disabled.cop0.cause >> 2U) & 0x1fU) == 11U &&
              ((disabled.cop0.cause >> 28U) & 3U) == 1U &&
              disabled.cop0.bad_virtual_address == 0x12345678U &&
              disabled.cop0.epc == cursor - 4U &&
              (disabled.cop0.cause & 0x80000000U) != 0U &&
              disabled.cop1.fcr31 == 0x0055aa00U &&
              disabled.read_fpr(10U) == 0x11223344U &&
              disabled.read_fpr(11U) == 0x55667788U,
          std::string("delay-slot CU1-disabled ") + disabled_case.label +
              " changed state or missed CpU EPC/BD/CE");
    cursor += 4U;
  }

  // Shared ME COP1 profile: the convert family executes identically off the
  // Main core, like ABS.S/NEG.S/C.cond.S.
  SparseMemory me_memory;
  me_memory.map_zero(base, 0x20U);
  me_memory.put_word(base, cop1_convert_w_s(kFunctTrunc, 13U, 12U));
  me_memory.put_word(base + 4U, cop1_cvt_s_w(15U, 14U));
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine, base);
  media_engine.cop0.status = cu1;
  media_engine.cop1.fcr31 = 0U;
  media_engine.write_fpr(12U, kOneAndHalf);
  media_engine.write_fpr(14U, 5U);
  check(interpreter.step(media_engine, me_memory).status ==
                pcpu::StepStatus::Retired &&
            static_cast<std::int32_t>(media_engine.read_fpr(13U)) == 1 &&
            interpreter.step(media_engine, me_memory).status ==
                pcpu::StepStatus::Retired &&
            media_engine.read_fpr(15U) == 0x40a00000U,
        "shared ME COP1 profile did not execute the W.S/S.W convert family");

  check(interpreter.supports(psprecomp::allegrex::InstructionId::kTruncws) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCeilws) &&
            interpreter.supports(
                psprecomp::allegrex::InstructionId::kFloorws) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCvtws) &&
            interpreter.supports(psprecomp::allegrex::InstructionId::kCvtsw),
        "convert family missing from interpreter support table");
}

void test_cop1_scalar_arith_family() {
  // ADD.S/SUB.S/MUL.S/DIV.S/SQRT.S are the fourth and final promoted
  // scalar-COP1 slice (cop1_arith_v1). Every non-gated expected word below
  // was cross-checked two ways before being transcribed here: (1) an
  // offline standalone harness (fpu_math.hpp compiled outside the tree)
  // diffed all 1,626 rows of refs/pspautotests/tests/cpu/fpu/fpu.expected's
  // add.s/sub.s/mul.s/div.s/sqrt.s/rounding-mode/flush-to-zero sections
  // byte-for-byte against the corpus's own printf("%f", ...) rendering --
  // 1,626 compared, 0 mismatches, 0 gate mismatches, 0 unexpected overflows;
  // (2) the exact hex words below were re-extracted from that same
  // fpu_math.hpp build for the specific operand pairs used here, so the
  // constants are the corpus-proven bit patterns, not a hand-rounded decimal
  // literal (which can legitimately differ in the last bit, e.g. 1.0/1.4
  // renders as "-0.714286" either way but is NOT bit-identical to the
  // nearest float literal spelled "-0.714286f").
  using psprecomp::allegrex::InstructionId;
  constexpr std::uint32_t base = 0x4600U;
  constexpr std::uint32_t cu1 = 1U << 29U;
  // FCC0 set, RM=RN (RM must stay RN here: the corpus rows below were
  // generated under fpu.c's default reset rounding mode, and several rows
  // are rounding-sensitive, e.g. DIV.S(1.0, -1.4) and the ADD.S rounded
  // row). The dedicated RM-sensitivity block below seeds every RM value
  // explicitly.
  constexpr std::uint32_t kSeededFcr31 = 0x00800000U;

  constexpr std::uint32_t kOne = 0x3f800000U;
  constexpr std::uint32_t kNegOne = 0xbf800000U;
  constexpr std::uint32_t kOneAndHalf = 0x3fc00000U;
  constexpr std::uint32_t kNegOneAndHalf = 0xbfc00000U;
  constexpr std::uint32_t kTwo = 0x40000000U;
  constexpr std::uint32_t kZero = 0x00000000U;
  constexpr std::uint32_t kNegZero = 0x80000000U;
  constexpr std::uint32_t kNegFourteenTenths = 0xbfb33333U;  // -1.4
  constexpr std::uint32_t kTwentyThousandPointSixish = 0x469c4133U;  // 20000.599609
  constexpr std::uint32_t kFour = 0x40800000U;
  constexpr std::uint32_t kTwentyMillion = 0x4b989680U;  // 20000000.0
  constexpr std::uint32_t kInfinity = 0x7f800000U;
  constexpr std::uint32_t kNegInfinity = 0xff800000U;
  constexpr std::uint32_t kQuietNan = 0x7fc00001U;
  constexpr std::uint32_t kSignalingNan = 0x7f800001U;
  constexpr std::uint32_t kFltMax = 0x7f7fffffU;

  SparseMemory memory;
  memory.map_zero(base, 0x400U);
  std::uint32_t cursor = base;
  pcpu::Interpreter interpreter;

  // --- Representative corpus rows (transcribed from fpu.expected's
  // add.s/sub.s/mul.s/div.s/sqrt.s sections) ---
  struct BinaryCase final {
    std::uint32_t function;
    std::uint32_t left;   // FS operand (fpu.c's first printed value).
    std::uint32_t right;  // FT operand (fpu.c's second printed value).
    std::uint32_t expected;
    const char* label;
  };
  constexpr std::uint32_t kAdd = 0x00U, kSub = 0x01U, kMul = 0x02U, kDiv = 0x03U;
  constexpr BinaryCase kBinaryCases[] = {
      // add.s: fpu.expected 1.000000, 1.500000 => 2.500000.
      {kAdd, kOne, kOneAndHalf, 0x40200000U, "ADD.S(1.0, 1.5)"},
      // add.s: 1.000000, -1.000000 => 0.000000 (IEEE signed-zero rule: +0
      // under the default RN, not -0 -- x + -x cancels to +0).
      {kAdd, kOne, kNegOne, kZero, "ADD.S(1.0, -1.0) signed-zero cancellation"},
      // add.s: 1.000000, 20000.599609 => 20001.599609 (rounded sum).
      {kAdd, kOne, kTwentyThousandPointSixish, 0x469c4333U,
       "ADD.S(1.0, 20000.599609) rounded"},
      // add.s: 1.000000, inf => inf / 1.000000, -inf => -inf (one-sided
      // infinity executes and is corpus-covered).
      {kAdd, kOne, kInfinity, kInfinity, "ADD.S(1.0, inf)"},
      {kAdd, kOne, kNegInfinity, kNegInfinity, "ADD.S(1.0, -inf)"},
      // sub.s == add.s(a, neg(b)): -1.0 - (-1.0) = 0.0; 1.5 - (-1.5) = 3.0.
      {kSub, kNegOne, kNegOne, kZero, "SUB.S(-1.0, -1.0)"},
      {kSub, kOneAndHalf, kNegOneAndHalf, 0x40400000U, "SUB.S(1.5, -1.5) = 3.0"},
      // mul.s: 0.000000, -1.000000 => -0.000000 (sign-of-product rule for a
      // zero operand).
      {kMul, kZero, kNegOne, kNegZero, "MUL.S(0.0, -1.0) signed zero"},
      // mul.s: 1.500000, 1.500000 => 2.250000.
      {kMul, kOneAndHalf, kOneAndHalf, 0x40100000U, "MUL.S(1.5, 1.5) = 2.25"},
      // mul.s: -1.000000, inf => -inf (one-sided infinity executes).
      {kMul, kNegOne, kInfinity, kNegInfinity, "MUL.S(-1.0, inf)"},
      // mul.s renormalization across the smallest-normal power-of-two
      // boundary: a normal at exponent -126 (field 1) with an all-ones-after
      // rounding mantissa must carry into 2^-125, not mis-encode as a signed
      // zero. Not corpus-reachable (fpu.c's magnitudes never approach the
      // subnormal boundary); pinned from IEEE-754 spec transcription after a
      // review probe found the round-up renormalization skipped at -126.
      {kMul, 0x00fffffeU, 0x3f800001U, 0x01000000U,
       "MUL.S 2^-126 all-ones renorm = 2^-125"},
      // div.s: 1.000000, 2.000000 => 0.500000 (asymmetric: verifies
      // dividend/divisor direction, not the reciprocal 2.0).
      {kDiv, kOne, kTwo, 0x3f000000U, "DIV.S(1.0, 2.0) = 0.5"},
      // div.s: 1.000000, -1.400000 => -0.714286 (repeating-decimal rounding).
      {kDiv, kOne, kNegFourteenTenths, 0xbf36db6eU, "DIV.S(1.0, -1.4) rounded"},
      // div.s: 1.000000, inf => 0.000000 (x/inf executes, corpus-covered).
      {kDiv, kOne, kInfinity, kZero, "DIV.S(1.0, inf)"},
      // div.s: 0.000000, -inf => -0.000000.
      {kDiv, kZero, kNegInfinity, kNegZero, "DIV.S(0.0, -inf)"},
  };
  for (const auto& binary_case : kBinaryCases) {
    memory.put_word(cursor, cop1_arith_s(binary_case.function, 3U, 1U, 2U));
    pcpu::CpuState exec(pcpu::CoreId::Main, cursor);
    exec.cop0.status = cu1;
    exec.cop1.fcr31 = kSeededFcr31;
    exec.write_fpr(1U, binary_case.left);
    exec.write_fpr(2U, binary_case.right);
    const auto result = interpreter.step(exec, memory);
    check(result.status == pcpu::StepStatus::Retired &&
              exec.read_fpr(3U) == binary_case.expected &&
              exec.cop1.fcr31 == kSeededFcr31,
          std::string(binary_case.label) +
              " diverged from the transcribed corpus row or wrote fcr31");
    cursor += 4U;
  }

  struct UnaryCase final {
    std::uint32_t operand;
    std::uint32_t expected;
    const char* label;
  };
  constexpr std::uint32_t kSqrt = 0x04U;
  constexpr UnaryCase kSqrtCases[] = {
      // sqrt.s: 4.000000 => 2.000000 (exact).
      {kFour, kTwo, "SQRT.S(4.0) = 2.0"},
      // sqrt.s: 20000000.000000 => 4472.135742 (irrational, rounded).
      {kTwentyMillion, 0x458bc116U, "SQRT.S(20000000.0) rounded"},
      // sqrt.s: inf => inf (NOT gated -- only a1 <= 0 is skipped).
      {kInfinity, kInfinity, "SQRT.S(inf)"},
  };
  for (const auto& sqrt_case : kSqrtCases) {
    memory.put_word(cursor, cop1_convert_w_s(kSqrt, 5U, 4U));
    pcpu::CpuState exec(pcpu::CoreId::Main, cursor);
    exec.cop0.status = cu1;
    exec.cop1.fcr31 = kSeededFcr31;
    exec.write_fpr(4U, sqrt_case.operand);
    const auto result = interpreter.step(exec, memory);
    check(result.status == pcpu::StepStatus::Retired &&
              exec.read_fpr(5U) == sqrt_case.expected &&
              exec.cop1.fcr31 == kSeededFcr31,
          std::string(sqrt_case.label) +
              " diverged from the transcribed corpus row or wrote fcr31");
    cursor += 4U;
  }

  // --- RM sensitivity for MUL.S (fpu.c's testRoundingMul; the only op the
  // corpus directly proves is RM-sensitive). Applying the same fcr31 bits
  // 1..0 mechanism to ADD/SUB/DIV/SQRT is a single-mechanism judgment call
  // documented on the interpreter's case, not corpus-measured for those
  // four. ---
  constexpr std::uint32_t kMulA1 = 0x3e97d668U;  // 0.2965576648712158203125
  constexpr std::uint32_t kMulA2 = 0x42780000U;  // 62.0
  struct RmCase final {
    std::uint32_t rm;
    std::uint32_t expected;
    const char* label;
  };
  constexpr RmCase kRmCases[] = {
      {0U, 0x419317b5U, "RINT_0 (RN-even) = 18.386576"},
      {1U, 0x419317b4U, "CAST_1 (RZ) = 18.386574"},
      {2U, 0x419317b5U, "CEIL_2 (RUP) = 18.386576"},
      {3U, 0x419317b4U, "FLOOR_3 (RDOWN) = 18.386574"},
  };
  for (const auto& rm_case : kRmCases) {
    memory.put_word(cursor, cop1_arith_s(kMul, 8U, 6U, 7U));
    pcpu::CpuState exec(pcpu::CoreId::Main, cursor);
    exec.cop0.status = cu1;
    exec.cop1.fcr31 = rm_case.rm;
    exec.write_fpr(6U, kMulA1);
    exec.write_fpr(7U, kMulA2);
    const auto result = interpreter.step(exec, memory);
    check(result.status == pcpu::StepStatus::Retired &&
              exec.read_fpr(8U) == rm_case.expected &&
              exec.cop1.fcr31 == rm_case.rm,
          std::string("MUL.S rounding-mode row ") + rm_case.label +
              " diverged from testRoundingMul's corpus row");
    cursor += 4U;
  }

  // --- Sticky-bit decisiveness: ADD.S(1.0, 2^-30). The addend aligns 30
  // bits right of the sum's GRS window, so it survives ONLY as the folded
  // sticky bit; under round-toward-+infinity a nonzero sticky must grow the
  // result by one ulp (0x3f800001), and under round-to-nearest it must not
  // (0x3f800000). IEEE-754 spec transcription (the uniform-RM judgment call
  // documented on the interpreter case), pinned so a sticky-fold defect in
  // shift_right_sticky cannot pass silently. ---
  {
    constexpr std::uint32_t kTwoPowMinus30 = 0x30800000U;
    struct StickyCase final {
      std::uint32_t rm;
      std::uint32_t expected;
      const char* label;
    };
    constexpr StickyCase kStickyCases[] = {
        {2U, 0x3f800001U, "RUP grows by the sticky ulp"},
        {0U, 0x3f800000U, "RN leaves the sticky below half"},
    };
    for (const auto& sticky_case : kStickyCases) {
      memory.put_word(cursor, cop1_arith_s(kAdd, 26U, 24U, 25U));
      pcpu::CpuState exec(pcpu::CoreId::Main, cursor);
      exec.cop0.status = cu1;
      exec.cop1.fcr31 = sticky_case.rm;
      exec.write_fpr(24U, kOne);
      exec.write_fpr(25U, kTwoPowMinus30);
      const auto result = interpreter.step(exec, memory);
      check(result.status == pcpu::StepStatus::Retired &&
                exec.read_fpr(26U) == sticky_case.expected &&
                exec.cop1.fcr31 == sticky_case.rm,
            std::string("ADD.S sticky-decisive row (") + sticky_case.label +
                ") diverged");
      cursor += 4U;
    }
  }

  // --- Flush-to-zero (FCR31.FS, bit 24): mul.s 1.1754944e-38 * 0.5. ---
  constexpr std::uint32_t kSmall = 0x00800000U;  // 1.1754944e-38
  constexpr std::uint32_t kHalf = 0x3f000000U;
  {
    // FS=0: subnormal result produced exactly (fpu.expected: => 5.87747e-39).
    memory.put_word(cursor, cop1_arith_s(kMul, 10U, 9U, 20U));
    pcpu::CpuState exec(pcpu::CoreId::Main, cursor);
    exec.cop0.status = cu1;
    exec.cop1.fcr31 = 0U;
    exec.write_fpr(9U, kSmall);
    exec.write_fpr(20U, kHalf);
    const auto result = interpreter.step(exec, memory);
    check(result.status == pcpu::StepStatus::Retired &&
              exec.read_fpr(10U) == 0x00400000U && exec.cop1.fcr31 == 0U,
          "MUL.S flush-to-zero FS=0 diverged from the corpus subnormal row");
    cursor += 4U;
  }
  {
    // FS=1: the identical subnormal result flushes to a signed zero
    // (fpu.expected: => 0).
    memory.put_word(cursor, cop1_arith_s(kMul, 12U, 11U, 21U));
    pcpu::CpuState exec(pcpu::CoreId::Main, cursor);
    exec.cop0.status = cu1;
    exec.cop1.fcr31 = 1U << 24U;  // FS.
    exec.write_fpr(11U, kSmall);
    exec.write_fpr(21U, kHalf);
    const auto result = interpreter.step(exec, memory);
    check(result.status == pcpu::StepStatus::Retired &&
              exec.read_fpr(12U) == kZero && exec.cop1.fcr31 == (1U << 24U),
          "MUL.S flush-to-zero FS=1 diverged from the corpus flushed row");
    cursor += 4U;
  }

  // --- Gate predicates: every corpus-unrepresented operand class faults
  // UnimplementedInstruction with no state advance, matching the
  // ABS.S/NEG.S/convert idiom. ---
  struct GateCase final {
    std::uint32_t word;
    std::uint32_t fs_value;
    std::uint32_t ft_value;  // ignored for unary (SQRT.S).
    const char* label;
  };
  const GateCase gate_cases[] = {
      // NaN operands, every op, quiet and signaling.
      {cop1_arith_s(kAdd, 15U, 13U, 14U), kQuietNan, kOne, "ADD.S quiet-NaN"},
      {cop1_arith_s(kAdd, 15U, 13U, 14U), kSignalingNan, kOne, "ADD.S signaling-NaN"},
      {cop1_arith_s(kSub, 15U, 13U, 14U), kQuietNan, kOne, "SUB.S quiet-NaN"},
      {cop1_arith_s(kSub, 15U, 13U, 14U), kSignalingNan, kOne, "SUB.S signaling-NaN"},
      {cop1_arith_s(kMul, 15U, 13U, 14U), kQuietNan, kOne, "MUL.S quiet-NaN"},
      {cop1_arith_s(kMul, 15U, 13U, 14U), kSignalingNan, kOne, "MUL.S signaling-NaN"},
      {cop1_arith_s(kDiv, 15U, 13U, 14U), kQuietNan, kOne, "DIV.S quiet-NaN"},
      {cop1_arith_s(kDiv, 15U, 13U, 14U), kSignalingNan, kOne, "DIV.S signaling-NaN"},
      {cop1_convert_w_s(kSqrt, 15U, 13U), kQuietNan, 0U, "SQRT.S quiet-NaN"},
      {cop1_convert_w_s(kSqrt, 15U, 13U), kSignalingNan, 0U, "SQRT.S signaling-NaN"},
      // ADD.S/SUB.S: both-infinite, regardless of sign combination (fpu.c's
      // areOperandsOkay tests isinf(a1)&&isinf(a2) identically for add/sub).
      {cop1_arith_s(kAdd, 15U, 13U, 14U), kInfinity, kInfinity, "ADD.S(inf, inf)"},
      {cop1_arith_s(kAdd, 15U, 13U, 14U), kInfinity, kNegInfinity, "ADD.S(inf, -inf)"},
      {cop1_arith_s(kSub, 15U, 13U, 14U), kInfinity, kInfinity, "SUB.S(inf, inf)"},
      {cop1_arith_s(kSub, 15U, 13U, 14U), kInfinity, kNegInfinity, "SUB.S(inf, -inf)"},
      // MUL.S: 0 * inf either order.
      {cop1_arith_s(kMul, 15U, 13U, 14U), kZero, kInfinity, "MUL.S(0.0, inf)"},
      {cop1_arith_s(kMul, 15U, 13U, 14U), kInfinity, kZero, "MUL.S(inf, 0.0)"},
      // DIV.S: divisor zero (either dividend sign), and inf/inf.
      {cop1_arith_s(kDiv, 15U, 13U, 14U), kOne, kZero, "DIV.S(1.0, 0.0)"},
      {cop1_arith_s(kDiv, 15U, 13U, 14U), kZero, kZero, "DIV.S(0.0, 0.0)"},
      {cop1_arith_s(kDiv, 15U, 13U, 14U), kInfinity, kInfinity, "DIV.S(inf, inf)"},
      // SQRT.S: negative, +0.0, -0.0 (a1 <= 0 in fpu.c's isOperandOkay).
      {cop1_convert_w_s(kSqrt, 15U, 13U), kNegOne, 0U, "SQRT.S(-1.0)"},
      {cop1_convert_w_s(kSqrt, 15U, 13U), kZero, 0U, "SQRT.S(+0.0)"},
      {cop1_convert_w_s(kSqrt, 15U, 13U), kNegZero, 0U, "SQRT.S(-0.0)"},
  };
  for (const auto& gate_case : gate_cases) {
    memory.put_word(cursor, gate_case.word);
    pcpu::CpuState exec(pcpu::CoreId::Main, cursor);
    exec.cop0.status = cu1;
    exec.cop1.fcr31 = kSeededFcr31;
    exec.write_fpr(13U, gate_case.fs_value);
    exec.write_fpr(14U, gate_case.ft_value);
    exec.write_fpr(15U, 0xdeadbeefU);
    const auto result = interpreter.step(exec, memory);
    check(result.status == pcpu::StepStatus::Faulted &&
              exec.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
              exec.pc == cursor && exec.read_fpr(13U) == gate_case.fs_value &&
              exec.read_fpr(14U) == gate_case.ft_value &&
              exec.read_fpr(15U) == 0xdeadbeefU &&
              exec.cop1.fcr31 == kSeededFcr31 && exec.retired_cycles == 0U,
          std::string(gate_case.label) +
              " executed instead of failing closed on a corpus-unrepresented "
              "operand class");
    cursor += 4U;
  }

  // --- Overflow: the locked corpus's largest operand magnitude (2e7) never
  // drives an overflow-producing result; both classes fault
  // UnimplementedInstruction rather than fabricate an unrepresented result
  // encoding (HW-FPU-003). ---
  {
    memory.put_word(cursor, cop1_arith_s(kMul, 18U, 16U, 17U));
    pcpu::CpuState exec(pcpu::CoreId::Main, cursor);
    exec.cop0.status = cu1;
    exec.cop1.fcr31 = kSeededFcr31;
    exec.write_fpr(16U, kFltMax);
    exec.write_fpr(17U, kTwo);
    exec.write_fpr(18U, 0xdeadbeefU);
    const auto result = interpreter.step(exec, memory);
    check(result.status == pcpu::StepStatus::Faulted &&
              exec.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
              exec.pc == cursor && exec.read_fpr(18U) == 0xdeadbeefU &&
              exec.cop1.fcr31 == kSeededFcr31 && exec.retired_cycles == 0U,
          "MUL.S(FLT_MAX, 2.0) executed instead of failing closed on overflow");
    cursor += 4U;
  }
  {
    memory.put_word(cursor, cop1_arith_s(kAdd, 18U, 16U, 17U));
    pcpu::CpuState exec(pcpu::CoreId::Main, cursor);
    exec.cop0.status = cu1;
    exec.cop1.fcr31 = kSeededFcr31;
    exec.write_fpr(16U, kFltMax);
    exec.write_fpr(17U, kFltMax);
    exec.write_fpr(18U, 0xdeadbeefU);
    const auto result = interpreter.step(exec, memory);
    check(result.status == pcpu::StepStatus::Faulted &&
              exec.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
              exec.pc == cursor && exec.read_fpr(18U) == 0xdeadbeefU &&
              exec.cop1.fcr31 == kSeededFcr31 && exec.retired_cycles == 0U,
          "ADD.S(FLT_MAX, FLT_MAX) executed instead of failing closed on "
          "overflow");
    cursor += 4U;
  }

  // --- CU1-disabled: CpU entry before any transfer/effect, one per op. ---
  struct DisabledCase final {
    std::uint32_t word;
    const char* label;
  };
  const DisabledCase disabled_cases[] = {
      {cop1_arith_s(kAdd, 21U, 19U, 20U), "ADD.S"},
      {cop1_arith_s(kSub, 21U, 19U, 20U), "SUB.S"},
      {cop1_arith_s(kMul, 21U, 19U, 20U), "MUL.S"},
      {cop1_arith_s(kDiv, 21U, 19U, 20U), "DIV.S"},
      {cop1_convert_w_s(kSqrt, 21U, 19U), "SQRT.S"},
  };
  for (const auto& disabled_case : disabled_cases) {
    memory.put_word(cursor, disabled_case.word);
    pcpu::CpuState disabled(pcpu::CoreId::Main, cursor);
    disabled.cop0.bad_virtual_address = 0x12345678U;
    disabled.cop0.cause = 2U << 28U;
    disabled.cop1.fcr31 = 0x0055aa00U;
    disabled.write_fpr(19U, 0x11223344U);
    disabled.write_fpr(20U, 0x55667788U);
    disabled.write_fpr(21U, 0x99aabbccU);
    disabled.in_delay_slot = true;
    disabled.delay_slot_owner_pc = cursor - 4U;
    check(interpreter.step(disabled, memory).status ==
                  pcpu::StepStatus::ExceptionEntered &&
              ((disabled.cop0.cause >> 2U) & 0x1fU) == 11U &&
              ((disabled.cop0.cause >> 28U) & 3U) == 1U &&
              disabled.cop0.bad_virtual_address == 0x12345678U &&
              disabled.cop0.epc == cursor - 4U &&
              (disabled.cop0.cause & 0x80000000U) != 0U &&
              disabled.cop1.fcr31 == 0x0055aa00U &&
              disabled.read_fpr(19U) == 0x11223344U &&
              disabled.read_fpr(20U) == 0x55667788U &&
              disabled.read_fpr(21U) == 0x99aabbccU,
          std::string("delay-slot CU1-disabled ") + disabled_case.label +
              " changed state or missed CpU EPC/BD/CE");
    cursor += 4U;
  }

  // --- Shared ME COP1 profile. ---
  SparseMemory me_memory;
  me_memory.map_zero(base, 0x10U);
  me_memory.put_word(base, cop1_arith_s(kAdd, 2U, 0U, 1U));
  me_memory.put_word(base + 4U, cop1_convert_w_s(kSqrt, 4U, 3U));
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine, base);
  media_engine.cop0.status = cu1;
  media_engine.cop1.fcr31 = 0U;
  media_engine.write_fpr(0U, kOne);
  media_engine.write_fpr(1U, kOneAndHalf);
  media_engine.write_fpr(3U, kFour);
  check(interpreter.step(media_engine, me_memory).status ==
                pcpu::StepStatus::Retired &&
            media_engine.read_fpr(2U) == 0x40200000U &&
            interpreter.step(media_engine, me_memory).status ==
                pcpu::StepStatus::Retired &&
            media_engine.read_fpr(4U) == kTwo,
        "shared ME COP1 profile did not execute the arithmetic family");

  check(interpreter.supports(InstructionId::kAdds) &&
            interpreter.supports(InstructionId::kSubs) &&
            interpreter.supports(InstructionId::kMuls) &&
            interpreter.supports(InstructionId::kDivs) &&
            interpreter.supports(InstructionId::kSqrts),
        "arithmetic family missing from interpreter support table");
}

void test_cop1_control_transport_profile() {
  constexpr std::uint32_t base = 0x4900U;
  constexpr std::uint32_t cu1 = 1U << 29U;
  const pcpu::Interpreter transport(pcpu::ScalarCop1Profile::ControlTransport);
  const pcpu::Interpreter legacy;
  check(transport.scalar_cop1_profile() == pcpu::ScalarCop1Profile::ControlTransport &&
            legacy.scalar_cop1_profile() == pcpu::ScalarCop1Profile::CorpusPartial,
        "scalar COP1 profile construction");
  bool invalid_rejected = false;
  try { const pcpu::Interpreter invalid(static_cast<pcpu::ScalarCop1Profile>(255)); }
  catch (const std::invalid_argument&) { invalid_rejected = true; }
  check(invalid_rejected, "unknown scalar COP1 profile accepted");
  SparseMemory memory;
  memory.map_zero(base, 0x40U);
  memory.put_word(base, UINT32_C(0x44daf800));  // actual firmware: ctc1 k0,$31
  memory.put_word(base + 4U, cop1_control(false, 8U, 31U));
  memory.put_word(base + 8U, UINT32_C(0x00000000));
  for (const auto value : {0U, 0xe00U, 0xf80U, 0x1800fffU, 0xfe000003U}) {
    pcpu::CpuState s(pcpu::CoreId::Main, base);
    s.cop0.status = cu1 | 2U;  // reached firmware is in EXL
    s.pending_exception = true;
    s.write_gpr(26U, value);
    s.cop1.fcr31 = 0x1f07cU;
    check(transport.step(s, memory).status == pcpu::StepStatus::Retired &&
              s.cop1.fcr31 == (value & 0x0181ffffU) && s.pc == base + 4U &&
              s.pending_exception && s.read_gpr(26U) == value,
          "cause-clear FCR31 restore did not apply full corpus mask");
    check(transport.step(s, memory).status == pcpu::StepStatus::Retired &&
              s.read_gpr(8U) == (value & 0x0181ffffU), "FCR31 transport readback");
    check(transport.step(s, memory).status == pcpu::StepStatus::Retired,
          "armed control transport prohibited integer continuation");
  }
  for (const auto value : {0x1000U, 0x20000U, 0x10800U, 0x3ffffU}) {
    pcpu::CpuState s(pcpu::CoreId::Main, base);
    s.cop0.status = cu1;
    s.write_gpr(26U, value);
    s.cop1.fcr31 = 0xe00U;
    const auto before = s;
    check(transport.step(s, memory).status == pcpu::StepStatus::Faulted,
          "unsupported immediate cause/E write admitted");
    auto expected = before; expected.fault = s.fault; expected.runnable = false;
    check(pcpu::same_cpu_state(s, expected), "cause/E rejection had pre-fault effects");
  }
  // Every currently executable scalar computation is excluded, independently
  // of operand choice and of whether enables happen to be clear at this step.
  std::vector<std::uint32_t> computations{
      0x46000005U, 0x46000007U, 0x4600000dU, 0x4600000eU,
      0x4600000fU, 0x46000024U, 0x46800020U,
      0x46000000U, 0x46000001U, 0x46000002U, 0x46000003U, 0x46000004U};
  for (std::uint32_t predicate = 0; predicate < 16U; ++predicate)
    computations.push_back(0x46000030U + predicate);
  check(computations.size() == 28U, "scalar computation exclusion inventory");
  for (const auto word : computations) {
    memory.put_word(base, word);
    for (const auto control : {0U, 0xe00U}) {
      pcpu::CpuState s(pcpu::CoreId::Main, base);
      s.cop0.status = cu1;
      s.cop1.fcr31 = control;
      s.write_fpr(0U, 0x3f800000U);
      const auto before = s;
      check(transport.step(s, memory).status == pcpu::StepStatus::Faulted &&
                s.fault.message.find("outside the control-transport profile") != std::string::npos,
            "control-transport admitted scalar computation");
      auto expected = before; expected.fault = s.fault; expected.runnable = false;
      check(pcpu::same_cpu_state(s, expected), "computation rejection changed guest state");
    }
    pcpu::CpuState unusable(pcpu::CoreId::Main, base);
    check(transport.step(unusable, memory).status == pcpu::StepStatus::ExceptionEntered &&
              ((unusable.cop0.cause >> 2U) & 31U) == 11U,
          "transport computation rejection preceded CU1 exception");
  }
  memory.put_word(base, UINT32_C(0x44daf800));
  pcpu::CpuState old(pcpu::CoreId::Main, base);
  old.cop0.status = cu1; old.write_gpr(26U, 0xe00U);
  check(legacy.step(old, memory).status == pcpu::StepStatus::Faulted &&
            old.cop1.fcr31 == 0U, "legacy enable rejection changed");
}

void test_cop1_fcr31_write_family() {
  // CTC1-to-FCR31 is the fifth promoted scalar-COP1 slice and a PARTIAL
  // admission: the corpus-proven write mask (fpu_math.hpp's
  // kFcr31ProvenWritableMask, transcribed from
  // refs/pspautotests/tests/cpu/fpu/fcr.expected's updatefcr31 read-back
  // sequence) always executes, but a write that would leave any
  // exception-ENABLE bit (bits 11..7) nonzero fails closed instead, because
  // fcr.c never arms an enable and then triggers the corresponding
  // floating-point exception -- the write-before-FPE path stays
  // corpus-unrepresented (HW-FPU-001).
  constexpr std::uint32_t base = 0x4a00U;
  constexpr std::uint32_t cu1 = 1U << 29U;
  pcpu::Interpreter interpreter;

  // --- 1. Every non-enable corpus update row, transcribed verbatim from
  // fcr.expected: (written value, expected read-back). Each row starts from
  // a fresh CpuState, matching fcr.c's updatefcr31() being a full-register
  // CTC1 write rather than a read-modify-write from software's perspective.
  {
    SparseMemory memory;
    memory.map_zero(base, 0x40U);
    memory.put_word(base, cop1_control(true, 8U, 31U));  // ctc1 t0,$31
    struct UpdateRow final {
      std::uint32_t written;
      std::uint32_t expected;
      const char* name;
    };
    constexpr UpdateRow kRows[] = {
        {0x00000003U, 0x00000003U, "Update rounding mode (RM)"},
        {0x0000007CU, 0x0000007CU, "Update flags"},
        {0x0001F000U, 0x0001F000U, "Update cause"},
        {0x01000000U, 0x01000000U, "Update flushing (FS)"},
        {0x00400000U, 0x00000000U, "Update flushing (FO)"},
        {0x00200000U, 0x00000000U, "Update flushing (FN)"},
        {0x00800000U, 0x00800000U, "Update FCC"},
        {0xFE000000U, 0x00000000U, "Update FCC1-7"},
        {0x001C0000U, 0x00000000U, "Update unknown"},
    };
    for (const auto& row : kRows) {
      pcpu::CpuState exec(pcpu::CoreId::Main, base);
      exec.cop0.status = cu1;
      exec.write_gpr(8U, row.written);
      check(interpreter.step(exec, memory).status ==
                    pcpu::StepStatus::Retired &&
                exec.cop1.fcr31 == row.expected,
            std::string("CTC1 FCR31 write diverged from fcr.expected's ") +
                row.name);
    }
  }

  // --- 1b. A write is a full-register overwrite, not a merge: a prior
  // nonzero field is cleared by a later write whose value has zero bits
  // there, exactly as fcr.expected's "Update enables" row (0x00000f80)
  // clears the immediately preceding "Update flags" result (0x0000007c)
  // rather than accumulating 0x00000ffc. Reproduced here with two
  // non-enable fields (flags then cause) so the merge check itself is not
  // gated by the enable rule below.
  {
    SparseMemory memory;
    memory.map_zero(base, 0x10U);
    memory.put_word(base, cop1_control(true, 8U, 31U));
    memory.put_word(base + 4U, cop1_control(true, 9U, 31U));
    pcpu::CpuState exec(pcpu::CoreId::Main, base);
    exec.cop0.status = cu1;
    exec.write_gpr(8U, 0x0000007CU);
    exec.write_gpr(9U, 0x0001F000U);
    check(interpreter.step(exec, memory).status == pcpu::StepStatus::Retired &&
              exec.cop1.fcr31 == 0x0000007CU &&
              interpreter.step(exec, memory).status ==
                  pcpu::StepStatus::Retired &&
              exec.cop1.fcr31 == 0x0001F000U,
        "CTC1 FCR31 merged fields across writes instead of overwriting");
  }

  // --- 2. The enable-gate fault: any write that would leave a nonzero
  // exception-enable bit (11..7) fails closed with UnimplementedInstruction,
  // changes no state, and does not advance pc. Exercised at each individual
  // enable bit position, the full enable-field corpus row (0x00000f80)
  // itself, and combined with quiet non-enable payload bits to prove the
  // whole instruction is rejected rather than partially applied.
  {
    SparseMemory memory;
    memory.map_zero(base, 0x40U);
    constexpr std::uint32_t kEnableBits[] = {
        1U << 7U, 1U << 8U, 1U << 9U, 1U << 10U, 1U << 11U,
        0x00000F80U,               // the full enable field, as fcr.c writes it.
        0x00000F80U | 0x0000007CU, // enables plus a quiet flags payload.
    };
    for (const auto enable_word : kEnableBits) {
      memory.put_word(base, cop1_control(true, 9U, 31U));  // ctc1 t1,$31
      pcpu::CpuState exec(pcpu::CoreId::Main, base);
      exec.cop0.status = cu1;
      exec.cop1.fcr31 = 0x12345678U;
      exec.write_gpr(9U, enable_word);
      check(interpreter.step(exec, memory).status ==
                    pcpu::StepStatus::Faulted &&
                exec.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
                exec.pc == base && exec.cop1.fcr31 == 0x12345678U,
            "CTC1 FCR31 enable-bit write did not fail closed");
    }
  }

  // --- 3. CU1-disabled: CTC1 FCR31 takes CpU before any register or
  // control effect, matching every other COP1 transport/control row.
  {
    SparseMemory memory;
    memory.map_zero(base, 0x10U);
    memory.put_word(base, cop1_control(true, 10U, 31U));  // ctc1 t2,$31
    pcpu::CpuState exec(pcpu::CoreId::Main, base);
    exec.cop0.bad_virtual_address = 0x13131313U;
    exec.cop1.fcr31 = 0xa5a5a5a5U;
    exec.write_gpr(10U, 0x00000003U);
    check(interpreter.step(exec, memory).status ==
                  pcpu::StepStatus::ExceptionEntered &&
              ((exec.cop0.cause >> 2U) & 0x1fU) == 11U &&
              ((exec.cop0.cause >> 28U) & 3U) == 1U &&
              exec.cop0.bad_virtual_address == 0x13131313U &&
              exec.cop1.fcr31 == 0xa5a5a5a5U &&
              exec.read_gpr(10U) == 0x00000003U,
          "CU1-disabled CTC1 FCR31 changed source/control state");
  }

  // --- 4. ctc1_fcr31 is Main-only, like every other FCR control row
  // (cfc1_fcr0/25/26/27/28/31, ctc1_fcr0); the Media Engine profile rejects
  // it as a profile violation rather than executing or decoder-gating it.
  {
    SparseMemory memory;
    memory.map_zero(base, 0x10U);
    memory.put_word(base, cop1_control(true, 11U, 31U));
    pcpu::CpuState exec(pcpu::CoreId::MediaEngine, base);
    exec.cop0.status = cu1;
    exec.cop1.fcr31 = 0x22222222U;
    exec.write_gpr(11U, 0x00000003U);
    check(interpreter.step(exec, memory).status == pcpu::StepStatus::Faulted &&
              exec.fault.kind == pcpu::FaultKind::ProfileViolation &&
              exec.cop1.fcr31 == 0x22222222U,
          "Media Engine executed the Main-only CTC1 FCR31 row");
  }

  // --- 5. Integration: the RM field CTC1 writes is the same fcr31 bits
  // 1..0 CVT.W.S already reads, so writing RM=1 (truncate) through CTC1 and
  // then executing CVT.W.S on a tie value proves the two rows are wired
  // through the same architected state rather than each reading an
  // independently seeded field.
  {
    constexpr std::uint32_t kFunctCvtWS = 0x24U;
    constexpr std::uint32_t kOneAndHalf = 0x3fc00000U;  // 1.5f
    SparseMemory memory;
    memory.map_zero(base, 0x10U);
    memory.put_word(base, cop1_control(true, 12U, 31U));       // ctc1 t3,$31
    memory.put_word(base + 4U, cop1_convert_w_s(kFunctCvtWS, 5U, 4U));
    pcpu::CpuState exec(pcpu::CoreId::Main, base);
    exec.cop0.status = cu1;
    exec.write_gpr(12U, 0x00000001U);  // RM = 1 (truncate toward zero).
    exec.write_fpr(4U, kOneAndHalf);
    check(interpreter.step(exec, memory).status == pcpu::StepStatus::Retired &&
              exec.cop1.fcr31 == 0x00000001U &&
              interpreter.step(exec, memory).status ==
                  pcpu::StepStatus::Retired &&
              static_cast<std::int32_t>(exec.read_fpr(5U)) == 1,
          "CTC1-written RM was not consumed by the following CVT.W.S");
  }

  // --- 6. Integration: the FS field CTC1 writes is the same fcr31 bit 24
  // the arithmetic family's shared round_and_pack path reads, reproducing
  // the corpus flush-to-zero pair (fpu.expected: mul.s 1.1754944e-38 * 0.5
  // is 5.87747e-39 unflushed, 0 flushed) with the FS bit set through CTC1
  // rather than seeded directly into CpuState.
  {
    constexpr std::uint32_t kMul = 0x02U;
    constexpr std::uint32_t kSmall = 0x00800000U;  // 1.1754944e-38
    constexpr std::uint32_t kHalf = 0x3f000000U;
    SparseMemory memory;
    memory.map_zero(base, 0x10U);
    memory.put_word(base, cop1_control(true, 13U, 31U));  // ctc1 t4,$31
    memory.put_word(base + 4U, cop1_arith_s(kMul, 10U, 9U, 20U));
    pcpu::CpuState exec(pcpu::CoreId::Main, base);
    exec.cop0.status = cu1;
    exec.write_gpr(13U, 1U << 24U);  // FS.
    exec.write_fpr(9U, kSmall);
    exec.write_fpr(20U, kHalf);
    check(interpreter.step(exec, memory).status == pcpu::StepStatus::Retired &&
              exec.cop1.fcr31 == (1U << 24U) &&
              interpreter.step(exec, memory).status ==
                  pcpu::StepStatus::Retired &&
              exec.read_fpr(10U) == 0U,
          "CTC1-written FS was not consumed by the following MUL.S flush");
  }

  // --- 7. Integration: the FCC0 bit CTC1 writes is the same fcr31 bit 23
  // BC1T already reads, so writing FCC0=1 through CTC1 and then executing
  // BC1T proves the branch consumes the CTC1-written condition.
  {
    SparseMemory memory;
    memory.map_zero(base, 0x10U);
    memory.put_word(base, cop1_control(true, 14U, 31U));  // ctc1 t5,$31
    memory.put_word(base + 4U, cop1_branch(0x45010000U, 3));  // bc1t +3
    pcpu::CpuState exec(pcpu::CoreId::Main, base);
    exec.cop0.status = cu1;
    exec.write_gpr(14U, 1U << 23U);  // FCC0.
    check(interpreter.step(exec, memory).status == pcpu::StepStatus::Retired &&
              exec.cop1.fcr31 == (1U << 23U) &&
              interpreter.step(exec, memory).status ==
                  pcpu::StepStatus::Retired &&
              exec.pc == base + 8U && exec.next_pc == base + 20U &&
              exec.in_delay_slot,
          "CTC1-written FCC0 was not consumed by the following BC1T");
  }

  check(interpreter.supports(psprecomp::allegrex::InstructionId::kCtc1Fcr31),
        "CTC1 FCR31 missing from interpreter support table");
}

void test_cop1_control_and_branch_family() {
  constexpr std::uint32_t base = 0x3c00U;
  constexpr std::uint32_t cu1 = 1U << 29U;
  SparseMemory memory;
  memory.map_zero(base, 0x80U);
  const std::uint32_t controls[] = {
      cop1_control(false, 8U, 0U),  cop1_control(false, 9U, 25U),
      cop1_control(false, 10U, 26U), cop1_control(false, 11U, 27U),
      cop1_control(false, 12U, 28U), cop1_control(false, 13U, 31U),
      cop1_control(true, 14U, 0U),   cop1_control(false, 15U, 0U),
  };
  for (std::size_t index = 0U;
       index < sizeof(controls) / sizeof(controls[0]); ++index) {
    memory.put_word(base + static_cast<std::uint32_t>(index * 4U),
                    controls[index]);
  }
  pcpu::Interpreter interpreter;
  const pcpu::CpuState reset_context(pcpu::CoreId::Main);
  const pcpu::CpuState process_context(
      pcpu::CoreId::Main, base, pcpu::EntryContext::PspProcess);
  const pcpu::CpuState me_reset_context(pcpu::CoreId::MediaEngine);
  const pcpu::CpuState me_process_context(
      pcpu::CoreId::MediaEngine, base, pcpu::EntryContext::PspProcess);
  check(reset_context.cop1.fcr31 == 0U &&
            process_context.cop1.fcr31 == 0x00000e00U &&
            me_reset_context.cop1.fcr31 == 0U &&
            me_process_context.cop1.fcr31 == 0U,
        "PSP process-entry FCR31 oracle leaked into generic reset state");
  pcpu::CpuState control(pcpu::CoreId::Main, base);
  control.cop0.status = cu1;
  control.cop1.fcr31 = 0x0181ffffU;
  control.write_gpr(14U, 0xdeadbeefU);
  for (std::size_t index = 0U;
       index < sizeof(controls) / sizeof(controls[0]); ++index) {
    check(interpreter.step(control, memory).status == pcpu::StepStatus::Retired,
          "COP1 control instruction faulted");
  }
  check(control.read_gpr(8U) == 0x00003351U &&
            control.read_gpr(9U) == 0U && control.read_gpr(10U) == 0U &&
            control.read_gpr(11U) == 0U && control.read_gpr(12U) == 0U &&
            control.read_gpr(13U) == 0x0181ffffU &&
            control.read_gpr(14U) == 0xdeadbeefU &&
            control.read_gpr(15U) == 0x00003351U &&
            control.cop1.fcr31 == 0x0181ffffU,
        "hardware-pinned FCR reads or ignored FCR0 write diverged");

  memory.put_word(base + 32U, cop1_control(false, 17U, 0U));
  pcpu::CpuState disabled_control(pcpu::CoreId::Main, base + 32U);
  disabled_control.cop0.bad_virtual_address = 0x12345678U;
  disabled_control.cop0.cause = 2U << 28U;
  disabled_control.cop1.fcr31 = 0xa5a5a5a5U;
  disabled_control.write_gpr(17U, 0xfeedfaceU);
  check(interpreter.step(disabled_control, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((disabled_control.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled_control.cop0.cause >> 28U) & 3U) == 1U &&
            disabled_control.cop0.bad_virtual_address == 0x12345678U &&
            disabled_control.cop1.fcr31 == 0xa5a5a5a5U &&
            disabled_control.read_gpr(17U) == 0xfeedfaceU,
        "CU1-disabled CFC1 missed CpU or changed GPR/control state");

  memory.put_word(base + 36U, cop1_control(true, 18U, 0U));
  pcpu::CpuState disabled_write(pcpu::CoreId::Main, base + 36U);
  disabled_write.cop1.fcr31 = 0x24681357U;
  disabled_write.write_gpr(18U, 0xabcdef01U);
  check(interpreter.step(disabled_write, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((disabled_write.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled_write.cop0.cause >> 28U) & 3U) == 1U &&
            disabled_write.cop1.fcr31 == 0x24681357U &&
            disabled_write.read_gpr(18U) == 0xabcdef01U,
        "CU1-disabled CTC1 FCR0 changed source/control state");

  struct BranchForm final {
    std::uint32_t match;
    bool branch_true;
    bool likely;
  };
  constexpr BranchForm forms[] = {
      {0x45000000U, false, false}, {0x45010000U, true, false},
      {0x45020000U, false, true},  {0x45030000U, true, true},
  };
  constexpr std::uint32_t branch_pc = base + 40U;
  for (const auto& form : forms) {
    for (const bool condition : {false, true}) {
      memory.put_word(branch_pc, cop1_branch(form.match, 3));
      pcpu::CpuState state(pcpu::CoreId::Main, branch_pc);
      state.cop0.status = cu1;
      state.cop1.fcr31 = 0x00000e00U |
                         (condition ? (1U << 23U) : 0U);
      const auto old_fcr31 = state.cop1.fcr31;
      check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired,
            "BC1 predicate/form probe faulted");
      const bool taken = form.branch_true ? condition : !condition;
      if (form.likely && !taken) {
        check(state.pc == branch_pc + 8U &&
                  state.next_pc == branch_pc + 12U &&
                  !state.in_delay_slot,
              "not-taken BC1 likely did not annul its delay slot");
      } else {
        check(state.pc == branch_pc + 4U &&
                  state.next_pc ==
                      (taken ? branch_pc + 16U : branch_pc + 8U) &&
                  state.in_delay_slot &&
                  state.delay_slot_owner_pc == branch_pc,
              "BC1 target or delay-slot scheduling diverged");
      }
      check(state.cop1.fcr31 == old_fcr31,
            "BC1 changed FCR31 condition/control state");
    }
  }

  memory.put_word(branch_pc, cop1_branch(0x45030000U, 3));
  memory.put_word(branch_pc + 4U, addiu(2U, 0U, 7));
  memory.put_word(branch_pc + 8U, addiu(3U, 0U, 9));
  pcpu::CpuState taken_likely(pcpu::CoreId::Main, branch_pc);
  taken_likely.cop0.status = cu1;
  taken_likely.cop1.fcr31 = 1U << 23U;
  check(interpreter.step(taken_likely, memory).status ==
                pcpu::StepStatus::Retired &&
            interpreter.step(taken_likely, memory).status ==
                pcpu::StepStatus::Retired &&
            taken_likely.read_gpr(2U) == 7U &&
            taken_likely.pc == branch_pc + 16U,
        "taken BC1TL did not execute its delay-slot side effect exactly once");

  pcpu::CpuState annulled_likely(pcpu::CoreId::Main, branch_pc);
  annulled_likely.cop0.status = cu1;
  annulled_likely.cop1.fcr31 = 0U;
  check(interpreter.step(annulled_likely, memory).status ==
                pcpu::StepStatus::Retired &&
            interpreter.step(annulled_likely, memory).status ==
                pcpu::StepStatus::Retired &&
            annulled_likely.read_gpr(2U) == 0U &&
            annulled_likely.read_gpr(3U) == 9U,
        "not-taken BC1TL executed its annulled delay-slot side effect");

  memory.put_word(branch_pc, cop1_branch(0x45000000U, 3));
  memory.put_word(branch_pc + 4U, lw(2U, 0U, 3));
  pcpu::CpuState delay_fault(pcpu::CoreId::Main, branch_pc);
  delay_fault.cop0.status = cu1;
  delay_fault.cop1.fcr31 = 0U;
  check(interpreter.step(delay_fault, memory).status ==
                pcpu::StepStatus::Retired &&
            interpreter.step(delay_fault, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((delay_fault.cop0.cause >> 2U) & 0x1fU) == 4U &&
            (delay_fault.cop0.cause & 0x80000000U) != 0U &&
            delay_fault.cop0.epc == branch_pc,
        "fault in an executed BC1 delay slot lost branch EPC/BD ownership");

  memory.put_word(branch_pc, cop1_branch(0x45010000U, 3));
  pcpu::CpuState me_branch(pcpu::CoreId::MediaEngine, branch_pc);
  me_branch.cop0.status = cu1;
  me_branch.cop1.fcr31 = 1U << 23U;
  check(interpreter.step(me_branch, memory).status ==
                pcpu::StepStatus::Retired &&
            me_branch.pc == branch_pc + 4U &&
            me_branch.next_pc == branch_pc + 16U && me_branch.in_delay_slot,
        "ME did not execute shared enabled BC1T semantics");

  memory.put_word(branch_pc, cop1_branch(0x45020000U, 3));
  pcpu::CpuState disabled_me_branch(pcpu::CoreId::MediaEngine, branch_pc);
  disabled_me_branch.cop0.bad_virtual_address = 0x11223344U;
  check(interpreter.step(disabled_me_branch, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((disabled_me_branch.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled_me_branch.cop0.cause >> 28U) & 3U) == 1U &&
            disabled_me_branch.cop0.bad_virtual_address == 0x11223344U &&
            disabled_me_branch.cop0.epc == branch_pc,
        "CU1-disabled ME BC1FL annulled before CpU entry");

  memory.put_word(branch_pc, cop1_branch(0x45030000U, 3));
  pcpu::CpuState disabled_branch(pcpu::CoreId::Main, branch_pc);
  disabled_branch.cop0.bad_virtual_address = 0x76543210U;
  check(interpreter.step(disabled_branch, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((disabled_branch.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled_branch.cop0.cause >> 28U) & 3U) == 1U &&
            disabled_branch.cop0.epc == branch_pc &&
            disabled_branch.cop0.bad_virtual_address == 0x76543210U,
        "CU1-disabled BC1TL annulled or branched before CpU entry");

  SparseMemory wrap_memory;
  wrap_memory.map_zero(0U, 4U);
  wrap_memory.put_word(0U, cop1_branch(0x45000000U, -2));
  pcpu::CpuState wrapped(pcpu::CoreId::Main, 0U);
  wrapped.cop0.status = cu1;
  wrapped.cop1.fcr31 &= ~(1U << 23U);
  check(interpreter.step(wrapped, wrap_memory).status ==
                pcpu::StepStatus::Retired &&
            wrapped.pc == 4U && wrapped.next_pc == 0xfffffffcU &&
            wrapped.in_delay_slot,
        "BC1 negative target did not wrap in the 32-bit PC domain");
}

void test_vfpu_raw_transport_and_transactional_memory() {
  constexpr std::uint32_t base = 0x3a80U;
  constexpr std::uint32_t data = 0x600U;
  constexpr std::uint32_t cu2 = 1U << 30U;
  SparseMemory memory;
  memory.map_zero(base, 0x40U);
  memory.map_zero(data, 0x100U);
  memory.map_zero(0U, 4U);
  memory.put_word(base, vfpu_move(true, 8U, 127U));
  memory.put_word(base + 4U, vfpu_move(false, 9U, 127U));
  memory.put_word(base + 8U, vfpu_memory(0xc8000000U, 0x65U, 10U, -4));
  memory.put_word(base + 12U, vfpu_memory(0xe8000000U, 0x65U, 10U, 0));
  memory.put_word(data, 0x7fa12345U);

  pcpu::Interpreter interpreter;
  pcpu::CpuState enabled(pcpu::CoreId::Main, base);
  enabled.cop0.status = cu2;
  enabled.write_gpr(8U, 0x80000000U);
  enabled.write_gpr(10U, data + 16U);
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            enabled.read_vpr(127U) == 0x80000000U,
        "MTV did not preserve raw signed-zero bits");
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            enabled.read_gpr(9U) == 0x80000000U,
        "MFV did not preserve raw VFPU bits");
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            enabled.read_vpr(0x65U) == 0x7fa12345U,
        "LVS did not preserve its split VPR or signed word offset");
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            memory.word(data + 16U) == 0x7fa12345U,
        "SVS did not store an uninterpreted VFPU word");
  memory.put_word(base + 44U, vfpu_move(false, 11U, 42U));
  pcpu::CpuState undefined_read(pcpu::CoreId::Main, base + 44U);
  undefined_read.cop0.status = cu2;
  undefined_read.write_gpr(11U, 0x12345678U);
  check(interpreter.step(undefined_read, memory).status ==
                pcpu::StepStatus::Faulted &&
            undefined_read.fault.kind ==
                pcpu::FaultKind::UnpredictableInstruction &&
            undefined_read.read_gpr(11U) == 0x12345678U &&
            !undefined_read.vpr_is_valid(42U) &&
            undefined_read.pc == base + 44U,
        "MFV made host-zeroed undefined reset VPR contents observable");

  memory.put_word(base + 48U,
                  vfpu_memory(0xc8000000U, 6U, 11U, -4));
  memory.put_word(0U, 0xff800001U);
  pcpu::CpuState wrapped_load(pcpu::CoreId::Main, base + 48U);
  wrapped_load.cop0.status = cu2;
  wrapped_load.write_gpr(11U, 16U);
  check(interpreter.step(wrapped_load, memory).status ==
                pcpu::StepStatus::Retired &&
            wrapped_load.read_vpr(6U) == 0xff800001U,
        "LVS signed word offset did not wrap in the 32-bit address domain");

  // Exercise every quad name as an overlapping view of the 128 scalar words.
  // Column names use strides of 32; row names use adjacent scalar identities.
  for (std::uint8_t vector = 0U; vector < 64U; ++vector) {
    const auto matrix = static_cast<std::uint8_t>((vector >> 2U) & 7U);
    const auto selector = static_cast<std::uint8_t>(vector & 3U);
    const bool row = (vector & 0x20U) != 0U;
    std::array<std::uint8_t, 4> lanes{};
    for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
      lanes[lane] = static_cast<std::uint8_t>(
          matrix * 4U +
          (row ? lane + selector * 32U : selector + lane * 32U));
      memory.put_word(data + lane * 4U,
                      0x10000000U | (vector << 8U) | lane);
    }
    for (std::uint8_t scalar = 0U; scalar < 128U; ++scalar) {
      enabled.write_vpr(scalar, 0xdead0000U | scalar);
    }
    enabled.pc = base + 16U;
    enabled.next_pc = base + 20U;
    enabled.in_delay_slot = false;
    memory.put_word(base + 16U,
                    vfpu_memory(0xd8000000U, vector, 10U, -4));
    check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired,
          "LVQ alias-layout probe faulted");
    if (vector == 0x00U) {
      check(enabled.read_vpr(0U) == 0x10000000U &&
                enabled.read_vpr(32U) == 0x10000001U &&
                enabled.read_vpr(64U) == 0x10000002U &&
                enabled.read_vpr(96U) == 0x10000003U,
            "hardware-pinned C000 aliases diverged");
    } else if (vector == 0x20U) {
      check(enabled.read_vpr(0U) == 0x10002000U &&
                enabled.read_vpr(1U) == 0x10002001U &&
                enabled.read_vpr(2U) == 0x10002002U &&
                enabled.read_vpr(3U) == 0x10002003U,
            "hardware-pinned R000 aliases diverged");
    } else if (vector == 0x1fU) {
      check(enabled.read_vpr(31U) == 0x10001f00U &&
                enabled.read_vpr(63U) == 0x10001f01U &&
                enabled.read_vpr(95U) == 0x10001f02U &&
                enabled.read_vpr(127U) == 0x10001f03U,
            "hardware-pinned C730 aliases diverged");
    } else if (vector == 0x3fU) {
      check(enabled.read_vpr(124U) == 0x10003f00U &&
                enabled.read_vpr(125U) == 0x10003f01U &&
                enabled.read_vpr(126U) == 0x10003f02U &&
                enabled.read_vpr(127U) == 0x10003f03U,
            "hardware-pinned R703 aliases diverged");
    }
    for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
      check(enabled.read_vpr(lanes[lane]) ==
                (0x10000000U | (vector << 8U) | lane),
            "LVQ wrote the wrong scalar alias");
      enabled.write_vpr(lanes[lane],
                        0xa0000000U | (vector << 8U) | lane);
    }
    enabled.pc = base + 20U;
    enabled.next_pc = base + 24U;
    memory.put_word(base + 20U,
                    vfpu_memory(0xf8000000U, vector, 10U, 0));
    check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired,
          "SVQ alias-layout probe faulted");
    for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
      check(memory.word(data + 16U + lane * 4U) ==
                (0xa0000000U | (vector << 8U) | lane),
            "SVQ read the wrong scalar alias");
    }
  }

  memory.put_word(base + 24U,
                  vfpu_memory(0xd8000000U, 0U, 10U, 0));
  pcpu::CpuState disabled(pcpu::CoreId::Main, base + 24U);
  disabled.write_gpr(10U, 3U);
  disabled.cop0.bad_virtual_address = 0xdeadbeefU;
  disabled.cop0.cause = 1U << 28U;
  disabled.write_vpr(0U, 0x11223344U);
  check(interpreter.step(disabled, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((disabled.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled.cop0.cause >> 28U) & 3U) == 2U &&
            disabled.cop0.bad_virtual_address == 0xdeadbeefU &&
            disabled.read_vpr(0U) == 0x11223344U,
        "CU2-disabled LVQ did not take CpU before address/effects");

  pcpu::CpuState unaligned_load(pcpu::CoreId::Main, base + 24U);
  unaligned_load.cop0.status = cu2;
  unaligned_load.write_gpr(10U, 3U);
  unaligned_load.write_vpr(0U, 0x55667788U);
  check(interpreter.step(unaligned_load, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((unaligned_load.cop0.cause >> 2U) & 0x1fU) == 4U &&
            unaligned_load.cop0.bad_virtual_address == 3U &&
            unaligned_load.read_vpr(0U) == 0x55667788U,
        "misaligned LVQ lost AdEL or changed its destination");

  memory.put_word(base + 28U,
                  vfpu_memory(0xf8000000U, 0x20U, 10U, 0));
  pcpu::CpuState unaligned_store(pcpu::CoreId::Main, base + 28U);
  unaligned_store.cop0.status = cu2;
  unaligned_store.write_gpr(10U, 3U);
  unaligned_store.in_delay_slot = true;
  unaligned_store.delay_slot_owner_pc = base + 24U;
  const auto old_zero_word = memory.word(0U);
  check(interpreter.step(unaligned_store, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((unaligned_store.cop0.cause >> 2U) & 0x1fU) == 5U &&
            (unaligned_store.cop0.cause & 0x80000000U) != 0U &&
            unaligned_store.cop0.epc == base + 24U &&
            memory.word(0U) == old_zero_word,
        "delay-slot misaligned SVQ lost AdES EPC/BD or changed memory");

  memory.put_word(base + 36U,
                  vfpu_memory(0xc8000000U, 0x65U, 10U, 0));
  pcpu::CpuState disabled_scalar(pcpu::CoreId::Main, base + 36U);
  disabled_scalar.write_gpr(10U, 3U);
  disabled_scalar.cop0.bad_virtual_address = 0x12345678U;
  disabled_scalar.write_vpr(0x65U, 0xabcdef01U);
  check(interpreter.step(disabled_scalar, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((disabled_scalar.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled_scalar.cop0.cause >> 28U) & 3U) == 2U &&
            disabled_scalar.cop0.bad_virtual_address == 0x12345678U &&
            disabled_scalar.read_vpr(0x65U) == 0xabcdef01U,
        "CU2-disabled LVS did not precede scalar address/effects");

  pcpu::CpuState unaligned_scalar_load(pcpu::CoreId::Main, base + 36U);
  unaligned_scalar_load.cop0.status = cu2;
  unaligned_scalar_load.write_gpr(10U, 3U);
  unaligned_scalar_load.write_vpr(0x65U, 0x10203040U);
  check(interpreter.step(unaligned_scalar_load, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((unaligned_scalar_load.cop0.cause >> 2U) & 0x1fU) == 4U &&
            unaligned_scalar_load.cop0.bad_virtual_address == 3U &&
            unaligned_scalar_load.read_vpr(0x65U) == 0x10203040U,
        "misaligned LVS lost AdEL or changed its VPR destination");

  memory.put_word(base + 40U,
                  vfpu_memory(0xe8000000U, 0x65U, 10U, 0));
  pcpu::CpuState unaligned_scalar_store(pcpu::CoreId::Main, base + 40U);
  unaligned_scalar_store.cop0.status = cu2;
  unaligned_scalar_store.write_gpr(10U, 3U);
  const auto scalar_store_sentinel = memory.word(0U);
  check(interpreter.step(unaligned_scalar_store, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((unaligned_scalar_store.cop0.cause >> 2U) & 0x1fU) == 5U &&
            unaligned_scalar_store.cop0.bad_virtual_address == 3U &&
            memory.word(0U) == scalar_store_sentinel,
        "misaligned SVS lost AdES or changed memory");

  BusFaultMemory scalar_load_bus(
      vfpu_memory(0xc8000000U, 0x65U, 10U, 0));
  pcpu::CpuState scalar_failed_load(pcpu::CoreId::Main, base);
  scalar_failed_load.cop0.status = cu2;
  scalar_failed_load.cop0.bad_virtual_address = 0x13572468U;
  scalar_failed_load.write_vpr(0x65U, 0x55667788U);
  check(interpreter.step(scalar_failed_load, scalar_load_bus).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((scalar_failed_load.cop0.cause >> 2U) & 0x1fU) == 7U &&
            scalar_failed_load.cop0.bad_virtual_address == 0x13572468U &&
            scalar_failed_load.read_vpr(0x65U) == 0x55667788U,
        "bus-faulted LVS changed BadVAddr or its VPR destination");

  BusFaultMemory scalar_store_bus(
      vfpu_memory(0xe8000000U, 0x65U, 10U, 0));
  pcpu::CpuState scalar_failed_store(pcpu::CoreId::Main, base);
  scalar_failed_store.cop0.status = cu2;
  scalar_failed_store.cop0.bad_virtual_address = 0x24681357U;
  scalar_failed_store.write_vpr(0x65U, 0xaabbccddU);
  check(interpreter.step(scalar_failed_store, scalar_store_bus).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((scalar_failed_store.cop0.cause >> 2U) & 0x1fU) == 7U &&
            scalar_failed_store.cop0.bad_virtual_address == 0x24681357U &&
            scalar_failed_store.read_vpr(0x65U) == 0xaabbccddU,
        "bus-faulted SVS changed BadVAddr/VPR state or missed DBE");

  BusFaultMemory load_bus(vfpu_memory(0xd8000000U, 0U, 10U, 0));
  pcpu::CpuState failed_load(pcpu::CoreId::Main, base);
  failed_load.cop0.status = cu2;
  failed_load.cop0.bad_virtual_address = 0xdeadbeefU;
  for (const std::uint8_t lane :
       std::array<std::uint8_t, 4>{0U, 32U, 64U, 96U}) {
    failed_load.write_vpr(lane, 0xcafe0000U | lane);
  }
  check(interpreter.step(failed_load, load_bus).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((failed_load.cop0.cause >> 2U) & 0x1fU) == 7U &&
            failed_load.cop0.bad_virtual_address == 0xdeadbeefU &&
            failed_load.read_vpr(0U) == 0xcafe0000U &&
            failed_load.read_vpr(96U) == 0xcafe0060U,
        "bus-faulted LVQ changed BadVAddr or partially changed VPRs");

  BusFaultMemory store_bus(vfpu_memory(0xf8000000U, 0x20U, 10U, 0));
  pcpu::CpuState failed_store(pcpu::CoreId::Main, base);
  failed_store.cop0.status = cu2;
  failed_store.cop0.bad_virtual_address = 0x76543210U;
  for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
    failed_store.write_vpr(lane, 0x12340000U | lane);
  }
  check(interpreter.step(failed_store, store_bus).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((failed_store.cop0.cause >> 2U) & 0x1fU) == 7U &&
            failed_store.cop0.bad_virtual_address == 0x76543210U,
        "bus-faulted SVQ changed BadVAddr or missed DBE");

  SparseMemory partial;
  partial.map_zero(base, 4U);
  partial.map_zero(data, 12U);
  partial.put_word(base, vfpu_memory(0xf8000000U, 0x20U, 10U, 0));
  for (std::uint32_t lane = 0U; lane < 3U; ++lane) {
    partial.put_word(data + lane * 4U, 0x11110000U | lane);
  }
  pcpu::CpuState partial_store(pcpu::CoreId::Main, base);
  partial_store.cop0.status = cu2;
  partial_store.write_gpr(10U, data);
  for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
    partial_store.write_vpr(lane, 0xaaaa0000U | lane);
  }
  check(interpreter.step(partial_store, partial).status ==
                pcpu::StepStatus::ExceptionEntered &&
            partial.word(data) == 0x11110000U &&
            partial.word(data + 8U) == 0x11110002U,
        "rejected SVQ exposed a partial memory write");

  memory.put_word(base + 32U, vfpu_move(false, 12U, 12U));
  pcpu::CpuState nested(pcpu::CoreId::Main, base + 32U);
  nested.cop0.status = (1U << 1U) | (1U << 22U);
  nested.cop0.cause = 0x80000000U;
  nested.cop0.epc = 0x81234560U;
  nested.write_gpr(12U, 0x11111111U);
  nested.write_vpr(12U, 0x22222222U);
  check(interpreter.step(nested, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((nested.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((nested.cop0.cause >> 28U) & 3U) == 2U &&
            (nested.cop0.cause & 0x80000000U) != 0U &&
            nested.cop0.epc == 0x81234560U &&
            nested.read_gpr(12U) == 0x11111111U &&
            nested.read_vpr(12U) == 0x22222222U &&
            nested.pc == 0xbfc00200U,
        "nested-EXL MFV CpU entry overwrote EPC/BD or transport state");
}

void test_vfpu_partial_quad_memory() {
  constexpr std::uint32_t base = 0x3b40U;
  constexpr std::uint32_t data = 0x900U;
  constexpr std::uint32_t cu2 = 1U << 30U;
  constexpr std::uint8_t base_register = 10U;
  SparseMemory memory;
  memory.map_zero(base, 0x40U);
  memory.map_zero(data, 0x40U);
  pcpu::Interpreter interpreter;

  struct Operation {
    std::uint32_t match;
    bool left;
    bool load;
    const char* name;
  };
  constexpr std::array<Operation, 4> operations{{
      {0xd4000000U, true, true, "LVL.Q"},
      {0xd4000002U, false, true, "LVR.Q"},
      {0xf4000000U, true, false, "SVL.Q"},
      {0xf4000002U, false, false, "SVR.Q"},
  }};

  const auto quad_lanes = [](const std::uint8_t vector) {
    const auto matrix = static_cast<std::uint8_t>((vector >> 2U) & 7U);
    const auto selector = static_cast<std::uint8_t>(vector & 3U);
    const bool row = (vector & 0x20U) != 0U;
    std::array<std::uint8_t, 4> lanes{};
    for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
      lanes[lane] = static_cast<std::uint8_t>(
          matrix * 4U +
          (row ? lane + selector * 32U : selector + lane * 32U));
    }
    return lanes;
  };

  // The row and column cases are the two hardware-pinned alias shapes in
  // pspautotests. Exercise every word offset for each of the four operations.
  for (const std::uint8_t vector :
       std::array<std::uint8_t, 2>{0U, 0x20U}) {
    const auto lanes = quad_lanes(vector);
    for (const auto& operation : operations) {
      for (std::uint8_t offset = 0U; offset < 4U; ++offset) {
        memory.put_word(
            base, vfpu_memory(operation.match, vector, base_register, 0));
        for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
          memory.put_word(data + lane * 4U,
                          0x51000000U | (vector << 8U) | lane);
        }
        pcpu::CpuState state(pcpu::CoreId::Main, base);
        state.cop0.status = cu2;
        state.write_gpr(base_register, data + offset * 4U);
        for (std::uint8_t scalar = 0U; scalar < 128U; ++scalar) {
          state.write_vpr(scalar, 0xdead0000U | scalar);
        }

        const auto count = static_cast<std::uint8_t>(
            operation.left ? offset + 1U : 4U - offset);
        std::uint8_t expected_mask = 0U;
        std::array<bool, 4> selected_memory{};
        std::array<bool, 4> selected_vector{};
        std::array<std::uint8_t, 4> memory_for_vector{};
        std::array<std::uint8_t, 4> vector_for_memory{};
        for (std::uint8_t index = 0U; index < count; ++index) {
          const auto memory_lane = static_cast<std::uint8_t>(
              operation.left ? offset - index : offset + index);
          const auto vector_lane = static_cast<std::uint8_t>(
              operation.left ? 3U - index : index);
          expected_mask = static_cast<std::uint8_t>(
              expected_mask | (1U << memory_lane));
          selected_memory[memory_lane] = true;
          selected_vector[vector_lane] = true;
          memory_for_vector[vector_lane] = memory_lane;
          vector_for_memory[memory_lane] = vector_lane;
        }

        if (!operation.load) {
          for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
            state.write_vpr(lanes[lane],
                            0xa5000000U | (vector << 8U) | lane);
          }
          // An unselected undefined alias must not contaminate a partial
          // store. Selected aliases are checked separately below.
          for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
            if (!selected_vector[lane]) {
              state.vfpu.valid[lanes[lane]] = false;
              break;
            }
          }
        }
        const auto previous_load_calls = memory.masked_load_calls;
        const auto previous_store_calls = memory.masked_store_calls;
        const auto result = interpreter.step(state, memory);
        check(result.status == pcpu::StepStatus::Retired &&
                  state.pc == base + 4U &&
                  memory.last_masked_address == data &&
                  memory.last_word_mask == expected_mask &&
                  memory.masked_load_calls ==
                      previous_load_calls + (operation.load ? 1U : 0U) &&
                  memory.masked_store_calls ==
                      previous_store_calls + (operation.load ? 0U : 1U),
              std::string(operation.name) +
                  " did not retire through its exact masked transaction");

        for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
          if (operation.load) {
            const auto expected =
                selected_vector[lane]
                    ? (0x51000000U | (vector << 8U) |
                       memory_for_vector[lane])
                    : (0xdead0000U | lanes[lane]);
            check(state.read_vpr(lanes[lane]) == expected,
                  std::string(operation.name) +
                      " wrote the wrong row/column scalar alias");
          } else {
            const auto expected =
                selected_memory[lane]
                    ? (0xa5000000U | (vector << 8U) |
                       vector_for_memory[lane])
                    : (0x51000000U | (vector << 8U) | lane);
            check(memory.word(data + lane * 4U) == expected,
                  std::string(operation.name) +
                      " changed the wrong memory word");
          }
        }
      }
    }
  }

  memory.put_word(
      base, vfpu_memory(0xf4000000U, 0x20U, base_register, 0));
  for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
    memory.put_word(data + lane * 4U, 0x33000000U | lane);
  }
  pcpu::CpuState undefined_store(pcpu::CoreId::Main, base);
  undefined_store.cop0.status = cu2;
  undefined_store.write_gpr(base_register, data);
  undefined_store.vfpu.valid[3U] = false;
  const auto undefined_store_calls = memory.masked_store_calls;
  check(interpreter.step(undefined_store, memory).status ==
                pcpu::StepStatus::Faulted &&
            undefined_store.fault.kind ==
                pcpu::FaultKind::UnpredictableInstruction &&
            undefined_store.pc == base &&
            memory.masked_store_calls == undefined_store_calls &&
            memory.word(data) == 0x33000000U &&
            memory.word(data + 12U) == 0x33000003U,
        "SVL.Q observed an undefined selected VPR after memory effects");

  memory.put_word(
      base, vfpu_memory(0xd4000000U, 0x20U, base_register, 0));
  pcpu::CpuState rejected_load(pcpu::CoreId::Main, base);
  rejected_load.cop0.status = cu2;
  rejected_load.write_gpr(base_register, data + 4U);
  for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
    rejected_load.write_vpr(lane, 0x44000000U | lane);
  }
  const auto rejected_load_vpr = rejected_load.vfpu;
  memory.reject_masked = true;
  check(interpreter.step(rejected_load, memory).status ==
                pcpu::StepStatus::Faulted &&
            rejected_load.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            rejected_load.pc == base &&
            rejected_load.vfpu.vpr == rejected_load_vpr.vpr &&
            rejected_load.vfpu.valid == rejected_load_vpr.valid,
        "rejected LVL.Q partially committed VPR state or guessed a fault");

  memory.put_word(
      base, vfpu_memory(0xf4000002U, 0x20U, base_register, 0));
  pcpu::CpuState rejected_store(pcpu::CoreId::Main, base);
  rejected_store.cop0.status = cu2;
  rejected_store.write_gpr(base_register, data + 4U);
  for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
    rejected_store.write_vpr(lane, 0x55000000U | lane);
  }
  const std::array<std::uint32_t, 4> before_store{
      memory.word(data), memory.word(data + 4U),
      memory.word(data + 8U), memory.word(data + 12U)};
  check(interpreter.step(rejected_store, memory).status ==
                pcpu::StepStatus::Faulted &&
            rejected_store.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            rejected_store.pc == base &&
            memory.word(data) == before_store[0] &&
            memory.word(data + 4U) == before_store[1] &&
            memory.word(data + 8U) == before_store[2] &&
            memory.word(data + 12U) == before_store[3],
        "rejected SVR.Q partially committed memory or guessed a fault");
  memory.reject_masked = false;

  const auto calls_before_misaligned =
      memory.masked_load_calls + memory.masked_store_calls;
  memory.put_word(
      base, vfpu_memory(0xd4000002U, 0x20U, base_register, 0));
  pcpu::CpuState misaligned(pcpu::CoreId::Main, base);
  misaligned.cop0.status = cu2;
  misaligned.write_gpr(base_register, data + 1U);
  check(interpreter.step(misaligned, memory).status ==
                pcpu::StepStatus::Faulted &&
            misaligned.fault.kind ==
                pcpu::FaultKind::UnimplementedInstruction &&
            misaligned.pc == base &&
            memory.masked_load_calls + memory.masked_store_calls ==
                calls_before_misaligned,
        "byte-misaligned LVR.Q reached memory or invented an exception");

  pcpu::CpuState disabled(pcpu::CoreId::Main, base);
  disabled.write_gpr(base_register, data + 1U);
  disabled.cop0.bad_virtual_address = 0x12345678U;
  check(interpreter.step(disabled, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((disabled.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled.cop0.cause >> 28U) & 3U) == 2U &&
            disabled.cop0.bad_virtual_address == 0x12345678U &&
            memory.masked_load_calls + memory.masked_store_calls ==
                calls_before_misaligned,
        "CU2-disabled LVR.Q did not precede its unproven address behavior");
}

void test_vfpu_prefix_producers() {
  constexpr std::uint32_t base = 0x3bc0U;
  constexpr std::uint32_t data = 0x800U;
  constexpr std::uint32_t cu2 = 1U << 30U;
  SparseMemory memory;
  memory.map_zero(base, 0x40U);
  memory.map_zero(data, 0x10U);
  memory.put_word(base, 0xdc00f824U);
  memory.put_word(base + 4U, 0xdd001f25U);
  memory.put_word(base + 8U, 0xde000055U);
  memory.put_word(base + 12U, 0xdc000123U);
  memory.put_word(base + 16U, 0xd000a0a0U);
  memory.put_word(base + 20U, 0x48620083U);
  memory.put_word(base + 24U, beq(0U, 0U, 1));
  memory.put_word(base + 28U, 0xdc000456U);
  memory.put_word(base + 32U, branch(0x15U, 0U, 0U, 1));
  memory.put_word(base + 36U, 0xdc000789U);
  memory.put_word(base + 40U, vfpu_move(true, 8U, 0U));
  memory.put_word(base + 44U,
                  vfpu_memory(0xd8000000U, 0U, 9U, 0));
  for (std::uint32_t lane = 0U; lane < 4U; ++lane) {
    memory.put_word(data + lane * 4U, 0x33000000U | lane);
  }
  pcpu::Interpreter interpreter;

  pcpu::CpuState enabled(pcpu::CoreId::Main, base);
  enabled.cop0.status = cu2;
  check(!enabled.vfpu.source_prefix.valid &&
            !enabled.vfpu.target_prefix.valid &&
            !enabled.vfpu.destination_prefix.valid,
        "VFPU prefix reset invented guest-visible values");
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            enabled.vfpu.source_prefix.raw == 0xf824U &&
            enabled.vfpu.source_prefix.valid &&
            enabled.vfpu.source_prefix.pending &&
            !enabled.vfpu.target_prefix.valid &&
            !enabled.vfpu.destination_prefix.valid,
        "VPFXS did not produce independent raw pending state");
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            enabled.vfpu.target_prefix.raw == 0x1f25U &&
            enabled.vfpu.target_prefix.valid &&
            enabled.vfpu.target_prefix.pending &&
            enabled.vfpu.source_prefix.raw == 0xf824U,
        "VPFXT changed source prefix state or lost its raw bits");
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            enabled.vfpu.destination_prefix.raw == 0x55U &&
            enabled.vfpu.destination_prefix.valid &&
            enabled.vfpu.destination_prefix.pending &&
            enabled.vfpu.target_prefix.raw == 0x1f25U,
        "VPFXD changed another prefix or lost its raw bits");
  check(interpreter.step(enabled, memory).status == pcpu::StepStatus::Retired &&
            enabled.vfpu.source_prefix.raw == 0x123U &&
            enabled.vfpu.source_prefix.valid &&
            enabled.vfpu.source_prefix.pending &&
            enabled.vfpu.target_prefix.raw == 0x1f25U &&
            enabled.vfpu.destination_prefix.raw == 0x55U,
        "last VPFXS producer did not overwrite only pending source state");

  const auto unchanged_by_gate = [&](pcpu::CpuState state,
                                     const std::uint32_t pc,
                                     const char* message) {
    state.pc = pc;
    state.next_pc = pc + 4U;
    const auto result = interpreter.step(state, memory);
    check(result.status == pcpu::StepStatus::Faulted &&
              state.fault.kind ==
                  pcpu::FaultKind::UnimplementedInstruction &&
              state.pc == pc && state.next_pc == pc + 4U &&
              state.vfpu.source_prefix.raw == 0x123U &&
              state.vfpu.source_prefix.valid &&
              state.vfpu.source_prefix.pending &&
              state.vfpu.target_prefix.raw == 0x1f25U &&
              state.vfpu.target_prefix.valid &&
              state.vfpu.target_prefix.pending &&
              state.vfpu.destination_prefix.raw == 0x55U &&
              state.vfpu.destination_prefix.valid &&
              state.vfpu.destination_prefix.pending,
          message);
  };
  unchanged_by_gate(enabled, base + 16U,
                    "unimplemented VFPU consumer changed state");
  unchanged_by_gate(enabled, base + 20U,
                    "unimplemented MFVC changed pending prefixes");

  pcpu::CpuState nonconsumers = enabled;
  nonconsumers.pc = base + 40U;
  nonconsumers.next_pc = base + 44U;
  nonconsumers.write_gpr(8U, 0x12345678U);
  nonconsumers.write_gpr(9U, data);
  check(interpreter.step(nonconsumers, memory).status ==
                pcpu::StepStatus::Retired &&
            interpreter.step(nonconsumers, memory).status ==
                pcpu::StepStatus::Retired &&
            nonconsumers.vfpu.source_prefix.raw == 0x123U &&
            nonconsumers.vfpu.source_prefix.pending &&
            nonconsumers.vfpu.target_prefix.raw == 0x1f25U &&
            nonconsumers.vfpu.target_prefix.pending &&
            nonconsumers.vfpu.destination_prefix.raw == 0x55U &&
            nonconsumers.vfpu.destination_prefix.pending,
        "VFPU transport or memory operation consumed pending prefixes");

  pcpu::CpuState delay_producer(pcpu::CoreId::Main, base + 24U);
  delay_producer.cop0.status = cu2;
  check(interpreter.step(delay_producer, memory).status ==
                pcpu::StepStatus::Retired &&
            delay_producer.in_delay_slot &&
            interpreter.step(delay_producer, memory).status ==
                pcpu::StepStatus::Retired &&
            delay_producer.vfpu.source_prefix.raw == 0x456U &&
            delay_producer.vfpu.source_prefix.pending,
        "executed branch delay slot did not produce VPFXS state");
  pcpu::CpuState annulled_producer(pcpu::CoreId::Main, base + 32U);
  annulled_producer.cop0.status = cu2;
  check(interpreter.step(annulled_producer, memory).status ==
                pcpu::StepStatus::Retired &&
            annulled_producer.pc == base + 40U &&
            !annulled_producer.vfpu.source_prefix.valid,
        "annulled branch-likely delay slot produced VPFXS state");

  pcpu::CpuState disabled(pcpu::CoreId::Main, base);
  disabled.vfpu.source_prefix = {0xabcdeU, true, true};
  disabled.vfpu.target_prefix = {0x54321U, true, true};
  disabled.vfpu.destination_prefix = {0x987U, true, true};
  disabled.in_delay_slot = true;
  disabled.delay_slot_owner_pc = base - 4U;
  check(interpreter.step(disabled, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((disabled.cop0.cause >> 2U) & 0x1fU) == 11U &&
            ((disabled.cop0.cause >> 28U) & 3U) == 2U &&
            disabled.cop0.epc == base - 4U &&
            (disabled.cop0.cause & 0x80000000U) != 0U &&
            disabled.vfpu.source_prefix.raw == 0xabcdeU &&
            disabled.vfpu.source_prefix.valid &&
            disabled.vfpu.source_prefix.pending &&
            disabled.vfpu.target_prefix.raw == 0x54321U &&
            disabled.vfpu.target_prefix.valid &&
            disabled.vfpu.target_prefix.pending &&
            disabled.vfpu.destination_prefix.raw == 0x987U &&
            disabled.vfpu.destination_prefix.valid &&
            disabled.vfpu.destination_prefix.pending,
        "CU2-disabled VPFXS changed prefix state before CpU entry");

  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine, base);
  media_engine.cop0.status = cu2;
  check(interpreter.step(media_engine, memory).status ==
                pcpu::StepStatus::Faulted &&
            media_engine.fault.kind == pcpu::FaultKind::ProfileViolation &&
            !media_engine.vfpu.source_prefix.valid,
        "Media Engine executed a main-only VFPU prefix producer");
}

void test_syscall_exception_entry() {
  constexpr std::uint32_t base = 0x3a00U;
  constexpr std::uint32_t ebase = 0x88000180U;
  constexpr std::uint32_t code = 0xabcdeU;
  constexpr std::uint32_t raw = syscall(code);
  SparseMemory memory;
  memory.map_zero(base, 0x20U);
  memory.put_word(base, raw);
  pcpu::Interpreter interpreter;

  pcpu::CpuState ordinary(pcpu::CoreId::Main, base);
  ordinary.cop0.status = 0x10000001U;
  ordinary.set_base_privilege(pcpu::PrivilegeMode::User);
  ordinary.cop0.cause = 0x8000fc7cU;
  ordinary.cop0.bad_virtual_address = 0xdeadbeefU;
  ordinary.cop0.exception_base = ebase;
  ordinary.write_gpr(2U, 0x12345678U);
  const auto ordinary_result = interpreter.step(ordinary, memory);
  check(ordinary_result.status == pcpu::StepStatus::ExceptionEntered &&
            ordinary_result.raw_word == raw &&
            ordinary_result.instruction != nullptr &&
            ordinary_result.instruction->id ==
                psprecomp::allegrex::InstructionId::kSyscall &&
            ordinary.cop0.epc == base &&
            ((ordinary.cop0.cause >> 2U) & 0x1fU) == 8U &&
            (ordinary.cop0.cause & 0x80000000U) == 0U &&
            (ordinary.cop0.cause & 0x0000fc00U) == 0x0000fc00U &&
            ordinary.cop0.status == 0x10000013U &&
            ordinary.cop0.bad_virtual_address == 0xdeadbeefU &&
            ordinary.cop0.sccode == (code << 2U) &&
            ordinary.effective_privilege() == pcpu::PrivilegeMode::Kernel &&
            ordinary.pending_exception && ordinary.runnable &&
            ordinary.pc == ebase && ordinary.next_pc == ebase + 4U &&
            !ordinary.in_delay_slot && ordinary.delay_slot_owner_pc == 0U &&
            ordinary.read_gpr(2U) == 0x12345678U &&
            ordinary.fault.kind == pcpu::FaultKind::None,
        "ordinary SYSCALL did not atomically enter the guest COP0 handler");

  memory.put_word(base, beq(0U, 0U, 2));
  memory.put_word(base + 4U, syscall(0x1010U));
  pcpu::CpuState delay(pcpu::CoreId::Main, base);
  delay.set_base_privilege(pcpu::PrivilegeMode::User);
  delay.cop0.exception_base = ebase;
  delay.cop0.bad_virtual_address = 0xcafebabeU;
  check(interpreter.step(delay, memory).status == pcpu::StepStatus::Retired &&
            delay.pc == base + 4U && delay.in_delay_slot &&
            delay.delay_slot_owner_pc == base,
        "SYSCALL delay-slot setup did not retire the owning branch");
  const auto delay_result = interpreter.step(delay, memory);
  check(delay_result.status == pcpu::StepStatus::ExceptionEntered &&
            delay_result.raw_word == syscall(0x1010U) &&
            delay.cop0.epc == base &&
            ((delay.cop0.cause >> 2U) & 0x1fU) == 8U &&
            (delay.cop0.cause & 0x80000000U) != 0U &&
            delay.cop0.status == 0x12U &&
            delay.cop0.sccode == (0x1010U << 2U) &&
            delay.cop0.bad_virtual_address == 0xcafebabeU &&
            delay.effective_privilege() == pcpu::PrivilegeMode::Kernel &&
            delay.pending_exception && delay.pc == ebase &&
            delay.next_pc == ebase + 4U && !delay.in_delay_slot &&
            delay.delay_slot_owner_pc == 0U,
        "delay-slot SYSCALL lost branch EPC/BD or partial-state ordering");

  memory.put_word(base + 8U, syscall(0xfffffU));
  pcpu::CpuState nested(pcpu::CoreId::Main, base + 8U);
  nested.in_delay_slot = true;
  nested.delay_slot_owner_pc = base + 4U;
  nested.cop0.status = (1U << 1U) | (1U << 22U) | 0x10000000U;
  nested.set_base_privilege(pcpu::PrivilegeMode::User);
  nested.cop0.cause = 0x80005554U;
  nested.cop0.epc = 0x81234560U;
  nested.cop0.bad_virtual_address = 0x76543210U;
  const auto nested_result = interpreter.step(nested, memory);
  check(nested_result.status == pcpu::StepStatus::ExceptionEntered &&
            nested.cop0.epc == 0x81234560U &&
            ((nested.cop0.cause >> 2U) & 0x1fU) == 8U &&
            (nested.cop0.cause & 0x80000000U) != 0U &&
            (nested.cop0.cause & 0x00005500U) == 0x00005500U &&
            nested.cop0.status ==
                ((1U << 1U) | (1U << 22U) | 0x10000010U) &&
            nested.cop0.sccode == (0xfffffU << 2U) &&
            nested.cop0.bad_virtual_address == 0x76543210U &&
            nested.effective_privilege() == pcpu::PrivilegeMode::Kernel &&
            nested.pending_exception && nested.pc == 0xbfc00200U &&
            nested.next_pc == 0xbfc00204U && !nested.in_delay_slot &&
            nested.delay_slot_owner_pc == 0U,
        "nested-EXL SYSCALL overwrote EPC/BD or missed the BEV vector");
}

void test_breakpoint_exception_entry() {
  constexpr std::uint32_t base = 0x3b00U;
  constexpr std::uint32_t ebase = 0x88000180U;
  constexpr std::uint32_t code = 0xabcdeU;
  constexpr std::uint32_t raw = breakpoint(code);
  SparseMemory memory;
  memory.map_zero(base, 0x20U);
  memory.put_word(base, raw);
  pcpu::Interpreter interpreter;

  pcpu::CpuState ordinary(pcpu::CoreId::Main, base);
  ordinary.cop0.status = 0x10000001U;
  ordinary.set_base_privilege(pcpu::PrivilegeMode::User);
  ordinary.cop0.cause = 0x8000fc7cU;
  ordinary.cop0.bad_virtual_address = 0xdeadbeefU;
  ordinary.cop0.exception_base = ebase;
  ordinary.cop0.sccode = 0x13579bdfU;
  ordinary.hi = 0x11223344U;
  ordinary.lo = 0x55667788U;
  ordinary.ll_valid = true;
  ordinary.ll_address = 0x08801234U;
  ordinary.write_gpr(2U, 0x12345678U);
  const auto ordinary_result = interpreter.step(ordinary, memory);
  check(ordinary_result.status == pcpu::StepStatus::ExceptionEntered &&
            ordinary_result.raw_word == raw &&
            ordinary_result.instruction != nullptr &&
            ordinary_result.instruction->id ==
                psprecomp::allegrex::InstructionId::kBreak &&
            ordinary.cop0.epc == base &&
            ((ordinary.cop0.cause >> 2U) & 0x1fU) == 9U &&
            (ordinary.cop0.cause & 0x80000000U) == 0U &&
            (ordinary.cop0.cause & 0x0000fc00U) == 0x0000fc00U &&
            ordinary.cop0.status == 0x10000013U &&
            ordinary.cop0.bad_virtual_address == 0xdeadbeefU &&
            ordinary.cop0.sccode == 0x13579bdfU &&
            ordinary.effective_privilege() == pcpu::PrivilegeMode::Kernel &&
            ordinary.pending_exception && ordinary.runnable &&
            ordinary.pc == ebase && ordinary.next_pc == ebase + 4U &&
            !ordinary.in_delay_slot && ordinary.delay_slot_owner_pc == 0U &&
            ordinary.read_gpr(2U) == 0x12345678U &&
            ordinary.hi == 0x11223344U && ordinary.lo == 0x55667788U &&
            ordinary.ll_valid && ordinary.ll_address == 0x08801234U &&
            ordinary.fault.kind == pcpu::FaultKind::None,
        "ordinary BREAK did not atomically enter the guest breakpoint handler");

  memory.put_word(base, beq(0U, 0U, 2));
  memory.put_word(base + 4U, breakpoint(7U));
  pcpu::CpuState delay(pcpu::CoreId::Main, base);
  delay.set_base_privilege(pcpu::PrivilegeMode::User);
  delay.cop0.exception_base = ebase;
  delay.cop0.bad_virtual_address = 0xcafebabeU;
  delay.cop0.sccode = 0xa5a5a5a5U;
  check(interpreter.step(delay, memory).status == pcpu::StepStatus::Retired &&
            delay.pc == base + 4U && delay.in_delay_slot &&
            delay.delay_slot_owner_pc == base,
        "BREAK delay-slot setup did not retire the owning branch");
  const auto delay_result = interpreter.step(delay, memory);
  check(delay_result.status == pcpu::StepStatus::ExceptionEntered &&
            delay_result.raw_word == breakpoint(7U) &&
            delay.cop0.epc == base &&
            ((delay.cop0.cause >> 2U) & 0x1fU) == 9U &&
            (delay.cop0.cause & 0x80000000U) != 0U &&
            delay.cop0.status == 0x12U &&
            delay.cop0.sccode == 0xa5a5a5a5U &&
            delay.cop0.bad_virtual_address == 0xcafebabeU &&
            delay.effective_privilege() == pcpu::PrivilegeMode::Kernel &&
            delay.pending_exception && delay.pc == ebase &&
            delay.next_pc == ebase + 4U && !delay.in_delay_slot &&
            delay.delay_slot_owner_pc == 0U,
        "delay-slot BREAK lost branch EPC/BD or changed non-breakpoint state");

  memory.put_word(base + 8U, breakpoint(0xfffffU));
  pcpu::CpuState nested(pcpu::CoreId::Main, base + 8U);
  nested.in_delay_slot = true;
  nested.delay_slot_owner_pc = base + 4U;
  nested.cop0.status = (1U << 1U) | (1U << 22U) | 0x10000000U;
  nested.set_base_privilege(pcpu::PrivilegeMode::User);
  nested.cop0.cause = 0x80005554U;
  nested.cop0.epc = 0x81234560U;
  nested.cop0.bad_virtual_address = 0x76543210U;
  nested.cop0.sccode = 0x2468ace0U;
  const auto nested_result = interpreter.step(nested, memory);
  check(nested_result.status == pcpu::StepStatus::ExceptionEntered &&
            nested.cop0.epc == 0x81234560U &&
            ((nested.cop0.cause >> 2U) & 0x1fU) == 9U &&
            (nested.cop0.cause & 0x80000000U) != 0U &&
            (nested.cop0.cause & 0x00005500U) == 0x00005500U &&
            nested.cop0.status ==
                ((1U << 1U) | (1U << 22U) | 0x10000010U) &&
            nested.cop0.sccode == 0x2468ace0U &&
            nested.cop0.bad_virtual_address == 0x76543210U &&
            nested.effective_privilege() == pcpu::PrivilegeMode::Kernel &&
            nested.pending_exception && nested.pc == 0xbfc00200U &&
            nested.next_pc == 0xbfc00204U && !nested.in_delay_slot &&
            nested.delay_slot_owner_pc == 0U,
        "nested-EXL BREAK overwrote EPC/BD or changed SCCODE/BadVAddr");
}

void test_branch_and_likely_family() {
  constexpr std::uint32_t base = 0x3c00U;
  SparseMemory memory;
  memory.map_zero(base, 16U);
  pcpu::Interpreter interpreter;
  const auto check_branch = [&](const std::uint32_t word,
                                const std::uint32_t rs_value,
                                const bool taken, const bool likely,
                                const bool link, const char* message) {
    memory.put_word(base, word);
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.write_gpr(8U, rs_value);
    state.write_gpr(9U, rs_value);
    state.write_gpr(31U, 0xfeedfaceU);
    const auto result = interpreter.step(state, memory);
    const bool annulled = likely && !taken;
    check(result.status == pcpu::StepStatus::Retired &&
              state.pc == (annulled ? base + 8U : base + 4U) &&
              state.next_pc ==
                  (annulled ? base + 12U
                            : (taken ? base + 12U : base + 8U)) &&
              state.in_delay_slot == !annulled &&
              state.delay_slot_owner_pc == (annulled ? 0U : base) &&
              state.read_gpr(31U) ==
                  (link ? base + 8U : 0xfeedfaceU),
          message);
  };

  check_branch(branch(0x06U, 8U, 0U, 2), 0U, true, false, false,
               "blez zero did not take its delay slot");
  check_branch(branch(0x07U, 8U, 0U, 2), 0U, false, false, false,
               "bgtz zero did not fall through with a delay slot");
  check_branch(branch(0x01U, 8U, 0x00U, 2), 0xffffffffU, true, false,
               false, "bltz did not use signed comparison");
  check_branch(branch(0x01U, 8U, 0x01U, 2), 0xffffffffU, false, false,
               false, "bgez did not use signed comparison");
  check_branch(branch(0x01U, 8U, 0x02U, 2), 0U, false, true, false,
               "bltzl did not annul its untaken delay slot");
  check_branch(branch(0x01U, 8U, 0x03U, 2), 0U, true, true, false,
               "bgezl did not execute its taken delay slot");
  check_branch(branch(0x01U, 8U, 0x10U, 2), 0U, false, false, true,
               "bltzal did not link before an untaken delayed branch");
  check_branch(branch(0x01U, 8U, 0x11U, 2), 0xffffffffU, false, false,
               true, "bgezal did not link before an untaken delayed branch");
  check_branch(branch(0x01U, 8U, 0x12U, 2), 0U, false, true, true,
               "bltzall did not link while annulling an untaken delay slot");
  check_branch(branch(0x01U, 8U, 0x13U, 2), 0xffffffffU, false, true,
               true, "bgezall did not link while annulling an untaken delay slot");
  check_branch(branch(0x14U, 8U, 9U, 2), 7U, true, true, false,
               "beql did not execute its taken delay slot");
  check_branch(branch(0x15U, 8U, 9U, 2), 7U, false, true, false,
               "bnel did not annul its untaken delay slot");
  check_branch(branch(0x16U, 8U, 0U, 2), 1U, false, true, false,
               "blezl did not annul its untaken delay slot");
  check_branch(branch(0x17U, 8U, 0U, 2), 1U, true, true, false,
               "bgtzl did not execute its taken delay slot");

  // A taken likely branch is an ordinary delayed branch for exception
  // purposes: the delay-slot fault belongs to the branch and sets Cause.BD.
  memory.put_word(base, branch(0x14U, 8U, 9U, 2));
  memory.put_word(base + 4U, lw(10U, 0U, 3));
  pcpu::CpuState delay_fault(pcpu::CoreId::Main, base);
  delay_fault.write_gpr(8U, 1U);
  delay_fault.write_gpr(9U, 1U);
  check(interpreter.step(delay_fault, memory).status ==
                pcpu::StepStatus::Retired &&
            interpreter.step(delay_fault, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            delay_fault.cop0.epc == base &&
            (delay_fault.cop0.cause & 0x80000000U) != 0U,
        "taken branch-likely delay fault lost EPC/BD ownership");
}

void test_nontrapping_integer_alu_family() {
  constexpr std::uint32_t base = 0x3d00U;
  SparseMemory memory;
  memory.map_zero(base, 4U);
  pcpu::Interpreter interpreter;
  const auto execute = [&](const std::uint32_t word,
                           const std::uint32_t left,
                           const std::uint32_t right,
                           const std::uint32_t destination = 0U) {
    memory.put_word(base, word);
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.write_gpr(8U, left);
    state.write_gpr(9U, right);
    state.write_gpr(10U, destination);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired,
          "non-trapping integer ALU instruction faulted");
    return state.read_gpr(10U);
  };

  check(execute(r_word(0x02U, 0U, 8U, 10U, 4U), 0x80000001U, 0U) ==
            0x08000000U,
        "srl diverged");
  check(execute(r_word(0x02U, 1U, 8U, 10U, 4U), 0x80000001U, 0U) ==
            0x18000000U,
        "rotr diverged");
  check(execute(r_word(0x03U, 0U, 8U, 10U, 4U), 0x80000001U, 0U) ==
            0xf8000000U,
        "sra diverged");
  check(execute(r_word(0x04U, 9U, 8U, 10U), 0x80000001U, 33U) == 2U,
        "sllv did not mask its shift count");
  check(execute(r_word(0x06U, 9U, 8U, 10U), 0x80000001U, 33U) ==
            0x40000000U,
        "srlv did not mask its shift count");
  check(execute(r_word(0x06U, 9U, 8U, 10U, 1U), 0x80000001U, 4U) ==
            0x18000000U,
        "rotrv diverged");
  check(execute(r_word(0x07U, 9U, 8U, 10U), 0x80000001U, 4U) ==
            0xf8000000U,
        "srav diverged");

  check(execute(r_word(0x0aU, 8U, 9U, 10U), 0x12345678U, 0U,
                0xfeedfaceU) == 0x12345678U &&
            execute(r_word(0x0aU, 8U, 9U, 10U), 0x12345678U, 1U,
                    0xfeedfaceU) == 0xfeedfaceU &&
            execute(r_word(0x0bU, 8U, 9U, 10U), 0x12345678U, 1U,
                    0xfeedfaceU) == 0x12345678U,
        "movz/movn conditional write semantics diverged");
  check(execute(r_word(0x16U, 8U, 0U, 10U), 0x000fffffU, 0U) == 12U &&
            execute(r_word(0x17U, 8U, 0U, 10U), 0xfff00000U, 0U) == 12U &&
            execute(r_word(0x16U, 8U, 0U, 10U), 0U, 0U) == 32U &&
            execute(r_word(0x17U, 8U, 0U, 10U), 0xffffffffU, 0U) == 32U,
        "clz/clo edge semantics diverged");

  check(execute(r_word(0x24U, 8U, 9U, 10U), 0xf0f00f0fU,
                0x0ff0ff00U) == 0x00f00f00U &&
            execute(r_word(0x25U, 8U, 9U, 10U), 0xf0f00f0fU,
                    0x0ff0ff00U) == 0xfff0ff0fU &&
            execute(r_word(0x26U, 8U, 9U, 10U), 0xf0f00f0fU,
                    0x0ff0ff00U) == 0xff00f00fU &&
            execute(r_word(0x27U, 8U, 9U, 10U), 0xf0f00f0fU,
                    0x0ff0ff00U) == 0x000f00f0U,
        "logical register operations diverged");
  check(execute(r_word(0x2aU, 8U, 9U, 10U), 0xffffffffU, 1U) == 1U &&
            execute(r_word(0x2bU, 8U, 9U, 10U), 0xffffffffU, 0U) == 0U &&
            execute(r_word(0x2cU, 8U, 9U, 10U), 0xffffffffU, 1U) == 1U &&
            execute(r_word(0x2dU, 8U, 9U, 10U), 0xffffffffU, 1U) ==
                0xffffffffU,
        "signed/unsigned comparison or min/max semantics diverged");

  check(execute(i_word(0x0aU, 8U, 10U, 1U), 0xffffffffU, 0U) == 1U &&
            execute(i_word(0x0bU, 8U, 10U, 0xffffU), 0xfffffffeU, 0U) ==
                1U &&
            execute(i_word(0x0cU, 8U, 10U, 0x00ffU), 0xffff1234U, 0U) ==
                0x34U &&
            execute(i_word(0x0dU, 8U, 10U, 0x8001U), 0x12340000U, 0U) ==
                0x12348001U &&
            execute(i_word(0x0eU, 8U, 10U, 0xffffU), 0xffff0000U, 0U) ==
                0xffffffffU,
        "immediate ALU sign/zero extension diverged");
}

void test_signed_overflow_arithmetic_family() {
  constexpr std::uint32_t base = 0x3dc0U;
  constexpr std::uint32_t ebase = 0x88000180U;
  SparseMemory memory;
  memory.map_zero(base, 0x20U);
  pcpu::Interpreter interpreter;

  struct NormalVector final {
    std::uint32_t word;
    std::uint32_t left;
    std::uint32_t right;
    std::uint32_t expected;
  };
  constexpr NormalVector normal_vectors[] = {
      {r_word(0x20U, 8U, 9U, 10U), 0x7ffffffeU, 1U, 0x7fffffffU},
      {r_word(0x20U, 8U, 9U, 10U), 0xfffffffeU, 0xffffffffU,
       0xfffffffdU},
      {r_word(0x22U, 8U, 9U, 10U), 0x80000001U, 1U, 0x80000000U},
      {r_word(0x22U, 8U, 9U, 10U), 0x7ffffffeU, 0xffffffffU,
       0x7fffffffU},
      {i_word(0x08U, 8U, 10U, 1U), 0x7ffffffeU, 0U, 0x7fffffffU},
      {i_word(0x08U, 8U, 10U, 0xffffU), 0x80000001U, 0U,
       0x80000000U},
  };
  for (const auto core : {pcpu::CoreId::Main, pcpu::CoreId::MediaEngine}) {
    for (const auto& vector : normal_vectors) {
      memory.put_word(base, vector.word);
      pcpu::CpuState state(core, base);
      state.write_gpr(8U, vector.left);
      state.write_gpr(9U, vector.right);
      state.write_gpr(10U, 0xfeedfaceU);
      check(interpreter.step(state, memory).status ==
                    pcpu::StepStatus::Retired &&
                state.read_gpr(10U) == vector.expected &&
                state.pc == base + 4U && state.next_pc == base + 8U &&
                !state.pending_exception,
            "non-overflowing ADD/ADDI/SUB diverged across CPU profiles");
    }
  }

  struct OverflowVector final {
    std::uint32_t word;
    std::uint32_t left;
    std::uint32_t right;
  };
  constexpr OverflowVector overflow_vectors[] = {
      {r_word(0x20U, 8U, 9U, 10U), 0x7fffffffU, 1U},
      {r_word(0x20U, 8U, 9U, 8U), 0x80000000U, 0xffffffffU},
      {r_word(0x22U, 8U, 9U, 9U), 0x80000000U, 1U},
      {r_word(0x22U, 8U, 9U, 0U), 0x7fffffffU, 0xffffffffU},
      {i_word(0x08U, 8U, 8U, 1U), 0x7fffffffU, 0U},
      {i_word(0x08U, 8U, 0U, 0xffffU), 0x80000000U, 0U},
  };
  for (const auto& vector : overflow_vectors) {
    memory.put_word(base, vector.word);
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.cop0.status = 0x10000001U;
    state.set_base_privilege(pcpu::PrivilegeMode::User);
    state.cop0.cause = 0x0000fc7cU;
    state.cop0.bad_virtual_address = 0xdeadbeefU;
    state.cop0.exception_base = ebase;
    state.cop0.sccode = 0x2468ace0U;
    state.write_gpr(10U, 0xfeedfaceU);
    state.write_gpr(8U, vector.left);
    state.write_gpr(9U, vector.right);
    state.hi = 0x11223344U;
    state.lo = 0x55667788U;
    state.ll_valid = true;
    state.ll_address = 0x08801234U;
    state.write_fpr(31U, 0x7fa12345U);
    state.cop1.fcr31 = 0x0181ffffU;
    state.vfpu.source_prefix = {0x12345U, true, true};
    state.vfpu.target_prefix = {0x54321U, true, true};
    state.vfpu.destination_prefix = {0x987U, true, true};
    state.provenance = {"overflow.prx", ".text", "pinned overflow vector",
                        "sha256:overflow", "loader", 17U};
    state.retired_cycles = 41U;
    const auto gprs_before = state.gpr;
    const auto fprs_before = state.cop1.fpr;
    const auto result = interpreter.step(state, memory);
    check(result.status == pcpu::StepStatus::ExceptionEntered &&
              result.raw_word == vector.word &&
              result.instruction != nullptr &&
              ((state.cop0.cause >> 2U) & 0x1fU) == 12U &&
              (state.cop0.cause & 0x80000000U) == 0U &&
              (state.cop0.cause & 0x0000fc00U) == 0x0000fc00U &&
              state.cop0.epc == base &&
              state.cop0.status == 0x10000013U &&
              state.cop0.bad_virtual_address == 0xdeadbeefU &&
              state.cop0.sccode == 0x2468ace0U &&
              state.pc == ebase && state.next_pc == ebase + 4U &&
              state.gpr == gprs_before &&
              state.hi == 0x11223344U && state.lo == 0x55667788U &&
              state.ll_valid && state.ll_address == 0x08801234U &&
              state.cop1.fpr == fprs_before &&
              state.cop1.fcr31 == 0x0181ffffU &&
              state.vfpu.source_prefix.raw == 0x12345U &&
              state.vfpu.source_prefix.valid &&
              state.vfpu.source_prefix.pending &&
              state.vfpu.target_prefix.raw == 0x54321U &&
              state.vfpu.target_prefix.valid &&
              state.vfpu.target_prefix.pending &&
              state.vfpu.destination_prefix.raw == 0x987U &&
              state.vfpu.destination_prefix.valid &&
              state.vfpu.destination_prefix.pending &&
              state.provenance.module == "overflow.prx" &&
              state.provenance.segment == ".text" &&
              state.provenance.edge == "pinned overflow vector" &&
              state.provenance.post_relocation_digest ==
                  "sha256:overflow" &&
              state.provenance.last_executable_writer == "loader" &&
              state.provenance.instruction_visibility_epoch == 17U &&
              state.retired_cycles == 41U &&
              state.pending_exception && state.runnable &&
              state.fault.kind == pcpu::FaultKind::None,
          "signed arithmetic overflow did not enter ExcCode 12 before effects");
  }

  memory.put_word(base, beq(0U, 0U, 2));
  memory.put_word(base + 4U, r_word(0x20U, 8U, 9U, 10U));
  pcpu::CpuState delay(pcpu::CoreId::Main, base);
  delay.cop0.exception_base = ebase;
  delay.write_gpr(8U, 0x7fffffffU);
  delay.write_gpr(9U, 1U);
  delay.write_gpr(10U, 0xfeedfaceU);
  check(interpreter.step(delay, memory).status == pcpu::StepStatus::Retired &&
            interpreter.step(delay, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            delay.cop0.epc == base &&
            ((delay.cop0.cause >> 2U) & 0x1fU) == 12U &&
            (delay.cop0.cause & 0x80000000U) != 0U &&
            delay.read_gpr(10U) == 0xfeedfaceU &&
            delay.pc == ebase && delay.next_pc == ebase + 4U &&
            !delay.in_delay_slot && delay.delay_slot_owner_pc == 0U,
        "delay-slot arithmetic overflow lost owner EPC/BD or wrote RD");

  memory.put_word(base + 8U, i_word(0x08U, 8U, 10U, 1U));
  pcpu::CpuState nested(pcpu::CoreId::MediaEngine, base + 8U);
  nested.cop0.status = (1U << 1U) | (1U << 22U);
  nested.cop0.cause = 0x80005554U;
  nested.cop0.epc = 0x81234560U;
  nested.write_gpr(8U, 0x7fffffffU);
  nested.write_gpr(10U, 0xfeedfaceU);
  check(interpreter.step(nested, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            nested.cop0.epc == 0x81234560U &&
            ((nested.cop0.cause >> 2U) & 0x1fU) == 12U &&
            (nested.cop0.cause & 0x80000000U) != 0U &&
            nested.read_gpr(10U) == 0xfeedfaceU &&
            nested.pc == 0xbfc00200U &&
            nested.next_pc == 0xbfc00204U,
        "nested-EXL arithmetic overflow overwrote EPC/BD or destination");
}

void test_multiply_divide_unit_family() {
  constexpr std::uint32_t base = 0x3e00U;
  SparseMemory memory;
  memory.map_zero(base, 4U);
  pcpu::Interpreter interpreter;
  struct MduResult final {
    std::uint32_t hi;
    std::uint32_t lo;
    std::uint32_t destination;
  };
  const auto execute = [&](const std::uint32_t word,
                           const std::uint32_t left,
                           const std::uint32_t right,
                           const std::uint32_t initial_hi = 0U,
                           const std::uint32_t initial_lo = 0U) {
    memory.put_word(base, word);
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.write_gpr(8U, left);
    state.write_gpr(9U, right);
    state.write_gpr(10U, 0xfeedfaceU);
    state.hi = initial_hi;
    state.lo = initial_lo;
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired,
          "multiply/divide unit instruction faulted");
    return MduResult{state.hi, state.lo, state.read_gpr(10U)};
  };

  const auto mfhi = execute(r_word(0x10U, 0U, 0U, 10U), 0U, 0U,
                            0x12345678U, 0x9abcdef0U);
  const auto mthi = execute(r_word(0x11U, 8U, 0U, 0U), 0x0badc0deU, 0U,
                            0x12345678U, 0x9abcdef0U);
  const auto mflo = execute(r_word(0x12U, 0U, 0U, 10U), 0U, 0U,
                            0x12345678U, 0x9abcdef0U);
  const auto mtlo = execute(r_word(0x13U, 8U, 0U, 0U), 0x0badc0deU, 0U,
                            0x12345678U, 0x9abcdef0U);
  check(mfhi.destination == 0x12345678U &&
            mfhi.lo == 0x9abcdef0U &&
            mthi.hi == 0x0badc0deU && mthi.lo == 0x9abcdef0U &&
            mflo.destination == 0x9abcdef0U &&
            mflo.hi == 0x12345678U &&
            mtlo.hi == 0x12345678U && mtlo.lo == 0x0badc0deU,
        "HI/LO transfer instructions changed the wrong half or register");

  const auto mult = execute(r_word(0x18U, 8U, 9U, 0U), 0xfffffffeU, 3U);
  const auto multu = execute(r_word(0x19U, 8U, 9U, 0U), 0xfffffffeU, 3U);
  check(mult.hi == 0xffffffffU && mult.lo == 0xfffffffaU &&
            multu.hi == 2U && multu.lo == 0xfffffffaU,
        "signed/unsigned 32x32 multiplication diverged");

  struct AccumulateVector final {
    std::uint32_t initial_lo;
    std::uint32_t initial_hi;
    std::uint32_t left;
    std::uint32_t right;
    std::uint64_t madd;
    std::uint64_t maddu;
    std::uint64_t msub;
    std::uint64_t msubu;
  };
  // All seven defined rows in the hardware-derived cpu_alu accumulator table.
  // Its source mistakenly loops over an eighth out-of-bounds row, so that
  // non-authoritative output is deliberately excluded.
  constexpr AccumulateVector accumulate_vectors[] = {
      {1U, 2U, 3U, 4U, 8589934605ULL, 8589934605ULL, 8589934581ULL,
       8589934581ULL},
      {0xffffffffU, 0xfffffffeU, 0xfffffffdU, 0xfffffffcU,
       18446744069414584331ULL, 18446744039349813259ULL,
       18446744069414584307ULL, 25769803763ULL},
      {0x80000000U, 0x8fffffffU, 0x10000000U, 0x42385722U,
       10674522264860360704ULL, 10674522264860360704ULL,
       10078064813767917568ULL, 10078064813767917568ULL},
      {0x10000000U, 0x1fffffffU, 0x70000000U, 0x72233411U,
       5904050639243051008ULL, 5904050639243051008ULL,
       17154379444840824832ULL, 17154379444840824832ULL},
      {0x12345678U, 0x8fffffffU, 0x00033333U, 0xffffffffU,
       10376293537471865669ULL, 10377194256538346309ULL,
       10376293537472285099ULL, 10375392818405804459ULL},
      {0xffffffffU, 0x00fffff0U, 0x80000000U, 0xffffffffU,
       72057531760902143ULL, 9295429564320710655ULL, 72057527465934847ULL,
       9295429568615677951ULL},
      {0U, 0U, 0U, 1U, 0ULL, 0ULL, 0ULL, 0ULL},
  };
  const auto combined = [](const MduResult& result) {
    return (static_cast<std::uint64_t>(result.hi) << 32U) | result.lo;
  };
  for (const auto& vector : accumulate_vectors) {
    const auto madd = execute(r_word(0x1cU, 8U, 9U, 0U), vector.left,
                              vector.right, vector.initial_hi,
                              vector.initial_lo);
    const auto maddu = execute(r_word(0x1dU, 8U, 9U, 0U), vector.left,
                               vector.right, vector.initial_hi,
                               vector.initial_lo);
    const auto msub = execute(r_word(0x2eU, 8U, 9U, 0U), vector.left,
                              vector.right, vector.initial_hi,
                              vector.initial_lo);
    const auto msubu = execute(r_word(0x2fU, 8U, 9U, 0U), vector.left,
                               vector.right, vector.initial_hi,
                               vector.initial_lo);
    check(combined(madd) == vector.madd && combined(maddu) == vector.maddu &&
              combined(msub) == vector.msub &&
              combined(msubu) == vector.msubu,
          "hardware-derived HI/LO accumulator vector diverged");
  }

  const auto div_negative =
      execute(r_word(0x1aU, 8U, 9U, 0U), 0xffffff9cU, 3U);
  const auto div_corpus_conflict =
      execute(r_word(0x1aU, 8U, 9U, 0U), 1U, 0xffffffffU);
  const auto div_remainder =
      execute(r_word(0x1aU, 8U, 9U, 0U), 100U, 3U);
  const auto divu =
      execute(r_word(0x1bU, 8U, 9U, 0U), 0x80000000U, 0xffffffffU);
  check(div_negative.hi == 0xffffffffU &&
            div_negative.lo == 0xffffffdfU &&
            div_corpus_conflict.hi == 0U &&
            div_corpus_conflict.lo == 0xffffffffU &&
            div_remainder.hi == 1U && div_remainder.lo == 33U &&
            divu.hi == 0x80000000U && divu.lo == 0U,
        "normal or hardware-derived division vectors diverged");

  // cpu_alu.expected cannot report HI for DIV(1,-1): its signed LO=-1 is
  // converted to 64 bits before OR-packing and forces the printed upper half
  // to ones. The separate hardware record confirms HI=0, so the packed corpus
  // row is not conflicting evidence.

  // Exact hardware-observed exceptional-input vectors. Keep them out of host
  // / and % so neither signed overflow nor division by zero reaches host UB.
  const auto div_zero_positive =
      execute(r_word(0x1aU, 8U, 9U, 0U), 0x1234U, 0U);
  const auto div_zero_negative =
      execute(r_word(0x1aU, 8U, 9U, 0U), 0xfffffff0U, 0U);
  const auto divu_zero_small =
      execute(r_word(0x1bU, 8U, 9U, 0U), 0xffffU, 0U);
  const auto divu_zero_large =
      execute(r_word(0x1bU, 8U, 9U, 0U), 0x10000U, 0U);
  const auto div_overflow = execute(r_word(0x1aU, 8U, 9U, 0U),
                                    0x80000000U, 0xffffffffU);
  check(div_zero_positive.hi == 0x1234U &&
            div_zero_positive.lo == 0xffffffffU &&
            div_zero_negative.hi == 0xfffffff0U &&
            div_zero_negative.lo == 1U &&
            divu_zero_small.hi == 0xffffU &&
            divu_zero_small.lo == 0xffffU &&
            divu_zero_large.hi == 0x10000U &&
            divu_zero_large.lo == 0xffffffffU &&
            div_overflow.hi == 0U &&
            div_overflow.lo == 0x80000000U,
        "hardware-derived exceptional division policy diverged");
}

void test_special3_scalar_family() {
  constexpr std::uint32_t base = 0x3e80U;
  SparseMemory memory;
  memory.map_zero(base, 4U);
  pcpu::Interpreter interpreter;
  const auto execute = [&](const std::uint32_t word,
                           const std::uint32_t source,
                           const std::uint32_t destination) {
    memory.put_word(base, word);
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.write_gpr(8U, source);
    state.write_gpr(10U, destination);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired,
          "SPECIAL3 scalar instruction faulted");
    return state.read_gpr(10U);
  };

  const auto ext = special3_word(0x7c000000U, 8U, 10U, 16U, 6U);
  check(execute(ext, 0U, 0xffffffffU) == 0U &&
            execute(ext, 0xfedcba98U, 0x12345678U) == 0x000172eaU &&
            execute(ext, 0xffffffffU, 0U) == 0x0001ffffU,
        "hardware-derived EXT vectors diverged");

  const auto ins = special3_word(0x7c000004U, 8U, 10U, 16U, 4U);
  check(execute(ins, 0U, 0xffffffffU) == 0xfffe000fU &&
            execute(ins, 0xfedcba98U, 0x12345678U) == 0x1235a988U &&
            execute(ins, 0xffffffffU, 0U) == 0x0001fff0U,
        "hardware-derived INS vectors diverged");

  const auto unary = [](const std::uint32_t match) {
    return match | (8U << 16U) | (10U << 11U);
  };
  constexpr std::uint32_t unary_inputs[] = {
      0x00000000U, 0x00000001U, 0x00000002U, 0x00000081U,
      0x0000007fU, 0x00008123U, 0x00007fffU, 0x7fffffffU,
      0xffffffffU, 0xfffffffeU, 0x80000000U};
  constexpr std::uint32_t seb_expected[] = {
      0x00000000U, 0x00000001U, 0x00000002U, 0xffffff81U,
      0x0000007fU, 0x00000023U, 0xffffffffU, 0xffffffffU,
      0xffffffffU, 0xfffffffeU, 0x00000000U};
  constexpr std::uint32_t seh_expected[] = {
      0x00000000U, 0x00000001U, 0x00000002U, 0x00000081U,
      0x0000007fU, 0xffff8123U, 0x00007fffU, 0xffffffffU,
      0xffffffffU, 0xfffffffeU, 0x00000000U};
  constexpr std::uint32_t bitrev_expected[] = {
      0x00000000U, 0x80000000U, 0x40000000U, 0x81000000U,
      0xfe000000U, 0xc4810000U, 0xfffe0000U, 0xfffffffeU,
      0xffffffffU, 0x7fffffffU, 0x00000001U};
  constexpr std::uint32_t wsbh_expected[] = {
      0x00000000U, 0x00000100U, 0x00000200U, 0x00008100U,
      0x00007f00U, 0x00002381U, 0x0000ff7fU, 0xff7fffffU,
      0xffffffffU, 0xfffffeffU, 0x00800000U};
  constexpr std::uint32_t wsbw_expected[] = {
      0x00000000U, 0x01000000U, 0x02000000U, 0x81000000U,
      0x7f000000U, 0x23810000U, 0xff7f0000U, 0xffffff7fU,
      0xffffffffU, 0xfeffffffU, 0x00000080U};
  for (std::size_t index = 0;
       index < sizeof(unary_inputs) / sizeof(unary_inputs[0]); ++index) {
    check(execute(unary(0x7c000420U), unary_inputs[index], 0U) ==
                  seb_expected[index] &&
              execute(unary(0x7c000620U), unary_inputs[index], 0U) ==
                  seh_expected[index] &&
              execute(unary(0x7c000520U), unary_inputs[index], 0U) ==
                  bitrev_expected[index] &&
              execute(unary(0x7c0000a0U), unary_inputs[index], 0U) ==
                  wsbh_expected[index] &&
              execute(unary(0x7c0000e0U), unary_inputs[index], 0U) ==
                  wsbw_expected[index],
          "hardware-derived SPECIAL3 unary vector diverged");
  }

  const auto check_unpredictable = [&](const std::uint32_t word,
                                       const char* message) {
    memory.put_word(base, word);
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.write_gpr(8U, 0xffffffffU);
    state.write_gpr(10U, 0x12345678U);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Faulted &&
              state.fault.kind == pcpu::FaultKind::UnpredictableInstruction &&
              state.pc == base && state.read_gpr(10U) == 0x12345678U,
          message);
  };
  check_unpredictable(special3_word(0x7c000000U, 8U, 10U, 1U, 31U),
                      "UNPREDICTABLE EXT range did not fail before effects");
  check_unpredictable(special3_word(0x7c000004U, 8U, 10U, 3U, 4U),
                      "UNPREDICTABLE INS range did not fail before effects");
}

void test_scalar_byte_halfword_memory_family() {
  constexpr std::uint32_t base = 0x3f00U;
  constexpr std::uint32_t data = 0x0200U;
  SparseMemory memory;
  memory.map_zero(base, 0x40U);
  memory.map_zero(data, 4U);
  memory.put_word(data, 0x80ff7f01U);
  const std::uint32_t program[] = {
      i_word(0x20U, 8U, 10U, 3U), i_word(0x24U, 8U, 11U, 2U),
      i_word(0x21U, 8U, 12U, 2U), i_word(0x25U, 8U, 13U, 2U),
      i_word(0x28U, 8U, 9U, 1U),  i_word(0x29U, 8U, 9U, 2U),
  };
  for (std::size_t index = 0; index < sizeof(program) / sizeof(program[0]);
       ++index) {
    memory.put_word(base + static_cast<std::uint32_t>(index * 4U),
                    program[index]);
  }
  pcpu::CpuState state(pcpu::CoreId::Main, base);
  state.write_gpr(8U, data);
  state.write_gpr(9U, 0xa1b2c3d4U);
  pcpu::Interpreter interpreter;
  for (std::size_t index = 0; index < sizeof(program) / sizeof(program[0]);
       ++index) {
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired,
          "scalar byte/halfword memory instruction faulted");
  }
  check(state.read_gpr(10U) == 0xffffff80U &&
            state.read_gpr(11U) == 0xffU &&
            state.read_gpr(12U) == 0xffff80ffU &&
            state.read_gpr(13U) == 0x80ffU,
        "byte/halfword sign or zero extension diverged");
  check(memory.word(data) == 0xc3d4d401U,
        "byte/halfword stores did not preserve neighboring bytes");

  memory.put_word(base + 0x18U, i_word(0x24U, 8U, 14U, 0x0204U));
  pcpu::CpuState wrapped_address(pcpu::CoreId::Main, base + 0x18U);
  wrapped_address.write_gpr(8U, 0xfffffffcU);
  check(interpreter.step(wrapped_address, memory).status ==
                pcpu::StepStatus::Retired &&
            wrapped_address.read_gpr(14U) == 1U,
        "scalar-memory effective address did not wrap modulo 2^32");

  // The generic memory contract preflights the whole access, so a failed
  // aligned halfword store cannot leave its first byte modified.
  memory.map_zero(data + 4U, 1U);
  memory.put_word(base + 0x20U, i_word(0x29U, 8U, 9U, 4U));
  pcpu::CpuState partial_store(pcpu::CoreId::Main, base + 0x20U);
  partial_store.write_gpr(8U, data);
  partial_store.write_gpr(9U, 0x11223344U);
  check(interpreter.step(partial_store, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((partial_store.cop0.cause >> 2U) & 0x1fU) == 5U &&
            memory.byte(data + 4U) == 0U,
        "failed halfword store was not atomic before AdES");
}

void test_ll_sc_post_ipl_model_boundary_preserves_pre_effect_state() {
  const auto profile = psprecomp::machine::MachineProfile::locked_01g_661(
      psprecomp::memory::kPostIplBootDataWindowMinimumReachedExtent);
  auto config = psprecomp::memory::PostIplBootDataWindowConfig{
      std::vector<std::uint8_t>(
          psprecomp::memory::kPostIplBootDataWindowMinimumReachedExtent, 0U),
      "llsc-post-ipl-profile",
      "llsc-post-ipl-evidence"};
  config.initial_bytes[0x200U] = 0x44U;
  config.initial_bytes[0x201U] = 0x33U;
  config.initial_bytes[0x202U] = 0x22U;
  config.initial_bytes[0x203U] = 0x11U;
  psprecomp::memory::MachineMemory memory(
      profile, psprecomp::memory::CacheProfile{}, std::move(config), nullptr);
  pcpu::MemoryFault fault;
  constexpr std::uint32_t code = psprecomp::memory::kMainRamPhysicalBase + 0x6000U;
  check(memory.device_write(code, ll(2U, 8U, 0), 4U, fault) &&
            memory.device_write(code + 4U, sc(2U, 8U, 0), 4U, fault),
        "failed to install LL/SC post-IPL boundary program");

  pcpu::Interpreter interpreter;
  pcpu::CpuState ll_state(pcpu::CoreId::Main, code);
  ll_state.write_gpr(8U, 0xbfc00200U);
  ll_state.write_gpr(2U, 0xa5a5a5a5U);
  const auto ll_before = ll_state;
  const auto ll_result = interpreter.step(ll_state, memory);
  check(ll_result.status == pcpu::StepStatus::Faulted &&
            ll_state.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
            ll_state.fault.address == 0xbfc00200U &&
            ll_state.pc == ll_before.pc &&
            ll_state.next_pc == ll_before.next_pc &&
            ll_state.read_gpr(2U) == 0xa5a5a5a5U &&
            !ll_state.ll_valid,
        "post-IPL LL boundary changed RT/reservation/PC before rejection");

  pcpu::CpuState sc_state(pcpu::CoreId::Main, code + 4U);
  sc_state.write_gpr(8U, 0xbfc00220U);
  sc_state.write_gpr(2U, 0xdeadbeefU);
  sc_state.ll_valid = true;
  sc_state.ll_address = 0xbfc00220U;
  const auto sc_before = sc_state;
  const auto sc_result = interpreter.step(sc_state, memory);
  std::uint32_t observed = 0U;
  check(memory.device_read(0x1fc00220U, 4U, observed, fault), fault.message);
  check(sc_result.status == pcpu::StepStatus::Faulted &&
            sc_state.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
            sc_state.fault.address == 0xbfc00220U &&
            sc_state.pc == sc_before.pc &&
            sc_state.next_pc == sc_before.next_pc &&
            sc_state.read_gpr(2U) == 0xdeadbeefU &&
            sc_state.ll_valid && sc_state.ll_address == 0xbfc00220U &&
            observed == 0U,
        "post-IPL SC boundary changed RT/reservation/PC/memory before rejection");

  pcpu::CpuState failed_sc(pcpu::CoreId::Main, code + 4U);
  failed_sc.write_gpr(8U, 0xbfc00224U);
  failed_sc.write_gpr(2U, 0xcafebabeU);
  const auto failed_before = failed_sc;
  const auto failed_result = interpreter.step(failed_sc, memory);
  check(memory.device_read(0x1fc00224U, 4U, observed, fault), fault.message);
  check(failed_result.status == pcpu::StepStatus::Faulted &&
            failed_sc.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
            failed_sc.pc == failed_before.pc &&
            failed_sc.next_pc == failed_before.next_pc &&
            failed_sc.read_gpr(2U) == 0xcafebabeU &&
            !failed_sc.ll_valid && observed == 0U,
        "post-IPL SC without reservation wrote RT/memory or advanced before rejection");
}

void test_ll_sc_machine_memory_cached_main_ram_regression() {
  const auto profile = psprecomp::machine::MachineProfile::locked_01g_661(0U);
  psprecomp::memory::MachineMemory memory(profile);
  pcpu::MemoryFault fault;
  constexpr std::uint32_t code = psprecomp::memory::kMainRamPhysicalBase + 0x7000U;
  constexpr std::uint32_t data = psprecomp::memory::kMainRamPhysicalBase + 0x7100U;
  check(memory.device_write(code, ll(2U, 8U, 0), 4U, fault) &&
            memory.device_write(code + 4U, sc(2U, 8U, 0), 4U, fault) &&
            memory.device_write(data, 0x11223344U, 4U, fault),
        "failed to install LL/SC cached Main RAM regression program");

  pcpu::Interpreter interpreter;
  pcpu::CpuState state(pcpu::CoreId::Main, code);
  state.write_gpr(8U, data);
  check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            state.read_gpr(2U) == 0x11223344U &&
            state.ll_valid && state.ll_address == data,
        "MachineMemory cached Main RAM LL no longer establishes a reservation");
  state.write_gpr(2U, 0xaabbccddU);
  check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            state.read_gpr(2U) == 1U && !state.ll_valid,
        "MachineMemory cached Main RAM SC no longer reports success");
  check(memory.cache_operation(
            state, psprecomp::memory::CacheOperation::DataWriteback, data,
            4U, fault),
        fault.message);
  std::uint32_t physical = 0U;
  check(memory.device_read(data, 4U, physical, fault) &&
            physical == 0xaabbccddU,
        "MachineMemory cached Main RAM SC did not preserve write semantics");
}

void test_ll_sc_same_agent_reservation_family() {
  // HW-CPU-002-LLSC-001/-002 (RESOLVED) cover only the same-agent case in
  // aligned module-owned user RAM; cross-agent invalidation stays gated on
  // HW-CACHE-002 and is not exercised here.
  constexpr std::uint32_t base = 0x5000U;
  constexpr std::uint32_t data = 0x0280U;
  SparseMemory memory;
  memory.map_zero(base, 0x40U);
  memory.map_zero(data, 4096U + 4U);
  pcpu::Interpreter interpreter;

  // LL followed by an SC to the same address: baseline case, SC=1 and the
  // store commits.
  memory.put_word(data, 0x11111111U);
  memory.put_word(base, ll(8U, 9U, 0));
  memory.put_word(base + 4U, sc(10U, 9U, 0));
  pcpu::CpuState success(pcpu::CoreId::Main, base);
  success.write_gpr(9U, data);
  success.write_gpr(10U, 0x99999999U);
  check(interpreter.step(success, memory).status == pcpu::StepStatus::Retired,
        "LL faulted on an aligned same-agent word");
  check(success.read_gpr(8U) == 0x11111111U && success.ll_valid &&
            success.ll_address == data,
        "LL did not load the word and arm the reservation");
  check(interpreter.step(success, memory).status == pcpu::StepStatus::Retired,
        "SC faulted against its own fresh reservation");
  check(success.read_gpr(10U) == 1U && memory.word(data) == 0x99999999U &&
            !success.ll_valid,
        "SC against a matching fresh reservation did not succeed and store");

  // SC with no prior LL: the reservation starts invalid, so SC must fail and
  // must not store.
  memory.put_word(data, 0x22222222U);
  memory.put_word(base + 8U, sc(11U, 9U, 0));
  pcpu::CpuState no_reservation(pcpu::CoreId::Main, base + 8U);
  no_reservation.write_gpr(9U, data);
  no_reservation.write_gpr(11U, 0xdeadbeefU);
  check(interpreter.step(no_reservation, memory).status ==
                pcpu::StepStatus::Retired,
        "SC without a prior LL faulted instead of failing closed");
  check(no_reservation.read_gpr(11U) == 0U && memory.word(data) == 0x22222222U,
        "SC without a prior LL wrote 1 or stored");

  // LL at one address, SC at a different address: the reservation is armed
  // but does not match, so SC must fail and must not store.
  constexpr std::uint32_t other = data + 4096U;
  memory.put_word(data, 0x33333333U);
  memory.put_word(other, 0x44444444U);
  memory.put_word(base + 0xcU, ll(8U, 9U, 0));
  memory.put_word(base + 0x10U, sc(12U, 9U, 4096));
  pcpu::CpuState mismatched(pcpu::CoreId::Main, base + 0xcU);
  mismatched.write_gpr(9U, data);
  mismatched.write_gpr(12U, 0xcafef00dU);
  check(interpreter.step(mismatched, memory).status ==
                pcpu::StepStatus::Retired,
        "LL faulted while arming the mismatched-address reservation");
  check(mismatched.ll_valid && mismatched.ll_address == data,
        "LL did not arm the reservation at its own address");
  check(interpreter.step(mismatched, memory).status ==
                pcpu::StepStatus::Retired,
        "SC to a different address faulted instead of failing closed");
  check(mismatched.read_gpr(12U) == 0U && memory.word(other) == 0x44444444U &&
            !mismatched.ll_valid,
        "SC to a non-reserved address wrote 1, stored, or left the "
        "reservation armed");

  // LL alignment fault: the load, the GPR write, and the reservation must
  // all be untouched, matching the LW fail-closed contract.
  memory.put_word(base + 0x14U, ll(13U, 9U, 1));
  pcpu::CpuState ll_misaligned(pcpu::CoreId::Main, base + 0x14U);
  ll_misaligned.write_gpr(9U, data);
  ll_misaligned.write_gpr(13U, 0x12345678U);
  check(interpreter.step(ll_misaligned, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((ll_misaligned.cop0.cause >> 2U) & 0x1fU) == 4U &&
            ll_misaligned.read_gpr(13U) == 0x12345678U &&
            !ll_misaligned.ll_valid,
        "misaligned LL did not fail closed with AdEL and no side effects");

  // SC alignment fault: the reservation from a prior successful LL must
  // survive the fault untouched, and no store must occur.
  memory.put_word(data, 0x55555555U);
  memory.put_word(base + 0x18U, ll(8U, 9U, 0));
  memory.put_word(base + 0x1cU, sc(14U, 9U, 1));
  pcpu::CpuState sc_misaligned(pcpu::CoreId::Main, base + 0x18U);
  sc_misaligned.write_gpr(9U, data);
  sc_misaligned.write_gpr(14U, 0x87654321U);
  check(interpreter.step(sc_misaligned, memory).status ==
                pcpu::StepStatus::Retired,
        "LL faulted ahead of the SC alignment case");
  check(interpreter.step(sc_misaligned, memory).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((sc_misaligned.cop0.cause >> 2U) & 0x1fU) == 5U &&
            sc_misaligned.read_gpr(14U) == 0x87654321U &&
            sc_misaligned.ll_valid && sc_misaligned.ll_address == data &&
            memory.word(data) == 0x55555555U,
        "misaligned SC did not fail closed with AdES and no side effects");
}

void test_unaligned_word_merge_family() {
  constexpr std::uint32_t base = 0x4000U;
  constexpr std::uint32_t data = 0x0240U;
  constexpr std::uint32_t old_register = 0x0f0e0d0cU;
  constexpr std::uint32_t store_source = 0x12345678U;
  constexpr std::uint32_t initial_words[] = {
      0x44332211U, 0x88776655U, 0xccbbaa99U, 0x00ffeeddU};
  constexpr std::uint32_t lwr_expected[] = {
      0x44332211U, 0x0f443322U, 0x0f0e4433U, 0x0f0e0d44U};
  constexpr std::uint32_t lwl_expected[] = {
      0x110e0d0cU, 0x22110d0cU, 0x3322110cU, 0x44332211U};
  constexpr std::uint32_t swr_expected[] = {
      0x12345678U, 0x34567811U, 0x56782211U, 0x78332211U};
  constexpr std::uint32_t swl_expected[] = {
      0x44332212U, 0x44331234U, 0x44123456U, 0x12345678U};
  constexpr std::uint32_t lwr_base7_expected[] = {
      0x0f0e0d88U, 0xccbbaa99U, 0x0fccbbaaU, 0x0f0eccbbU};
  constexpr std::uint32_t lwl_base7_expected[] = {
      0x88776655U, 0x990e0d0cU, 0xaa990d0cU, 0xbbaa990cU};
  constexpr std::uint32_t lwr_negative_expected[] = {
      0x0f887766U, 0x88776655U, 0x0f0e0d44U, 0x0f0e4433U};
  constexpr std::uint32_t lwl_negative_expected[] = {
      0x66550d0cU, 0x550e0d0cU, 0x44332211U, 0x3322110cU};
  SparseMemory memory;
  memory.map_zero(base, 4U);
  memory.map_zero(data, 16U);
  pcpu::Interpreter interpreter;
  const auto reset_data = [&]() {
    for (std::size_t index = 0;
         index < sizeof(initial_words) / sizeof(initial_words[0]); ++index) {
      memory.put_word(data + static_cast<std::uint32_t>(index * 4U),
                      initial_words[index]);
    }
  };
  const auto execute_load = [&](const std::uint8_t opcode,
                                const std::uint32_t base_offset,
                                const std::int16_t immediate) {
    memory.put_word(
        base, i_word(opcode, 8U, 9U,
                     static_cast<std::uint16_t>(immediate)));
    reset_data();
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.write_gpr(8U, data + base_offset);
    state.write_gpr(9U, old_register);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired,
          "unaligned merge load faulted");
    return state.read_gpr(9U);
  };
  const auto execute_store = [&](const std::uint8_t opcode,
                                 const std::uint32_t base_offset,
                                 const std::int16_t immediate) {
    memory.put_word(
        base, i_word(opcode, 8U, 9U,
                     static_cast<std::uint16_t>(immediate)));
    reset_data();
    pcpu::CpuState state(pcpu::CoreId::Main, base);
    state.write_gpr(8U, data + base_offset);
    state.write_gpr(9U, store_source);
    check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired,
          "unaligned merge store faulted");
  };
  for (std::uint32_t offset = 0U; offset < 4U; ++offset) {
    const auto immediate = static_cast<std::int16_t>(offset);
    check(execute_load(0x26U, 0U, immediate) == lwr_expected[offset] &&
              execute_load(0x22U, 0U, immediate) == lwl_expected[offset],
          "hardware-derived unaligned word merge vector diverged");
    execute_store(0x2eU, 0U, immediate);
    check(memory.word(data) == swr_expected[offset] &&
              memory.word(data + 4U) == initial_words[1] &&
              memory.word(data + 8U) == initial_words[2] &&
              memory.word(data + 12U) == initial_words[3],
          "hardware-derived aligned-base SWR vector diverged");
    execute_store(0x2aU, 0U, immediate);
    check(memory.word(data) == swl_expected[offset] &&
              memory.word(data + 4U) == initial_words[1] &&
              memory.word(data + 8U) == initial_words[2] &&
              memory.word(data + 12U) == initial_words[3],
          "hardware-derived aligned-base SWL vector diverged");

    check(execute_load(0x26U, 7U, immediate) ==
                  lwr_base7_expected[offset] &&
              execute_load(0x22U, 7U, immediate) ==
                  lwl_base7_expected[offset],
          "hardware-derived adjacent-word merge load vector diverged");
    execute_store(0x2eU, 7U, immediate);
    const auto swr_word1 = offset == 0U ? 0x78776655U : initial_words[1];
    const std::uint32_t swr_word2[] = {
        initial_words[2], 0x12345678U, 0x34567899U, 0x5678aa99U};
    check(memory.word(data) == initial_words[0] &&
              memory.word(data + 4U) == swr_word1 &&
              memory.word(data + 8U) == swr_word2[offset] &&
              memory.word(data + 12U) == initial_words[3],
          "hardware-derived adjacent-word SWR vector diverged");
    execute_store(0x2aU, 7U, immediate);
    const std::uint32_t swl_word1[] = {
        0x12345678U, initial_words[1], initial_words[1], initial_words[1]};
    const std::uint32_t swl_word2[] = {
        initial_words[2], 0xccbbaa12U, 0xccbb1234U, 0xcc123456U};
    check(memory.word(data) == initial_words[0] &&
              memory.word(data + 4U) == swl_word1[offset] &&
              memory.word(data + 8U) == swl_word2[offset] &&
              memory.word(data + 12U) == initial_words[3],
          "hardware-derived adjacent-word SWL vector diverged");

    const auto negative = static_cast<std::int16_t>(
        -static_cast<std::int32_t>(offset));
    check(execute_load(0x26U, 5U, negative) ==
                  lwr_negative_expected[offset] &&
              execute_load(0x22U, 5U, negative) ==
                  lwl_negative_expected[offset],
          "hardware-derived negative-offset merge load vector diverged");
  }
  // The corpus's negative-offset "store" macros accidentally invoke LWR/LWL;
  // their unchanged-memory output is not treated as an SWR/SWL oracle.
  BusFaultMemory merge_load(i_word(0x22U, 8U, 9U, 1U));
  pcpu::CpuState failed_merge_load(pcpu::CoreId::Main, base);
  failed_merge_load.cop0.bad_virtual_address = 0xabcdef01U;
  failed_merge_load.write_gpr(8U, data);
  failed_merge_load.write_gpr(9U, old_register);
  check(interpreter.step(failed_merge_load, merge_load).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((failed_merge_load.cop0.cause >> 2U) & 0x1fU) == 7U &&
            failed_merge_load.cop0.bad_virtual_address == 0xabcdef01U &&
            failed_merge_load.read_gpr(9U) == old_register,
        "bus-faulted LWL changed BadVAddr or partially merged its GPR");

  BusFaultMemory merge_store(i_word(0x2eU, 8U, 9U, 2U));
  pcpu::CpuState failed_merge_store(pcpu::CoreId::Main, base);
  failed_merge_store.cop0.bad_virtual_address = 0x10203040U;
  failed_merge_store.write_gpr(8U, data);
  failed_merge_store.write_gpr(9U, store_source);
  check(interpreter.step(failed_merge_store, merge_store).status ==
                pcpu::StepStatus::ExceptionEntered &&
            ((failed_merge_store.cop0.cause >> 2U) & 0x1fU) == 7U &&
            failed_merge_store.cop0.bad_virtual_address == 0x10203040U &&
            failed_merge_store.read_gpr(9U) == store_source,
        "bus-faulted SWR changed BadVAddr or its source GPR");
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
  bool before_barrier(const pcpu::BarrierReason reason,
                      const pcpu::CoreId from, const pcpu::CoreId to,
                      const std::uint64_t cycle) noexcept override {
    barriers.emplace_back(reason, cycle);
    barrier_cores.emplace_back(from, to);
    return true;
  }

  void deliver_event(const pcpu::ScheduledEvent& event, pcpu::CpuState& main,
                     pcpu::CpuState& media_engine) noexcept override {
    delivered.push_back(event);
    if (event.kind == 7U) media_engine.runnable = false;
    if (event.kind == 10U) {
      saw_delay_slot = main.in_delay_slot &&
                       main.delay_slot_owner_pc == 0x6000U;
    }
    if (event.kind == 12U) {
      saw_annulled_frontier = main.pc == 0x6408U && !main.in_delay_slot &&
                             main.delay_slot_owner_pc == 0U;
    }
    if (event.kind == 11U) main.runnable = true;
    if (event.kind == 20U) main.cop0.cause |= 1U << 10U;
    if (event.kind == 21U) {
      main.cop0.cause |= 1U << 10U;
      media_engine.cop0.cause |= 1U << 10U;
    }
    if (event.kind == 22U) main.cop0.cause &= ~(1U << 10U);
  }

  std::vector<std::pair<pcpu::BarrierReason, std::uint64_t>> barriers;
  std::vector<std::pair<pcpu::CoreId, pcpu::CoreId>> barrier_cores;
  std::vector<pcpu::ScheduledEvent> delivered;
  bool saw_delay_slot{};
  bool saw_annulled_frontier{};
};

class RejectOnceHooks final : public pcpu::SchedulerHooks {
 public:
  bool before_barrier(const pcpu::BarrierReason reason,
                      const pcpu::CoreId from, const pcpu::CoreId to,
                      const std::uint64_t cycle) noexcept override {
    barriers.emplace_back(reason, cycle);
    barrier_cores.emplace_back(from, to);
    return allow;
  }

  void deliver_event(const pcpu::ScheduledEvent& event, pcpu::CpuState&,
                     pcpu::CpuState&) noexcept override {
    delivered.push_back(event);
  }

  bool allow{};
  std::vector<std::pair<pcpu::BarrierReason, std::uint64_t>> barriers;
  std::vector<std::pair<pcpu::CoreId, pcpu::CoreId>> barrier_cores;
  std::vector<pcpu::ScheduledEvent> delivered;
};

void test_scheduler_reject_retry_preserves_cpu_deadlines() {
  constexpr std::uint64_t kMainDeadline = UINT64_C(0x1111111111111111);
  constexpr std::uint64_t kMediaDeadline = UINT64_C(0x2222222222222222);
  constexpr std::uint32_t kIp2 = UINT32_C(1) << 10U;
  SparseMemory memory;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;

  {
    auto main = psp_process_main(0x7600U);
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine, 0x7640U);
    media_engine.runnable = false;
    main.next_event_deadline = kMainDeadline;
    media_engine.next_event_deadline = kMediaDeadline;
    const auto before_main = main;
    const auto before_media = media_engine;
    pcpu::CooperativeScheduler scheduler;
    scheduler.schedule(0U, pcpu::CoreId::Main, 77U);
    RejectOnceHooks hooks;
    const auto rejected = scheduler.run(main, media_engine, memory, interpreter,
                                        0U, timing, &hooks);
    check(rejected.reason == pcpu::StopReason::BarrierRejected &&
              rejected.events == 0U && rejected.interrupts == 0U &&
              rejected.instructions == 0U && pcpu::same_cpu_state(main, before_main) &&
              pcpu::same_cpu_state(media_engine, before_media) &&
              hooks.delivered.empty(),
          "rejected due event changed CPU/deadline state before delivery");
    hooks.allow = true;
    const auto retried = scheduler.run(main, media_engine, memory, interpreter,
                                       0U, timing, &hooks);
    check(retried.reason == pcpu::StopReason::InstructionBudget &&
              retried.events == 1U && retried.interrupts == 0U &&
              retried.instructions == 0U && hooks.delivered.size() == 1U &&
              hooks.delivered.front().kind == 77U &&
              main.next_event_deadline == std::numeric_limits<std::uint64_t>::max() &&
              media_engine.next_event_deadline ==
                  std::numeric_limits<std::uint64_t>::max(),
          "accepted retry did not deliver the pending event exactly once");
    const auto settled = scheduler.run(main, media_engine, memory, interpreter,
                                       0U, timing, &hooks);
    check(settled.events == 0U && hooks.delivered.size() == 1U,
          "delivered event reappeared after an accepted retry");
  }

  {
    auto main = psp_process_main(0x7680U);
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine, 0x76c0U);
    media_engine.runnable = false;
    main.cop0.status = UINT32_C(1) | kIp2;
    main.cop0.cause = kIp2;
    main.cop0.exception_base = 0x7700U;
    main.next_event_deadline = kMainDeadline;
    media_engine.next_event_deadline = kMediaDeadline;
    const auto before_main = main;
    const auto before_media = media_engine;
    pcpu::CooperativeScheduler scheduler;
    RejectOnceHooks hooks;
    const auto rejected = scheduler.run(main, media_engine, memory, interpreter,
                                        0U, timing, &hooks);
    check(rejected.reason == pcpu::StopReason::BarrierRejected &&
              rejected.events == 0U && rejected.interrupts == 0U &&
              rejected.instructions == 0U && pcpu::same_cpu_state(main, before_main) &&
              pcpu::same_cpu_state(media_engine, before_media),
          "rejected eligible IRQ changed CPU/deadline state before admission");
    hooks.allow = true;
    const auto retried = scheduler.run(main, media_engine, memory, interpreter,
                                       0U, timing, &hooks);
    check(retried.reason == pcpu::StopReason::InstructionBudget &&
              retried.events == 0U && retried.interrupts == 1U &&
              retried.instructions == 0U && main.pc == 0x7700U &&
              main.cop0.epc == 0x7680U &&
              main.next_event_deadline == std::numeric_limits<std::uint64_t>::max() &&
              media_engine.next_event_deadline ==
                  std::numeric_limits<std::uint64_t>::max(),
          "accepted retry did not admit the pending IRQ exactly once");
    const auto settled = scheduler.run(main, media_engine, memory, interpreter,
                                       0U, timing, &hooks);
    check(settled.interrupts == 0U && main.pc == 0x7700U,
          "admitted IRQ re-entered without clearing EXL");
  }
}

void test_async_interrupt_admission() {
  constexpr std::uint32_t ie = 1U << 0U;
  constexpr std::uint32_t exl = 1U << 1U;
  constexpr std::uint32_t erl = 1U << 2U;
  constexpr std::uint32_t ip2 = 1U << 10U;
  constexpr std::uint32_t ebase = 0x88000180U;
  pcpu::Interpreter interpreter;
  SparseMemory memory;
  pcpu::InstructionTiming timing;
  const auto admit = [&](pcpu::CpuState& state) {
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    RecordingHooks hooks;
    return scheduler.run(state, media_engine, memory, interpreter, 0U, timing,
                         &hooks);
  };

  auto ordinary = psp_process_main(0x7000U);
  ordinary.cop0.status = ie | ip2;
  ordinary.set_base_privilege(pcpu::PrivilegeMode::User);
  ordinary.cop0.cause = ip2 | (11U << 2U) | (2U << 28U);
  ordinary.cop0.exception_base = ebase;
  ordinary.cop0.bad_virtual_address = 0xdeadbeefU;
  ordinary.vfpu.source_prefix = {0xabcdeU, true, true};
  ordinary.vfpu.target_prefix = {0x54321U, true, true};
  ordinary.vfpu.destination_prefix = {0x987U, true, true};
  const auto admitted = admit(ordinary);
  check(admitted.interrupts == 1U && admitted.instructions == 0U &&
            ((ordinary.cop0.cause >> 2U) & 0x1fU) == 0U &&
            (ordinary.cop0.cause & ip2) != 0U &&
            ordinary.cop0.epc == 0x7000U &&
            (ordinary.cop0.cause & 0x80000000U) == 0U &&
            ordinary.cop0.bad_virtual_address == 0xdeadbeefU &&
            ordinary.vfpu.source_prefix.raw == 0xabcdeU &&
            ordinary.vfpu.source_prefix.valid &&
            ordinary.vfpu.source_prefix.pending &&
            ordinary.vfpu.target_prefix.raw == 0x54321U &&
            ordinary.vfpu.target_prefix.valid &&
            ordinary.vfpu.target_prefix.pending &&
            ordinary.vfpu.destination_prefix.raw == 0x987U &&
            ordinary.vfpu.destination_prefix.valid &&
            ordinary.vfpu.destination_prefix.pending &&
            (ordinary.cop0.status & exl) != 0U &&
            ordinary.effective_privilege() == pcpu::PrivilegeMode::Kernel &&
            ordinary.pc == ebase && ordinary.next_pc == ebase + 4U &&
            ordinary.pending_exception && ordinary.runnable,
        "ordinary asynchronous interrupt entry diverged");

  const auto blocked = [&](const std::uint32_t status,
                           const std::uint32_t cause,
                           const char* message) {
    auto state = psp_process_main(0x7040U);
    state.cop0.status = status;
    state.cop0.cause = cause;
    check(!interpreter.interrupt_eligible(state) &&
              admit(state).interrupts == 0U &&
              state.pc == 0x7040U && state.cop0.cause == cause,
          message);
  };
  blocked(ip2, ip2, "Status.IE=0 did not mask interrupt admission");
  blocked(ie | exl | ip2, ip2, "Status.EXL did not mask interrupt admission");
  blocked(ie | erl | ip2, ip2, "Status.ERL did not mask interrupt admission");
  blocked(ie | (1U << 11U), ip2,
          "nonintersecting Status.IM/Cause.IP admitted an interrupt");

  auto invalid_profile_base = psp_process_main(0x70c0U);
  invalid_profile_base.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  invalid_profile_base.cop0.status = ie | ip2;
  invalid_profile_base.cop0.cause = ip2;
  invalid_profile_base.cop0.epc = 0x12345678U;
  invalid_profile_base.interrupt_control_valid = true;
  invalid_profile_base.interrupt_control_enabled = true;
  const auto invalid_profile_admission = admit(invalid_profile_base);
  check(invalid_profile_admission.reason == pcpu::StopReason::CpuFault &&
            invalid_profile_admission.interrupts == 0U &&
            invalid_profile_admission.instructions == 0U &&
            invalid_profile_base.fault.kind == pcpu::FaultKind::InvalidCpuState &&
            invalid_profile_base.cop0.status == (ie | ip2) &&
            invalid_profile_base.cop0.cause == ip2 &&
            invalid_profile_base.cop0.epc == 0x12345678U &&
            invalid_profile_base.pc == 0x70c0U,
        "invalid ExceptionMan exception base was overwritten by interrupt admission");

  // Exercise the post-retirement service boundary as well as initial entry.
  auto delayed_invalid_base = psp_process_main(0x70e0U);
  delayed_invalid_base.cop0.exception_control_profile =
      pcpu::Cop0ExceptionControlProfile::ExceptionManInit;
  delayed_invalid_base.cop0.status = ie | ip2;
  delayed_invalid_base.cop0.epc = 0x87654320U;
  memory.put_word(0x70e0U, addiu(2U, 0U, 7));
  pcpu::CpuState delayed_me(pcpu::CoreId::MediaEngine);
  delayed_me.runnable = false;
  pcpu::CooperativeScheduler delayed_scheduler;
  delayed_scheduler.schedule(1U, pcpu::CoreId::Main, 20U);
  RecordingHooks delayed_hooks;
  const auto delayed_fault = delayed_scheduler.run(
      delayed_invalid_base, delayed_me, memory, interpreter, 2U, timing,
      &delayed_hooks);
  check(delayed_fault.reason == pcpu::StopReason::CpuFault &&
            delayed_fault.faulted_core == pcpu::CoreId::Main &&
            delayed_fault.instructions == 1U && delayed_fault.events == 1U &&
            delayed_fault.interrupts == 0U && delayed_fault.cycle == 1U &&
            delayed_invalid_base.pc == 0x70e4U &&
            delayed_invalid_base.read_gpr(2U) == 7U &&
            delayed_invalid_base.cop0.epc == 0x87654320U &&
            delayed_invalid_base.cop0.status == (ie | ip2) &&
            delayed_invalid_base.cop0.cause == ip2 &&
            !delayed_invalid_base.pending_exception,
        "post-retirement invalid exception entry lost its CPU fault or mutated CP0");

  auto delay = psp_process_main(0x7104U);
  delay.cop0.status = ie | ip2 | (1U << 22U);
  delay.cop0.cause = ip2;
  delay.in_delay_slot = true;
  delay.delay_slot_owner_pc = 0x7100U;
  delay.cop0.bad_virtual_address = 0x12345678U;
  check(admit(delay).interrupts == 1U &&
            delay.cop0.epc == 0x7100U &&
            (delay.cop0.cause & 0x80000000U) != 0U &&
            (delay.cop0.cause & ip2) != 0U &&
            delay.cop0.bad_virtual_address == 0x12345678U &&
            delay.pc == 0xbfc00200U && !delay.in_delay_slot,
        "delay-slot/BEV interrupt entry lost EPC/BD/IP/BadVAddr");

  // A level request remains pending across entry. Clearing EXL simulates the
  // future ERET boundary; the still-asserted IP line then re-enters.
  ordinary.cop0.status &= ~exl;
  ordinary.pc = 0x7200U;
  ordinary.next_pc = 0x7204U;
  check(admit(ordinary).interrupts == 1U &&
            ordinary.cop0.epc == 0x7200U,
        "persistent interrupt line did not re-enter after EXL cleared");
  ordinary.cop0.status &= ~exl;
  ordinary.cop0.cause &= ~ip2;
  ordinary.pc = 0x7240U;
  check(admit(ordinary).interrupts == 0U &&
            ordinary.pc == 0x7240U,
        "deasserted interrupt line still entered an exception");

  auto halted = psp_process_main(0x7280U);
  halted.runnable = false;
  halted.cop0.status = ie | ip2;
  halted.cop0.cause = ip2;
  check(interpreter.interrupt_eligible(halted) &&
            admit(halted).interrupts == 0U && !halted.runnable &&
            halted.pc == 0x7280U && !halted.pending_exception,
        "pending interrupt woke a halted core");
}

void test_scheduler_interrupt_admission() {
  constexpr std::uint32_t ie = 1U << 0U;
  constexpr std::uint32_t exl = 1U << 1U;
  constexpr std::uint32_t ip2 = 1U << 10U;
  SparseMemory memory;
  memory.map_zero(0x7400U, 0x100U);
  memory.put_word(0x7400U, addiu(2U, 0U, 7));
  memory.put_word(0x7480U, addiu(3U, 0U, 9));
  memory.put_word(0x74c0U, 0x42000018U);
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;

  auto main = psp_process_main(0xdead0000U);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  main.cop0.status = ie | ip2;
  main.cop0.exception_base = 0x7400U;
  pcpu::CooperativeScheduler scheduler;
  scheduler.schedule(0U, pcpu::CoreId::Main, 20U);
  RecordingHooks hooks;
  const auto zero = scheduler.run(main, media_engine, memory, interpreter, 0U,
                                  timing, &hooks);
  check(zero.reason == pcpu::StopReason::InstructionBudget &&
            zero.events == 1U && zero.interrupts == 1U &&
            zero.instructions == 0U && zero.cycle == 0U &&
            main.retired_cycles == 0U && main.pc == 0x7400U &&
            hooks.barriers.size() == 2U &&
            hooks.barriers[0].first ==
                pcpu::BarrierReason::ScheduledEvent &&
            hooks.barriers[1].first ==
                pcpu::BarrierReason::InterruptAdmission,
        "zero-budget event/interrupt ordering or accounting diverged");
  const auto handler = scheduler.run(main, media_engine, memory, interpreter,
                                     1U, timing, &hooks);
  check(handler.instructions == 1U && handler.interrupts == 0U &&
            main.retired_cycles == 1U && main.read_gpr(2U) == 7U,
        "interrupt entry consumed budget/cycles or handler did not execute");

  auto tied_main = psp_process_main(0xdead1000U);
  pcpu::CpuState tied_me(pcpu::CoreId::MediaEngine, 0xdead2000U);
  tied_main.cop0.status = ie | ip2;
  tied_me.cop0.status = ie | ip2;
  tied_main.cop0.cause = ip2;
  tied_me.cop0.cause = ip2;
  tied_main.cop0.exception_base = 0x7400U;
  tied_me.cop0.exception_base = 0x7480U;
  tied_main.vfpu.source_prefix = {0x11111U, true, true};
  tied_me.vfpu.source_prefix = {0x22222U, true, true};
  tied_main.retired_cycles = 3U;
  tied_me.retired_cycles = 7U;
  pcpu::CooperativeScheduler tied_scheduler;
  RecordingHooks tied_hooks;
  const auto tied = tied_scheduler.run(tied_main, tied_me, memory, interpreter,
                                       0U, timing, &tied_hooks);
  check(tied.events == 0U && tied.interrupts == 2U &&
            tied.instructions == 0U && tied_main.pc == 0x7400U &&
            tied_me.pc == 0x7480U && tied_main.retired_cycles == 3U &&
            tied_me.retired_cycles == 7U && tied.cycle == 3U &&
            tied_main.vfpu.source_prefix.raw == 0x11111U &&
            tied_me.vfpu.source_prefix.raw == 0x22222U &&
            tied_hooks.barriers.size() == 2U &&
            tied_hooks.barrier_cores.size() == 2U &&
            tied_hooks.barriers[0].first ==
                pcpu::BarrierReason::InterruptAdmission &&
            tied_hooks.barriers[0].second == 3U &&
            tied_hooks.barrier_cores[0] ==
                std::pair{pcpu::CoreId::Main, pcpu::CoreId::Main} &&
            tied_hooks.barriers[1].first ==
                pcpu::BarrierReason::InterruptAdmission &&
            tied_hooks.barriers[1].second == 7U &&
            tied_hooks.barrier_cores[1] ==
                std::pair{pcpu::CoreId::MediaEngine,
                          pcpu::CoreId::MediaEngine},
        "dual-core zero-cost interrupt admission was not Main-then-ME stable");

  auto no_hook = psp_process_main(0xdead5000U);
  pcpu::CpuState no_hook_me(pcpu::CoreId::MediaEngine);
  no_hook_me.runnable = false;
  no_hook.cop0.status = ie | ip2;
  no_hook.cop0.cause = ip2;
  no_hook.retired_cycles = 5U;
  no_hook_me.retired_cycles = 9U;
  no_hook.next_event_deadline = 111U;
  no_hook_me.next_event_deadline = 222U;
  pcpu::CooperativeScheduler no_hook_scheduler;
  bool rejected_without_hook = false;
  try {
    (void)no_hook_scheduler.run(no_hook, no_hook_me, memory, interpreter, 0U,
                                timing);
  } catch (const std::invalid_argument&) {
    rejected_without_hook = true;
  }
  check(rejected_without_hook && no_hook.pc == 0xdead5000U &&
            no_hook.cop0.status == (ie | ip2) &&
            no_hook.cop0.cause == ip2 && !no_hook.pending_exception &&
            no_hook.retired_cycles == 5U &&
            no_hook_me.retired_cycles == 9U &&
            no_hook.next_event_deadline == 111U &&
            no_hook_me.next_event_deadline == 222U &&
            no_hook_scheduler.cycle() == 0U,
        "eligible interrupt without a semantic barrier hook did not fail closed");
  auto earlier = psp_process_main(0xdead6000U);
  pcpu::CpuState earlier_me(pcpu::CoreId::MediaEngine);
  earlier_me.runnable = false;
  bool poisoned_horizon = false;
  try {
    (void)no_hook_scheduler.run(earlier, earlier_me, memory, interpreter, 0U,
                                timing);
  } catch (const std::invalid_argument&) {
    poisoned_horizon = true;
  }
  check(!poisoned_horizon,
        "rejected interrupt admission poisoned the scheduler horizon");

  auto latent_no_hook = psp_process_main(0x74c0U);
  pcpu::CpuState latent_no_hook_me(pcpu::CoreId::MediaEngine);
  latent_no_hook_me.runnable = false;
  latent_no_hook.cop0.status = exl | ie | ip2;
  latent_no_hook.cop0.cause = ip2;
  latent_no_hook.cop0.epc = 0xdead6100U;
  latent_no_hook.ll_valid = true;
  latent_no_hook.pending_exception = true;
  pcpu::CooperativeScheduler latent_no_hook_scheduler;
  bool latent_rejected = false;
  try {
    (void)latent_no_hook_scheduler.run(latent_no_hook, latent_no_hook_me,
                                       memory, interpreter, 1U, timing);
  } catch (const std::invalid_argument&) {
    latent_rejected = true;
  }
  check(latent_rejected && latent_no_hook.pc == 0x74c0U &&
            latent_no_hook.cop0.status == (exl | ie | ip2) &&
            latent_no_hook.cop0.epc == 0xdead6100U &&
            latent_no_hook.ll_valid && latent_no_hook.pending_exception &&
            latent_no_hook.retired_cycles == 0U &&
            latent_no_hook_scheduler.cycle() == 0U,
        "latent post-ERET IRQ without a hook did not reject before effects");

  auto masked = psp_process_main(0xdead3000U);
  pcpu::CpuState masked_me(pcpu::CoreId::MediaEngine);
  masked_me.runnable = false;
  masked.cop0.status = ip2;
  masked.cop0.exception_base = 0x7400U;
  pcpu::CooperativeScheduler masked_scheduler;
  masked_scheduler.schedule(0U, pcpu::CoreId::Main, 20U);
  RecordingHooks masked_hooks;
  const auto masked_result = masked_scheduler.run(
      masked, masked_me, memory, interpreter, 0U, timing, &masked_hooks);
  check(masked_result.interrupts == 0U &&
            (masked.cop0.cause & ip2) != 0U && masked.pc == 0xdead3000U,
        "masked interrupt request did not remain latched");
  masked.cop0.status |= ie;
  const auto enabled_result = masked_scheduler.run(
      masked, masked_me, memory, interpreter, 0U, timing, &masked_hooks);
  check(enabled_result.interrupts == 1U && masked.pc == 0x7400U,
        "latched interrupt was not admitted when Status.IE became enabled");

  auto settled = psp_process_main(0xdead4000U);
  pcpu::CpuState settled_me(pcpu::CoreId::MediaEngine);
  settled_me.runnable = false;
  settled.cop0.status = ie | ip2;
  pcpu::CooperativeScheduler settled_scheduler;
  settled_scheduler.schedule(0U, pcpu::CoreId::Main, 20U);
  settled_scheduler.schedule(0U, pcpu::CoreId::Main, 22U);
  RecordingHooks settled_hooks;
  const auto settled_result = settled_scheduler.run(
      settled, settled_me, memory, interpreter, 0U, timing, &settled_hooks);
  check(settled_result.events == 2U && settled_result.interrupts == 0U &&
            (settled.cop0.cause & ip2) == 0U && settled.pc == 0xdead4000U,
        "same-cycle assert/deassert did not settle before IRQ sampling");

  auto returning = psp_process_main(0x74c0U);
  pcpu::CpuState returning_me(pcpu::CoreId::MediaEngine);
  returning_me.runnable = false;
  returning.cop0.status = ie | exl | ip2;
  returning.cop0.cause = ip2;
  returning.cop0.epc = 0xdead7000U;
  returning.cop0.exception_base = 0x7400U;
  returning.pending_exception = true;
  returning.vfpu.source_prefix = {0x13579U, true, true};
  pcpu::CooperativeScheduler return_scheduler;
  RecordingHooks return_hooks;
  const auto returned = return_scheduler.run(
      returning, returning_me, memory, interpreter, 1U, timing,
      &return_hooks);
  check(returned.instructions == 1U && returned.interrupts == 1U &&
            returned.cycle == 1U && returning.retired_cycles == 1U &&
            returning.pc == 0x7400U &&
            returning.cop0.epc == 0xdead7000U &&
            (returning.cop0.status & exl) != 0U &&
            returning.vfpu.source_prefix.raw == 0x13579U &&
            return_hooks.barriers.size() == 1U &&
            return_hooks.barriers[0] ==
                std::pair{pcpu::BarrierReason::InterruptAdmission, 1ULL},
        "post-ERET IRQ was not re-admitted before target fetch/accounting");

  auto masked_return = psp_process_main(0x74c0U);
  pcpu::CpuState masked_return_me(pcpu::CoreId::MediaEngine);
  masked_return_me.runnable = false;
  masked_return.cop0.status = exl | ip2;
  masked_return.cop0.cause = ip2;
  masked_return.cop0.epc = 0xdead7100U;
  pcpu::CooperativeScheduler masked_return_scheduler;
  RecordingHooks masked_return_hooks;
  const auto masked_returned = masked_return_scheduler.run(
      masked_return, masked_return_me, memory, interpreter, 1U, timing,
      &masked_return_hooks);
  check(masked_returned.instructions == 1U &&
            masked_returned.interrupts == 0U &&
            masked_returned.cycle == 1U &&
            masked_return.pc == 0xdead7100U &&
            masked_return_hooks.barriers.empty(),
        "masked pending IP prevented ERET target restoration");

  auto invalid_ksu = psp_process_main(0xdead8000U);
  pcpu::CpuState invalid_ksu_me(pcpu::CoreId::MediaEngine);
  invalid_ksu_me.runnable = false;
  invalid_ksu.cop0.status = 1U << 3U;
  pcpu::CooperativeScheduler invalid_scheduler;
  RecordingHooks invalid_hooks;
  bool invalid_rejected = false;
  try {
    (void)invalid_scheduler.run(invalid_ksu, invalid_ksu_me, memory,
                                interpreter, 0U, timing, &invalid_hooks);
  } catch (const std::invalid_argument&) {
    invalid_rejected = true;
  }
  check(invalid_rejected && invalid_ksu.pc == 0xdead8000U &&
            invalid_ksu.cop0.status == (1U << 3U) &&
            invalid_scheduler.cycle() == 0U && invalid_hooks.barriers.empty(),
        "scheduler laundered unsupported KSU through an event/IRQ boundary");

  auto parked_main = psp_process_main(0xdead8100U);
  pcpu::CpuState parked_invalid(pcpu::CoreId::MediaEngine, 0xdead8200U);
  parked_main.runnable = false;
  parked_invalid.runnable = false;
  parked_invalid.cop0.status = 1U << 3U;
  pcpu::CooperativeScheduler parked_scheduler;
  parked_scheduler.schedule(0U, pcpu::CoreId::MediaEngine, 11U);
  RecordingHooks parked_hooks;
  bool parked_rejected = false;
  try {
    (void)parked_scheduler.run(parked_main, parked_invalid, memory,
                               interpreter, 0U, timing, &parked_hooks);
  } catch (const std::invalid_argument&) {
    parked_rejected = true;
  }
  check(parked_rejected && !parked_main.runnable &&
            !parked_invalid.runnable &&
            parked_invalid.cop0.status == (1U << 3U) &&
            parked_invalid.pc == 0xdead8200U &&
            parked_invalid.retired_cycles == 0U &&
            parked_scheduler.cycle() == 0U &&
            parked_hooks.barriers.empty() && parked_hooks.delivered.empty(),
        "halted invalid KSU mutated scheduler/event state before rejection");
  parked_invalid.cop0.status = 0U;
  const auto parked_retried = parked_scheduler.run(
      parked_main, parked_invalid, memory, interpreter, 0U, timing,
      &parked_hooks);
  check(parked_retried.events == 1U && parked_main.runnable &&
            !parked_invalid.runnable &&
            parked_hooks.delivered.size() == 1U,
        "invalid-KSU rejection erased or poisoned the queued wake event");
}

class PcBoundary final : public pcpu::InstructionBoundary {
 public:
  explicit PcBoundary(const std::uint32_t pc) noexcept : pc_(pc) {}

  bool stop_before(const pcpu::CoreId,
                   const pcpu::CpuState& state) noexcept override {
    return state.pc == pc_;
  }

 private:
  std::uint32_t pc_{};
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

void test_event_observes_branch_likely_annul() {
  SparseMemory memory;
  // The annulled address 0x6404 is deliberately unmapped. Reaching 0x6408
  // proves it was neither fetched nor allowed to fault or take effects.
  memory.put_word(0x6400U, branch(0x14U, 8U, 9U, 1));
  memory.put_word(0x6408U, addiu(2U, 0U, 7));
  pcpu::CpuState main(pcpu::CoreId::Main, 0x6400U);
  main.write_gpr(8U, 1U);
  main.write_gpr(9U, 2U);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  pcpu::CooperativeScheduler scheduler;
  scheduler.schedule(1U, pcpu::CoreId::Main, 12U);
  RecordingHooks hooks;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                    2U, timing, &hooks);
  check(result.reason == pcpu::StopReason::InstructionBudget &&
            result.instructions == 2U && result.events == 1U &&
            hooks.saw_annulled_frontier && main.read_gpr(2U) == 7U,
        "event or fetch observed an annulled branch-likely delay slot");
}

void test_event_precedes_instruction_boundary_without_fetch() {
  SparseMemory memory;
  pcpu::CpuState main(pcpu::CoreId::Main, 0x6600U);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  pcpu::CooperativeScheduler scheduler;
  scheduler.schedule(0U, pcpu::CoreId::Main, 13U);
  RecordingHooks hooks;
  PcBoundary boundary(0x6600U);
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                    1U, timing, &hooks, &boundary);
  check(result.reason == pcpu::StopReason::InstructionBoundary &&
            result.instructions == 0U && result.events == 1U &&
            hooks.delivered.size() == 1U &&
            hooks.delivered[0].kind == 13U && main.pc == 0x6600U &&
            main.fault.kind == pcpu::FaultKind::None,
        "due event did not precede a pre-fetch instruction boundary");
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


pcpu::CountClock test_count_clock(const std::uint32_t seed = 0U,
                                  const std::uint64_t epoch = 0U) {
  return pcpu::CountClock(pcpu::CountClockProfile{
      seed, epoch, 1U, 1U, "test-main-count-clock",
      "synthetic unit-test profile; no PSP timing admission"});
}

constexpr std::uint32_t mfc0_count(const std::uint8_t rt) {
  return cop0_move(false, rt, 9U);
}

constexpr std::uint32_t mtc0_count(const std::uint8_t rt) {
  return cop0_move(true, rt, 9U);
}

constexpr std::uint32_t mtc0_compare(const std::uint8_t rt) {
  return cop0_move(true, rt, 11U);
}

void install_count_spacing(SparseMemory& memory, const std::uint32_t pc,
                           const std::uint32_t spacing) {
  memory.put_word(pc, mfc0_count(8U));
  for (std::uint32_t index = 0U; index < spacing; ++index) {
    memory.put_word(pc + 4U + index * 4U, 0U);
  }
  memory.put_word(pc + 4U + spacing * 4U, mfc0_count(9U));
}

void install_count_busy_leaf(SparseMemory& memory, const std::uint32_t pc) {
  memory.put_word(pc, mfc0_count(8U));          // mfc0 t0,$9 Count
  memory.put_word(pc + 4U, sw(8U, 4U, 24));     // sw t0,24(a0)
  memory.put_word(pc + 8U, addu(9U, 5U, 0U));   // move t1,a1
  memory.put_word(pc + 12U, addiu(9U, 9U, -1));
  memory.put_word(pc + 16U, bne(9U, 0U, -2));   // bnez t1,loop
  memory.put_word(pc + 20U, 0U);
  memory.put_word(pc + 24U, mfc0_count(10U));
}

std::uint32_t run_count_busy_leaf_delta(const std::uint32_t iterations,
                                        const pcpu::InstructionTiming& timing) {
  constexpr std::uint32_t kPc = 0x8c00U;
  constexpr std::uint32_t kResult = 0x9100U;
  SparseMemory memory;
  memory.map_zero(kResult, 0x80U);
  install_count_busy_leaf(memory, kPc);
  pcpu::CpuState main(pcpu::CoreId::Main, kPc);
  main.count_active_cycles_valid = true;
  main.write_gpr(4U, kResult);
  main.write_gpr(5U, iterations);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  pcpu::Interpreter interpreter;
  pcpu::CooperativeScheduler scheduler;
  auto clock = test_count_clock();
  const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                    static_cast<std::size_t>(3U * iterations + 4U),
                                    timing, nullptr, nullptr, &clock);
  check(result.reason == pcpu::StopReason::InstructionBudget &&
            result.instructions == static_cast<std::size_t>(3U * iterations + 4U),
        "Count busy-loop leaf did not retire the requested window");
  return main.read_gpr(10U) - main.read_gpr(8U);
}

void test_mfc0_count_active_clock_binding() {
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;

  {
    SparseMemory memory;
    memory.put_word(0x8000U, mfc0_count(2U));
    memory.put_word(0x8004U, mfc0_count(3U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8000U);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    auto clock = test_count_clock(0x10U);
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      2U, timing, nullptr, nullptr, &clock);
    check(result.reason == pcpu::StopReason::InstructionBudget &&
              main.read_gpr(2U) == 0x10U && main.read_gpr(3U) == 0x11U &&
              main.count_active_cycles == 2U && main.retired_cycles == 2U,
          "adjacent mfc0_count reads were not pre-retirement active-cycle reads");
  }

  {
    SparseMemory memory;
    memory.put_word(0x8020U, mfc0_count(2U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8020U);
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing);
    check(result.reason == pcpu::StopReason::CpuFault &&
              main.fault.message.find("mfc0_count") != std::string::npos &&
              !main.count_active_cycles_valid && main.count_active_cycles == 0U,
          "unbound mfc0_count did not fail closed without silently seeding Count");
  }

  {
    SparseMemory memory;
    memory.put_word(0x8040U, mfc0_count(2U));
    memory.put_word(0x8044U, mfc0_count(3U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8040U);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    auto clock = test_count_clock(0xffffffffU);
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      2U, timing, nullptr, nullptr, &clock);
    check(result.instructions == 2U && main.read_gpr(2U) == 0xffffffffU &&
              main.read_gpr(3U) == 0U,
          "mfc0_count active clock did not wrap modulo 2^32");
  }

  {
    SparseMemory memory;
    memory.put_word(0x8060U, mfc0_count(2U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8060U);
    main.count_active_cycles_valid = true;
    main.count_active_cycles = 3U;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    auto clock = test_count_clock(0U, 4U);
    const auto before = main;
    bool rejected_before_epoch = false;
    try {
      static_cast<void>(scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing, nullptr, nullptr, &clock));
    } catch (const std::invalid_argument&) {
      rejected_before_epoch = true;
    }
    check(rejected_before_epoch && pcpu::same_cpu_state(main, before),
          "Count run before seed epoch did not fail closed before effects");
  }
}


void test_count_compare_profile_transfers_and_timer_guards() {
  constexpr std::uint32_t kPc = 0x8500U;
  constexpr std::uint32_t kIe = 1U;
  constexpr std::uint32_t kIm7 = pcpu::kCop0CauseTimerInterruptPending;
  pcpu::Interpreter interpreter;

  const auto prepare_count_compare_state = [](const std::uint32_t pc) {
    pcpu::CpuState state(pcpu::CoreId::Main, pc);
    state.count_active_cycles_valid = true;
    state.cop0.count_compare_profile =
        pcpu::Cop0CountCompareProfile::InterruptManInit;
    state.cop0.count_epoch_valid = true;
    state.cop0.timer_pending_valid = true;
    return state;
  };
  const auto state_preserved_except_fault = [](pcpu::CpuState after,
                                               const pcpu::CpuState& before) {
    after.fault = before.fault;
    after.runnable = before.runnable;
    return pcpu::same_cpu_state(after, before);
  };

  {
    SparseMemory memory;
    memory.put_word(kPc, mtc0_count(2U));
    pcpu::CpuState state(pcpu::CoreId::Main, kPc);
    state.write_gpr(2U, 0x12345678U);
    const auto before = state;
    auto clock = test_count_clock();
    pcpu::CountClockReadContext context{&clock, 0U};
    const auto result = interpreter.step(state, memory, &context);
    check(result.status == pcpu::StepStatus::Faulted &&
              state.fault.kind == pcpu::FaultKind::UnimplementedInstruction &&
              state.fault.message.find("mtc0_count") != std::string::npos &&
              state_preserved_except_fault(state, before),
          "MTC0 Count without the explicit profile changed Count state");
  }

  {
    SparseMemory memory;
    memory.put_word(kPc, mtc0_compare(2U));
    auto state = prepare_count_compare_state(kPc);
    state.cop0.count_epoch_value = 10U;
    state.cop0.cause = kIm7;
    state.cop0.timer_pending = true;
    state.cop0.status = kIe | kIm7;
    state.interrupt_control_valid = true;
    state.interrupt_control_enabled = true;
    state.write_gpr(2U, 20U);
    auto clock = test_count_clock();
    pcpu::CountClockReadContext context{&clock, 0U};
    const auto result = interpreter.step(state, memory, &context);
    const auto effective = pcpu::cop0_effective_cause(state.cop0);
    check(result.status == pcpu::StepStatus::Retired &&
              state.cop0.compare_valid && state.cop0.compare == 20U &&
              state.cop0.timer_pending_valid && !state.cop0.timer_pending &&
              state.cop0.timer_deadline_valid &&
              state.cop0.timer_deadline_active_cycle == 10U &&
              (state.cop0.cause & kIm7) != 0U && effective.has_value() &&
              (*effective & kIm7) != 0U &&
              interpreter.interrupt_requested_known(state).value_or(false),
          "MTC0 Compare ack cleared or hid an external Cause.IP7 source");
  }

  {
    SparseMemory memory;
    memory.put_word(kPc, mtc0_compare(2U));
    pcpu::CountClock clock(pcpu::CountClockProfile{
        0U, 0U, 1U, 3U, "synthetic-phase-count-clock",
        "unit-test current-phase evidence, not PSP timing"});
    auto state = prepare_count_compare_state(kPc);
    state.count_active_cycles = 5U;
    state.cop0.count_epoch_value = 0U;
    state.write_gpr(2U, 2U);
    pcpu::CountClockReadContext context{&clock, 5U};
    const auto result = interpreter.step(state, memory, &context);
    check(result.status == pcpu::StepStatus::Retired &&
              state.cop0.timer_deadline_active_cycle == 6U,
          "MTC0 Compare deadline used stale epoch phase instead of current phase");
  }

  const auto execute_count_write = [&](const std::uint32_t old_count,
                                       const std::uint32_t compare,
                                       const std::uint32_t requested,
                                       const bool should_retire,
                                       const char* label) {
    SparseMemory memory;
    memory.put_word(kPc, mtc0_count(2U));
    auto state = prepare_count_compare_state(kPc);
    state.cop0.count_epoch_value = old_count;
    state.cop0.compare_valid = true;
    state.cop0.compare = compare;
    state.write_gpr(2U, requested);
    const auto before = state;
    auto clock = test_count_clock();
    pcpu::CountClockReadContext context{&clock, 0U};
    const auto result = interpreter.step(state, memory, &context);
    if (should_retire) {
      check(result.status == pcpu::StepStatus::Retired &&
                state.cop0.count_epoch_valid &&
                state.cop0.count_epoch_value == requested &&
                state.cop0.timer_deadline_valid && state.pc == kPc + 4U,
            std::string(label) + " was rejected or lost the Count write");
    } else {
      check(result.status == pcpu::StepStatus::Faulted &&
                state.fault.message.find("crossing or equality") !=
                    std::string::npos &&
                state_preserved_except_fault(state, before),
            std::string(label) + " was admitted before hardware qualification");
    }
  };
  execute_count_write(10U, 20U, 15U, true,
                      "non-crossing forward Count write");
  execute_count_write(10U, 20U, 25U, false,
                      "forward Count write crossing Compare");
  execute_count_write(0xfffffff0U, 0x10U, 0U, true,
                      "wrapped non-crossing Count write");
  execute_count_write(0xfffffff0U, 0x10U, 0x20U, false,
                      "wrapped Count write crossing Compare");
  execute_count_write(10U, 20U, 10U, true,
                      "unchanged Count write with future Compare");
  execute_count_write(20U, 20U, 21U, false,
                      "Count write starting at Compare equality");

  {
    SparseMemory memory;
    memory.put_word(kPc, mtc0_count(2U));
    auto state = prepare_count_compare_state(kPc);
    state.cop0.count_epoch_valid = false;
    state.cop0.compare_valid = true;
    state.cop0.compare = 20U;
    state.write_gpr(2U, 15U);
    const auto before = state;
    auto clock = test_count_clock();
    pcpu::CountClockReadContext context{&clock, 0U};
    const auto result = interpreter.step(state, memory, &context);
    check(result.status == pcpu::StepStatus::Faulted &&
              state.fault.kind == pcpu::FaultKind::InvalidCpuState &&
              state.fault.message.find("valid Count epoch") != std::string::npos &&
              state_preserved_except_fault(state, before),
          "MTC0 Count established an epoch over an existing Compare value");
  }

  {
    SparseMemory memory;
    memory.put_word(kPc, mtc0_count(2U));
    pcpu::CountClock clock(pcpu::CountClockProfile{
        0U, 0U, 1U, std::numeric_limits<std::uint32_t>::max(),
        "synthetic-overflow-count-clock",
        "unit-test overflow evidence, not PSP timing"});
    auto state = prepare_count_compare_state(kPc);
    state.count_active_cycles = std::numeric_limits<std::uint64_t>::max() - 1U;
    state.cop0.count_epoch_value = 0U;
    state.cop0.count_epoch_active_cycle = state.count_active_cycles;
    state.cop0.compare_valid = true;
    state.cop0.compare = 2U;
    state.cop0.timer_deadline_valid = true;
    state.cop0.timer_deadline_active_cycle = 12345U;
    state.write_gpr(2U, 0U);
    const auto before = state;
    pcpu::CountClockReadContext context{&clock, state.count_active_cycles};
    const auto result = interpreter.step(state, memory, &context);
    check(result.status == pcpu::StepStatus::Faulted &&
              state.fault.message.find("ambiguous Compare deadline") !=
                  std::string::npos &&
              state_preserved_except_fault(state, before),
          "MTC0 Count overflow rejection mutated epoch or timer deadline");
  }
}

void test_count_compare_scheduler_unknown_and_deadline_behavior() {
  constexpr std::uint32_t kPc = 0x8580U;
  constexpr std::uint32_t kIe = 1U;
  constexpr std::uint32_t kIm7 = pcpu::kCop0CauseTimerInterruptPending;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  SparseMemory memory;
  memory.put_word(kPc, 0U);

  {
    auto state = psp_process_main(kPc);
    state.cop0.count_compare_profile =
        pcpu::Cop0CountCompareProfile::InterruptManInit;
    state.cop0.timer_pending_valid = false;
    state.cop0.status = kIe | kIm7;
    state.count_active_cycles_valid = true;
    state.interrupt_control_valid = true;
    state.interrupt_control_enabled = true;
    check(!interpreter.interrupt_requested(state) &&
              !interpreter.interrupt_requested_known(state).has_value(),
          "unknown timer state was collapsed by interrupt_requested");
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    RecordingHooks hooks;
    auto clock = test_count_clock();
    const auto result = scheduler.run(state, media_engine, memory, interpreter,
                                      0U, timing, &hooks, nullptr, &clock);
    check(result.reason == pcpu::StopReason::CpuFault &&
              result.faulted_core == pcpu::CoreId::Main &&
              state.fault.kind == pcpu::FaultKind::InvalidCpuState &&
              state.fault.message.find("unknown CP0 timer pending state") !=
                  std::string::npos &&
              hooks.barriers.empty() && state.pc == kPc,
          "scheduler treated unknown eligible timer state as no interrupt");
  }

  {
    auto state = psp_process_main(kPc);
    state.cop0.count_compare_profile =
        pcpu::Cop0CountCompareProfile::InterruptManInit;
    state.cop0.timer_pending_valid = false;
    state.cop0.cause = kIm7;
    state.cop0.status = kIe | kIm7;
    state.count_active_cycles_valid = true;
    state.interrupt_control_valid = true;
    state.interrupt_control_enabled = true;
    state.cop0.exception_base = 0x8600U;
    check(interpreter.interrupt_requested_known(state).value_or(false),
          "raw external IP7 was hidden by unknown timer state");
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    RecordingHooks hooks;
    auto clock = test_count_clock();
    const auto result = scheduler.run(state, media_engine, memory, interpreter,
                                      0U, timing, &hooks, nullptr, &clock);
    check(result.interrupts == 1U && state.pc == 0x8600U &&
              (state.cop0.cause & kIm7) != 0U,
          "known external IP7 did not admit or survive with timer unknown");
  }

  {
    auto state = psp_process_main(kPc);
    state.cop0.count_compare_profile =
        pcpu::Cop0CountCompareProfile::InterruptManInit;
    state.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    bool rejected = false;
    try {
      static_cast<void>(scheduler.run(state, media_engine, memory, interpreter,
                                      0U, timing));
    } catch (const std::invalid_argument&) {
      rejected = true;
    }
    check(rejected,
          "scheduler accepted Count/Compare profile state without Count clock");
  }

  {
    auto state = psp_process_main(kPc);
    state.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.cop0.count_compare_profile =
        pcpu::Cop0CountCompareProfile::InterruptManInit;
    pcpu::CooperativeScheduler scheduler;
    auto clock = test_count_clock();
    bool rejected = false;
    try {
      static_cast<void>(scheduler.run(state, media_engine, memory, interpreter,
                                      0U, timing, nullptr, nullptr, &clock));
    } catch (const std::invalid_argument&) {
      rejected = true;
    }
    check(rejected, "scheduler accepted Media Engine Count/Compare state");
  }

  {
    auto state = psp_process_main(kPc);
    state.count_active_cycles_valid = true;
    state.cop0.count_compare_profile =
        pcpu::Cop0CountCompareProfile::InterruptManInit;
    state.cop0.count_epoch_valid = true;
    state.cop0.timer_pending_valid = true;
    state.cop0.timer_pending = false;
    state.cop0.timer_deadline_valid = true;
    state.cop0.timer_deadline_active_cycle = 0U;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    RecordingHooks hooks;
    auto clock = test_count_clock();
    const auto result = scheduler.run(state, media_engine, memory, interpreter,
                                      0U, timing, &hooks, nullptr, &clock);
    check(result.reason == pcpu::StopReason::InstructionBudget &&
              result.events == 1U && state.cop0.timer_pending &&
              !state.cop0.timer_deadline_valid &&
              hooks.barriers ==
                  std::vector{std::pair{pcpu::BarrierReason::CountTimer, 0ULL}},
          "scheduler did not materialize a due Count/Compare timer boundary");
  }
}

void test_mfc0_count_repeated_runs_and_binding_rejection() {
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;

  {
    SparseMemory memory;
    memory.put_word(0x8080U, mfc0_count(2U));
    memory.put_word(0x8084U, mfc0_count(3U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8080U);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    auto clock = test_count_clock();
    const auto first = scheduler.run(main, media_engine, memory, interpreter,
                                     1U, timing, nullptr, nullptr, &clock);
    const auto second = scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing, nullptr, nullptr, &clock);
    check(first.instructions == 1U && second.instructions == 1U &&
              main.read_gpr(2U) == 0U && main.read_gpr(3U) == 1U &&
              main.count_active_cycles == 2U,
          "repeated budget-1 Count runs did not preserve active-cycle state");
  }

  {
    SparseMemory memory;
    memory.put_word(0x80c0U, mfc0_count(2U));
    memory.put_word(0x80c4U, mfc0_count(3U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x80c0U);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    auto clock = test_count_clock();
    const auto first = scheduler.run(main, media_engine, memory, interpreter,
                                     1U, timing, nullptr, nullptr, &clock);
    const auto before = main;
    bool rejected_omission = false;
    try {
      static_cast<void>(scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing));
    } catch (const std::invalid_argument&) {
      rejected_omission = true;
    }
    check(first.instructions == 1U && rejected_omission &&
              pcpu::same_cpu_state(main, before),
          "Count-bound scheduler accepted an omitted Count clock");
  }

  {
    SparseMemory memory;
    memory.put_word(0x8140U, mfc0_count(2U));
    memory.put_word(0x8144U, mfc0_count(3U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8140U);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    auto clock = test_count_clock();
    pcpu::CountClock changed_clock(pcpu::CountClockProfile{
        0U, 0U, 1U, 2U, "changed-test-main-count-clock",
        "changed synthetic unit-test profile; no PSP timing admission"});
    static_cast<void>(scheduler.run(main, media_engine, memory, interpreter,
                                    1U, timing, nullptr, nullptr, &clock));
    const auto before = main;
    bool rejected_profile_change = false;
    try {
      static_cast<void>(scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing, nullptr, nullptr,
                                      &changed_clock));
    } catch (const std::invalid_argument&) {
      rejected_profile_change = true;
    }
    check(rejected_profile_change && pcpu::same_cpu_state(main, before),
          "Count-bound scheduler accepted a changed Count profile");
  }

  {
    SparseMemory memory;
    memory.put_word(0x8180U, mfc0_count(2U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8180U);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    scheduler.schedule(0U, pcpu::CoreId::Main, 8U);
    auto first_clock = test_count_clock(0x10U);
    bool rejected_missing_hook = false;
    try {
      static_cast<void>(scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing, nullptr, nullptr,
                                      &first_clock));
    } catch (const std::invalid_argument&) {
      rejected_missing_hook = true;
    }
    pcpu::CountClock later_clock(pcpu::CountClockProfile{
        0x20U, 0U, 1U, 1U, "later-test-main-count-clock",
        "later synthetic unit-test profile; no PSP timing admission"});
    RecordingHooks hooks;
    const auto accepted = scheduler.run(main, media_engine, memory, interpreter,
                                        1U, timing, &hooks, nullptr,
                                        &later_clock);
    check(rejected_missing_hook && accepted.instructions == 1U &&
              accepted.events == 1U && main.read_gpr(2U) == 0x20U,
          "rejected first Count run permanently bound the scheduler profile");
  }

  {
    SparseMemory memory;
    memory.put_word(0x81c0U, mfc0_count(2U));
    memory.put_word(0x81c4U, mfc0_count(3U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x81c0U);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    auto clock = test_count_clock();
    const auto active_timing = pcpu::InstructionTiming::main_active_count_leaf_loop();
    static_cast<void>(scheduler.run(main, media_engine, memory, interpreter,
                                    1U, timing, nullptr, nullptr, &clock));
    const auto before = main;
    bool rejected_fixed_to_leaf = false;
    try {
      static_cast<void>(scheduler.run(main, media_engine, memory, interpreter,
                                      1U, active_timing, nullptr, nullptr,
                                      &clock));
    } catch (const std::invalid_argument&) {
      rejected_fixed_to_leaf = true;
    }
    check(rejected_fixed_to_leaf && pcpu::same_cpu_state(main, before),
          "Count-bound scheduler accepted a fixed-to-leaf timing transition");
  }

  {
    SparseMemory memory;
    memory.put_word(0x8200U, mfc0_count(2U));
    memory.put_word(0x8204U, mfc0_count(3U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8200U);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    auto clock = test_count_clock();
    const auto active_timing = pcpu::InstructionTiming::main_active_count_leaf_loop();
    static_cast<void>(scheduler.run(main, media_engine, memory, interpreter,
                                    1U, active_timing, nullptr, nullptr,
                                    &clock));
    const auto before = main;
    bool rejected_leaf_to_fixed = false;
    try {
      static_cast<void>(scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing, nullptr, nullptr, &clock));
    } catch (const std::invalid_argument&) {
      rejected_leaf_to_fixed = true;
    }
    check(rejected_leaf_to_fixed && pcpu::same_cpu_state(main, before),
          "Count-bound scheduler accepted a leaf-to-fixed timing transition");
  }

  {
    SparseMemory memory;
    memory.put_word(0x8160U, mfc0_count(2U));
    memory.put_word(0x8164U, mfc0_count(3U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8160U);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    auto clock = test_count_clock();
    static_cast<void>(scheduler.run(main, media_engine, memory, interpreter,
                                    1U, timing, nullptr, nullptr, &clock));
    main.count_active_cycles = 0U;
    const auto before = main;
    bool rejected_rollback = false;
    try {
      static_cast<void>(scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing, nullptr, nullptr, &clock));
    } catch (const std::invalid_argument&) {
      rejected_rollback = true;
    }
    check(rejected_rollback && pcpu::same_cpu_state(main, before),
          "Count-bound scheduler accepted an active-cycle rollback");
  }
}

void test_mfc0_count_core_and_privilege_rejection() {
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  auto clock = test_count_clock();

  {
    SparseMemory memory;
    memory.put_word(0x8100U, mfc0_count(2U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8180U);
    main.runnable = false;
    main.count_active_cycles_valid = true;
    main.count_active_cycles = 7U;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine, 0x8100U);
    pcpu::CooperativeScheduler scheduler;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing, nullptr, nullptr, &clock);
    check(result.reason == pcpu::StopReason::CpuFault &&
              result.faulted_core == pcpu::CoreId::MediaEngine &&
              media_engine.fault.message.find("mfc0_count") != std::string::npos &&
              main.count_active_cycles == 7U,
          "ME mfc0_count did not fail closed without charging Main Count");
  }

  {
    SparseMemory memory;
    memory.put_word(0x8120U, mfc0_count(2U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8120U);
    main.set_base_privilege(pcpu::PrivilegeMode::User);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing, nullptr, nullptr, &clock);
    check(result.reason == pcpu::StopReason::CpuFault &&
              main.fault.message.find("mfc0_count") != std::string::npos &&
              main.count_active_cycles == 0U,
          "user-mode mfc0_count did not fail closed before active-cycle charge");
  }
}

void test_mfc0_count_delay_slot_and_idle_accounting() {
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  auto clock = test_count_clock();

  {
    SparseMemory memory;
    memory.put_word(0x8200U, beq(0U, 0U, 1));
    memory.put_word(0x8204U, mfc0_count(2U));
    memory.put_word(0x8208U, 0U);
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8200U);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      2U, timing, nullptr, nullptr, &clock);
    check(result.instructions == 2U && main.read_gpr(2U) == 1U &&
              main.count_active_cycles == 2U,
          "delay-slot mfc0_count did not read the pre-retirement active Count");
  }

  {
    SparseMemory memory;
    memory.put_word(0x8240U, mfc0_count(2U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8240U);
    main.runnable = false;
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    scheduler.schedule(5U, pcpu::CoreId::Main, 11U);
    RecordingHooks hooks;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      1U, timing, &hooks, nullptr, &clock);
    check(result.instructions == 1U && result.events == 1U &&
              main.retired_cycles == 6U && main.count_active_cycles == 1U &&
              main.read_gpr(2U) == 0U,
          "idle event wake charged Main Count with elapsed event time");
  }

  {
    SparseMemory memory;
    memory.put_word(0x8280U, addiu(2U, 2U, 1));
    memory.put_word(0x8284U, addiu(2U, 2U, 1));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x82c0U);
    main.runnable = false;
    main.count_active_cycles_valid = true;
    main.count_active_cycles = 7U;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine, 0x8280U);
    pcpu::CooperativeScheduler scheduler;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      2U, timing, nullptr, nullptr, &clock);
    check(result.instructions == 2U && main.count_active_cycles == 7U &&
              media_engine.retired_cycles == 2U,
          "ME CPU work charged the halted Main active Count");
  }

  {
    SparseMemory memory;
    pcpu::CpuState main(pcpu::CoreId::Main, 0x82e0U);
    main.count_active_cycles_valid = true;
    main.count_active_cycles = 123U;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    scheduler.schedule(0U, pcpu::CoreId::Main, 8U);
    RecordingHooks hooks;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      0U, timing, &hooks, nullptr, &clock);
    check(result.instructions == 0U && result.events == 1U &&
              main.count_active_cycles == 123U,
          "device event completion charged Main active Count without CPU work");
  }
}

void test_main_active_count_leaf_loop_timing_profile() {
  const auto active_profile = pcpu::InstructionTiming::main_active_count_leaf_loop();
  check(run_count_busy_leaf_delta(1000U, active_profile) == 5001U &&
            run_count_busy_leaf_delta(10000U, active_profile) == 50001U,
        "opt-in active Count timing did not replay captured busy-loop rows");
  check(run_count_busy_leaf_delta(10U, pcpu::InstructionTiming{}) == 33U,
        "default fixed-one timing profile did not preserve old Count accounting");

  pcpu::Interpreter interpreter;
  auto clock = test_count_clock();
  {
    SparseMemory memory;
    memory.put_word(0x8300U, mfc0_count(8U));
    memory.put_word(0x8304U, addiu(9U, 0U, 0));
    memory.put_word(0x8308U, bne(9U, 0U, -1));
    memory.put_word(0x830cU, 0U);
    memory.put_word(0x8310U, mfc0_count(10U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8300U);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      5U, active_profile, nullptr, nullptr,
                                      &clock);
    check(result.instructions == 5U && main.read_gpr(10U) - main.read_gpr(8U) == 4U,
          "untaken backward BNE received the taken-loop Count cost");
  }

  {
    SparseMemory memory;
    memory.put_word(0x8340U, mfc0_count(8U));
    memory.put_word(0x8344U, addiu(9U, 0U, 1));
    memory.put_word(0x8348U, bne(9U, 0U, 1));
    memory.put_word(0x834cU, 0U);
    memory.put_word(0x8350U, mfc0_count(10U));
    pcpu::CpuState main(pcpu::CoreId::Main, 0x8340U);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      5U, active_profile, nullptr, nullptr,
                                      &clock);
    check(result.instructions == 5U && main.read_gpr(10U) - main.read_gpr(8U) == 4U,
          "taken forward BNE received the backward-loop Count cost");
  }

  for (const auto spacing : {0U, 1U, 4U, 16U}) {
    SparseMemory memory;
    const auto pc = 0x8400U + spacing * 0x40U;
    install_count_spacing(memory, pc, spacing);
    pcpu::CpuState main(pcpu::CoreId::Main, pc);
    main.count_active_cycles_valid = true;
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;
    const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                      static_cast<std::size_t>(spacing + 2U),
                                      active_profile, nullptr, nullptr, &clock);
    check(result.instructions == static_cast<std::size_t>(spacing + 2U) &&
              main.read_gpr(9U) - main.read_gpr(8U) == spacing + 1U,
          "Count spacing row did not match active instruction costs");
  }
}

void test_prebuilt_icache_entry_to_import_boundary() {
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
  pcpu::CpuState main(pcpu::CoreId::Main, loaded.entry,
                      pcpu::EntryContext::PspProcess);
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
  psprecomp::baremetal::PrxImportBoundary import_boundary(loaded);
  const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                    100U, timing, nullptr, &import_boundary);
  check(result.reason == pcpu::StopReason::InstructionBoundary &&
            result.boundary_core == pcpu::CoreId::Main &&
            result.instructions == 31U,
        "prebuilt icache entry-to-import slice faulted");
  constexpr std::uint32_t create_thread_stub = 0x08816cbcU;
  check(main.pc == create_thread_stub && !main.in_delay_slot,
        "icache entry did not stop before executing its first import stub: pc=" +
            std::to_string(main.pc) + " delay=" +
            std::to_string(main.in_delay_slot));
  std::uint32_t stub_jump = 0U;
  std::uint32_t stub_delay = 0U;
  check(memory.device_read(create_thread_stub, 4U, stub_jump, memory_fault) &&
            memory.device_read(create_thread_stub + 4U, 4U, stub_delay,
                               memory_fault) &&
            stub_jump == 0x03e00008U && stub_delay == 0U &&
            main.read_gpr(31U) == 0x08804154U,
        "import boundary modified or executed the raw guest stub");
  const auto* threadman = import_boundary.library();
  check(threadman != nullptr && import_boundary.function_index() == 9U &&
            threadman->name == "ThreadManForUser" &&
            import_boundary.function_nid() == 0x446d8de6U &&
            threadman->function_nids.size() > 10U &&
            threadman->function_stubs + 9U * 8U == create_thread_stub &&
            threadman->function_nids[9U] == 0x446d8de6U &&
            threadman->function_stubs + 10U * 8U == 0x08816cc4U &&
            threadman->function_nids[10U] == 0xf475845dU,
        "icache import boundary did not resolve to CreateThread/StartThread");
  check(main.read_gpr(4U) == 0x08816fa0U &&
            main.read_gpr(5U) == 0x08804000U && main.read_gpr(6U) == 32U &&
            main.read_gpr(7U) == 0x00040000U && main.read_gpr(9U) == 0U,
        "sceKernelCreateThread arguments diverged at the import boundary");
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

void test_prebuilt_icache_main_to_cache_import_boundary() {
  constexpr std::uint32_t load_address = 0x08804000U;
  constexpr std::uint32_t test_main = 0x0880436cU;
  constexpr std::uint32_t initial_sp = 0x09fff000U;
  const auto loaded = PrxImage::from_file(PSP_ICACHE_PRX).load(load_address);
  psprecomp::memory::MachineMemory memory(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  pcpu::MemoryFault memory_fault;
  for (const auto& segment : loaded.segments) {
    check(memory.device_write_bytes(segment.runtime_address, segment.bytes,
                                    memory_fault),
          "failed to place icache corpus for its test-main slice");
  }
  pcpu::CpuState main(pcpu::CoreId::Main, test_main,
                      pcpu::EntryContext::PspProcess);
  main.write_gpr(4U, 0x11112222U);
  main.write_gpr(5U, 0x33334444U);
  main.write_gpr(29U, initial_sp);
  main.write_gpr(31U, 0x0badf00dU);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  pcpu::Interpreter interpreter;
  pcpu::CooperativeScheduler scheduler;
  pcpu::InstructionTiming timing;
  psprecomp::baremetal::PrxImportBoundary import_boundary(loaded);
  const auto result = scheduler.run(main, media_engine, memory, interpreter,
                                    100U, timing, nullptr, &import_boundary);
  const auto* library = import_boundary.library();
  check(result.reason == pcpu::StopReason::InstructionBoundary &&
            result.instructions == 11U && main.pc == 0x08816ce4U &&
            library != nullptr && library->name == "UtilsForKernel" &&
            import_boundary.function_index() == 0U &&
            import_boundary.function_nid() == 0xc2df770eU,
        "icache test main did not stop at IcacheInvalidateRange");
  check(main.read_gpr(4U) == 0x0881e384U &&
            main.read_gpr(5U) == 0x1000U &&
            main.read_gpr(29U) == initial_sp - 16U &&
            main.read_gpr(30U) == initial_sp - 16U &&
            main.read_gpr(31U) == 0x08804398U,
        "IcacheInvalidateRange call state or arguments diverged");
  std::uint32_t stub_jump = 0U;
  std::uint32_t stub_delay = 0U;
  check(memory.device_read(main.pc, 4U, stub_jump, memory_fault) &&
            memory.device_read(main.pc + 4U, 4U, stub_delay, memory_fault) &&
            stub_jump == 0x03e00008U && stub_delay == 0U,
        "cache import boundary modified or executed the raw guest stub");
}

void test_hardware_ordered_dynamic_code_visibility() {
  constexpr std::uint32_t code = 0x08002000U;
  constexpr std::uint32_t return_pc = 0x08003000U;
  auto profile = psprecomp::machine::MachineProfile::locked_01g_661(0U);
  psprecomp::memory::MachineMemory memory(profile);
  pcpu::MemoryFault fault;
  check(memory.device_write(code, addiu(2U, 0U, 1), 4U, fault) &&
            memory.device_write(code + 4U, jr(31U), 4U, fault) &&
            memory.device_write(code + 8U, 0U, 4U, fault),
        "failed to place hardware-ordered dynamic-code fixture");
  pcpu::CpuState state(pcpu::CoreId::Main, code);
  state.write_gpr(31U, return_pc);
  pcpu::Interpreter interpreter;
  const auto reset = [&]() {
    state.pc = code;
    state.next_pc = code + 4U;
    state.in_delay_slot = false;
    state.delay_slot_owner_pc = 0U;
    state.write_gpr(2U, 0U);
  };
  const auto execute = [&]() {
    for (std::size_t index = 0; index < 3U; ++index) {
      check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired,
            "dynamic-code fixture faulted");
    }
    check(state.pc == return_pc && !state.in_delay_slot,
          "dynamic-code fixture did not retire through its return delay slot");
    return state.read_gpr(2U);
  };

  check(execute() == 1U, "initial instruction-visible program diverged");
  check(memory.cpu_write(state, code, addiu(2U, 0U, 42), 4U, fault),
        "failed to write replacement code through D-cache");
  check(memory.cache_operation(
            state, psprecomp::memory::CacheOperation::InstructionInvalidate,
            code, 4U, fault),
        "failed to invalidate replacement code's I-cache line");
  reset();
  check(execute() == 1U,
        "I invalidate incorrectly exposed dirty D-cache replacement bytes");

  check(memory.cache_operation(
            state,
            psprecomp::memory::CacheOperation::DataWritebackInvalidate, code,
            4U, fault),
        "dynamic-code D-cache writeback/invalidate failed");
  reset();
  check(execute() == 1U,
        "D writeback incorrectly bypassed the stale I-cache line");

  check(memory.cache_operation(
            state, psprecomp::memory::CacheOperation::InstructionInvalidate,
            code, 4U, fault),
        "dynamic-code I-cache invalidate failed");
  reset();
  check(execute() == 42U,
        "D writeback/invalidate then I invalidate did not expose new code");
}

void test_scalar_store_machine_cache_visibility() {
  constexpr std::uint32_t code = 0x08006000U;
  constexpr std::uint32_t data = 0x08007000U;
  auto profile = psprecomp::machine::MachineProfile::locked_01g_661(0U);
  psprecomp::memory::MachineMemory memory(profile);
  pcpu::MemoryFault fault;
  check(memory.device_write(code, i_word(0x28U, 8U, 9U, 1U), 4U, fault) &&
            memory.device_write(code + 4U, i_word(0x29U, 8U, 9U, 2U), 4U,
                                fault) &&
            memory.device_write(code + 8U, i_word(0x28U, 8U, 9U, 0U), 4U,
                                fault) &&
            memory.device_write(data, 0x11223344U, 4U, fault),
        "failed to place scalar-store cache fixture");
  pcpu::CpuState state(pcpu::CoreId::Main, code);
  state.write_gpr(8U, data);
  state.write_gpr(9U, 0xaabbccddU);
  pcpu::Interpreter interpreter;
  check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            interpreter.step(state, memory).status == pcpu::StepStatus::Retired,
        "cached scalar stores faulted");
  std::uint32_t value = 0U;
  check(memory.device_read(data, 4U, value, fault) && value == 0x11223344U,
        "cached byte/halfword stores leaked before D writeback");
  check(memory.load(state, data, 4U, value, fault) && value == 0xccdddd44U,
        "CPU did not observe its cached byte/halfword stores");
  check(memory.cache_operation(
            state, psprecomp::memory::CacheOperation::DataWriteback, data, 4U,
            fault) &&
            memory.device_read(data, 4U, value, fault) &&
            value == 0xccdddd44U,
        "D writeback did not expose cached scalar stores to the device");

  state.pc = code + 8U;
  state.next_pc = code + 12U;
  state.write_gpr(8U, data | 0x40000000U);
  state.write_gpr(9U, 0xaaU);
  check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            memory.device_read(data, 4U, value, fault) &&
            value == 0xccddddaaU,
        "uncached byte store was not immediately device-visible");
}

void test_vfpu_machine_memory_visibility() {
  constexpr std::uint32_t code = 0x0800a000U;
  constexpr std::uint32_t data = 0x0800b000U;
  constexpr std::uint32_t loaded_data = data + 0x40U;
  constexpr std::uint32_t cu2 = 1U << 30U;
  auto profile = psprecomp::machine::MachineProfile::locked_01g_661(0U);
  psprecomp::memory::MachineMemory memory(profile);
  pcpu::MemoryFault fault;
  check(memory.device_write(
            code, vfpu_memory(0xf8000000U, 0x20U, 8U, 0), 4U, fault) &&
            memory.device_write(
                code + 4U,
                vfpu_memory(0xf8000000U, 0x20U, 8U, 0), 4U, fault) &&
            memory.device_write(
                code + 8U,
                vfpu_memory(0xd8000000U, 0x00U, 9U, 0), 4U, fault),
        "failed to place VFPU MachineMemory fixture");
  for (std::uint32_t lane = 0U; lane < 4U; ++lane) {
    check(memory.device_write(loaded_data + lane * 4U,
                              0x77000000U | lane, 4U, fault),
          "failed to place LVQ device-visible source");
  }

  pcpu::CpuState state(pcpu::CoreId::Main, code);
  state.cop0.status = cu2;
  state.write_gpr(8U, data);
  state.write_gpr(9U, loaded_data);
  for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
    state.write_vpr(lane, 0x33000000U | lane);
  }
  pcpu::Interpreter interpreter;
  check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired,
        "cached end-to-end SVQ faulted");
  std::uint32_t visible = 0U;
  check(memory.device_read(data, 4U, visible, fault) && visible == 0U,
        "cached end-to-end SVQ leaked before D writeback");
  check(memory.cache_operation(
            state, psprecomp::memory::CacheOperation::DataWriteback, data,
            16U, fault),
        "cached end-to-end SVQ writeback failed");
  for (std::uint32_t lane = 0U; lane < 4U; ++lane) {
    check(memory.device_read(data + lane * 4U, 4U, visible, fault) &&
              visible == (0x33000000U | lane),
          "cached end-to-end SVQ writeback lost a lane");
  }

  state.write_gpr(8U, data | 0x40000000U);
  for (std::uint8_t lane = 0U; lane < 4U; ++lane) {
    state.write_vpr(lane, 0x44000000U | lane);
  }
  check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired,
        "uncached end-to-end SVQ faulted");
  for (std::uint32_t lane = 0U; lane < 4U; ++lane) {
    check(memory.device_read(data + lane * 4U, 4U, visible, fault) &&
              visible == (0x44000000U | lane),
          "uncached end-to-end SVQ was not immediately device-visible");
  }

  check(interpreter.step(state, memory).status == pcpu::StepStatus::Retired &&
            state.read_vpr(0U) == 0x77000000U &&
            state.read_vpr(32U) == 0x77000001U &&
            state.read_vpr(64U) == 0x77000002U &&
            state.read_vpr(96U) == 0x77000003U,
        "cached end-to-end LVQ lost its hardware-pinned aliases");
}

// Pins the fpu.prx fix: the pspautotests fpu corpus transcript
// (refs/pspautotests/tests/cpu/fpu/fpu.prx, fpu.expected) is hardware ground
// truth that test_main's very first instruction (an LWC1) executes
// successfully on real PSP process entry, not a CoprocessorUnusable
// exception. A real PspProcess entry must therefore already have Status.CU1
// armed; Reset entry (CPU reset, not process entry) must not gain it.
void test_psp_process_entry_arms_cop1_usable() {
  constexpr std::uint32_t kCoprocessor1Usable = 1U << 29U;
  const auto process_entry = psp_process_main(0x08804000U);
  check((process_entry.cop0.status & kCoprocessor1Usable) != 0U,
        "PspProcess entry did not arm Status.CU1 for the fpu.prx corpus");

  const pcpu::CpuState reset_entry(pcpu::CoreId::Main, 0x08804000U);
  check((reset_entry.cop0.status & kCoprocessor1Usable) == 0U,
        "CPU reset entry gained Status.CU1 that only PspProcess entry owns");

  const auto media_engine_process_entry = pcpu::CpuState(
      pcpu::CoreId::MediaEngine, 0x08804000U, pcpu::EntryContext::PspProcess);
  check((media_engine_process_entry.cop0.status & kCoprocessor1Usable) == 0U,
        "Media Engine PspProcess entry gained Main's CU1 arming");
}

}  // namespace

int main() {
  try {
    test_exact_cpu_state_equality();
    test_psp_process_entry_arms_cop1_usable();
    test_integer_memory_and_delay_slot();
    test_fail_closed_decode_and_delay_control();
    test_sync_ordering_barrier();
    test_cache_fail_closed_ordering();
    test_main_interrupt_control_family();
    test_main_interrupt_latch_profile_status_ie();
    test_software_cause_rmw_profile();
    test_interrupt_dispatch_profile_context_and_status();
    test_interrupt_dispatch_jump_alignment_profile();
    test_executable_inventory_and_address_exceptions();
    test_cp0_state_and_exception_return();
    test_cop1_raw_transport_and_unusable_exception();
    test_cop1_scalar_sign_family();
    test_cop1_scalar_compare_family();
    test_cop1_scalar_convert_family();
    test_cop1_scalar_arith_family();
    test_cop1_fcr31_write_family();
    test_cop1_control_transport_profile();
    test_cop1_control_and_branch_family();
    test_vfpu_raw_transport_and_transactional_memory();
    test_vfpu_partial_quad_memory();
    test_vfpu_prefix_producers();
    test_syscall_exception_entry();
    test_breakpoint_exception_entry();
    test_branch_and_likely_family();
    test_signed_overflow_arithmetic_family();
    test_nontrapping_integer_alu_family();
    test_multiply_divide_unit_family();
    test_special3_scalar_family();
    test_scalar_byte_halfword_memory_family();
    test_ll_sc_post_ipl_model_boundary_preserves_pre_effect_state();
    test_ll_sc_machine_memory_cached_main_ram_regression();
    test_ll_sc_same_agent_reservation_family();
    test_unaligned_word_merge_family();
    test_jump_and_link_ordering();
    test_async_interrupt_admission();
    test_scheduler_interrupt_admission();
    test_scheduler_reject_retry_preserves_cpu_deadlines();
    test_dual_cpu_scheduler_events();
    test_event_observes_delay_boundary();
    test_event_observes_branch_likely_annul();
    test_event_precedes_instruction_boundary_without_fetch();
    test_halted_core_wakes_at_future_event();
    test_scheduler_rejects_retired_history_and_overflow();
    test_mfc0_count_active_clock_binding();
    test_count_compare_profile_transfers_and_timer_guards();
    test_count_compare_scheduler_unknown_and_deadline_behavior();
    test_mfc0_count_repeated_runs_and_binding_rejection();
    test_mfc0_count_core_and_privilege_rejection();
    test_mfc0_count_delay_slot_and_idle_accounting();
    test_main_active_count_leaf_loop_timing_profile();
    test_zero_budget_pumps_due_events();
    test_prebuilt_icache_entry_to_import_boundary();
    test_prebuilt_icache_main_to_cache_import_boundary();
    test_hardware_ordered_dynamic_code_visibility();
    test_scalar_store_machine_cache_visibility();
    test_vfpu_machine_memory_visibility();
    std::cout << "CPU executor tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
