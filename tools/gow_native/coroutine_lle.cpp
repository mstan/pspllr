// SPDX-License-Identifier: MIT
#include "interpreter.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using psprecomp::cpu::CoreId;
using psprecomp::cpu::CpuState;
using psprecomp::cpu::EntryContext;
using psprecomp::cpu::Interpreter;
using psprecomp::cpu::Memory;
using psprecomp::cpu::MemoryFault;
using psprecomp::cpu::MemoryFaultKind;
using psprecomp::cpu::StepStatus;

constexpr std::uint32_t kFunctionStart = 0x08A157B8U;
constexpr std::uint32_t kFunctionEnd = 0x08A158A0U;
constexpr std::uint32_t kFunctionBytes = kFunctionEnd - kFunctionStart;
constexpr std::uint32_t kImageBase = 0x08804000U;
constexpr std::uint32_t kImageSize = 3590780U;
constexpr std::uint32_t kSwapSlot = 0x08B36148U;
constexpr std::uint32_t kCurrentObjectSlot = 0x08B36150U;
constexpr std::uint32_t kFrameBytes = 0x60U;
constexpr std::uint32_t kMaxSteps = 64U;

struct Access final {
  std::string operation;
  std::uint32_t pc{};
  std::uint32_t address{};
  std::uint32_t size{};
  std::uint32_t value{};
};

struct Region final {
  std::uint32_t base{};
  std::vector<std::uint8_t> bytes;
  bool executable{};
  bool writable{};
};

class RouteMemory final : public Memory {
 public:
  void map(std::uint32_t base, std::vector<std::uint8_t> bytes,
           const bool executable, const bool writable) {
    if (bytes.empty() ||
        static_cast<std::uint64_t>(base) + bytes.size() >
            std::numeric_limits<std::uint32_t>::max()) {
      throw std::runtime_error("invalid mapped region");
    }
    const std::uint64_t end = static_cast<std::uint64_t>(base) + bytes.size();
    for (const auto& region : regions_) {
      const std::uint64_t other_end =
          static_cast<std::uint64_t>(region.base) + region.bytes.size();
      if (base < other_end && region.base < end) {
        throw std::runtime_error("overlapping mapped regions");
      }
    }
    regions_.push_back({base, std::move(bytes), executable, writable});
  }

  bool fetch_u32(const CpuState&, const std::uint32_t address,
                 std::uint32_t& value, MemoryFault& fault) override {
    const Region* region = find(address, sizeof(value));
    if (region == nullptr || !region->executable) {
      return fail(address, "instruction fetch outside original routine range",
                  fault);
    }
    return read_bytes(address, sizeof(value), value, fault,
                      "instruction fetch unmapped");
  }

  bool load(const CpuState& state, const std::uint32_t address,
            const std::uint32_t size, std::uint32_t& value,
            MemoryFault& fault) override {
    if (!read_bytes(address, size, value, fault, "data load unmapped")) {
      return false;
    }
    accesses_.push_back({"load", state.pc, address, size, value});
    return true;
  }

  bool store(const CpuState& state, const std::uint32_t address,
             const std::uint32_t value, const std::uint32_t size,
             MemoryFault& fault) override {
    Region* region = find_mutable(address, size);
    if (region == nullptr || !region->writable || size == 0U || size > 4U) {
      return fail(address, "data store outside writable fixture memory", fault);
    }
    const auto offset = static_cast<std::size_t>(address - region->base);
    for (std::uint32_t index = 0; index < size; ++index) {
      region->bytes[offset + index] =
          static_cast<std::uint8_t>(value >> (index * 8U));
    }
    accesses_.push_back({"store", state.pc, address, size, value});
    fault = {};
    return true;
  }

  bool load_u32x4(const CpuState& state, const std::uint32_t address,
                  std::array<std::uint32_t, 4>& values,
                  MemoryFault& fault) override {
    std::array<std::uint32_t, 4> loaded{};
    for (std::uint32_t index = 0; index < loaded.size(); ++index) {
      if (!load(state, address + index * 4U, 4U, loaded[index], fault)) {
        return false;
      }
    }
    values = loaded;
    return true;
  }

  bool store_u32x4(const CpuState& state, const std::uint32_t address,
                   const std::array<std::uint32_t, 4>& values,
                   MemoryFault& fault) override {
    Region* region = find_mutable(address, 16U);
    if (region == nullptr || !region->writable) {
      return fail(address, "quad data store outside writable fixture memory",
                  fault);
    }
    for (std::uint32_t index = 0; index < values.size(); ++index) {
      if (!store(state, address + index * 4U, values[index], 4U, fault)) {
        return false;
      }
    }
    return true;
  }

  void poke_word(std::uint32_t address, const std::uint32_t value) {
    Region* region = find_mutable(address, 4U);
    if (region == nullptr || !region->writable) {
      throw std::runtime_error("fixture word outside writable memory");
    }
    auto offset = static_cast<std::size_t>(address - region->base);
    for (std::uint32_t index = 0; index < 4U; ++index) {
      region->bytes[offset + index] =
          static_cast<std::uint8_t>(value >> (index * 8U));
    }
  }

  [[nodiscard]] std::uint32_t peek_word(std::uint32_t address) const {
    std::uint32_t result{};
    MemoryFault fault{};
    if (!read_bytes(address, 4U, result, fault, "fixture word unmapped")) {
      throw std::runtime_error(fault.message);
    }
    return result;
  }

  [[nodiscard]] std::vector<std::uint32_t> words(
      const std::uint32_t base, const std::uint32_t byte_count) const {
    if ((byte_count & 3U) != 0U) throw std::runtime_error("unaligned word dump");
    std::vector<std::uint32_t> result;
    for (std::uint32_t offset = 0; offset < byte_count; offset += 4U) {
      result.push_back(peek_word(base + offset));
    }
    return result;
  }

  [[nodiscard]] const std::vector<Access>& accesses() const noexcept {
    return accesses_;
  }

 private:
  [[nodiscard]] const Region* find(std::uint32_t address,
                                   std::uint32_t size) const noexcept {
    if (size == 0U) return nullptr;
    const std::uint64_t end = static_cast<std::uint64_t>(address) + size;
    for (const auto& region : regions_) {
      const std::uint64_t region_end =
          static_cast<std::uint64_t>(region.base) + region.bytes.size();
      if (address >= region.base && end <= region_end) return &region;
    }
    return nullptr;
  }

  [[nodiscard]] Region* find_mutable(std::uint32_t address,
                                     std::uint32_t size) noexcept {
    if (size == 0U) return nullptr;
    const std::uint64_t end = static_cast<std::uint64_t>(address) + size;
    for (auto& region : regions_) {
      const std::uint64_t region_end =
          static_cast<std::uint64_t>(region.base) + region.bytes.size();
      if (address >= region.base && end <= region_end) return &region;
    }
    return nullptr;
  }

  bool read_bytes(std::uint32_t address, std::uint32_t size,
                  std::uint32_t& value, MemoryFault& fault,
                  const char* message) const {
    const Region* region = find(address, size);
    if (region == nullptr || size == 0U || size > 4U) {
      return fail(address, message, fault);
    }
    const auto offset = static_cast<std::size_t>(address - region->base);
    value = 0U;
    for (std::uint32_t index = 0; index < size; ++index) {
      value |= static_cast<std::uint32_t>(region->bytes[offset + index])
               << (index * 8U);
    }
    fault = {};
    return true;
  }

  static bool fail(std::uint32_t address, const char* message,
                   MemoryFault& fault) {
    fault = {MemoryFaultKind::AddressError, address, message};
    return false;
  }

  std::vector<Region> regions_;
  std::vector<Access> accesses_;
};

struct Snapshot final {
  std::array<std::uint32_t, 32> gpr{};
  std::array<std::uint32_t, 32> fpr{};
};

[[nodiscard]] Snapshot snapshot(const CpuState& state) {
  Snapshot result{};
  for (std::uint8_t index = 0; index < 32U; ++index) {
    result.gpr[index] = state.read_gpr(index);
    result.fpr[index] = state.read_fpr(index);
  }
  return result;
}

[[nodiscard]] std::vector<std::uint32_t> saved_frame(const Snapshot& state) {
  std::vector<std::uint32_t> frame(24U);
  frame[0] = state.gpr[4];
  frame[1] = state.gpr[31];
  for (std::uint32_t index = 0; index < 8U; ++index) {
    frame[2U + index] = state.gpr[16U + index];
  }
  frame[10] = state.gpr[30];
  frame[11] = state.gpr[31];
  for (std::uint32_t index = 0; index < 12U; ++index) {
    frame[12U + index] = state.fpr[20U + index];
  }
  return frame;
}

void put_frame(RouteMemory& memory, const std::uint32_t address,
               const std::vector<std::uint32_t>& words) {
  if (words.size() != 24U) throw std::runtime_error("coroutine frame must be 0x60 bytes");
  for (std::uint32_t index = 0; index < words.size(); ++index) {
    memory.poke_word(address + index * 4U, words[index]);
  }
}

void check(bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

[[nodiscard]] std::string hex32(const std::uint32_t value) {
  std::ostringstream result;
  result << "0x" << std::uppercase << std::hex << std::setw(8)
         << std::setfill('0') << value;
  return result.str();
}

[[nodiscard]] const char* caller_function(const std::uint32_t address) {
  switch (address) {
    case 0x088D9D80U: return "f_088D96D4";
    case 0x088DA35CU: return "f_088DA2EC";
    case 0x088DA65CU:
    case 0x088DA8C4U:
    case 0x088DA958U: return "f_088DA61C";
    case 0x088DD740U: return "f_088DD3D8";
    case 0x088DF1F8U: return "f_088DF128";
    case 0x088E37F0U: return "f_088E3744";
    case 0x088E3C8CU: return "f_088E3B5C";
    case 0x088E45F0U: return "f_088E45A0";
    default: throw std::runtime_error("validated callsite lacks a function owner");
  }
}

[[nodiscard]] const char* caller_source(const std::uint32_t address) {
  switch (address) {
    case 0x088D9D80U:
    case 0x088DA35CU:
    case 0x088DA65CU:
    case 0x088DA8C4U:
    case 0x088DA958U:
    case 0x088DD740U:
    case 0x088DF1F8U: return "code_029.c";
    case 0x088E37F0U:
    case 0x088E3C8CU:
    case 0x088E45F0U: return "code_030.c";
    default: throw std::runtime_error("validated callsite lacks a source unit");
  }
}

void print_hex_array(std::ostream& out, const std::uint32_t* values,
                     const std::size_t count) {
  out << '[';
  for (std::size_t index = 0; index < count; ++index) {
    if (index != 0U) out << ',';
    out << '"' << hex32(values[index]) << '"';
  }
  out << ']';
}

void print_words(std::ostream& out,
                 const std::vector<std::uint32_t>& words) {
  print_hex_array(out, words.data(), words.size());
}

struct Fixture final {
  RouteMemory memory;
  CpuState state;
  std::uint32_t id{};
  std::uint32_t frame_a{};
  std::uint32_t frame_b{};
  std::uint32_t caller_ra_a{};
  std::uint32_t caller_ra_b{};
  std::uint32_t current_object{};
  std::vector<std::uint32_t> frame_b_initial;
  Snapshot state_a_initial{};

  Fixture(std::uint32_t fixture_id, const std::uint32_t caller_ra,
          const std::uint32_t target_ra, const std::vector<std::uint8_t>& code)
      : state(CoreId::Main, kFunctionStart, EntryContext::PspProcess), id(fixture_id),
        caller_ra_a(caller_ra), caller_ra_b(target_ra),
        current_object(0x0C000000U + fixture_id) {
    const std::uint32_t stack_a = 0x09F00000U + fixture_id * 0x10000U;
    const std::uint32_t stack_b = 0x09E00000U + fixture_id * 0x10000U;
    frame_a = stack_a - kFrameBytes;
    frame_b = stack_b - kFrameBytes;
    if ((frame_a & 15U) != 0U || (frame_b & 15U) != 0U) {
      throw std::runtime_error("fixture stacks must be 16-byte aligned");
    }

    memory.map(kFunctionStart, code, true, false);
    memory.map(frame_a, std::vector<std::uint8_t>(kFrameBytes, 0xCCU), false,
               true);
    memory.map(frame_b, std::vector<std::uint8_t>(kFrameBytes, 0xDDU), false,
               true);
    memory.map(kSwapSlot, std::vector<std::uint8_t>(12U, 0U), false, true);

    for (std::uint8_t index = 1U; index < 32U; ++index) {
      state.write_gpr(index,
                      0x11000000U + fixture_id * 0x00100000U +
                          static_cast<std::uint32_t>(index) * 0x101U);
      state.write_fpr(index,
                      0x3F000000U + fixture_id * 0x00010000U +
                          static_cast<std::uint32_t>(index) * 0x101U);
    }
    state.write_gpr(4U, 0xA0001000U + fixture_id);
    state.write_gpr(5U, 0xA0002000U + fixture_id);
    state.write_gpr(29U, stack_a);
    state.write_gpr(31U, caller_ra_a);
    state.pc = kFunctionStart;
    state.next_pc = kFunctionStart + 4U;
    state.in_delay_slot = false;
    state.delay_slot_owner_pc = 0U;
    state_a_initial = snapshot(state);

    frame_b_initial.resize(24U);
    frame_b_initial[0] = 0xB0001000U + fixture_id;
    frame_b_initial[1] = caller_ra_b;
    for (std::uint32_t index = 0; index < 8U; ++index) {
      frame_b_initial[2U + index] =
          0xB1000000U + fixture_id * 0x10000U + index * 0x101U;
    }
    frame_b_initial[10] = 0xB2000000U + fixture_id;
    frame_b_initial[11] = caller_ra_b;
    for (std::uint32_t index = 0; index < 12U; ++index) {
      frame_b_initial[12U + index] =
          0x3F800000U + fixture_id * 0x10000U + index * 0x101U;
    }
    put_frame(memory, frame_b, frame_b_initial);
    memory.poke_word(kSwapSlot, frame_b);
    memory.poke_word(kCurrentObjectSlot, current_object);
  }
};

struct RunResult final {
  std::vector<std::uint32_t> pc_trace;
  std::uint32_t caller_frame{};
  std::uint32_t other_frame{};
  std::uint32_t swap_before{};
  std::uint32_t swap_after{};
  std::uint32_t object_before{};
  std::uint32_t object_after{};
  Snapshot before{};
  Snapshot after{};
  std::vector<std::uint32_t> caller_frame_before;
  std::vector<std::uint32_t> other_frame_before;
  std::vector<std::uint32_t> caller_frame_after;
  std::vector<std::uint32_t> other_frame_after;
  std::vector<Access> accesses;
  std::uint32_t step_count{};
  std::uint32_t final_pc{};
  std::uint32_t final_next_pc{};
  std::uint32_t final_delay_slot_owner{};
  bool final_in_delay_slot{};
};

[[nodiscard]] RunResult execute_switch(Fixture& fixture,
                                       const std::uint32_t max_steps) {
  RunResult result{};
  result.before = snapshot(fixture.state);
  result.caller_frame = fixture.state.read_gpr(29U) - kFrameBytes;
  result.swap_before = fixture.memory.peek_word(kSwapSlot);
  result.other_frame = result.swap_before;
  result.object_before = fixture.memory.peek_word(kCurrentObjectSlot);
  const auto expected_saved = saved_frame(result.before);
  result.caller_frame_before = fixture.memory.words(result.caller_frame,
                                                     kFrameBytes);
  result.other_frame_before = fixture.memory.words(result.other_frame,
                                                    kFrameBytes);
  const auto access_start = fixture.memory.accesses().size();

  Interpreter interpreter;
  bool returned = false;
  for (std::uint32_t step = 0; step < max_steps; ++step) {
    const std::uint32_t pc = fixture.state.pc;
    check(pc >= kFunctionStart && pc < kFunctionEnd,
          "instruction fetch left original routine range at " + hex32(pc));
    result.pc_trace.push_back(pc);
    const auto step_result = interpreter.step(fixture.state, fixture.memory);
    if (step_result.status != StepStatus::Retired) {
      std::ostringstream message;
      message << "strict interpreter stopped at " << hex32(pc)
              << " with status " << static_cast<unsigned>(step_result.status)
              << " raw=" << hex32(step_result.raw_word);
      if (!fixture.state.fault.message.empty()) {
        message << " fault=" << fixture.state.fault.message;
      }
      throw std::runtime_error(message.str());
    }
    ++result.step_count;
    if (fixture.state.pc == fixture.state.read_gpr(5U)) {
      returned = true;
      break;
    }
  }
  check(returned, "instruction cap reached before the routine returned");
  check(!fixture.state.in_delay_slot,
        "routine returned while a branch delay slot remained active");
  check(fixture.state.read_gpr(0U) == 0U, "zero register changed");

  result.after = snapshot(fixture.state);
  result.final_pc = fixture.state.pc;
  result.final_next_pc = fixture.state.next_pc;
  result.final_delay_slot_owner = fixture.state.delay_slot_owner_pc;
  result.final_in_delay_slot = fixture.state.in_delay_slot;
  result.swap_after = fixture.memory.peek_word(kSwapSlot);
  result.object_after = fixture.memory.peek_word(kCurrentObjectSlot);
  result.caller_frame_after = fixture.memory.words(result.caller_frame,
                                                    kFrameBytes);
  result.other_frame_after = fixture.memory.words(result.other_frame,
                                                   kFrameBytes);
  const auto& all_accesses = fixture.memory.accesses();
  result.accesses.assign(all_accesses.begin() +
                             static_cast<std::ptrdiff_t>(access_start),
                         all_accesses.end());

  check(result.caller_frame_after == expected_saved,
        "saved frame differs from original MIPS save instructions");
  check(result.other_frame_after == result.other_frame_before,
        "target coroutine frame was modified during restore");
  check(result.swap_after == result.caller_frame,
        "global swap slot does not point to the saved caller frame");
  check(result.object_after == result.object_before,
        "current coroutine object slot changed in original machine code");
  check(fixture.state.read_gpr(4U) == result.other_frame_before[0],
        "restored a0 does not match target frame");
  check(fixture.state.read_gpr(5U) == result.other_frame_before[1],
        "restored a1 does not match target frame return address");
  for (std::uint32_t index = 0; index < 8U; ++index) {
    check(fixture.state.read_gpr(static_cast<std::uint8_t>(16U + index)) ==
              result.other_frame_before[2U + index],
          "restored saved GPR differs from target frame");
  }
  check(fixture.state.read_gpr(30U) == result.other_frame_before[10],
        "restored frame pointer differs from target frame");
  check(fixture.state.read_gpr(31U) == result.other_frame_before[11],
        "restored return address differs from target frame");
  for (std::uint32_t index = 0; index < 12U; ++index) {
    check(fixture.state.read_fpr(static_cast<std::uint8_t>(20U + index)) ==
              result.other_frame_before[12U + index],
          "restored saved FPR differs from target frame");
  }
  check(fixture.state.read_gpr(29U) == result.other_frame + kFrameBytes,
        "restored stack pointer is not target-frame end");
  check(fixture.state.pc == result.other_frame_before[1],
        "control did not return through target frame r5 value");
  check(result.step_count == 58U,
        "original routine did not retire its expected 58 instructions");
  return result;
}

void print_snapshot(std::ostream& out, const Snapshot& state) {
  out << "{\"gpr\":";
  print_hex_array(out, state.gpr.data(), state.gpr.size());
  out << ",\"fpr\":";
  print_hex_array(out, state.fpr.data(), state.fpr.size());
  out << '}';
}

void print_accesses(std::ostream& out, const std::vector<Access>& accesses) {
  out << '[';
  for (std::size_t index = 0; index < accesses.size(); ++index) {
    const auto& access = accesses[index];
    if (index != 0U) out << ',';
    out << "{\"op\":\"" << access.operation << "\",\"pc\":\""
        << hex32(access.pc) << "\",\"address\":\""
        << hex32(access.address) << "\",\"size\":" << access.size
        << ",\"value\":\"" << hex32(access.value) << "\"}";
  }
  out << ']';
}

void print_run(std::ostream& out, const std::string& name,
               const std::uint32_t caller_ra,
               const std::uint32_t target_ra, const RunResult& run) {
  out << "{\"name\":\"" << name << "\",\"caller_function\":\""
      << caller_function(caller_ra) << "\",\"caller_source\":\""
      << caller_source(caller_ra) << "\",\"target_function\":\""
      << caller_function(target_ra) << "\",\"target_source\":\""
      << caller_source(target_ra) << "\",\"caller_ra\":\""
      << hex32(caller_ra) << "\",\"target_ra\":\""
      << hex32(target_ra) << "\",\"steps\":" << run.step_count
      << ",\"return_boundary\":{\"pc\":\"" << hex32(run.final_pc)
      << "\",\"next_pc\":\"" << hex32(run.final_next_pc)
      << "\",\"in_delay_slot\":"
      << (run.final_in_delay_slot ? "true" : "false")
      << ",\"delay_slot_owner_pc\":\""
      << hex32(run.final_delay_slot_owner) << "\"}"
      << ",\"caller_frame\":\"" << hex32(run.caller_frame)
      << "\",\"target_frame\":\"" << hex32(run.other_frame)
      << "\",\"pc_trace\":";
  print_hex_array(out, run.pc_trace.data(), run.pc_trace.size());
  out << ",\"registers_before\":";
  print_snapshot(out, run.before);
  out << ",\"registers_after\":";
  print_snapshot(out, run.after);
  out << ",\"frame_memory\":{\"caller_before\":";
  print_words(out, run.caller_frame_before);
  out << ",\"caller_after\":";
  print_words(out, run.caller_frame_after);
  out << ",\"target_before\":";
  print_words(out, run.other_frame_before);
  out << ",\"target_after\":";
  print_words(out, run.other_frame_after);
  out << "},\"globals\":{\"swap_slot_before\":\""
      << hex32(run.swap_before) << "\",\"swap_slot_after\":\""
      << hex32(run.swap_after) << "\",\"current_object_slot_before\":\""
      << hex32(run.object_before) << "\",\"current_object_slot_after\":\""
      << hex32(run.object_after) << "\"},\"memory_accesses\":";
  print_accesses(out, run.accesses);
  out << ",\"checks\":{\"saved_frame_matches\":true,\"target_frame_unchanged\":true,"
         "\"swap_slot_replaced\":true,\"current_object_slot_unchanged\":true,"
         "\"restored_registers_match_target\":true,\"returned_to_target_ra\":true}}";
}

[[nodiscard]] std::vector<std::uint8_t> read_image_range(
    const std::string& path, const std::uint32_t routine_start,
    const std::uint32_t routine_end) {
  std::ifstream input(path, std::ios::binary);
  if (!input) throw std::runtime_error("cannot open image.bin");
  input.seekg(0, std::ios::end);
  const auto length = input.tellg();
  if (length != static_cast<std::streamoff>(kImageSize)) {
    throw std::runtime_error("image.bin size does not match pinned donor image");
  }
  const std::uint64_t offset = routine_start - kImageBase;
  const std::uint32_t byte_count = routine_end - routine_start;
  if (routine_start < kImageBase || offset + byte_count > kImageSize) {
    throw std::runtime_error("requested routine range lies outside pinned image");
  }
  input.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
  std::vector<std::uint8_t> bytes(byte_count);
  input.read(reinterpret_cast<char*>(bytes.data()),
             static_cast<std::streamsize>(bytes.size()));
  if (!input || bytes.size() != kFunctionBytes) {
    throw std::runtime_error("could not read exact original coroutine routine bytes");
  }
  return bytes;
}

[[nodiscard]] std::uint32_t parse_u32(const std::string& value) {
  std::size_t used = 0U;
  const auto result = static_cast<std::uint32_t>(std::stoul(value, &used, 0));
  if (used != value.size()) throw std::runtime_error("invalid numeric argument");
  return result;
}

void validate_return_pc(const std::uint32_t address) {
  // Each value is the instruction after a real call to f_08A157B8 in the
  // pinned generated source; synthetic fixture frames may use only these PCs.
  constexpr std::array<std::uint32_t, 10> kLegalSwitchContinuations{
      0x088D9D80U, 0x088DA35CU, 0x088DA65CU, 0x088DA8C4U, 0x088DA958U,
      0x088DD740U, 0x088DF1F8U, 0x088E37F0U, 0x088E3C8CU, 0x088E45F0U};
  check(std::find(kLegalSwitchContinuations.begin(),
                  kLegalSwitchContinuations.end(), address) !=
            kLegalSwitchContinuations.end(),
        "return PC is not in the allowlist of actual switch call continuations");
}

}  // namespace

int main(int argc, char** argv) {
  try {
    std::string image_path;
    std::uint32_t routine_start = kFunctionStart;
    std::uint32_t routine_end = kFunctionEnd;
    std::uint32_t max_steps = 58U;
    for (int index = 1; index < argc; ++index) {
      const std::string argument = argv[index];
      if ((argument == "--image" || argument == "--routine-start" ||
           argument == "--routine-end" || argument == "--max-steps") &&
          index + 1 < argc) {
        const std::string value = argv[++index];
        if (argument == "--image") image_path = value;
        else if (argument == "--routine-start") routine_start = parse_u32(value);
        else if (argument == "--routine-end") routine_end = parse_u32(value);
        else max_steps = parse_u32(value);
      } else {
        throw std::runtime_error("unknown or incomplete argument: " + argument);
      }
    }
    check(!image_path.empty(), "--image is required");
    check(routine_start == kFunctionStart && routine_end == kFunctionEnd,
          "routine range must exactly match 0x08A157B8..0x08A158A0");
    check(max_steps >= 58U && max_steps <= kMaxSteps,
          "max steps must cover 58 instructions and may not exceed 64");

    const std::uint32_t caller_a = 0x088DA35CU;
    const std::uint32_t target_b = 0x088DD740U;
    const std::uint32_t caller_a2 = 0x088DF1F8U;
    const std::uint32_t target_b2 = 0x088E45F0U;
    const std::uint32_t caller_b3 = 0x088E3C8CU;
    for (const auto address : {caller_a, target_b, caller_a2,
                               target_b2, caller_b3}) {
      validate_return_pc(address);
    }

    const auto code = read_image_range(image_path, routine_start, routine_end);
    std::ostringstream output;
    output << "{\"status\":\"pass\",\"engine\":\"psprecomp::cpu::Interpreter::step\","
              "\"hle_substitution_count\":0,\"synthetic_firmware_boot\":false,"
              "\"cpu_state_entry_profile\":\"PspProcess (CU1 enabled)\","
              "\"fixture_registers_and_frames_are_synthetic_inputs\":true,"
              "\"caller_bodies_executed_between_switches\":false,"
              "\"routine\":{\"start\":\""
           << hex32(routine_start) << "\",\"end\":\"" << hex32(routine_end)
           << "\",\"bytes\":" << code.size() << "},\"max_steps\":"
           << max_steps << ",\"scenarios\":[";

    auto first = std::make_unique<Fixture>(1U, caller_a, target_b, code);
    const auto first_result = execute_switch(*first, max_steps);
    print_run(output, "caller-a-to-target-b", caller_a, target_b, first_result);

    auto roundtrip = std::make_unique<Fixture>(2U, caller_a2, target_b2, code);
    const auto roundtrip_first = execute_switch(*roundtrip, max_steps);
    output << ',';
    print_run(output, "roundtrip-a-to-b", caller_a2, target_b2,
              roundtrip_first);

    // The restored B context is the second call's live input. The caller body
    // between its continuation and next switch is intentionally outside this
    // routine-only probe; RA is set to a second real call continuation, as a
    // MIPS JAL would, then the original routine is executed again.
    roundtrip->state.pc = kFunctionStart;
    roundtrip->state.next_pc = kFunctionStart + 4U;
    roundtrip->state.in_delay_slot = false;
    roundtrip->state.delay_slot_owner_pc = 0U;
    roundtrip->state.write_gpr(31U, caller_b3);
    const auto roundtrip_back = execute_switch(*roundtrip, max_steps);
    output << ',';
    print_run(output, "roundtrip-b-to-a", caller_b3, caller_a2,
              roundtrip_back);
    output << "]}";
    std::cout << output.str() << '\n';
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "coroutine_lle: " << error.what() << '\n';
    return 2;
  }
}
