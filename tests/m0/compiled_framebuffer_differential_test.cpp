#include "compiled_dispatcher.hpp"
#include "compiled_program.hpp"
#include "compiled_runtime.hpp"
#include "interpreter.hpp"
#include "machine_memory.hpp"
#include "scanout.hpp"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

extern "C" int psprecomp_generated_framebuffer_block(
    PspCompiledRuntime*, PspCompiledExitV1*);
extern "C" int psprecomp_generated_framebuffer_delay_taken(
    PspCompiledRuntime*, PspCompiledExitV1*);
extern "C" int psprecomp_generated_framebuffer_delay_fallthrough(
    PspCompiledRuntime*, PspCompiledExitV1*);
extern "C" int psprecomp_generated_store_burst(PspCompiledRuntime*,
                                                 PspCompiledExitV1*);
extern "C" int psprecomp_generated_load_burst(PspCompiledRuntime*,
                                                PspCompiledExitV1*);
extern "C" const PspCompiledProgramManifestV1
    psprecomp_generated_fixture_manifest;
extern "C" std::uint32_t psprecomp_generated_fixture_invoke(
    std::uint32_t implementation_id, PspCompiledRuntime* runtime,
    PspCompiledExitV1* exit, int* generated_result);

namespace {

namespace pallegrex = psprecomp::allegrex;
namespace pcpu = psprecomp::cpu;
namespace pdispatch = psprecomp::dispatch;
namespace pdisplay = psprecomp::display;
namespace pmem = psprecomp::memory;

constexpr std::uint32_t kProgramAddress =
    pmem::kMainRamPhysicalBase + 0x1000U;
constexpr std::uint32_t kDelayAddress = kProgramAddress + 20U;
constexpr std::uint32_t kRegionExit = kProgramAddress + 24U;
constexpr std::uint32_t kUncachedVramAddress =
    pmem::kVramPhysicalBase | 0x40000000U;
constexpr std::uint32_t kPixelCount = 480U * 272U;
constexpr std::uint32_t kInitialPixel = 0xff000000U;
constexpr std::uint32_t kStoreBurstCode =
    pmem::kMainRamPhysicalBase + 0x2000U;
constexpr std::uint32_t kStoreBurstData =
    pmem::kMainRamPhysicalBase + 0x3000U;
constexpr std::uint32_t kLoadBurstCode =
    pmem::kMainRamPhysicalBase + 0x4000U;
constexpr std::uint32_t kLoadBurstData =
    pmem::kMainRamPhysicalBase + 0x5000U;

void check(const bool condition, const std::string& message) {
  if (!condition) throw std::runtime_error(message);
}

std::uint64_t fnv1a64(const std::vector<std::uint8_t>& bytes) {
  std::uint64_t hash = UINT64_C(14695981039346656037);
  for (const auto byte : bytes) {
    hash ^= static_cast<std::uint64_t>(byte);
    hash *= UINT64_C(1099511628211);
  }
  return hash;
}

constexpr std::uint32_t addiu(const std::uint8_t rt,
                              const std::uint8_t rs,
                              const std::int16_t immediate) {
  return 0x24000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t sw(const std::uint8_t rt, const std::uint8_t rs,
                           const std::int16_t immediate) {
  return 0xac000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t lw(const std::uint8_t rt, const std::uint8_t rs,
                           const std::int16_t immediate) {
  return 0x8c000000U | (static_cast<std::uint32_t>(rs) << 21U) |
         (static_cast<std::uint32_t>(rt) << 16U) |
         static_cast<std::uint16_t>(immediate);
}

constexpr std::uint32_t bne(const std::uint8_t rs, const std::uint8_t rt,
                            const std::int16_t immediate) {
  return 0x14000000U | (static_cast<std::uint32_t>(rs) << 21U) |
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

std::vector<std::uint8_t> store_burst_program() {
  std::vector<std::uint8_t> bytes;
  for (const auto word : {sw(9U, 8U, 0), sw(10U, 8U, 4),
                          sw(11U, 8U, 8), sw(12U, 8U, 12)}) {
    append_word(bytes, word);
  }
  return bytes;
}

std::vector<std::uint8_t> load_burst_program() {
  std::vector<std::uint8_t> bytes;
  for (const auto word : {lw(9U, 8U, 0), lw(10U, 8U, 4),
                          lw(11U, 8U, 8), lw(12U, 8U, 12)}) {
    append_word(bytes, word);
  }
  return bytes;
}

class ProbeMemory final : public pcpu::Memory {
 public:
  ProbeMemory() {
    const std::array<std::uint32_t, 6> program = {
        sw(9U, 8U, 0), addiu(8U, 8U, 4), addiu(9U, 9U, 0x0101),
        addiu(10U, 10U, -1), bne(10U, 0U, -5), 0U};
    for (std::size_t index = 0U; index < program.size(); ++index) {
      words[kProgramAddress + static_cast<std::uint32_t>(index * 4U)] =
          program[index];
    }
  }

  pcpu::MemoryCapabilityStatus begin_dispatch(
      const void* owner, const std::uint64_t generation,
      const pcpu::CpuState&, pcpu::MemoryDispatchToken& token) noexcept override {
    if (!capability_enabled) {
      return pcpu::MemoryCapabilityStatus::Unsupported;
    }
    if (owner == nullptr || capability_owner != nullptr || generation == 0U) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    capability_owner = owner;
    capability_generation = generation;
    token_words(token) = {kDispatchMagic,
                          reinterpret_cast<std::uintptr_t>(owner), generation,
                          0U, 0U, 0U, 0U, 0U};
    return pcpu::MemoryCapabilityStatus::Success;
  }

  bool dispatch_active(const void* owner,
                       const pcpu::MemoryDispatchToken& token,
                       const pcpu::CpuState&) const noexcept override {
    const auto& encoded = token_words(token);
    return capability_enabled && capability_owner == owner &&
           encoded[0] == kDispatchMagic &&
           encoded[1] == reinterpret_cast<std::uintptr_t>(owner) &&
           encoded[2] == capability_generation;
  }

  pcpu::MemoryCapabilityStatus release_dispatch(
      const void* owner,
      const pcpu::MemoryDispatchToken& token) noexcept override {
    pcpu::CpuState state(pcpu::CoreId::Main);
    if (!dispatch_active(owner, token, state)) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    capability_owner = nullptr;
    capability_generation = 0U;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus acquire_cached_store_lease(
      const pcpu::MemoryDispatchToken& token, const pcpu::CpuState& state,
      const std::uint32_t address, const std::uint32_t size,
      pcpu::CachedStoreLease& lease) noexcept override {
    if (!capability_enabled) {
      return pcpu::MemoryCapabilityStatus::Unsupported;
    }
    if (!dispatch_active(capability_owner, token, state)) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    ++lease_acquires;
    auto& encoded = lease_words(lease);
    if (encoded[0] == kLeaseMagic &&
        encoded[3] == capability_generation) {
      ++lease_reuses;
    } else {
      ++lease_authorizations;
    }
    encoded = {kLeaseMagic, address, size, capability_generation,
               0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus commit_cached_store_lease(
      const pcpu::MemoryDispatchToken& token,
      const pcpu::CachedStoreLease& lease,
      const std::uint32_t value) noexcept override {
    pcpu::CpuState state(pcpu::CoreId::Main);
    const auto& encoded = lease_words(lease);
    if (!dispatch_active(capability_owner, token, state) ||
        encoded[0] != kLeaseMagic ||
        encoded[3] != capability_generation) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    ++lease_commits;
    words[static_cast<std::uint32_t>(encoded[1])] = value;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus acquire_cached_load_lease(
      const pcpu::MemoryDispatchToken& token, const pcpu::CpuState& state,
      const std::uint32_t address, const std::uint32_t size,
      pcpu::CachedLoadLease& lease) noexcept override {
    if (!capability_enabled) return pcpu::MemoryCapabilityStatus::Unsupported;
    if (!dispatch_active(capability_owner, token, state)) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    ++load_lease_acquires;
    auto& encoded = lease_words(lease);
    if (encoded[0] == kLoadLeaseMagic &&
        encoded[3] == capability_generation) {
      ++load_lease_reuses;
    } else {
      ++load_lease_authorizations;
    }
    encoded = {kLoadLeaseMagic, address, size, capability_generation,
               0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U};
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus read_cached_load_lease(
      const pcpu::MemoryDispatchToken& token,
      const pcpu::CachedLoadLease& lease,
      std::uint32_t& value) noexcept override {
    pcpu::CpuState state(pcpu::CoreId::Main);
    const auto& encoded = lease_words(lease);
    if (!dispatch_active(capability_owner, token, state) ||
        encoded[0] != kLoadLeaseMagic ||
        encoded[3] != capability_generation) {
      return pcpu::MemoryCapabilityStatus::Rejected;
    }
    const auto found = words.find(static_cast<std::uint32_t>(encoded[1]));
    if (found == words.end()) return pcpu::MemoryCapabilityStatus::Rejected;
    ++load_lease_reads;
    value = found->second;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  pcpu::MemoryCapabilityStatus dispatch_barrier(
      pcpu::MemoryBarrierReason) noexcept override {
    capability_owner = nullptr;
    capability_generation = 0U;
    return pcpu::MemoryCapabilityStatus::Success;
  }

  bool fetch_u32(const pcpu::CpuState&, const std::uint32_t address,
                 std::uint32_t& value, pcpu::MemoryFault& fault) override {
    ++fetch_count;
    if (throw_on_fetch) throw std::runtime_error("probe fetch exception");
    if (reject_fetch) {
      fault = {pcpu::MemoryFaultKind::BusError, address, "probe fetch fault"};
      return false;
    }
    const auto found = words.find(address);
    if (found == words.end()) {
      fault = {pcpu::MemoryFaultKind::BusError, address, "missing probe word"};
      return false;
    }
    value = found->second;
    return true;
  }

  bool load(const pcpu::CpuState&, const std::uint32_t address,
            std::uint32_t, std::uint32_t&, pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, address, "unused probe load"};
    return false;
  }

  bool store(const pcpu::CpuState&, const std::uint32_t address,
             const std::uint32_t value, const std::uint32_t,
             pcpu::MemoryFault& fault) override {
    ++store_count;
    if (throw_on_store) throw std::runtime_error("probe store exception");
    if (reject_store) {
      fault = {pcpu::MemoryFaultKind::BusError, address, "probe store fault"};
      return false;
    }
    words[address] = value;
    return true;
  }

  bool load_u32x4(const pcpu::CpuState&, const std::uint32_t address,
                  std::array<std::uint32_t, 4>&,
                  pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, address,
             "unused probe quad load"};
    return false;
  }

  bool store_u32x4(const pcpu::CpuState&, const std::uint32_t address,
                   const std::array<std::uint32_t, 4>&,
                   pcpu::MemoryFault& fault) override {
    fault = {pcpu::MemoryFaultKind::BusError, address,
             "unused probe quad store"};
    return false;
  }

  std::unordered_map<std::uint32_t, std::uint32_t> words;
  bool reject_fetch{};
  bool reject_store{};
  bool throw_on_fetch{};
  bool throw_on_store{};
  std::uint32_t fetch_count{};
  std::uint32_t store_count{};
  static constexpr std::uint64_t kDispatchMagic = UINT64_C(0x4453504252535431);
  static constexpr std::uint64_t kLeaseMagic = UINT64_C(0x4c53454252535431);
  static constexpr std::uint64_t kLoadLeaseMagic =
      UINT64_C(0x4c4c454252535431);
  bool capability_enabled{};
  const void* capability_owner{};
  std::uint64_t capability_generation{};
  std::uint32_t lease_acquires{};
  std::uint32_t lease_authorizations{};
  std::uint32_t lease_reuses{};
  std::uint32_t lease_commits{};
  std::uint32_t load_lease_acquires{};
  std::uint32_t load_lease_authorizations{};
  std::uint32_t load_lease_reuses{};
  std::uint32_t load_lease_reads{};
};

class AcceptingSchedulerHooks final : public pcpu::SchedulerHooks {
 public:
  bool before_barrier(const pcpu::BarrierReason reason, pcpu::CoreId,
                      pcpu::CoreId,
                      std::uint64_t) noexcept override {
    reasons.push_back(reason);
    return accept;
  }

  void deliver_event(const pcpu::ScheduledEvent&, pcpu::CpuState&,
                     pcpu::CpuState&) noexcept override {
    ++delivered;
  }

  std::vector<pcpu::BarrierReason> reasons;
  std::uint32_t delivered{};
  bool accept{true};
};

pcpu::CpuState framebuffer_state(const std::uint32_t pixels) {
  pcpu::CpuState state(pcpu::CoreId::Main, kProgramAddress);
  state.write_gpr(8U, kUncachedVramAddress);
  state.write_gpr(9U, kInitialPixel);
  state.write_gpr(10U, pixels);
  state.hi = 0x11111111U;
  state.lo = 0x22222222U;
  state.ll_valid = true;
  state.ll_address = 0x08004000U;
  state.cop0.cause = 0x00000300U;
  state.cop0.epc = 0x08005000U;
  state.cop0.error_epc = 0x08006000U;
  state.cop0.bad_virtual_address = 0xdeadbeefU;
  state.cop0.exception_base = 0x80000000U;
  state.cop0.sccode = 0x44U;
  state.cop1.fpr[7] = 0x7fc01234U;
  state.cop1.fcr31 = 0x00800e00U;
  state.vfpu.vpr[11] = 0xa5a5a5a5U;
  state.vfpu.valid[11] = true;
  state.vfpu.source_prefix = {0x00012345U, true, true};
  state.vfpu.target_prefix = {0x00023456U, true, false};
  state.vfpu.destination_prefix = {0x00034567U, true, true};
  state.pending_exception = true;
  state.next_event_deadline =
      std::numeric_limits<std::uint64_t>::max();
  state.fault.kind = pcpu::FaultKind::UnknownInstruction;
  state.fault.pc = 0x08007000U;
  state.fault.address = 0x08008000U;
  state.fault.raw_word = 0xffffffffU;
  state.fault.decode.status = pallegrex::DecodeStatus::kProfileViolation;
  state.fault.decode.pc = 0x08009000U;
  state.fault.decode.raw_word = 0x12345678U;
  state.fault.decode.profile = pallegrex::CpuProfile::kMediaEngine;
  state.fault.decode.module = "seeded-module";
  state.fault.decode.segment = "seeded-segment";
  state.fault.decode.edge_provenance = "seeded-edge";
  state.fault.decode.post_relocation_digest = "seeded-digest";
  state.fault.decode.last_executable_writer = "seeded-writer";
  state.fault.decode.instruction_visibility_epoch = 99U;
  state.fault.decode.message = "seeded decode diagnostic";
  state.fault.message = "seeded stale diagnostic";
  return state;
}

void generated_manifest_is_registry_data_and_switch_authority() {
  check(psprecomp_generated_fixture_manifest.abi_version ==
            PSPRECOMP_COMPILED_PROGRAM_ABI_VERSION &&
            psprecomp_generated_fixture_manifest.artifact_count == 3U,
        "generated fixture manifest identity changed");
  auto specs = pdispatch::import_compiled_program_manifest(
      psprecomp_generated_fixture_manifest);
  pdispatch::CompiledBlockRegistry registry(std::move(specs));
  check(registry.artifact_count() == 3U && registry.entry_count() == 5U,
        "generated manifest did not import every fixture route");
  pdispatch::CompiledProgramBinding binding(
      registry, psprecomp_generated_fixture_manifest);
  check(binding.implementation_count() == 5U && binding.contains(101U) &&
            binding.contains(102U) && binding.contains(103U) &&
            binding.contains(201U) && binding.contains(202U) &&
            !binding.contains(999U),
        "sealed integer binding lost or invented implementation IDs");

  auto state = framebuffer_state(1U);
  auto selected = registry.select(state);
  check(selected.found() && selected.implementation_id == 101U,
        "generated framebuffer manifest selected the wrong integer ID");
  state.pc = kDelayAddress;
  state.next_pc = kProgramAddress;
  state.in_delay_slot = true;
  state.delay_slot_owner_pc = kProgramAddress + 16U;
  selected = registry.select(state);
  check(selected.found() && selected.implementation_id == 102U,
        "generated delay alias selected the wrong integer ID");
  state = pcpu::CpuState(pcpu::CoreId::Main, kStoreBurstCode);
  selected = registry.select(state);
  check(selected.found() && selected.implementation_id == 201U,
        "generated store-burst manifest selected the wrong integer ID");
  state = pcpu::CpuState(pcpu::CoreId::Main, kLoadBurstCode);
  selected = registry.select(state);
  check(selected.found() && selected.implementation_id == 202U,
        "generated load-burst manifest selected the wrong integer ID");

  PspCompiledExitV1 untouched{};
  untouched.reason = PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION;
  int generated_result = 73;
  check(psprecomp_generated_fixture_invoke(
            0xf0000000U, nullptr, nullptr, &generated_result) ==
            PSPRECOMP_COMPILED_INVOKE_UNKNOWN_ID &&
            generated_result == 73 &&
            untouched.reason == PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
        "unknown generated implementation ID had side effects");
  check(psprecomp_generated_fixture_invoke(
            101U, nullptr, &untouched, &generated_result) ==
            PSPRECOMP_COMPILED_INVOKE_INVALID_ARGUMENT &&
            generated_result == 73 &&
            untouched.reason == PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
        "invalid invocation arguments reached generated code");

  const auto expect_binding_mismatch = [&](auto mutate,
                                           const char* message) {
    auto changed = pdispatch::import_compiled_program_manifest(
        psprecomp_generated_fixture_manifest);
    mutate(changed);
    try {
      pdispatch::CompiledBlockRegistry changed_registry(std::move(changed));
      pdispatch::CompiledProgramBinding changed_binding(
          changed_registry, psprecomp_generated_fixture_manifest);
      static_cast<void>(changed_binding);
    } catch (const pdispatch::ManifestImportError& error) {
      check(error.kind() ==
                pdispatch::ManifestImportErrorKind::RegistryMismatch,
            message);
      return;
    }
    throw std::runtime_error(message);
  };
  expect_binding_mismatch(
      [](auto& changed) { changed[0].entries.pop_back(); },
      "manifest binding accepted a missing registry entry");
  expect_binding_mismatch(
      [](auto& changed) {
        changed[1].entries.push_back(
            {901U, kStoreBurstCode + 4U, kStoreBurstCode + 8U, 0U, false});
      },
      "manifest binding accepted an extra registry entry");
  expect_binding_mismatch(
      [](auto& changed) {
        std::swap(changed[0].entries[0].implementation_id,
                  changed[1].entries[0].implementation_id);
      },
      "manifest binding accepted swapped implementation IDs");
  expect_binding_mismatch(
      [](auto& changed) { changed[0].artifact_id += "-renamed"; },
      "manifest binding accepted a different artifact ID");
  expect_binding_mismatch(
      [](auto& changed) { changed[0].core = pcpu::CoreId::MediaEngine; },
      "manifest binding accepted a different core");
  expect_binding_mismatch(
      [](auto& changed) { changed[0].provenance.module = "stale"; },
      "manifest binding accepted a different provenance module");
  expect_binding_mismatch(
      [](auto& changed) { changed[0].provenance.segment = "stale"; },
      "manifest binding accepted a different provenance segment");
  expect_binding_mismatch(
      [](auto& changed) { changed[0].provenance.edge = "stale"; },
      "manifest binding accepted a different provenance edge");
  expect_binding_mismatch(
      [](auto& changed) {
        changed[0].provenance.post_relocation_digest = "stale";
      },
      "manifest binding accepted a different provenance digest");
  expect_binding_mismatch(
      [](auto& changed) {
        changed[0].provenance.last_executable_writer = "stale";
      },
      "manifest binding accepted a different provenance writer");
  expect_binding_mismatch(
      [](auto& changed) {
        ++changed[0].provenance.instruction_visibility_epoch;
      },
      "manifest binding accepted a different provenance epoch");
  expect_binding_mismatch(
      [](auto& changed) {
        changed[1].entries[0].pc += 4U;
        changed[1].entries[0].next_pc += 4U;
      },
      "manifest binding accepted a different entry frontier");
  expect_binding_mismatch(
      [](auto& changed) { changed[1].code_spans[0].end -= 4U; },
      "manifest binding accepted a different guest code span");

  std::vector<PspCompiledArtifactManifestV1> duplicate_artifacts(
      psprecomp_generated_fixture_manifest.artifacts,
      psprecomp_generated_fixture_manifest.artifacts +
          psprecomp_generated_fixture_manifest.artifact_count);
  std::vector<PspCompiledManifestEntryV1> duplicate_entries(
      duplicate_artifacts[0].entries,
      duplicate_artifacts[0].entries + duplicate_artifacts[0].entry_count);
  duplicate_entries[1].implementation_id =
      duplicate_entries[0].implementation_id;
  duplicate_artifacts[0].entries = duplicate_entries.data();
  auto duplicate_manifest = psprecomp_generated_fixture_manifest;
  duplicate_manifest.artifacts = duplicate_artifacts.data();
  bool duplicate_rejected = false;
  try {
    pdispatch::CompiledProgramBinding duplicate_binding(registry,
                                                        duplicate_manifest);
    static_cast<void>(duplicate_binding);
  } catch (const pdispatch::RegistryBuildError& error) {
    duplicate_rejected =
        error.kind() ==
        pdispatch::RegistryBuildErrorKind::DuplicateImplementationId;
  }
  check(duplicate_rejected,
        "manifest binding accepted duplicate implementation IDs");

  auto bad_abi = psprecomp_generated_fixture_manifest;
  ++bad_abi.abi_version;
  try {
    static_cast<void>(pdispatch::import_compiled_program_manifest(bad_abi));
  } catch (const pdispatch::ManifestImportError& error) {
    check(error.kind() == pdispatch::ManifestImportErrorKind::AbiMismatch,
          "manifest ABI mismatch returned the wrong rejection");
    return;
  }
  throw std::runtime_error("manifest ABI mismatch was accepted");
}

void install_program(pmem::MachineMemory& memory) {
  pcpu::MemoryFault fault;
  check(memory.device_write_bytes(kProgramAddress, framebuffer_program(),
                                  fault),
        fault.message);
}

void step_interpreter(pcpu::CpuState& state, pcpu::Memory& memory,
                       const std::uint32_t count) {
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  for (std::uint32_t index = 0U; index < count; ++index) {
    const auto result = interpreter.step(state, memory);
    check(result.status == pcpu::StepStatus::Retired,
          "interpreter recovery faulted");
    state.retired_cycles += timing.cost(result.instruction);
  }
}

void check_parity(const pcpu::CpuState& compiled,
                  const pmem::MachineMemory& compiled_memory,
                  const pcpu::CpuState& interpreted,
                  const pmem::MachineMemory& interpreted_memory,
                  const std::string& label) {
  check(pcpu::same_cpu_state(compiled, interpreted) &&
            compiled_memory.physical_vram() ==
                interpreted_memory.physical_vram(),
        label);
}

class GeneratedFixtureAdapter final
    : public pdispatch::CompiledProgramAdapter {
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
    ++calls;
    return {static_cast<PspCompiledInvokeStatus>(status), generated_result};
  }

  std::size_t calls{};
};

void generated_outer_dispatcher_matches_interpreter() {
  constexpr std::uint32_t kOuterPixels = 4U;
  constexpr std::size_t kBudget =
      static_cast<std::size_t>(kOuterPixels) * 6U;
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory interpreted_memory(profile);
  pmem::MachineMemory compiled_memory(profile);
  install_program(interpreted_memory);
  install_program(compiled_memory);
  auto interpreted = framebuffer_state(kOuterPixels);
  auto compiled = framebuffer_state(kOuterPixels);
  step_interpreter(interpreted, interpreted_memory, kBudget);

  pdispatch::CompiledBlockRegistry registry(
      pdispatch::import_compiled_program_manifest(
          psprecomp_generated_fixture_manifest));
  GeneratedFixtureAdapter program;
  pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  pcpu::CooperativeScheduler scheduler;
  const auto result = dispatcher.run(
      compiled, media_engine, compiled_memory, pcpu::Interpreter{}, scheduler,
      kBudget, pcpu::InstructionTiming{});
  check(result.reason ==
            pdispatch::CompiledDispatchStopReason::InstructionBudget &&
            result.instructions == kBudget && result.events == 0U &&
            result.interrupts == 0U && program.calls == kOuterPixels &&
            result.compiled_exit.reason ==
                PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE,
        "real generated program did not compose through outer dispatch");
  check_parity(compiled, compiled_memory, interpreted, interpreted_memory,
               "outer-dispatched generated framebuffer differs from interpreter");
}

void generated_outer_dispatcher_resumes_exact_delay_aliases() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  for (const auto test_case :
       {std::pair<std::uint32_t, pdispatch::CompiledImplementationId>{2U,
                                                                     102U},
        std::pair<std::uint32_t, pdispatch::CompiledImplementationId>{1U,
                                                                     103U}}) {
    pmem::MachineMemory interpreted_memory(profile);
    pmem::MachineMemory compiled_memory(profile);
    install_program(interpreted_memory);
    install_program(compiled_memory);
    auto interpreted = framebuffer_state(test_case.first);
    auto compiled = framebuffer_state(test_case.first);
    step_interpreter(interpreted, interpreted_memory, 6U);

    pdispatch::CompiledBlockRegistry registry(
        pdispatch::import_compiled_program_manifest(
            psprecomp_generated_fixture_manifest));
    GeneratedFixtureAdapter program;
    pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);
    pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
    media_engine.runnable = false;
    pcpu::CooperativeScheduler scheduler;

    const auto prefix = dispatcher.run(
        compiled, media_engine, compiled_memory, pcpu::Interpreter{},
        scheduler, 5U, pcpu::InstructionTiming{});
    check(prefix.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              prefix.instructions == 5U && prefix.events == 0U &&
              prefix.interrupts == 0U && prefix.implementation_id == 101U &&
              prefix.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
              prefix.compiled_exit.retired_instructions == 5U &&
              compiled.pc == kDelayAddress && compiled.in_delay_slot &&
              compiled.delay_slot_owner_pc == kProgramAddress + 16U &&
              program.calls == 1U,
          "outer dispatcher lost the generated branch prefix frontier");

    const auto expected_next_pc =
        test_case.second == 102U ? kProgramAddress : kRegionExit;
    check(compiled.next_pc == expected_next_pc,
          "outer dispatcher recorded the wrong generated delay edge");

    const auto resumed = dispatcher.run(
        compiled, media_engine, compiled_memory, pcpu::Interpreter{},
        scheduler, 1U, pcpu::InstructionTiming{});
    check(resumed.reason ==
              pdispatch::CompiledDispatchStopReason::InstructionBudget &&
              resumed.instructions == 1U && resumed.events == 0U &&
              resumed.interrupts == 0U &&
              resumed.selection_status ==
                  pdispatch::CompiledSelectionStatus::Found &&
              resumed.implementation_id == test_case.second &&
              resumed.compiled_exit.reason ==
                  PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              resumed.compiled_exit.retired_instructions == 1U &&
              program.calls == 2U,
          "outer dispatcher did not select the exact generated delay alias");
    check_parity(compiled, compiled_memory, interpreted, interpreted_memory,
                 "outer-dispatched delay alias differs from interpreter");
  }
}

std::vector<std::uint8_t> full_frame_matches_interpreter() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory interpreted_memory(profile);
  pmem::MachineMemory compiled_memory(profile);
  install_program(interpreted_memory);
  install_program(compiled_memory);
  auto interpreted = framebuffer_state(kPixelCount);
  auto compiled = framebuffer_state(kPixelCount);
  step_interpreter(interpreted, interpreted_memory, kPixelCount * 6U);

  pcpu::InstructionTiming timing;
  PspCompiledRuntime runtime(compiled, compiled_memory, timing,
                             kPixelCount * 6U);
  PspCompiledExitV1 output{};
  std::uint32_t invocations = 0U;
  while (compiled.pc != kRegionExit) {
    int generated_result = 0;
    check(psprecomp_generated_fixture_invoke(
              101U, &runtime, &output, &generated_result) ==
                  PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
              generated_result != 0,
          "integer adapter rejected authoritative framebuffer execution");
    check(output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
              output.retired_instructions == 6U,
          "generated framebuffer block returned the wrong dispatch exit");
    ++invocations;
    check(invocations <= kPixelCount,
          "generated framebuffer block followed a host backedge");
  }
  check(invocations == kPixelCount,
        "generated framebuffer dispatch count changed");
  check_parity(compiled, compiled_memory, interpreted, interpreted_memory,
               "compiled framebuffer differs from interpreter");

  const auto& interpreted_vram = interpreted_memory.physical_vram();
  const auto& compiled_vram = compiled_memory.physical_vram();
  const pdisplay::FramebufferDescriptor descriptor;
  const auto interpreted_ppm = pdisplay::encode_binary_ppm(
      {interpreted_vram.data(), interpreted_vram.size()}, descriptor);
  const auto compiled_ppm = pdisplay::encode_binary_ppm(
      {compiled_vram.data(), compiled_vram.size()}, descriptor);
  constexpr std::size_t kPpmHeaderBytes = 15U;
  check(compiled_ppm == interpreted_ppm,
        "compiled framebuffer PPM differs from interpreter scanout");
  check(compiled_ppm.size() ==
            kPpmHeaderBytes + static_cast<std::size_t>(kPixelCount) * 3U,
        "compiled framebuffer PPM has the wrong exact extent");
  check(fnv1a64(compiled_ppm) == UINT64_C(0x78f6db123da104c9),
        "compiled framebuffer PPM diagnostic hash changed");
  return compiled_ppm;
}

void write_output(const std::string& path,
                  const std::vector<std::uint8_t>& bytes) {
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  check(output.good(), "could not open requested compiled PPM output");
  output.write(reinterpret_cast<const char*>(bytes.data()),
               static_cast<std::streamsize>(bytes.size()));
  check(output.good(), "could not write complete compiled PPM output");
}

void budget_recovery_matches_interpreter() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  for (std::uint32_t budget = 0U; budget <= 5U; ++budget) {
    pmem::MachineMemory interpreted_memory(profile);
    pmem::MachineMemory compiled_memory(profile);
    install_program(interpreted_memory);
    install_program(compiled_memory);
    auto interpreted = framebuffer_state(2U);
    auto compiled = framebuffer_state(2U);
    step_interpreter(interpreted, interpreted_memory, 6U);

    PspCompiledRuntime runtime(compiled, compiled_memory,
                               pcpu::InstructionTiming{}, budget);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_framebuffer_block(&runtime, &output) == 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
              output.retired_instructions == budget,
          "internal instruction budget did not produce an exact exit");
    if (budget == 5U) {
      check(compiled.pc == kDelayAddress && compiled.in_delay_slot &&
                compiled.next_pc == kProgramAddress,
            "BNE budget exit lost its taken delay frontier");
      PspCompiledRuntime wrong_edge(compiled, compiled_memory,
                                    pcpu::InstructionTiming{}, 1U);
      check(psprecomp_generated_framebuffer_delay_fallthrough(
                &wrong_edge, &output) == 0 &&
                output.reason == PSPRECOMP_COMPILED_EXIT_DELAY_STATE_MISMATCH,
            "wrong artifact-owned delay edge was accepted");
      PspCompiledRuntime delay_runtime(compiled, compiled_memory,
                                       pcpu::InstructionTiming{}, 1U);
      check(psprecomp_generated_framebuffer_delay_taken(
                &delay_runtime, &output) != 0 &&
                output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE,
            "artifact-owned taken delay entry did not resume");
    } else {
      step_interpreter(compiled, compiled_memory, 6U - budget);
    }
    check_parity(compiled, compiled_memory, interpreted, interpreted_memory,
                 "budget recovery differs from interpreter");
  }

  pmem::MachineMemory normal_memory(profile);
  install_program(normal_memory);
  pcpu::CpuState normal(pcpu::CoreId::Main, kDelayAddress);
  PspCompiledRuntime normal_runtime(normal, normal_memory,
                                    pcpu::InstructionTiming{}, 1U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_framebuffer_delay_taken(&normal_runtime,
                                                      &output) == 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_DELAY_STATE_MISMATCH &&
            normal_memory.physical_vram() ==
                pmem::MachineMemory(profile).physical_vram(),
        "normal NOP-PC entry was accepted as a delay resumption");

  pmem::MachineMemory interpreted_fallthrough_memory(profile);
  pmem::MachineMemory compiled_fallthrough_memory(profile);
  install_program(interpreted_fallthrough_memory);
  install_program(compiled_fallthrough_memory);
  auto interpreted_fallthrough = framebuffer_state(1U);
  auto compiled_fallthrough = framebuffer_state(1U);
  step_interpreter(interpreted_fallthrough,
                   interpreted_fallthrough_memory, 6U);
  PspCompiledRuntime fallthrough_prefix(
      compiled_fallthrough, compiled_fallthrough_memory,
      pcpu::InstructionTiming{}, 5U);
  check(psprecomp_generated_framebuffer_block(&fallthrough_prefix,
                                               &output) == 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_INSTRUCTION_BUDGET &&
            compiled_fallthrough.pc == kDelayAddress &&
            compiled_fallthrough.next_pc == kRegionExit &&
            compiled_fallthrough.in_delay_slot,
        "fallthrough budget exit lost its delay frontier");
  PspCompiledRuntime fallthrough_delay(
      compiled_fallthrough, compiled_fallthrough_memory,
      pcpu::InstructionTiming{}, 1U);
  check(psprecomp_generated_framebuffer_delay_fallthrough(
            &fallthrough_delay, &output) != 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE,
        "artifact-owned fallthrough delay entry did not resume");
  check_parity(compiled_fallthrough, compiled_fallthrough_memory,
               interpreted_fallthrough, interpreted_fallthrough_memory,
               "fallthrough delay recovery differs from interpreter");
}

void event_recovery_matches_interpreter() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory interpreted_memory(profile);
  pmem::MachineMemory compiled_memory(profile);
  install_program(interpreted_memory);
  install_program(compiled_memory);
  auto interpreted = framebuffer_state(2U);
  auto compiled = framebuffer_state(2U);
  step_interpreter(interpreted, interpreted_memory, 6U);
  compiled.next_event_deadline = 3U;
  PspCompiledRuntime runtime(compiled, compiled_memory,
                             pcpu::InstructionTiming{}, 6U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_framebuffer_block(&runtime, &output) == 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_EVENT_BOUNDARY &&
            output.retired_instructions == 3U && compiled.retired_cycles == 3U,
        "internal event deadline did not stop at an instruction boundary");
  compiled.next_event_deadline = std::numeric_limits<std::uint64_t>::max();
  step_interpreter(compiled, compiled_memory, 3U);
  check_parity(compiled, compiled_memory, interpreted, interpreted_memory,
               "event recovery differs from interpreter");

  pmem::MachineMemory delay_interpreted_memory(profile);
  pmem::MachineMemory delay_compiled_memory(profile);
  install_program(delay_interpreted_memory);
  install_program(delay_compiled_memory);
  auto delay_interpreted = framebuffer_state(2U);
  auto delay_compiled = framebuffer_state(2U);
  step_interpreter(delay_interpreted, delay_interpreted_memory, 6U);
  delay_compiled.next_event_deadline = 5U;
  PspCompiledRuntime delay_runtime(delay_compiled, delay_compiled_memory,
                                   pcpu::InstructionTiming{}, 6U);
  check(psprecomp_generated_framebuffer_block(&delay_runtime, &output) == 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_EVENT_BOUNDARY &&
            output.retired_instructions == 5U &&
            delay_compiled.pc == kDelayAddress &&
            delay_compiled.next_pc == kProgramAddress &&
            delay_compiled.in_delay_slot,
        "event before the delay slot lost its exact frontier");
  delay_compiled.next_event_deadline =
      std::numeric_limits<std::uint64_t>::max();
  PspCompiledRuntime resumed_delay(delay_compiled, delay_compiled_memory,
                                   pcpu::InstructionTiming{}, 1U);
  check(psprecomp_generated_framebuffer_delay_taken(&resumed_delay,
                                                     &output) != 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE,
        "event-stopped delay slot did not resume");
  check_parity(delay_compiled, delay_compiled_memory, delay_interpreted,
               delay_interpreted_memory,
               "delay-frontier event recovery differs from interpreter");
}

void generated_guard_and_fault_probes() {
  const auto reject_unchanged = [](pcpu::CpuState& state,
                                   ProbeMemory& memory,
                                   const PspCompiledExitReason reason,
                                   const std::string& label) {
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, pcpu::InstructionTiming{}, 6U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_framebuffer_block(&runtime, &output) == 0 &&
              output.reason == static_cast<std::uint32_t>(reason) &&
              pcpu::same_cpu_state(state, before),
          label);
  };

  for (std::uint32_t field = 0U; field < 6U; ++field) {
    ProbeMemory memory;
    auto state = framebuffer_state(2U);
    switch (field) {
      case 0U:
        state.provenance.module = "wrong-module";
        break;
      case 1U:
        state.provenance.segment = "wrong-segment";
        break;
      case 2U:
        state.provenance.edge = "wrong-edge";
        break;
      case 3U:
        state.provenance.post_relocation_digest = "wrong-digest";
        break;
      case 4U:
        state.provenance.last_executable_writer = "wrong-writer";
        break;
      case 5U:
        state.provenance.instruction_visibility_epoch = 1U;
        break;
      default:
        break;
    }
    reject_unchanged(state, memory,
                     PSPRECOMP_COMPILED_EXIT_PROVENANCE_MISMATCH,
                     "generated path accepted mismatched provenance");
    check(memory.fetch_count == 0U && memory.store_count == 0U,
          "provenance rejection reached memory");
  }

  {
    ProbeMemory memory;
    memory.words[kProgramAddress] ^= UINT32_C(1);
    auto state = framebuffer_state(2U);
    reject_unchanged(state, memory,
                     PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH,
                     "generated path accepted stale instruction content");
    check(memory.fetch_count == 1U && memory.store_count == 0U,
          "stale-content rejection crossed its fetch boundary");
  }
  {
    constexpr std::uint32_t kExpectedInterior =
        addiu(9U, 9U, 0x0101);
    ProbeMemory memory;
    ProbeMemory expected_memory;
    memory.words[kProgramAddress + 8U] ^= UINT32_C(1);
    expected_memory.words[kProgramAddress + 8U] ^= UINT32_C(1);
    auto state = framebuffer_state(2U);
    auto expected = state;
    step_interpreter(expected, expected_memory, 2U);
    PspCompiledRuntime runtime(state, memory, pcpu::InstructionTiming{}, 6U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_framebuffer_block(&runtime, &output) == 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_CONTENT_MISMATCH &&
              output.retired_instructions == 2U &&
              output.pc == kProgramAddress + 8U &&
              output.expected_word == kExpectedInterior &&
              output.raw_word == (kExpectedInterior ^ UINT32_C(1)) &&
              pcpu::same_cpu_state(state, expected) &&
              memory.fetch_count == 3U && memory.store_count == 1U,
          "interior content mismatch lost its precise retired prefix");
  }
  {
    ProbeMemory memory;
    auto state = framebuffer_state(2U);
    state.next_event_deadline = 0U;
    reject_unchanged(state, memory,
                     PSPRECOMP_COMPILED_EXIT_EVENT_BOUNDARY,
                     "due entry event reached generated instruction work");
    check(memory.fetch_count == 0U && memory.store_count == 0U,
          "due entry event reached memory");
  }
  {
    ProbeMemory memory;
    auto state = framebuffer_state(2U);
    state.cop0.status_profile = pcpu::Cop0StatusProfile::InterruptManImInit;
    reject_unchanged(state, memory,
                     PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE,
                     "compiled runtime accepted a bound Status IM profile");
    check(memory.fetch_count == 0U && memory.store_count == 0U,
          "Status IM profile runtime rejection reached memory");
  }
  {
    ProbeMemory memory;
    memory.reject_fetch = true;
    auto state = framebuffer_state(2U);
    reject_unchanged(state, memory,
                     PSPRECOMP_COMPILED_EXIT_INSTRUCTION_FETCH_FAULT,
                     "generated fetch fault changed architecture");
    check(memory.fetch_count == 1U && memory.store_count == 0U,
          "generated fetch fault performed extra memory work");
  }
  {
    ProbeMemory memory;
    memory.throw_on_fetch = true;
    auto state = framebuffer_state(2U);
    reject_unchanged(state, memory,
                     PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
                     "generated throwing fetch escaped the ABI");
  }
  {
    ProbeMemory memory;
    memory.reject_store = true;
    auto state = framebuffer_state(2U);
    reject_unchanged(state, memory,
                     PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
                     "generated store fault changed architecture");
    check(memory.fetch_count == 1U && memory.store_count == 1U,
          "generated store fault did not use one guarded access");
  }
  {
    ProbeMemory memory;
    auto state = framebuffer_state(2U);
    state.write_gpr(8U, kUncachedVramAddress + 2U);
    reject_unchanged(state, memory,
                     PSPRECOMP_COMPILED_EXIT_DATA_STORE_FAULT,
                     "generated misaligned store changed architecture");
    check(memory.fetch_count == 1U && memory.store_count == 0U,
          "misaligned generated store reached Memory::store");
  }
  {
    ProbeMemory memory;
    memory.throw_on_store = true;
    auto state = framebuffer_state(2U);
    reject_unchanged(state, memory,
                     PSPRECOMP_COMPILED_EXIT_HOST_EXCEPTION,
                     "generated throwing store escaped the ABI");
    check(memory.fetch_count == 1U && memory.store_count == 1U,
          "generated throwing store crossed its terminal exit");
  }

  {
    ProbeMemory memory;
    auto state = framebuffer_state(2U);
    state.pc = kDelayAddress;
    state.next_pc = kProgramAddress;
    state.in_delay_slot = true;
    state.delay_slot_owner_pc = kProgramAddress + 12U;
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, pcpu::InstructionTiming{}, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_framebuffer_delay_taken(&runtime, &output) == 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_INVALID_CPU_STATE &&
              pcpu::same_cpu_state(state, before) &&
                  memory.fetch_count == 0U,
          "generated delay entry accepted an incoherent owner");
  }
  {
    ProbeMemory memory;
    auto state = framebuffer_state(2U);
    state.pc = kDelayAddress;
    state.next_pc = kProgramAddress + 8U;
    state.in_delay_slot = true;
    state.delay_slot_owner_pc = kProgramAddress + 16U;
    const auto before = state;
    PspCompiledRuntime runtime(state, memory, pcpu::InstructionTiming{}, 1U);
    PspCompiledExitV1 output{};
    check(psprecomp_generated_framebuffer_delay_taken(&runtime, &output) == 0 &&
              output.reason ==
                  PSPRECOMP_COMPILED_EXIT_DELAY_STATE_MISMATCH &&
              pcpu::same_cpu_state(state, before) &&
                  memory.fetch_count == 0U,
          "generated delay entry accepted an unregistered next PC");
  }
}

void authoritative_machine_memory_classified_store() {
  constexpr std::uint32_t kCode = pmem::kMainRamPhysicalBase + 0x2000U;
  constexpr std::uint32_t kData = pmem::kMainRamPhysicalBase + 0x3000U;
  constexpr std::uint32_t kStore = 0xac620000U;  // sw v0, 0(v1)
  constexpr std::uint32_t kValue = 0x44332211U;
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile);
  pcpu::MemoryFault fault;
  check(memory.device_write(kCode, kStore, 4U, fault),
        "classified-store code installation");

  pcpu::CpuState state(pcpu::CoreId::Main, kCode);
  check(memory.cached_main_ram_span_offset(state, kData, 4U) == 0x3000U,
        "MachineMemory did not expose the eligible authoritative span");
  const PspCompiledBlockV1 block = {
      PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,
      static_cast<std::uint32_t>(sizeof(PspCompiledBlockV1)),
      state.pc,
      state.next_pc,
      state.delay_slot_owner_pc,
      PSPRECOMP_COMPILED_PROFILE_MAIN,
      0U,
      0U,
      0U,
      "",
      "",
      "",
      "",
      ""};
  PspCompiledRuntime runtime(state, memory, pcpu::InstructionTiming{}, 1U);
  PspCompiledExitV1 output{};
  check(psprecomp_compiled_enter(&runtime, &block, &output) != 0 &&
            psprecomp_compiled_begin_instruction(
                &runtime, kCode, kStore, &output) != 0 &&
            psprecomp_compiled_store(&runtime, kData, kValue, 4U, &output) !=
                0 &&
            psprecomp_compiled_retire_linear(&runtime, &output) != 0 &&
            psprecomp_compiled_leave(&runtime, &output) != 0,
        "compiled runtime rejected an authoritative MachineMemory span");
  std::uint32_t cached = 0U;
  std::uint32_t backing = 0U;
  check(memory.cpu_read(state, pmem::CpuReadKind::Data, kData, 4U, cached,
                        fault) &&
            memory.device_read(kData, 4U, backing, fault) &&
            cached == kValue && backing == 0U && state.pc == kCode + 4U &&
            state.retired_cycles == 1U,
        "classified store bypassed authoritative D-cache semantics");
}

void generated_store_burst_uses_one_retained_authorization() {
  constexpr std::array<std::uint32_t, 4> kStored = {
      0x44332211U, 0x88776655U, 0xccbbaa99U, 0x0fedcba9U};
  ProbeMemory memory;
  memory.words.clear();
  memory.capability_enabled = true;
  const auto program = std::array<std::uint32_t, 4>{
      sw(9U, 8U, 0), sw(10U, 8U, 4), sw(11U, 8U, 8), sw(12U, 8U, 12)};
  for (std::size_t index = 0U; index < program.size(); ++index) {
    memory.words[kStoreBurstCode +
                 static_cast<std::uint32_t>(index * 4U)] = program[index];
  }
  auto state = framebuffer_state(0U);
  state.pc = kStoreBurstCode;
  state.next_pc = kStoreBurstCode + 4U;
  state.in_delay_slot = false;
  state.delay_slot_owner_pc = 0U;
  state.write_gpr(8U, kStoreBurstData);
  for (std::size_t lane = 0U; lane < kStored.size(); ++lane) {
    state.write_gpr(static_cast<std::uint8_t>(9U + lane), kStored[lane]);
  }

  PspCompiledRuntime runtime(state, memory, pcpu::InstructionTiming{}, 4U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_store_burst(&runtime, &output) != 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
            output.retired_instructions == 4U &&
            memory.lease_acquires == 4U &&
            memory.lease_authorizations == 1U &&
            memory.lease_reuses == 3U && memory.lease_commits == 4U &&
            memory.store_count == 0U,
        "generated store burst bypassed retained lease authorization");
  for (std::size_t lane = 0U; lane < kStored.size(); ++lane) {
    const auto address =
        kStoreBurstData + static_cast<std::uint32_t>(lane * 4U);
    check(memory.words[address] == kStored[lane],
          "generated retained-lease store wrote the wrong lane");
  }
}

void generated_load_burst_uses_one_retained_authorization() {
  constexpr std::array<std::uint32_t, 4> kLoaded = {
      0x10203040U, 0x50607080U, 0x90a0b0c0U, 0xd0e0f001U};
  ProbeMemory memory;
  memory.words.clear();
  memory.capability_enabled = true;
  const auto program = std::array<std::uint32_t, 4>{
      lw(9U, 8U, 0), lw(10U, 8U, 4), lw(11U, 8U, 8), lw(12U, 8U, 12)};
  for (std::size_t index = 0U; index < program.size(); ++index) {
    memory.words[kLoadBurstCode + static_cast<std::uint32_t>(index * 4U)] =
        program[index];
    memory.words[kLoadBurstData + static_cast<std::uint32_t>(index * 4U)] =
        kLoaded[index];
  }
  auto state = framebuffer_state(0U);
  state.pc = kLoadBurstCode;
  state.next_pc = kLoadBurstCode + 4U;
  state.write_gpr(8U, kLoadBurstData);
  PspCompiledRuntime runtime(state, memory, pcpu::InstructionTiming{}, 4U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_load_burst(&runtime, &output) != 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
            output.retired_instructions == 4U &&
            memory.load_lease_acquires == 4U &&
            memory.load_lease_authorizations == 1U &&
            memory.load_lease_reuses == 3U && memory.load_lease_reads == 4U &&
            memory.store_count == 0U,
        "generated load burst bypassed retained load authorization");
  for (std::size_t lane = 0U; lane < kLoaded.size(); ++lane) {
    check(state.read_gpr(static_cast<std::uint8_t>(9U + lane)) == kLoaded[lane],
          "generated retained-lease load read the wrong lane");
  }
}

void generated_load_burst_matches_interpreter_checkpoint() {
  constexpr std::array<std::uint32_t, 4> kLoaded = {
      0x10203040U, 0x50607080U, 0x90a0b0c0U, 0xd0e0f001U};
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory interpreted_memory(profile);
  pmem::MachineMemory compiled_memory(profile);
  pcpu::MemoryFault fault;
  for (auto* memory : {&interpreted_memory, &compiled_memory}) {
    check(memory->device_write_bytes(kLoadBurstCode, load_burst_program(),
                                     fault),
          fault.message);
    for (std::size_t lane = 0U; lane < kLoaded.size(); ++lane) {
      check(memory->device_write(
                kLoadBurstData + static_cast<std::uint32_t>(lane * 4U),
                kLoaded[lane], 4U, fault),
            fault.message);
    }
  }
  const auto make_state = [] {
    auto state = framebuffer_state(0U);
    state.pc = kLoadBurstCode;
    state.next_pc = kLoadBurstCode + 4U;
    state.write_gpr(8U, kLoadBurstData);
    return state;
  };
  auto interpreted = make_state();
  auto compiled = make_state();
  std::uint32_t primed = 0U;
  check(interpreted_memory.cpu_read(interpreted, pmem::CpuReadKind::Data,
                                    kLoadBurstData, 4U, primed, fault) &&
            compiled_memory.cpu_read(compiled, pmem::CpuReadKind::Data,
                                 kLoadBurstData, 4U, primed, fault),
        "load-burst target line did not pre-prime");
  step_interpreter(interpreted, interpreted_memory, 4U);
  PspCompiledRuntime runtime(compiled, compiled_memory,
                             pcpu::InstructionTiming{}, 4U);
  PspCompiledExitV1 output{};
  check(psprecomp_generated_load_burst(&runtime, &output) != 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
            output.retired_instructions == 4U,
        "generated load burst did not retire exactly");
  check(pcpu::same_cpu_state(compiled, interpreted) &&
            compiled_memory.cosim_checkpoint() ==
                interpreted_memory.cosim_checkpoint(),
        "generated load-burst checkpoint differs from interpreter");
}

void generated_store_burst_matches_interpreter() {
  constexpr std::array<std::uint32_t, 4> kInitial = {
      0x10203040U, 0x50607080U, 0x90a0b0c0U, 0xd0e0f001U};
  constexpr std::array<std::uint32_t, 4> kStored = {
      0x44332211U, 0x88776655U, 0xccbbaa99U, 0x0fedcba9U};
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory interpreted_memory(profile);
  pmem::MachineMemory compiled_memory(profile);
  pcpu::MemoryFault fault;

  for (auto* memory : {&interpreted_memory, &compiled_memory}) {
    check(memory->device_write_bytes(kStoreBurstCode, store_burst_program(),
                                     fault),
          fault.message);
    for (std::size_t lane = 0U; lane < kInitial.size(); ++lane) {
      check(memory->device_write(
                kStoreBurstData + static_cast<std::uint32_t>(lane * 4U),
                kInitial[lane], 4U, fault),
            fault.message);
    }
  }

  auto make_state = [&] {
    auto state = framebuffer_state(0U);
    state.pc = kStoreBurstCode;
    state.next_pc = kStoreBurstCode + 4U;
    state.in_delay_slot = false;
    state.delay_slot_owner_pc = 0U;
    state.write_gpr(8U, kStoreBurstData);
    for (std::size_t lane = 0U; lane < kStored.size(); ++lane) {
      state.write_gpr(static_cast<std::uint8_t>(9U + lane), kStored[lane]);
    }
    return state;
  };
  auto interpreted = make_state();
  auto compiled = make_state();

  std::uint32_t primed = 0U;
  check(interpreted_memory.cpu_read(interpreted, pmem::CpuReadKind::Data,
                                    kStoreBurstData, 4U, primed, fault) &&
            primed == kInitial[0],
        "interpreter store-burst target line did not pre-prime");
  check(compiled_memory.cpu_read(compiled, pmem::CpuReadKind::Data,
                                 kStoreBurstData, 4U, primed, fault) &&
            primed == kInitial[0],
        "compiled store-burst target line did not pre-prime");

  step_interpreter(interpreted, interpreted_memory, 4U);
  PspCompiledRuntime runtime(compiled, compiled_memory,
                             pcpu::InstructionTiming{}, 4U);
  PspCompiledExitV1 output{};
  int generated_result = 0;
  check(psprecomp_generated_fixture_invoke(
            201U, &runtime, &output, &generated_result) ==
            PSPRECOMP_COMPILED_INVOKE_DISPATCHED &&
            generated_result != 0 &&
            output.reason == PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
            output.retired_instructions == 4U &&
            output.pc == kStoreBurstCode + 16U &&
            compiled.pc == kStoreBurstCode + 16U &&
            compiled.next_pc == kStoreBurstCode + 20U &&
            compiled.retired_cycles == 4U,
        "generated store burst returned the wrong exact retirement exit");
  check(pcpu::same_cpu_state(compiled, interpreted),
        "generated store-burst CPU state differs from interpreter");

  for (std::size_t lane = 0U; lane < kStored.size(); ++lane) {
    const auto address =
        kStoreBurstData + static_cast<std::uint32_t>(lane * 4U);
    std::uint32_t interpreted_cached = 0U;
    std::uint32_t compiled_cached = 0U;
    std::uint32_t interpreted_backing = 0U;
    std::uint32_t compiled_backing = 0U;
    check(interpreted_memory.cpu_read(interpreted, pmem::CpuReadKind::Data,
                                      address, 4U, interpreted_cached, fault) &&
              compiled_memory.cpu_read(compiled, pmem::CpuReadKind::Data,
                                       address, 4U, compiled_cached, fault) &&
              interpreted_cached == kStored[lane] &&
              compiled_cached == kStored[lane],
          "store-burst D-cache-visible lane differs from its exact value");
    check(interpreted_memory.device_read(address, 4U, interpreted_backing,
                                         fault) &&
              compiled_memory.device_read(address, 4U, compiled_backing,
                                          fault) &&
              interpreted_backing == kInitial[lane] &&
              compiled_backing == kInitial[lane],
          "store-burst dirty line leaked to physical backing before writeback");
  }
}

void generated_outer_dispatcher_store_burst_matches_interpreter() {
  constexpr std::array<std::uint32_t, 4> kInitial = {
      0x10203040U, 0x50607080U, 0x90a0b0c0U, 0xd0e0f001U};
  constexpr std::array<std::uint32_t, 4> kStored = {
      0x44332211U, 0x88776655U, 0xccbbaa99U, 0x0fedcba9U};
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory interpreted_memory(profile);
  pmem::MachineMemory compiled_memory(profile);
  pcpu::MemoryFault fault;

  for (auto* memory : {&interpreted_memory, &compiled_memory}) {
    check(memory->device_write_bytes(kStoreBurstCode, store_burst_program(),
                                     fault),
          fault.message);
    for (std::size_t lane = 0U; lane < kInitial.size(); ++lane) {
      check(memory->device_write(
                kStoreBurstData + static_cast<std::uint32_t>(lane * 4U),
                kInitial[lane], 4U, fault),
            fault.message);
    }
  }

  const auto make_state = [&] {
    auto state = framebuffer_state(0U);
    state.pc = kStoreBurstCode;
    state.next_pc = kStoreBurstCode + 4U;
    state.in_delay_slot = false;
    state.delay_slot_owner_pc = 0U;
    state.write_gpr(8U, kStoreBurstData);
    for (std::size_t lane = 0U; lane < kStored.size(); ++lane) {
      state.write_gpr(static_cast<std::uint8_t>(9U + lane), kStored[lane]);
    }
    return state;
  };
  auto interpreted = make_state();
  auto compiled = make_state();

  std::uint32_t primed = 0U;
  check(interpreted_memory.cpu_read(interpreted, pmem::CpuReadKind::Data,
                                    kStoreBurstData, 4U, primed, fault) &&
            primed == kInitial[0],
        "outer interpreter store-burst line did not pre-prime");
  check(compiled_memory.cpu_read(compiled, pmem::CpuReadKind::Data,
                                 kStoreBurstData, 4U, primed, fault) &&
            primed == kInitial[0],
        "outer compiled store-burst line did not pre-prime");
  step_interpreter(interpreted, interpreted_memory, 4U);

  pdispatch::CompiledBlockRegistry registry(
      pdispatch::import_compiled_program_manifest(
          psprecomp_generated_fixture_manifest));
  GeneratedFixtureAdapter program;
  pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  pcpu::CooperativeScheduler scheduler;
  const auto dispatched = dispatcher.run(
      compiled, media_engine, compiled_memory, pcpu::Interpreter{}, scheduler,
      4U, pcpu::InstructionTiming{});
  check(dispatched.reason ==
            pdispatch::CompiledDispatchStopReason::InstructionBudget &&
            dispatched.instructions == 4U && dispatched.events == 0U &&
            dispatched.interrupts == 0U &&
            dispatched.selection_status ==
                pdispatch::CompiledSelectionStatus::Found &&
            dispatched.implementation_id == 201U &&
            dispatched.compiled_exit.reason ==
                PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
            dispatched.compiled_exit.retired_instructions == 4U &&
            program.calls == 1U,
        "real generated store burst did not compose through outer dispatch");
  check(pcpu::same_cpu_state(compiled, interpreted),
        "outer-dispatched store-burst CPU state differs from interpreter");
  check(compiled_memory.physical_ram() == interpreted_memory.physical_ram() &&
            compiled_memory.physical_vram() ==
                interpreted_memory.physical_vram(),
        "outer-dispatched store burst changed different physical memory");

  for (std::size_t lane = 0U; lane < kStored.size(); ++lane) {
    const auto address =
        kStoreBurstData + static_cast<std::uint32_t>(lane * 4U);
    std::uint32_t interpreted_cached = 0U;
    std::uint32_t compiled_cached = 0U;
    std::uint32_t interpreted_backing = 0U;
    std::uint32_t compiled_backing = 0U;
    check(interpreted_memory.cpu_read(interpreted, pmem::CpuReadKind::Data,
                                      address, 4U, interpreted_cached, fault) &&
              compiled_memory.cpu_read(compiled, pmem::CpuReadKind::Data,
                                       address, 4U, compiled_cached, fault) &&
              interpreted_cached == kStored[lane] &&
              compiled_cached == kStored[lane],
          "outer-dispatched store burst changed D-cache visibility");
    check(interpreted_memory.device_read(address, 4U, interpreted_backing,
                                         fault) &&
              compiled_memory.device_read(address, 4U, compiled_backing,
                                          fault) &&
              interpreted_backing == kInitial[lane] &&
              compiled_backing == kInitial[lane],
          "outer-dispatched store burst changed backing visibility");
  }

  check(interpreted_memory.cache_operation(
            interpreted, pmem::CacheOperation::DataWritebackInvalidate,
            kStoreBurstData, 16U, fault) &&
            compiled_memory.cache_operation(
                compiled, pmem::CacheOperation::DataWritebackInvalidate,
                kStoreBurstData, 16U, fault),
        "outer store-burst writeback-invalidate failed");
  for (std::size_t lane = 0U; lane < kStored.size(); ++lane) {
    const auto address =
        kStoreBurstData + static_cast<std::uint32_t>(lane * 4U);
    std::uint32_t interpreted_backing = 0U;
    std::uint32_t compiled_backing = 0U;
    std::uint32_t interpreted_reloaded = 0U;
    std::uint32_t compiled_reloaded = 0U;
    check(interpreted_memory.device_read(address, 4U, interpreted_backing,
                                         fault) &&
              compiled_memory.device_read(address, 4U, compiled_backing,
                                          fault) &&
              interpreted_backing == kStored[lane] &&
              compiled_backing == kStored[lane],
          "outer-dispatched store burst lost dirty writeback state");
    check(interpreted_memory.cpu_read(interpreted, pmem::CpuReadKind::Data,
                                      address, 4U, interpreted_reloaded,
                                      fault) &&
              compiled_memory.cpu_read(compiled, pmem::CpuReadKind::Data,
                                       address, 4U, compiled_reloaded, fault) &&
              interpreted_reloaded == kStored[lane] &&
              compiled_reloaded == kStored[lane],
          "outer-dispatched store burst did not reload written-back data");
  }
  check(compiled_memory.physical_ram() == interpreted_memory.physical_ram() &&
            compiled_memory.physical_vram() ==
                interpreted_memory.physical_vram(),
        "outer-dispatched store burst diverged after visibility probes");
}

void generated_outer_dispatcher_load_burst_matches_interpreter() {
  constexpr std::array<std::uint32_t, 4> kLoaded = {
      0x10203040U, 0x50607080U, 0x90a0b0c0U, 0xd0e0f001U};
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory interpreted_memory(profile);
  pmem::MachineMemory compiled_memory(profile);
  pcpu::MemoryFault fault;
  for (auto* memory : {&interpreted_memory, &compiled_memory}) {
    check(memory->device_write_bytes(kLoadBurstCode, load_burst_program(),
                                     fault),
          fault.message);
    for (std::size_t lane = 0U; lane < kLoaded.size(); ++lane) {
      check(memory->device_write(
                kLoadBurstData + static_cast<std::uint32_t>(lane * 4U),
                kLoaded[lane], 4U, fault),
            fault.message);
    }
  }
  const auto make_state = [] {
    auto state = framebuffer_state(0U);
    state.pc = kLoadBurstCode;
    state.next_pc = kLoadBurstCode + 4U;
    state.in_delay_slot = false;
    state.delay_slot_owner_pc = 0U;
    state.write_gpr(8U, kLoadBurstData);
    return state;
  };
  auto interpreted = make_state();
  auto compiled = make_state();
  std::uint32_t primed = 0U;
  check(interpreted_memory.cpu_read(interpreted, pmem::CpuReadKind::Data,
                                    kLoadBurstData, 4U, primed, fault) &&
            compiled_memory.cpu_read(compiled, pmem::CpuReadKind::Data,
                                     kLoadBurstData, 4U, primed, fault) &&
            primed == kLoaded[0],
        "outer load-burst target line did not pre-prime");
  step_interpreter(interpreted, interpreted_memory, 4U);

  pdispatch::CompiledBlockRegistry registry(
      pdispatch::import_compiled_program_manifest(
          psprecomp_generated_fixture_manifest));
  GeneratedFixtureAdapter program;
  pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);
  pcpu::CpuState media_engine(pcpu::CoreId::MediaEngine);
  media_engine.runnable = false;
  pcpu::CooperativeScheduler scheduler;
  const auto dispatched = dispatcher.run(
      compiled, media_engine, compiled_memory, pcpu::Interpreter{}, scheduler,
      4U, pcpu::InstructionTiming{});
  check(dispatched.reason ==
            pdispatch::CompiledDispatchStopReason::InstructionBudget &&
            dispatched.instructions == 4U && dispatched.events == 0U &&
            dispatched.interrupts == 0U &&
            dispatched.selection_status ==
                pdispatch::CompiledSelectionStatus::Found &&
            dispatched.implementation_id == 202U &&
            dispatched.compiled_exit.reason ==
                PSPRECOMP_COMPILED_EXIT_BLOCK_COMPLETE &&
            dispatched.compiled_exit.retired_instructions == 4U &&
            program.calls == 1U,
        "outer dispatcher did not invoke generated load burst ID 202");
  check(pcpu::same_cpu_state(compiled, interpreted) &&
            compiled_memory.cosim_checkpoint() ==
                interpreted_memory.cosim_checkpoint(),
        "outer-dispatched load burst differs from interpreter checkpoint");
  for (std::size_t lane = 0U; lane < kLoaded.size(); ++lane) {
    check(compiled.read_gpr(static_cast<std::uint8_t>(9U + lane)) ==
              kLoaded[lane],
          "outer-dispatched load burst changed a destination GPR");
  }
}

void scheduler_revokes_production_dispatch_before_effects() {
  constexpr std::uint32_t kCode = pmem::kMainRamPhysicalBase + 0x4800U;
  constexpr std::uint32_t kNop = 0U;
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pcpu::InstructionTiming timing;
  pcpu::Interpreter interpreter;

  const auto make_block = [](const pcpu::CpuState& state) {
    return PspCompiledBlockV1{
        PSPRECOMP_COMPILED_RUNTIME_ABI_VERSION,
        static_cast<std::uint32_t>(sizeof(PspCompiledBlockV1)),
        state.pc,
        state.next_pc,
        state.delay_slot_owner_pc,
        PSPRECOMP_COMPILED_PROFILE_MAIN,
        state.in_delay_slot ? 1U : 0U,
        0U,
        state.provenance.instruction_visibility_epoch,
        state.provenance.module.c_str(),
        state.provenance.segment.c_str(),
        state.provenance.edge.c_str(),
        state.provenance.post_relocation_digest.c_str(),
        state.provenance.last_executable_writer.c_str()};
  };

  {
    pmem::MachineMemory memory(profile);
    pcpu::MemoryFault fault;
    check(memory.device_write(kCode, kNop, 4U, fault), fault.message);
    pcpu::CpuState main(pcpu::CoreId::Main, kCode);
    pcpu::CpuState media(pcpu::CoreId::MediaEngine);
    media.runnable = false;
    PspCompiledRuntime runtime(main, memory, timing, 1U);
    const auto block = make_block(main);
    PspCompiledExitV1 output{};
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "scheduled-event dispatch setup failed");

    pcpu::CooperativeScheduler scheduler;
    AcceptingSchedulerHooks hooks;
    hooks.accept = false;
    scheduler.schedule(0U, pcpu::CoreId::Main, 1U);
    const auto rejected = scheduler.run(main, media, memory, interpreter, 0U,
                                        timing, &hooks);
    check(rejected.reason == pcpu::StopReason::BarrierRejected &&
              rejected.events == 0U && hooks.delivered == 0U &&
              psprecomp_compiled_begin_instruction(
                  &runtime, kCode, kNop, &output) == 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_RUNTIME_BARRIER,
          "rejected event hook lost the pre-effect dispatch barrier");
    hooks.accept = true;
    const auto retried = scheduler.run(main, media, memory, interpreter, 0U,
                                       timing, &hooks);
    check(retried.events == 1U && hooks.delivered == 1U &&
              hooks.reasons ==
                  std::vector<pcpu::BarrierReason>{
                      pcpu::BarrierReason::ScheduledEvent,
                      pcpu::BarrierReason::ScheduledEvent},
          "rejected scheduled event did not remain pending for exact retry");
  }

  {
    constexpr std::uint32_t kIe = 1U << 0U;
    constexpr std::uint32_t kIp2 = 1U << 10U;
    pmem::MachineMemory memory(profile);
    pcpu::MemoryFault fault;
    check(memory.device_write(kCode, kNop, 4U, fault), fault.message);
    pcpu::CpuState main(pcpu::CoreId::Main, kCode);
    main.cop0.status = kIe | kIp2;
    main.cop0.cause = kIp2;
    main.interrupt_control_valid = true;
    main.interrupt_control_enabled = true;
    pcpu::CpuState media(pcpu::CoreId::MediaEngine);
    media.runnable = false;
    PspCompiledRuntime runtime(main, memory, timing, 1U);
    const auto block = make_block(main);
    PspCompiledExitV1 output{};
    check(psprecomp_compiled_enter(&runtime, &block, &output) != 0,
          "interrupt dispatch setup failed");

    pcpu::CooperativeScheduler scheduler;
    AcceptingSchedulerHooks hooks;
    hooks.accept = false;
    const auto rejected = scheduler.run(main, media, memory, interpreter, 0U,
                                        timing, &hooks);
    check(rejected.reason == pcpu::StopReason::BarrierRejected &&
              rejected.interrupts == 0U && !main.pending_exception &&
              psprecomp_compiled_leave(&runtime, &output) == 0 &&
              output.reason == PSPRECOMP_COMPILED_EXIT_RUNTIME_BARRIER,
          "rejected interrupt hook crossed the pre-effect barrier");
    hooks.accept = true;
    const auto retried = scheduler.run(main, media, memory, interpreter, 0U,
                                       timing, &hooks);
    check(retried.interrupts == 1U && main.pending_exception &&
              hooks.reasons ==
                  std::vector<pcpu::BarrierReason>{
                      pcpu::BarrierReason::InterruptAdmission,
                      pcpu::BarrierReason::InterruptAdmission},
          "rejected interrupt did not remain pending for exact retry");
  }
}



void dispatcher_refuses_status_im_profile() {
  const auto profile =
      psprecomp::machine::MachineProfile::locked_01g_661(0U);
  pmem::MachineMemory memory(profile);
  install_program(memory);
  auto main = framebuffer_state(2U);
  main.cop0.status_profile = pcpu::Cop0StatusProfile::InterruptManImInit;
  pcpu::CpuState media(pcpu::CoreId::MediaEngine);
  media.runnable = false;
  pcpu::CooperativeScheduler scheduler;
  pdispatch::CompiledBlockRegistry registry(
      pdispatch::import_compiled_program_manifest(
          psprecomp_generated_fixture_manifest));
  GeneratedFixtureAdapter program;
  pdispatch::SingleMainCompiledDispatcher dispatcher(registry, program);
  const auto result = dispatcher.run(main, media, memory, pcpu::Interpreter{},
                                     scheduler, 1U, pcpu::InstructionTiming{});
  check(result.reason == pdispatch::CompiledDispatchStopReason::InvalidTopology &&
            result.instructions == 0U && main.pc == kProgramAddress,
        "compiled dispatcher accepted a bound Status IM profile");
}

}  // namespace

int main(const int argc, const char* const argv[]) {
  try {
    check(argc == 1 || argc == 2,
          "usage: psprecomp-compiled-framebuffer-differential-test "
          "[output.ppm]");
    generated_manifest_is_registry_data_and_switch_authority();
    generated_outer_dispatcher_matches_interpreter();
    generated_outer_dispatcher_resumes_exact_delay_aliases();
    const auto ppm = full_frame_matches_interpreter();
    budget_recovery_matches_interpreter();
    event_recovery_matches_interpreter();
    generated_guard_and_fault_probes();
    authoritative_machine_memory_classified_store();
    generated_store_burst_uses_one_retained_authorization();
    generated_load_burst_uses_one_retained_authorization();
    generated_store_burst_matches_interpreter();
    generated_load_burst_matches_interpreter_checkpoint();
    generated_outer_dispatcher_store_burst_matches_interpreter();
    generated_outer_dispatcher_load_burst_matches_interpreter();
    scheduler_revokes_production_dispatch_before_effects();
    dispatcher_refuses_status_im_profile();
    if (argc == 2) write_output(argv[1], ppm);
    std::cout << "compiled framebuffer differential passed; ppm_bytes="
              << ppm.size() << "; fnv1a64=0x" << std::hex << fnv1a64(ppm)
              << '\n';
    return EXIT_SUCCESS;
  } catch (const std::exception& exception) {
    std::cerr << "compiled framebuffer differential failed: "
              << exception.what() << '\n';
    return EXIT_FAILURE;
  }
}
