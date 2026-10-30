#include "boot_interrupt_controller.hpp"
#include "interpreter.hpp"
#include "kirk_device.hpp"
#include "machine_memory.hpp"
#include "scheduler.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace pcpu = psprecomp::cpu;
namespace pdev = psprecomp::devices;
namespace pmem = psprecomp::memory;
using psprecomp::crypto::AesBlock;

constexpr std::uint32_t kSource = 0x08010000U;
constexpr std::uint32_t kDestination = 0x08012000U;
constexpr std::uint32_t kCode = 0x08020000U;
constexpr std::uint32_t kReturnPc = 0x08021000U;
constexpr std::uint32_t kBfcSource = 0x1fc00080U;
constexpr std::uint32_t kBfcDestination = 0x1fc00200U;
constexpr std::uint32_t kKirk = 0xbde00000U;

void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

std::vector<std::uint8_t> bytes(const std::string& hex) {
  std::vector<std::uint8_t> result;
  result.reserve(hex.size() / 2U);
  for (std::size_t i = 0; i < hex.size(); i += 2U) {
    result.push_back(static_cast<std::uint8_t>(
        std::stoul(hex.substr(i, 2U), nullptr, 16)));
  }
  return result;
}

AesBlock block(const std::string& hex) {
  const auto data = bytes(hex);
  require(data.size() == 16U, "AES block fixture size");
  AesBlock value{};
  std::copy(data.begin(), data.end(), value.begin());
  return value;
}

void write_le32(std::vector<std::uint8_t>& data,
                const std::size_t offset,
                const std::uint32_t value) {
  data[offset] = static_cast<std::uint8_t>(value);
  data[offset + 1U] = static_cast<std::uint8_t>(value >> 8U);
  data[offset + 2U] = static_cast<std::uint8_t>(value >> 16U);
  data[offset + 3U] = static_cast<std::uint8_t>(value >> 24U);
}

std::vector<std::uint8_t> plaintext_fixture() {
  return bytes(
      "030a11181f262d343b424950575e656c"
      "737a81888f969da4abb2b9c0c7ced5dc"
      "e3eaf1f8ff060d141b222930373e454c"
      "535a61686f767d848b9299a0a7aeb5bc"
      "c3cad1d8dfe6edf4fb020910171e252c"
      "333a41484f565d646b727980878e959c"
      "a3aab1b8bfc6cdd4dbe2e9f0f7fe050c"
      "131a21282f363d444b525960676e757c"
      "838a91989fa6adb4bbc2c9d0d7dee5ec"
      "f3fa01080f161d242b323940474e555c"
      "636a71787f868d949ba2a9b0b7bec5cc"
      "d3dae1e8eff6fd040b121920272e353c"
      "434a51585f666d747b828990979ea5ac");
}

std::vector<std::uint8_t> ciphertext_fixture() {
  return bytes(
      "4babe2ddff74fc46e7eaee375e02a511"
      "75fd79104a3dc6c7443d6765f41467aa"
      "ed10e5e8083e6f7ffa9824b90ffc7a00"
      "23ac0bf0b277b16b897366af81978a35"
      "e0ef2a4e14e6b8e659df731b02514a03"
      "ba4000c6e4d35a3d817217ddb0f3afed"
      "046c41bf2f24a806ee4bfd7c5f682700"
      "613e90ce96f8e9594f7fbcfab949093f"
      "82a100d0b7ffa67c0220bf465d71ff0c"
      "1c995b1dcc6f9b391c3897a7bf9767e8"
      "a123fc72d5bc127c90d2bc5d99d6f1"
      "a6a866627225c87004fbae8a89a44eb2"
      "13dfe5e8a264cbb207a2b83a2bca4853d8");
}

std::vector<std::uint8_t> command8_input() {
  auto body = ciphertext_fixture();
  std::vector<std::uint8_t> input(0x14U, 0U);
  const auto put_le32 = [&input](const std::size_t offset, std::uint32_t value) {
    input[offset] = static_cast<std::uint8_t>(value);
    input[offset + 1U] = static_cast<std::uint8_t>(value >> 8U);
    input[offset + 2U] = static_cast<std::uint8_t>(value >> 16U);
    input[offset + 3U] = static_cast<std::uint8_t>(value >> 24U);
  };
  put_le32(0x00U, 5U);
  put_le32(0x04U, 0U);
  put_le32(0x08U, 0U);
  put_le32(0x0cU, 0x100U);
  put_le32(0x10U, 0xd0U);
  input.insert(input.end(), body.begin(), body.end());
  return input;
}

std::vector<std::uint8_t> command11_body(const std::size_t size) {
  std::vector<std::uint8_t> result(size);
  for (std::size_t i = 0U; i < result.size(); ++i) {
    result[i] = static_cast<std::uint8_t>(((i * 29U + 0x41U) ^ (i >> 3U)) &
                                         0xffU);
  }
  return result;
}

std::vector<std::uint8_t> command11_input(const std::size_t size) {
  auto body = command11_body(size);
  std::vector<std::uint8_t> input(4U);
  input[0] = static_cast<std::uint8_t>(size);
  input[1] = static_cast<std::uint8_t>(size >> 8U);
  input[2] = static_cast<std::uint8_t>(size >> 16U);
  input[3] = static_cast<std::uint8_t>(size >> 24U);
  input.insert(input.end(), body.begin(), body.end());
  return input;
}

std::vector<std::uint8_t> command11_digest_14c() {
  return bytes("a6e561c018360acb6cb970d50227cb72fb72555d");
}

std::vector<std::uint8_t> command17_input() {
  return bytes(
      "36d9782848ff248ecf6f9ca648e49cb182e8ab10"
      "e16199d6444ad1dfc951ce17528008c254488c7b"
      "0651e2e1570aa9dcbca5339e13e2fb20f9cd000c"
      "e841928e355cb0df28e1e2c60f1ff614d36adc76"
      "af509252268850804b948f00bc823cac4f7ce926");
}

std::vector<std::uint8_t> command7_input90() {
  return bytes(
      "05000000000000000000000043000000900000000f584afc4fc2b6d828fb4567"
      "d9260bde29949fac767734f3654ef875988b14b1e69b75fe71f2cc6ff6f964a2"
      "dfc31a4d3b7596de48ab84e88d6f0ca1d57d45a93df19081dfc21e19bcaedd92"
      "32f021aaa01c35a1e96e8c7ffc3e485ff43e1b3b28ac0235acd03f142459b0c4"
      "60445eee002e332769c0aaccd328276d35886eaa3a7a60484b52d2b596dfea70"
      "b80b0dd4");
}

std::vector<std::uint8_t> command7_output90() {
  return bytes(
      "5a7fa4c9ee13385d82a7ccf1163b6085aacff4193e6388add2f71c41668bb0d5"
      "fa1f44698eb3d8fd22476c91b6db00254a6f94b9de03284d7297bce1062b5075"
      "9abfe4092e53789dc2e70c31567ba0c5ea0f34597ea3c8ed12375c81a6cbf015"
      "3a5f84a9cef3183d6287acd1f61b40658aafd4f91e43688db2d7fc21466b90b5"
      "daff24496e93b8dd02274c7196bbe005");
}

std::vector<std::uint8_t> command1_input31() {
  return bytes(
      "7e0e2ac3b2da92a206e9b8bd917e4cc3e9801405514c796a21e1c53b4c75cc6c"
      "017d9c6a6a15a16b02337376ff965388c9b6682889df1476db73b40cef6e5517"
      "93b8dd02274c7196bbe0052a4f7499bee3082d52779cc1e60b30557a9fc4e90e"
      "010000000000000000000000ef14395e1f00000080000000abd0f51a3f6489ae"
      "d3f81d42678cb1d6fb20456a8fb4d9fe23486d92b7dc01264b7095badf04294e"
      "7398bde2072c51769bc0e50a2f54799ec3e80d32577ca1c6eb10355a7fa4c9ee"
      "13385d82a7ccf1163b6085aacff4193e6388add2f71c41668bb0d5fa1f44698e"
      "b3d8fd22476c91b6db00254a6f94b9de03284d7297bce1062b50759abfe4092e"
      "53789dc2e70c31567ba0c5ea0f34597e31e9e61052593e646ca47e0f4c06ba73"
      "701ccadd192aa6ef0086fbe835427464");
}

std::vector<std::uint8_t> command1_output31() {
  return bytes(
      "f61b40658aafd4f91e43688db2d7fc21466b90b5daff24496e93b8dd02274c");
}

pmem::PostIplBootDataWindowConfig boot_data_window_config() {
  std::vector<std::uint8_t> bytes(
      pmem::kPostIplBootDataWindowMinimumReachedExtent, 0U);
  for (std::size_t index = 0U; index < bytes.size(); ++index) {
    bytes[index] = static_cast<std::uint8_t>((index * 17U + 3U) & 0xffU);
  }
  return {std::move(bytes), "kirk-bfc-dma-test-profile",
          "kirk-bfc-dma-test-evidence"};
}

pdev::KirkStaticKeyProfile static_key_profile(
    const std::string& identity = "synthetic-kirk-static-keys-v1") {
  return {block("00112233445566778899aabbccddeeff"),
          block("00112233445566778899aabbccddeeff"), identity,
          "OpenSSL synthetic CMD7/CMD1 key-profile evidence"};
}

std::array<std::uint8_t, 28U> array28(const std::vector<std::uint8_t>& input) {
  require(input.size() == 28U, "command 15 fixture size");
  std::array<std::uint8_t, 28U> result{};
  std::copy(input.begin(), input.end(), result.begin());
  return result;
}

std::vector<std::uint8_t> command15_input() {
  return bytes("0123456789abcdefdbecfd0e1f30415263748596a7b8c9daebfc0d1e");
}

std::vector<std::uint8_t> command15_output() {
  return bytes("0123456789abcdf05741d38b398af6c0f31a7b3f71123b21766f9938");
}

pdev::KirkCommand15CapturedProfile command15_captured_profile(
    const std::uint32_t source = kSource,
    const std::uint32_t destination = kDestination) {
  pdev::KirkCommand15CapturedProfile profile;
  profile.source = source;
  profile.destination = destination;
  profile.input = array28(command15_input());
  profile.output = array28(command15_output());
  profile.result = 0U;
  profile.latency_cycles = 4U;
  profile.profile_identity = "test-only-kirk-cmd15-captured-profile-v1";
  profile.evidence_identity =
      "synthetic unit fixture; never a production hardware capture";
  profile.timing_evidence =
      "test positive command 15 guest-time latency; hardware cycle timing unqualified";
  return profile;
}

pdev::KirkDeviceConfig config(const std::uint64_t latency = 4U,
                              const bool command11 = false,
                              const bool command17 = false,
                              const bool static_commands = false,
                              const bool command15 = false) {
  pdev::KirkDeviceConfig result{
      block("00112233445566778899aabbccddeeff"),
      block("0f0e0d0c0b0a09080706050403020100"),
      "synthetic-kirk-mesh-test-v1",
      latency,
      "test positive guest-time latency; hardware cycle timing unqualified",
      true,
      "test profile starts from an explicitly initialized idle CPU KIRK interface",
      std::nullopt,
      std::string{},
      std::nullopt,
      std::string{},
      std::nullopt,
      std::nullopt,
      std::string{},
      std::nullopt,
      std::string{}};
  if (command11) {
    result.command11_latency_cycles = latency;
    result.command11_timing_evidence =
        "test positive command 11 guest-time latency; hardware cycle timing unqualified";
  }
  if (command17) {
    result.command17_latency_cycles = latency;
    result.command17_timing_evidence =
        "test positive command 17 guest-time latency; hardware cycle timing unqualified";
  }
  if (static_commands) {
    result.static_keys = static_key_profile();
    result.command7_latency_cycles = latency;
    result.command7_timing_evidence =
        "test positive command 7 guest-time latency; hardware cycle timing unqualified";
    result.command1_latency_cycles = latency;
    result.command1_timing_evidence =
        "test positive command 1 guest-time latency; hardware cycle timing unqualified";
  }
  if (command15) {
    auto profile = command15_captured_profile();
    profile.latency_cycles = latency;
    result.command15_captured_profile = profile;
  }
  return result;
}

pdev::KirkDeviceConfig command17_null_destination_config(
    bool command11 = false);

struct Fixture final {
  pcpu::CooperativeScheduler scheduler;
  pdev::KirkDevice* kirk{};
  std::unique_ptr<pmem::MachineMemory> memory;
  pcpu::CpuState main{pcpu::CoreId::Main, kCode};
  pcpu::CpuState media{pcpu::CoreId::MediaEngine};

  explicit Fixture(const std::uint64_t latency = 4U,
                   const bool command11 = false,
                   const bool command17 = false,
                   const bool boot_data_window = false,
                   const bool static_commands = false,
                   const bool command15 = false) {
    auto device = std::make_unique<pdev::KirkDevice>(
        config(latency, command11, command17, static_commands, command15), scheduler);
    install(std::move(device), boot_data_window);
  }

  explicit Fixture(pdev::KirkDeviceConfig custom_config,
                   const bool boot_data_window = false, const bool scratch = false) {
    auto device = std::make_unique<pdev::KirkDevice>(std::move(custom_config),
                                                     scheduler);
    install(std::move(device), boot_data_window, scratch);
  }

  void install(std::unique_ptr<pdev::KirkDevice> device,
               const bool boot_data_window, const bool scratch = false) {
    kirk = device.get();
    const auto profile = psprecomp::machine::MachineProfile::locked_01g_661(
        scratch ? 0xb64U : (boot_data_window ? pmem::kPostIplBootDataWindowMinimumReachedExtent : 0U));
    if (boot_data_window) {
      auto window = boot_data_window_config();
      if (scratch) window.writable_scratch = pmem::PostIplBootDataScratchRangeConfig{
          0xa00U, 0x164U, "test-only-memlmd-scratch", "synthetic DMA knownness test"};
      memory = std::make_unique<pmem::MachineMemory>(
          profile, pmem::CacheProfile{}, std::move(window), std::move(device));
    } else {
      memory = std::make_unique<pmem::MachineMemory>(profile, pmem::CacheProfile{},
                                                     std::move(device));
    }
    media.runnable = false;
  }
};

void install_input(pmem::MachineMemory& memory,
                   const std::vector<std::uint8_t>& input = command8_input(),
                   std::uint32_t destination_seed = 0xeeeeeeeeU) {
  pcpu::MemoryFault fault;
  require(memory.device_write_bytes(kSource, input, fault), "install command 8 input");
  for (std::uint32_t offset = 0U; offset < 0xd0U; offset += 4U) {
    require(memory.device_write(kDestination + offset, destination_seed, 4U, fault),
            "seed destination");
  }
}

void install_bytes(pmem::MachineMemory& memory, const std::uint32_t address,
                   const std::vector<std::uint8_t>& bytes) {
  pcpu::MemoryFault fault;
  require(memory.device_write_bytes(address, bytes, fault), "install physical bytes");
}

std::vector<std::uint8_t> read_bytes(pmem::MachineMemory& memory,
                                     const std::uint32_t address,
                                     const std::uint32_t size) {
  std::vector<std::uint8_t> result(size);
  pcpu::MemoryFault fault;
  for (std::uint32_t offset = 0U; offset < size; ++offset) {
    std::uint32_t value = 0U;
    require(memory.device_read(address + offset, 1U, value, fault),
            "read physical byte");
    result[offset] = static_cast<std::uint8_t>(value);
  }
  return result;
}

void write_reg(pmem::MachineMemory& memory, pcpu::CpuState& state,
               const std::uint32_t offset, const std::uint32_t value) {
  pcpu::MemoryFault fault;
  require(memory.store(state, kKirk + offset, value, 4U, fault), "KIRK MMIO write");
}

bool try_write_reg(pmem::MachineMemory& memory, pcpu::CpuState& state,
                   const std::uint32_t offset, const std::uint32_t value) {
  pcpu::MemoryFault fault;
  return memory.store(state, kKirk + offset, value, 4U, fault);
}

std::uint32_t read_reg(pmem::MachineMemory& memory, pcpu::CpuState& state,
                       const std::uint32_t offset) {
  std::uint32_t value = 0U;
  pcpu::MemoryFault fault;
  require(memory.load(state, kKirk + offset, 4U, value, fault), "KIRK MMIO read");
  return value;
}

std::uint32_t device_word(pmem::MachineMemory& memory, const std::uint32_t address) {
  std::uint32_t value = 0U;
  pcpu::MemoryFault fault;
  require(memory.device_read(address, 4U, value, fault), "physical read");
  return value;
}

bool contains_subsequence(const std::vector<std::uint8_t>& haystack,
                          const AesBlock& needle) {
  return std::search(haystack.begin(), haystack.end(), needle.begin(),
                     needle.end()) != haystack.end();
}

std::uint32_t i_word(const std::uint32_t opcode, const std::uint32_t rs,
                     const std::uint32_t rt, const std::uint32_t imm) noexcept {
  return (opcode << 26U) | (rs << 21U) | (rt << 16U) | (imm & 0xffffU);
}

std::uint32_t r_word(const std::uint32_t rs, const std::uint32_t funct) noexcept {
  return (rs << 21U) | funct;
}

void program_command8(Fixture& fixture) {
  write_reg(*fixture.memory, fixture.main, 0x10U, 8U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, kSource);
  write_reg(*fixture.memory, fixture.main, 0x30U, kDestination);
}

void start_command8(Fixture& fixture) {
  program_command8(fixture);
  write_reg(*fixture.memory, fixture.main, 0x0cU, 1U);
}

void start_command8_at(Fixture& fixture, const std::uint32_t source,
                       const std::uint32_t destination) {
  write_reg(*fixture.memory, fixture.main, 0x10U, 8U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, source);
  write_reg(*fixture.memory, fixture.main, 0x30U, destination);
  write_reg(*fixture.memory, fixture.main, 0x0cU, 1U);
}

void program_command11(Fixture& fixture, const std::uint32_t source = kSource,
                       const std::uint32_t destination = kDestination) {
  write_reg(*fixture.memory, fixture.main, 0x10U, 11U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, source);
  write_reg(*fixture.memory, fixture.main, 0x30U, destination);
}

void program_command15(Fixture& fixture, const std::uint32_t source = kSource,
                       const std::uint32_t destination = kDestination) {
  write_reg(*fixture.memory, fixture.main, 0x10U, 15U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, source);
  write_reg(*fixture.memory, fixture.main, 0x30U, destination);
}

void start_command11_at(Fixture& fixture, const std::uint32_t source,
                        const std::uint32_t destination) {
  program_command11(fixture, source, destination);
  write_reg(*fixture.memory, fixture.main, 0x0cU, 1U);
}

void program_command17(Fixture& fixture, const std::uint32_t source = kSource) {
  write_reg(*fixture.memory, fixture.main, 0x10U, 17U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, source);
}

void start_command17_at(Fixture& fixture, const std::uint32_t source = kSource) {
  program_command17(fixture, source);
  write_reg(*fixture.memory, fixture.main, 0x0cU, 1U);
}

void program_command7(Fixture& fixture, const std::uint32_t source,
                      const std::uint32_t destination) {
  write_reg(*fixture.memory, fixture.main, 0x10U, 7U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, source);
  write_reg(*fixture.memory, fixture.main, 0x30U, destination);
}

void start_command7_at(Fixture& fixture, const std::uint32_t source,
                       const std::uint32_t destination) {
  program_command7(fixture, source, destination);
  write_reg(*fixture.memory, fixture.main, 0x0cU, 1U);
}

void program_command1(Fixture& fixture, const std::uint32_t source,
                      const std::uint32_t destination) {
  write_reg(*fixture.memory, fixture.main, 0x10U, 1U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, source);
  write_reg(*fixture.memory, fixture.main, 0x30U, destination);
}

void start_command1_at(Fixture& fixture, const std::uint32_t source,
                       const std::uint32_t destination) {
  program_command1(fixture, source, destination);
  write_reg(*fixture.memory, fixture.main, 0x0cU, 1U);
}

void require_pending_diagnostic(const Fixture& fixture,
                                const std::uint32_t source,
                                const std::uint32_t destination,
                                const std::uint32_t command = 8U) {
  const auto state = fixture.kirk->diagnostic_state();
  require(state.bound, "KIRK diagnostic did not expose bound state");
  require(!state.fatal_model_error && state.fatal_model_error_code == 0U,
          "KIRK diagnostic exposed unexpected fatal state");
  require(state.pending && state.pending_transaction_id != 0U &&
              state.pending_deadline != 0U && state.pending_command == command &&
              state.pending_source == source && state.pending_destination == destination,
          "KIRK diagnostic did not expose pending transaction fields");
  require(state.status_pattern == 0U && !state.result_valid && state.result == 0U,
          "KIRK diagnostic exposed premature result/phase");
}

void run_until_event(Fixture& fixture) {
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  fixture.main.runnable = false;
  const auto summary = fixture.scheduler.run(fixture.main, fixture.media, *fixture.memory,
                                             interpreter, 1U, timing, fixture.kirk);
  require(summary.reason == pcpu::StopReason::NoRunnableCpu, "event did not drain");
  require(summary.events == 1U, "completion event was not delivered");
}

void ack_completed(Fixture& fixture) {
  const auto status = read_reg(*fixture.memory, fixture.main, 0x1cU);
  require(status == 1U, "expected completed phase before ack");
  write_reg(*fixture.memory, fixture.main, 0x28U, status);
  require(read_reg(*fixture.memory, fixture.main, 0x1cU) == 0U,
          "ack did not clear completed phase pattern");
}

void constructor_requires_explicit_identity_and_latency() {
  pcpu::CooperativeScheduler scheduler;
  auto missing_identity = config();
  missing_identity.mesh_identity.clear();
  bool rejected = false;
  try {
    pdev::KirkDevice device(missing_identity, scheduler);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "missing mesh identity accepted");

  auto zero_latency = config(0U);
  rejected = false;
  try {
    pdev::KirkDevice device(zero_latency, scheduler);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "zero latency accepted");

  auto missing_evidence = config();
  missing_evidence.timing_evidence.clear();
  rejected = false;
  try {
    pdev::KirkDevice device(missing_evidence, scheduler);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "missing timing evidence accepted");

  auto uninitialized = config();
  uninitialized.cpu_interface_initialized = false;
  rejected = false;
  try {
    pdev::KirkDevice device(uninitialized, scheduler);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "missing initialized-interface profile accepted");

  auto bad_command15 = config();
  bad_command15.command15_captured_profile = command15_captured_profile();
  bad_command15.command15_captured_profile->latency_cycles = 0U;
  rejected = false;
  try {
    pdev::KirkDevice device(bad_command15, scheduler);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "zero-latency command 15 captured profile accepted");

  bad_command15 = config();
  bad_command15.command15_captured_profile = command15_captured_profile();
  bad_command15.command15_captured_profile->evidence_identity.clear();
  rejected = false;
  try {
    pdev::KirkDevice device(bad_command15, scheduler);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "missing command 15 captured profile evidence accepted");
}

void completion_is_scheduled_and_atomic() {
  Fixture fixture;
  install_input(*fixture.memory);
  start_command8(fixture);
  require_pending_diagnostic(fixture, kSource, kDestination);
  std::uint32_t premature_result = 0xccccccccU;
  pcpu::MemoryFault fault;
  require(!fixture.memory->load(fixture.main, kKirk + 0x14U, 4U,
                                premature_result, fault) &&
              premature_result == 0xccccccccU,
          "result read before phase1 completion was accepted");
  require(read_reg(*fixture.memory, fixture.main, 0x1cU) == 0U,
          "completion became visible before event deadline");
  require(device_word(*fixture.memory, kDestination) == 0xeeeeeeeeU,
          "destination changed before completion event");
  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, 0x1cU) == 1U,
          "completion phase not published");
  require(read_reg(*fixture.memory, fixture.main, 0x14U) == 0U,
          "success result not published");
  const auto completed_state = fixture.kirk->diagnostic_state();
  require(completed_state.bound && !completed_state.pending &&
              completed_state.status_pattern == 1U &&
              completed_state.result_valid && completed_state.result == 0U,
          "KIRK diagnostic did not expose completed phase/result state");
  const auto expected = plaintext_fixture();
  for (std::uint32_t offset = 0U; offset < expected.size(); offset += 4U) {
    const auto word = static_cast<std::uint32_t>(expected[offset]) |
        (static_cast<std::uint32_t>(expected[offset + 1U]) << 8U) |
        (static_cast<std::uint32_t>(expected[offset + 2U]) << 16U) |
        (static_cast<std::uint32_t>(expected[offset + 3U]) << 24U);
    require(device_word(*fixture.memory, kDestination + offset) == word,
            "completed KIRK output mismatch");
  }
  const auto report = fixture.kirk->last_completed_command8();
  require(report.has_value() && report->source == kSource &&
              report->destination == kDestination && report->input_size == 0xe4U &&
              report->output_size == 0xd0U &&
              report->mesh_identity == config().mesh_identity &&
              report->mesh_digest == fixture.kirk->mesh_digest(),
          "completed command report missing identity or DMA fields");
  const auto generic_report = fixture.kirk->last_completed_transaction();
  require(generic_report.has_value() && generic_report->command == 8U &&
              generic_report->result == 0U && generic_report->source == kSource &&
              generic_report->destination == kDestination &&
              generic_report->input_size == 0xe4U &&
              generic_report->output_size == 0xd0U &&
              generic_report->mesh_identity == config().mesh_identity &&
              generic_report->mesh_digest == fixture.kirk->mesh_digest(),
          "generic command 8 report missing fields");
  ack_completed(fixture);
}

void malformed_start_has_no_device_or_output_mutation() {
  Fixture fixture;
  auto malformed = command8_input();
  malformed[0] ^= 1U;
  install_input(*fixture.memory, malformed, 0xababababU);
  program_command8(fixture);
  const auto before = fixture.memory->cosim_checkpoint();
  require(!try_write_reg(*fixture.memory, fixture.main, 0x0cU, 1U),
          "malformed command 8 input accepted");
  const auto after = fixture.memory->cosim_checkpoint();
  require(before == after, "malformed start mutated device checkpoint");
  require(device_word(*fixture.memory, kDestination) == 0xababababU,
          "malformed start partially wrote destination");
}

void command15_programming_accepts_and_start_fails_closed_without_mutation() {
  Fixture fixture;
  const auto unprogrammed = fixture.kirk->diagnostic_state();
  require(!unprogrammed.command_valid && !unprogrammed.source_valid &&
              !unprogrammed.destination_valid,
          "KIRK diagnostics fabricated initial programming");
  const auto source = bytes(
      "0123456789abcdeffedcba987654321000112233445566778899aabb");
  const std::vector<std::uint8_t> destination(0x40U, 0xa5U);
  install_bytes(*fixture.memory, kSource, source);
  install_bytes(*fixture.memory, kDestination, destination);

  program_command15(fixture);
  const auto before = fixture.memory->cosim_checkpoint();
  pcpu::MemoryFault fault;
  require(!fixture.memory->store(fixture.main, kKirk + 0x0cU, 1U, 4U, fault),
          "command 15 start accepted without a captured trace profile");
  require(fault.kind == pcpu::MemoryFaultKind::BusError &&
              fault.address == kKirk + 0x0cU &&
              fault.message == "exact captured command-15 trace profile required",
          "command 15 start did not report the required fail-closed fault");
  require(before == fixture.memory->cosim_checkpoint(),
          "command 15 rejected start mutated device checkpoint");
  require(read_bytes(*fixture.memory, kSource,
                     static_cast<std::uint32_t>(source.size())) == source &&
              read_bytes(*fixture.memory, kDestination,
                         static_cast<std::uint32_t>(destination.size())) == destination,
          "command 15 rejected start mutated DMA memory");
  const auto state = fixture.kirk->diagnostic_state();
  require(state.command_valid && state.programmed_command == 15U &&
              state.source_valid && state.programmed_source == kSource &&
              state.destination_valid && state.programmed_destination == kDestination,
          "command 15 diagnostics lost the rejected transaction programming");
  require(!state.pending && state.status_pattern == 0U && !state.result_valid &&
              state.result == 0U && !state.fatal_model_error,
          "command 15 rejected start changed pending, status, result, or fatal state");

  fixture.main.runnable = false;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto summary = fixture.scheduler.run(fixture.main, fixture.media,
                                             *fixture.memory, interpreter, 1U,
                                             timing, fixture.kirk);
  require(summary.reason == pcpu::StopReason::NoRunnableCpu && summary.events == 0U,
          "command 15 rejected start scheduled a completion event");
}

void kirk_dma_initializes_unknown_scratch_but_cannot_read_unknown_source() {
  constexpr std::uint32_t scratch = 0x1fc00a00U;
  Fixture fixture(config(), true, true);
  install_bytes(*fixture.memory, kSource, command8_input());
  program_command8(fixture);
  write_reg(*fixture.memory, fixture.main, 0x30U, scratch);
  pcpu::MemoryFault fault;
  std::uint32_t sentinel = 0xaabbccddU;
  require(!fixture.memory->device_read(scratch, 4U, sentinel, fault) && sentinel == 0xaabbccddU,
          "scratch destination was readable before DMA initialization");
  write_reg(*fixture.memory, fixture.main, 0x0cU, 1U);
  require(!fixture.memory->device_read(scratch, 4U, sentinel, fault),
          "pending DMA published scratch bytes early");
  run_until_event(fixture);
  require(read_bytes(*fixture.memory, scratch, 0xd0U) == plaintext_fixture(),
          "scheduled DMA did not initialize unknown scratch output");
  require(!fixture.memory->device_read(scratch + 0xd0U, 1U, sentinel, fault),
          "DMA initialized a byte beyond its output span");
  ack_completed(fixture);
  // Address programming is storage, not a read. A partially initialized input
  // header must still reject at start before scheduling or changing state.
  write_reg(*fixture.memory, fixture.main, 0x2cU, scratch + 0x100U);
  write_reg(*fixture.memory, fixture.main, 0x30U, kDestination);
  const auto before = fixture.memory->cosim_checkpoint();
  require(!try_write_reg(*fixture.memory, fixture.main, 0x0cU, 1U) &&
              before == fixture.memory->cosim_checkpoint(),
          "KIRK read uninitialized scratch source or changed state on rejection");
}

void captured_command15_schedules_exact_one_use_transaction() {
  Fixture fixture(4U, false, false, false, false, true);
  const auto input = command15_input();
  const auto output = command15_output();
  const std::vector<std::uint8_t> destination(0x40U, 0xa5U);
  install_bytes(*fixture.memory, kSource, input);
  install_bytes(*fixture.memory, kDestination, destination);

  program_command15(fixture);
  write_reg(*fixture.memory, fixture.main, 0x0cU, 1U);
  auto state = fixture.kirk->diagnostic_state();
  require(state.command15_captured_profile_configured &&
              state.command15_captured_profile_consumed &&
              state.command15_captured_profile_identity ==
                  "test-only-kirk-cmd15-captured-profile-v1" &&
              state.command15_captured_evidence_identity ==
                  "synthetic unit fixture; never a production hardware capture" &&
              state.command15_captured_input_sha256 ==
                  "dceb8d94253207f096c7866f071512e61cf360cbf2f0c02b8508881d88a6984d" &&
              state.command15_captured_output_sha256 ==
                  "5187c26763d9eedea27c7c627afba27e04c00c0c7de9a5f1235edf69f19254dd" &&
              state.pending && state.pending_command == 15U &&
              state.pending_source == kSource &&
              state.pending_destination == kDestination &&
              state.command15_captured_seeded_state_identity.empty(),
          "captured command 15 did not expose pending consumed profile state");
  require(read_bytes(*fixture.memory, kDestination,
                     static_cast<std::uint32_t>(destination.size())) == destination,
          "captured command 15 mutated destination before deadline");

  run_until_event(fixture);
  state = fixture.kirk->diagnostic_state();
  require(!state.pending &&
              !state.command15_captured_seeded_state_identity.empty(),
          "captured command 15 did not publish seeded-state identity after successful completion");
  require(read_bytes(*fixture.memory, kDestination,
                     static_cast<std::uint32_t>(output.size())) == output,
          "captured command 15 did not write the captured output bytes");
  require(read_reg(*fixture.memory, fixture.main, 0x1cU) == 1U,
          "captured command 15 did not publish phase1 completion");
  require(read_reg(*fixture.memory, fixture.main, 0x14U) == 0U,
          "captured command 15 did not publish captured success result");
  const auto report = fixture.kirk->last_completed_transaction();
  require(report.has_value() && report->command == 15U &&
              report->source == kSource && report->destination == kDestination &&
              report->input_size == 28U && report->output_size == 28U &&
              report->captured_profile_identity ==
                  "test-only-kirk-cmd15-captured-profile-v1" &&
              report->captured_evidence_identity ==
                  "synthetic unit fixture; never a production hardware capture" &&
              report->captured_seeded_state_identity ==
                  state.command15_captured_seeded_state_identity,
          "captured command 15 report did not bind tuple provenance");

  ack_completed(fixture);
  program_command15(fixture);
  const auto before_duplicate = fixture.memory->cosim_checkpoint();
  pcpu::MemoryFault fault;
  require(!fixture.memory->store(fixture.main, kKirk + 0x0cU, 1U, 4U, fault),
          "captured command 15 profile accepted a duplicate start");
  require(fault.kind == pcpu::MemoryFaultKind::BusError &&
              fault.message == "KIRK command 15 captured trace profile already consumed" &&
              before_duplicate == fixture.memory->cosim_checkpoint(),
          "captured command 15 duplicate rejection mutated state or reported the wrong fault");
}

void captured_command15_mismatch_rejects_without_mutation_or_event() {
  Fixture fixture(4U, false, false, false, false, true);
  auto input = command15_input();
  input[13] ^= 0xffU;
  const std::vector<std::uint8_t> destination(0x40U, 0x5aU);
  install_bytes(*fixture.memory, kSource, input);
  install_bytes(*fixture.memory, kDestination, destination);

  program_command15(fixture);
  const auto before = fixture.memory->cosim_checkpoint();
  pcpu::MemoryFault fault;
  require(!fixture.memory->store(fixture.main, kKirk + 0x0cU, 1U, 4U, fault),
          "captured command 15 accepted a mismatched input tuple");
  require(fault.kind == pcpu::MemoryFaultKind::BusError &&
              fault.message == "KIRK command 15 captured profile input mismatch" &&
              before == fixture.memory->cosim_checkpoint(),
          "captured command 15 mismatch mutated state or reported wrong fault");
  require(read_bytes(*fixture.memory, kDestination,
                     static_cast<std::uint32_t>(destination.size())) == destination,
          "captured command 15 mismatch mutated destination");
  const auto state = fixture.kirk->diagnostic_state();
  require(!state.pending && !state.command15_captured_profile_consumed &&
              state.command15_captured_seeded_state_identity.empty(),
          "captured command 15 mismatch consumed or seeded the profile");

  fixture.main.runnable = false;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto summary = fixture.scheduler.run(fixture.main, fixture.media,
                                             *fixture.memory, interpreter, 1U,
                                             timing, fixture.kirk);
  require(summary.reason == pcpu::StopReason::NoRunnableCpu &&
              summary.events == 0U,
          "captured command 15 mismatch scheduled an event");
}

void captured_command15_register_mismatch_rejects_without_mutation() {
  Fixture fixture(4U, false, false, false, false, true);
  install_bytes(*fixture.memory, kSource, command15_input());
  const auto destination = command15_output();
  install_bytes(*fixture.memory, kDestination, destination);
  constexpr std::uint32_t kWrongDestination = kDestination + 0x100U;
  install_bytes(*fixture.memory, kWrongDestination,
                std::vector<std::uint8_t>(0x40U, 0xccU));
  program_command15(fixture, kSource, kWrongDestination);
  const auto before = fixture.memory->cosim_checkpoint();
  pcpu::MemoryFault fault;
  require(!fixture.memory->store(fixture.main, kKirk + 0x0cU, 1U, 4U, fault),
          "captured command 15 accepted a mismatched destination register");
  require(fault.kind == pcpu::MemoryFaultKind::BusError &&
              fault.message == "KIRK command 15 captured profile register mismatch" &&
              before == fixture.memory->cosim_checkpoint(),
          "captured command 15 register mismatch mutated state");
}

void captured_command15_in_place_alias_uses_start_snapshot() {
  auto custom = config();
  custom.command15_captured_profile =
      command15_captured_profile(kSource, kSource);
  Fixture fixture(std::move(custom));
  const auto input = command15_input();
  const auto output = command15_output();
  install_bytes(*fixture.memory, kSource, input);

  program_command15(fixture, kSource, kSource);
  write_reg(*fixture.memory, fixture.main, 0x0cU, 1U);
  auto mutated = input;
  mutated[0] ^= 0xffU;
  install_bytes(*fixture.memory, kSource, mutated);
  require(read_bytes(*fixture.memory, kSource,
                     static_cast<std::uint32_t>(mutated.size())) == mutated,
          "failed to mutate in-place command 15 source after start");
  run_until_event(fixture);
  require(read_bytes(*fixture.memory, kSource,
                     static_cast<std::uint32_t>(output.size())) == output,
          "in-place captured command 15 did not use its start-time source snapshot");
  const auto report = fixture.kirk->last_completed_transaction();
  require(report.has_value() && report->command == 15U &&
              report->source == kSource && report->destination == kSource,
          "in-place captured command 15 report lost aliased source/destination");
}

void busy_and_unknown_transactions_reject_without_mutation() {
  Fixture fixture;
  install_input(*fixture.memory);
  start_command8(fixture);
  const auto before = fixture.memory->cosim_checkpoint();
  require(!try_write_reg(*fixture.memory, fixture.main, 0x10U, 8U),
          "busy command register write accepted");
  require(!try_write_reg(*fixture.memory, fixture.main, 0x20U, 1U),
          "unknown KIRK register write accepted");
  std::uint32_t value = 0x77777777U;
  pcpu::MemoryFault fault;
  require(!fixture.memory->load(fixture.main, kKirk + 0x20U, 4U, value, fault) &&
              value == 0x77777777U,
          "unknown KIRK register read mutated read output");
  const auto after = fixture.memory->cosim_checkpoint();
  require(before == after, "rejected busy/unknown access mutated device state");
}

void invalid_dma_register_writes_reject_without_mutation() {
  Fixture fixture;
  install_input(*fixture.memory);
  write_reg(*fixture.memory, fixture.main, 0x10U, 8U);
  const auto before_source = fixture.memory->cosim_checkpoint();
  require(!try_write_reg(*fixture.memory, fixture.main, 0x2cU, 0x04000000U),
          "non-RAM source register write accepted");
  require(before_source == fixture.memory->cosim_checkpoint(),
          "rejected source register write mutated checkpoint");
  write_reg(*fixture.memory, fixture.main, 0x2cU, kSource);
  write_reg(*fixture.memory, fixture.main, 0x30U, 0x09ffff80U);
  const auto before_destination_start = fixture.memory->cosim_checkpoint();
  require(!try_write_reg(*fixture.memory, fixture.main, 0x0cU, 1U),
          "overflowing command 8 destination range accepted at start");
  require(before_destination_start == fixture.memory->cosim_checkpoint(),
          "rejected command 8 destination start mutated checkpoint");
}

void command11_config_is_optional_but_strict_when_present() {
  pcpu::CooperativeScheduler scheduler;
  pdev::KirkDevice default_device(config(), scheduler);
  static_cast<void>(default_device);

  auto zero_latency = config();
  zero_latency.command11_latency_cycles = 0U;
  zero_latency.command11_timing_evidence = "zero latency fixture";
  bool rejected = false;
  try {
    pdev::KirkDevice device(zero_latency, scheduler);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "zero command 11 latency accepted");

  auto missing_evidence = config();
  missing_evidence.command11_latency_cycles = 1U;
  rejected = false;
  try {
    pdev::KirkDevice device(missing_evidence, scheduler);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "missing command 11 timing evidence accepted");

  auto evidence_without_latency = config();
  evidence_without_latency.command11_timing_evidence = "orphan evidence";
  rejected = false;
  try {
    pdev::KirkDevice device(evidence_without_latency, scheduler);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "command 11 evidence without latency accepted");
}

void command17_config_is_optional_but_strict_when_present() {
  pcpu::CooperativeScheduler scheduler;
  pdev::KirkDevice default_device(config(), scheduler);
  static_cast<void>(default_device);

  auto zero_latency = config();
  zero_latency.command17_latency_cycles = 0U;
  zero_latency.command17_timing_evidence = "zero latency fixture";
  bool rejected = false;
  try {
    pdev::KirkDevice device(zero_latency, scheduler);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "zero command 17 latency accepted");

  auto missing_evidence = config();
  missing_evidence.command17_latency_cycles = 1U;
  rejected = false;
  try {
    pdev::KirkDevice device(missing_evidence, scheduler);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "missing command 17 timing evidence accepted");

  auto evidence_without_latency = config();
  evidence_without_latency.command17_timing_evidence = "orphan evidence";
  rejected = false;
  try {
    pdev::KirkDevice device(evidence_without_latency, scheduler);
  } catch (const std::invalid_argument&) {
    rejected = true;
  }
  require(rejected, "command 17 evidence without latency accepted");
}

void command17_null_destination_profile_requires_dependencies() {
  const auto rejects = [](pdev::KirkDeviceConfig candidate) {
    pcpu::CooperativeScheduler scheduler;
    try {
      pdev::KirkDevice device(std::move(candidate), scheduler);
    } catch (const std::invalid_argument&) {
      return true;
    }
    return false;
  };

  auto missing_profile_identity = command17_null_destination_config();
  missing_profile_identity.command17_null_destination_profile->profile_identity
      .clear();
  require(rejects(std::move(missing_profile_identity)),
          "command 17 null-destination profile accepted empty profile identity");

  auto missing_evidence_identity = command17_null_destination_config();
  missing_evidence_identity.command17_null_destination_profile->evidence_identity
      .clear();
  require(rejects(std::move(missing_evidence_identity)),
          "command 17 null-destination profile accepted empty evidence identity");

  auto missing_async = command17_null_destination_config();
  missing_async.async_interface.reset();
  require(rejects(std::move(missing_async)),
          "command 17 null-destination profile accepted without async interface");

  auto missing_latency = command17_null_destination_config();
  missing_latency.command17_latency_cycles.reset();
  missing_latency.command17_timing_evidence.clear();
  require(rejects(std::move(missing_latency)),
          "command 17 null-destination profile accepted without latency evidence");

  auto control_config = command17_null_destination_config();
  control_config.command17_null_destination_profile.reset();
  Fixture control(std::move(control_config));
  Fixture enabled(command17_null_destination_config());
  const auto control_checkpoint = control.kirk->checkpoint();
  const auto enabled_checkpoint = enabled.kirk->checkpoint();
  require(enabled_checkpoint.size() > control_checkpoint.size() &&
              std::equal(control_checkpoint.begin(), control_checkpoint.end(),
                         enabled_checkpoint.begin()),
          "command 17 null-destination checkpoint suffix was not opt-in tagged");

  auto alternate_config = command17_null_destination_config();
  alternate_config.command17_null_destination_profile->profile_identity +=
      "-alternate";
  Fixture alternate(std::move(alternate_config));
  require(enabled.kirk->checkpoint() != alternate.kirk->checkpoint(),
          "command 17 null-destination profile identity was omitted from checkpoint");
  auto alternate_evidence_config = command17_null_destination_config();
  alternate_evidence_config.command17_null_destination_profile->evidence_identity +=
      "-alternate";
  Fixture alternate_evidence(std::move(alternate_evidence_config));
  require(enabled.kirk->checkpoint() != alternate_evidence.kirk->checkpoint(),
          "command 17 null-destination evidence identity was omitted from checkpoint");
}

void command17_null_destination_is_opt_in_and_command_specific() {
  Fixture without_command(command17_null_destination_config());
  // A real caller has already fetched instructions. Establish runtime access
  // before comparing the full memory checkpoint: MachineMemory records its
  // first CPU access even when that access is rejected. This status read does
  // not program a command or destination and leaves the idle device unchanged.
  require(read_reg(*without_command.memory, without_command.main, 0x1cU) == 0U &&
              !without_command.kirk->diagnostic_state().command_valid,
          "command-specific rejection fixture did not start idle/unprogrammed");
  const auto before_without_command = without_command.memory->cosim_checkpoint();
  require(!try_write_reg(*without_command.memory, without_command.main, 0x30U, 0U) &&
              before_without_command == without_command.memory->cosim_checkpoint() &&
              !without_command.kirk->diagnostic_state().destination_valid,
          "command 17 destination zero was accepted before programming a command");

  Fixture without_profile(8U, false, true);
  write_reg(*without_profile.memory, without_profile.main, 0x10U, 17U);
  write_reg(*without_profile.memory, without_profile.main, 0x2cU, kSource);
  const auto before_without_profile = without_profile.memory->cosim_checkpoint();
  require(!try_write_reg(*without_profile.memory, without_profile.main, 0x30U, 0U),
          "command 17 destination zero was accepted without the opt-in profile");
  require(before_without_profile == without_profile.memory->cosim_checkpoint() &&
              !without_profile.kirk->diagnostic_state().destination_valid,
          "missing command 17 null-destination profile mutated destination state");

  Fixture other_command(command17_null_destination_config());
  write_reg(*other_command.memory, other_command.main, 0x10U, 8U);
  write_reg(*other_command.memory, other_command.main, 0x2cU, kSource);
  const auto before_other_command = other_command.memory->cosim_checkpoint();
  require(!try_write_reg(*other_command.memory, other_command.main, 0x30U, 0U),
          "command 8 accepted command 17's null destination exception");
  require(before_other_command == other_command.memory->cosim_checkpoint() &&
              !other_command.kirk->diagnostic_state().destination_valid,
          "other-command null destination rejection mutated state");
}

void command17_null_destination_succeeds_without_output() {
  Fixture fixture(command17_null_destination_config());
  const auto input = command17_input();
  const std::vector<std::uint8_t> destination_seed(20U, 0xa5U);
  install_bytes(*fixture.memory, kSource, input);
  install_bytes(*fixture.memory, kDestination, destination_seed);
  write_reg(*fixture.memory, fixture.main, 0x10U, 17U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, kSource);
  require(try_write_reg(*fixture.memory, fixture.main, 0x30U, 0U),
          "qualified command 17 null destination was rejected");
  const auto programmed = fixture.kirk->diagnostic_state();
  require(programmed.destination_valid && programmed.programmed_destination == 0U,
          "qualified command 17 null destination was not recorded");

  write_reg(*fixture.memory, fixture.main, 0x0cU, 1U);
  require_pending_diagnostic(fixture, kSource, 0U, 17U);
  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, 0x14U) == 0U &&
              read_bytes(*fixture.memory, kSource,
                         static_cast<std::uint32_t>(input.size())) == input &&
              read_bytes(*fixture.memory, kDestination, 20U) == destination_seed,
          "command 17 null destination changed result, source, or unrelated output bytes");
  const auto report = fixture.kirk->last_completed_transaction();
  require(report.has_value() && report->command == 17U && report->result == 0U &&
              report->destination == 0U && report->output_size == 0U,
          "command 17 null destination report did not preserve no-output fields");
  ack_completed(fixture);
}

void command17_null_destination_requires_idle_unarmed_interface() {
  Fixture busy(command17_null_destination_config());
  install_bytes(*busy.memory, kSource, command17_input());
  write_reg(*busy.memory, busy.main, 0x10U, 17U);
  write_reg(*busy.memory, busy.main, 0x2cU, kSource);
  write_reg(*busy.memory, busy.main, 0x30U, 0U);
  write_reg(*busy.memory, busy.main, 0x0cU, 1U);
  const auto before_busy = busy.memory->cosim_checkpoint();
  require(!try_write_reg(*busy.memory, busy.main, 0x30U, 0U) &&
              before_busy == busy.memory->cosim_checkpoint(),
          "busy command 17 accepted or mutated a null destination write");

  Fixture armed(command17_null_destination_config());
  write_reg(*armed.memory, armed.main, 0x10U, 17U);
  write_reg(*armed.memory, armed.main, 0x2cU, kSource);
  write_reg(*armed.memory, armed.main, 0x20U, 0x33U);
  const auto before_armed = armed.memory->cosim_checkpoint();
  require(!try_write_reg(*armed.memory, armed.main, 0x30U, 0U) &&
              before_armed == armed.memory->cosim_checkpoint() &&
              armed.kirk->diagnostic_state().async_stage == pdev::KirkAsyncStage::Armed,
          "armed command 17 accepted or mutated a null destination write");

  Fixture acknowledged(command17_null_destination_config());
  install_input(*acknowledged.memory);
  write_reg(*acknowledged.memory, acknowledged.main, 0x10U, 8U);
  write_reg(*acknowledged.memory, acknowledged.main, 0x2cU, kSource);
  write_reg(*acknowledged.memory, acknowledged.main, 0x30U, kDestination);
  write_reg(*acknowledged.memory, acknowledged.main, 0x20U, 0x33U);
  write_reg(*acknowledged.memory, acknowledged.main, 0x0cU, 1U);
  run_until_event(acknowledged);
  ack_completed(acknowledged);
  write_reg(*acknowledged.memory, acknowledged.main, 0x10U, 17U);
  write_reg(*acknowledged.memory, acknowledged.main, 0x2cU, kSource);
  const auto before_ack = acknowledged.memory->cosim_checkpoint();
  require(!try_write_reg(*acknowledged.memory, acknowledged.main, 0x30U, 0U) &&
              before_ack == acknowledged.memory->cosim_checkpoint() &&
              acknowledged.kirk->diagnostic_state().async_stage ==
                  pdev::KirkAsyncStage::Acknowledged,
          "acknowledged command interface accepted or mutated a null destination write");
}

void command17_null_destination_does_not_change_other_command_dma() {
  Fixture command8(command17_null_destination_config());
  install_input(*command8.memory);
  write_reg(*command8.memory, command8.main, 0x10U, 17U);
  write_reg(*command8.memory, command8.main, 0x2cU, kSource);
  write_reg(*command8.memory, command8.main, 0x30U, 0U);
  write_reg(*command8.memory, command8.main, 0x10U, 8U);
  write_reg(*command8.memory, command8.main, 0x2cU, kSource);
  const auto before_command8 = command8.memory->cosim_checkpoint();
  pcpu::MemoryFault command8_fault;
  const bool command8_started = command8.memory->store(
      command8.main, kKirk + 0x0cU, 1U, 4U, command8_fault);
  require(!command8_started &&
              command8_fault.message ==
                  "device DMA span is outside admitted physical RAM or post-IPL data" &&
              before_command8 == command8.memory->cosim_checkpoint(),
          "command 8 did not reach retained-null-destination DMA rejection cleanly");

  Fixture command11(command17_null_destination_config(true));
  const auto input = command11_input(0x14cU);
  install_bytes(*command11.memory, kSource, input);
  write_reg(*command11.memory, command11.main, 0x10U, 17U);
  write_reg(*command11.memory, command11.main, 0x2cU, kSource);
  write_reg(*command11.memory, command11.main, 0x30U, 0U);
  write_reg(*command11.memory, command11.main, 0x10U, 11U);
  write_reg(*command11.memory, command11.main, 0x2cU, kSource);
  const auto before_command11 = command11.memory->cosim_checkpoint();
  pcpu::MemoryFault command11_fault;
  const bool command11_started = command11.memory->store(
      command11.main, kKirk + 0x0cU, 1U, 4U, command11_fault);
  require(!command11_started &&
              command11_fault.message ==
                  "device DMA span is outside admitted physical RAM or post-IPL data" &&
              before_command11 == command11.memory->cosim_checkpoint(),
          "command 11 did not reach retained-null-destination DMA rejection cleanly");
}

void command11_requires_explicit_runtime_profile() {
  Fixture fixture;
  install_bytes(*fixture.memory, kSource, command11_input(0x14cU));
  install_bytes(*fixture.memory, kDestination, std::vector<std::uint8_t>(20U, 0xeeU));
  program_command11(fixture);
  const auto before = fixture.memory->cosim_checkpoint();
  require(!try_write_reg(*fixture.memory, fixture.main, 0x0cU, 1U),
          "command 11 start without explicit latency/evidence accepted");
  require(before == fixture.memory->cosim_checkpoint(),
          "command 11 missing-profile rejection mutated checkpoint");
  require(read_bytes(*fixture.memory, kDestination, 20U) ==
              std::vector<std::uint8_t>(20U, 0xeeU),
          "command 11 missing-profile rejection wrote output");
}

void command11_hashes_physical_body_and_reports_transaction() {
  Fixture fixture(6U, true);
  const auto input = command11_input(0x14cU);
  install_bytes(*fixture.memory, kSource, input);
  install_bytes(*fixture.memory, kDestination, std::vector<std::uint8_t>(20U, 0xccU));
  start_command11_at(fixture, kSource, kDestination);
  require_pending_diagnostic(fixture, kSource, kDestination, 11U);
  require(read_bytes(*fixture.memory, kDestination, 20U) ==
              std::vector<std::uint8_t>(20U, 0xccU),
          "command 11 wrote output before deadline");
  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, 0x1cU) == 1U,
          "command 11 completion phase not published");
  require(read_reg(*fixture.memory, fixture.main, 0x14U) == 0U,
          "command 11 success result not published");
  require(read_bytes(*fixture.memory, kDestination, 20U) == command11_digest_14c(),
          "command 11 SHA-1 digest mismatch");
  require(read_bytes(*fixture.memory, kSource, static_cast<std::uint32_t>(input.size())) ==
              input,
          "command 11 mutated source input");
  require(!fixture.kirk->last_completed_command8().has_value(),
          "command 11 appeared through command 8 compatibility report");
  const auto report = fixture.kirk->last_completed_transaction();
  require(report.has_value() && report->command == 11U && report->result == 0U &&
              report->source == kSource && report->destination == kDestination &&
              report->input_size == input.size() && report->output_size == 20U &&
              report->output_sha256 ==
                  "8665be319a22cb9042fafa2c2d382ff1b8a6f4b058e896780181364e7234b48f",
          "command 11 generic report missing fields");
  ack_completed(fixture);
}

void zero_size_command11_completes_with_result_and_no_output_write() {
  Fixture fixture(7U, true);
  const std::vector<std::uint8_t> input{0U, 0U, 0U, 0U};
  const std::vector<std::uint8_t> seed(20U, 0xabU);
  install_bytes(*fixture.memory, kSource, input);
  install_bytes(*fixture.memory, kDestination, seed);
  start_command11_at(fixture, kSource, kDestination);
  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, 0x1cU) == 1U,
          "zero-size command 11 completion phase not published");
  require(read_reg(*fixture.memory, fixture.main, 0x14U) == 0x10U,
          "zero-size command 11 did not publish KIRK_DATA_SIZE_ZERO");
  require(read_bytes(*fixture.memory, kDestination, 20U) == seed,
          "zero-size command 11 wrote output bytes");
  const auto report = fixture.kirk->last_completed_transaction();
  require(report.has_value() && report->command == 11U &&
              report->result == 0x10U && report->input_size == 4U &&
              report->output_size == 0U &&
              report->output_sha256 ==
                  "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
          "zero-size command 11 generic report missing fields");
  ack_completed(fixture);
}

void command11_bounds_reject_without_event_or_output_mutation() {
  Fixture source_overflow(5U, true);
  write_reg(*source_overflow.memory, source_overflow.main, 0x10U, 11U);
  write_reg(*source_overflow.memory, source_overflow.main, 0x2cU, 0x09fffffdU);
  write_reg(*source_overflow.memory, source_overflow.main, 0x30U, kDestination);
  const auto before_source = source_overflow.memory->cosim_checkpoint();
  require(!try_write_reg(*source_overflow.memory, source_overflow.main, 0x0cU, 1U),
          "command 11 accepted source header crossing RAM end");
  require(before_source == source_overflow.memory->cosim_checkpoint(),
          "command 11 source-bound rejection mutated checkpoint");

  Fixture destination_overflow(5U, true);
  install_bytes(*destination_overflow.memory, kSource, command11_input(1U));
  write_reg(*destination_overflow.memory, destination_overflow.main, 0x10U, 11U);
  write_reg(*destination_overflow.memory, destination_overflow.main, 0x2cU, kSource);
  write_reg(*destination_overflow.memory, destination_overflow.main, 0x30U,
            0x09fffff0U);
  const auto before_destination = destination_overflow.memory->cosim_checkpoint();
  require(!try_write_reg(*destination_overflow.memory, destination_overflow.main,
                         0x0cU, 1U),
          "command 11 accepted destination digest crossing RAM end");
  require(before_destination == destination_overflow.memory->cosim_checkpoint(),
          "command 11 destination-bound rejection mutated checkpoint");
}

void in_place_command11_uses_start_snapshot() {
  constexpr std::uint32_t kInPlace = 0x08016000U;
  Fixture fixture(5U, true);
  const auto input = command11_input(0x14cU);
  install_bytes(*fixture.memory, kInPlace, input);
  start_command11_at(fixture, kInPlace, kInPlace);
  require_pending_diagnostic(fixture, kInPlace, kInPlace, 11U);
  require(read_bytes(*fixture.memory, kInPlace, static_cast<std::uint32_t>(input.size())) ==
              input,
          "in-place command 11 mutated source before deadline");

  auto mutated = input;
  mutated[4U] ^= 0xffU;
  install_bytes(*fixture.memory, kInPlace, mutated);
  run_until_event(fixture);
  const auto final_bytes = read_bytes(*fixture.memory, kInPlace,
                                      static_cast<std::uint32_t>(input.size()));
  const auto expected_digest = command11_digest_14c();
  require(std::equal(final_bytes.begin(), final_bytes.begin() + 20,
                     expected_digest.begin(), expected_digest.end()),
          "in-place command 11 did not write digest from start snapshot");
  require(std::equal(final_bytes.begin() + 20, final_bytes.end(),
                     mutated.begin() + 20, mutated.end()),
          "in-place command 11 overwrote bytes beyond digest output");
}

void command11_dma_uses_physical_backing_without_cache_flush() {
  Fixture fixture(5U, true);
  install_bytes(*fixture.memory, kSource, command11_input(0x14cU));
  install_bytes(*fixture.memory, kDestination, std::vector<std::uint8_t>(20U, 0x11U));
  pcpu::MemoryFault fault;
  require(fixture.memory->store(fixture.main, kSource + 4U, 0xffffffffU, 4U, fault),
          "cached dirty command 11 source store rejected");
  std::uint32_t stale_destination = 0U;
  require(fixture.memory->load(fixture.main, kDestination, 4U, stale_destination, fault) &&
              stale_destination == 0x11111111U,
          "failed to populate stale command 11 destination cache line");
  start_command11_at(fixture, kSource, kDestination);
  run_until_event(fixture);
  require(device_word(*fixture.memory, kDestination) == 0xc061e5a6U,
          "command 11 did not read original physical source backing");
  std::uint32_t cached_destination = 0U;
  require(fixture.memory->load(fixture.main, kDestination, 4U, cached_destination, fault) &&
              cached_destination == 0x11111111U,
          "command 11 completion implicitly invalidated cached destination line");
}

void command11_in_place_bfc_output_and_cpu_visibility() {
  Fixture fixture(6U, true, false, true);
  const auto input = command11_input(0x14cU);
  install_bytes(*fixture.memory, kBfcSource, input);
  start_command11_at(fixture, kBfcSource, kBfcSource);
  require_pending_diagnostic(fixture, kBfcSource, kBfcSource, 11U);
  require(read_bytes(*fixture.memory, kBfcSource, static_cast<std::uint32_t>(input.size())) ==
              input,
          "BFC in-place command 11 mutated source before deadline");
  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, 0x14U) == 0U,
          "BFC command 11 did not publish success");
  const auto expected_digest = command11_digest_14c();
  const auto final_bytes = read_bytes(*fixture.memory, kBfcSource,
                                      static_cast<std::uint32_t>(input.size()));
  require(std::equal(final_bytes.begin(), final_bytes.begin() + 20,
                     expected_digest.begin(), expected_digest.end()),
          "BFC command 11 did not write digest output");
  require(std::equal(final_bytes.begin() + 20, final_bytes.end(),
                     input.begin() + 20, input.end()),
          "BFC command 11 overwrote bytes beyond digest output");
  pcpu::MemoryFault fault;
  std::uint32_t cpu_visible = 0U;
  require(fixture.memory->load_u32(fixture.main, 0xbfc00080U, cpu_visible, fault) &&
              cpu_visible == 0xc061e5a6U,
          "BFC command 11 output was not CPU-visible through uncached K1");
  const auto report = fixture.kirk->last_completed_transaction();
  require(report.has_value() && report->command == 11U &&
              report->source == kBfcSource && report->destination == kBfcSource &&
              report->input_size == input.size() && report->output_size == 20U,
          "BFC command 11 report did not preserve DMA span fields");
  ack_completed(fixture);
}

void command17_source_bfc_cpu_device_visibility() {
  Fixture fixture(8U, false, true, true);
  const auto input = command17_input();
  install_bytes(*fixture.memory, kBfcSource, input);
  pcpu::MemoryFault fault;
  std::uint32_t cpu_visible = 0U;
  require(fixture.memory->load_u32(fixture.main, 0xbfc00080U, cpu_visible, fault) &&
              cpu_visible == 0x2878d936U,
          "BFC command 17 source was not CPU-visible before DMA");
  start_command17_at(fixture, kBfcSource);
  require_pending_diagnostic(fixture, kBfcSource, 0U, 17U);
  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, 0x14U) == 0U,
          "BFC command 17 did not publish success");
  require(fixture.memory->load_u32(fixture.main, 0xbfc00080U, cpu_visible, fault) &&
              cpu_visible == 0x2878d936U,
          "BFC command 17 mutated or hid source bytes");
  const auto report = fixture.kirk->last_completed_transaction();
  require(report.has_value() && report->command == 17U &&
              report->source == kBfcSource && report->destination == 0U &&
              report->input_size == input.size() && report->output_size == 0U &&
              report->public_key_sha256 ==
                  "a75e0288b16d05c6eec54aa548da4d62ce242c0915df74682b78acd21a2eab1a",
          "BFC command 17 report did not preserve source or public key fields");
  ack_completed(fixture);
}

void kirk_bfc_crossings_reject_without_effects() {
  Fixture source_crossing(6U, true, false, true);
  const std::vector<std::uint8_t> crossing_header{4U, 0U, 0U, 0U};
  install_bytes(*source_crossing.memory, 0x1fc003fcU, crossing_header);
  program_command11(source_crossing, 0x1fc003fcU, kBfcDestination);
  const auto before_source = source_crossing.memory->cosim_checkpoint();
  require(!try_write_reg(*source_crossing.memory, source_crossing.main, 0x0cU, 1U),
          "BFC command 11 source span crossing was accepted");
  require(before_source == source_crossing.memory->cosim_checkpoint(),
          "BFC source crossing rejection mutated checkpoint");

  Fixture destination_crossing(6U, true, false, true);
  install_bytes(*destination_crossing.memory, kBfcSource, command11_input(0x14cU));
  program_command11(destination_crossing, kBfcSource, 0x1fc003f0U);
  const auto before_destination = destination_crossing.memory->cosim_checkpoint();
  require(!try_write_reg(*destination_crossing.memory, destination_crossing.main,
                         0x0cU, 1U),
          "BFC command 11 destination span crossing was accepted");
  require(before_destination == destination_crossing.memory->cosim_checkpoint(),
          "BFC destination crossing rejection mutated checkpoint");

  Fixture command17_crossing(8U, false, true, true);
  write_reg(*command17_crossing.memory, command17_crossing.main, 0x10U, 17U);
  write_reg(*command17_crossing.memory, command17_crossing.main, 0x2cU, 0x1fc003fdU);
  const auto before_cmd17 = command17_crossing.memory->cosim_checkpoint();
  require(!try_write_reg(*command17_crossing.memory, command17_crossing.main,
                         0x0cU, 1U),
          "BFC command 17 source span crossing was accepted");
  require(before_cmd17 == command17_crossing.memory->cosim_checkpoint(),
          "BFC command 17 crossing rejection mutated checkpoint");
}

void kirk_dma_register_rejects_unconfigured_bfc_and_aliases() {
  Fixture unconfigured(8U, false, true);
  write_reg(*unconfigured.memory, unconfigured.main, 0x10U, 17U);
  const auto before_unconfigured = unconfigured.memory->cosim_checkpoint();
  require(!try_write_reg(*unconfigured.memory, unconfigured.main, 0x2cU, kBfcSource),
          "unconfigured BFC DMA source register write accepted");
  require(before_unconfigured == unconfigured.memory->cosim_checkpoint(),
          "unconfigured BFC source rejection mutated checkpoint");

  Fixture aliases(8U, false, true, true);
  write_reg(*aliases.memory, aliases.main, 0x10U, 17U);
  const auto before_aliases = aliases.memory->cosim_checkpoint();
  require(!try_write_reg(*aliases.memory, aliases.main, 0x2cU, 0xbfc00080U) &&
              !try_write_reg(*aliases.memory, aliases.main, 0x2cU, 0x9fc00080U) &&
              !try_write_reg(*aliases.memory, aliases.main, 0x2cU, 0x88010000U) &&
              !try_write_reg(*aliases.memory, aliases.main, 0x30U, 0xbfc00200U),
          "KIRK DMA register accepted CPU aliases instead of physical spans");
  require(before_aliases == aliases.memory->cosim_checkpoint(),
          "KIRK DMA alias rejection mutated checkpoint");
}

void command17_requires_explicit_runtime_profile() {
  Fixture fixture;
  install_bytes(*fixture.memory, kSource, command17_input());
  program_command17(fixture);
  const auto before = fixture.memory->cosim_checkpoint();
  require(!try_write_reg(*fixture.memory, fixture.main, 0x0cU, 1U),
          "command 17 start without explicit latency/evidence accepted");
  require(before == fixture.memory->cosim_checkpoint(),
          "command 17 missing-profile rejection mutated checkpoint");
}

void command17_success_reports_without_destination_or_output() {
  Fixture fixture(8U, false, true);
  const auto input = command17_input();
  const std::vector<std::uint8_t> destination_seed(20U, 0xccU);
  install_bytes(*fixture.memory, kSource, input);
  install_bytes(*fixture.memory, kDestination, destination_seed);
  start_command17_at(fixture);
  require_pending_diagnostic(fixture, kSource, 0U, 17U);
  require(read_bytes(*fixture.memory, kSource, static_cast<std::uint32_t>(input.size())) ==
              input,
          "command 17 mutated source before deadline");
  require(read_bytes(*fixture.memory, kDestination, 20U) == destination_seed,
          "command 17 wrote output before deadline");
  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, 0x1cU) == 1U,
          "command 17 completion phase not published");
  require(read_reg(*fixture.memory, fixture.main, 0x14U) == 0U,
          "command 17 success result not published");
  require(read_bytes(*fixture.memory, kSource, static_cast<std::uint32_t>(input.size())) ==
              input,
          "command 17 mutated source input");
  require(read_bytes(*fixture.memory, kDestination, 20U) == destination_seed,
          "command 17 wrote destination output");
  const auto report = fixture.kirk->last_completed_transaction();
  require(report.has_value() && report->command == 17U && report->result == 0U &&
              report->source == kSource && report->destination == 0U &&
              report->input_size == input.size() && report->output_size == 0U &&
              report->input_sha256 ==
                  "71937e6ed55958424e1c2bfd907a08b92bc9dfea739280f7d462700306154d7f" &&
              report->output_sha256 ==
                  "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" &&
              report->curve_parameter_sha256 ==
                  "91b7c05b39032e8592d9fc0ff4bc2fc2dbba1ceeec22961ea0465f240c599d63" &&
              report->public_key_sha256 ==
                  "a75e0288b16d05c6eec54aa548da4d62ce242c0915df74682b78acd21a2eab1a" &&
              report->mesh_identity.empty() && report->mesh_digest.empty(),
          "command 17 report missing source, result, or public-key identity fields");
  ack_completed(fixture);
}

void command17_uses_physical_start_snapshot_without_cache_flush() {
  Fixture fixture(8U, false, true);
  const auto input = command17_input();
  install_bytes(*fixture.memory, kSource, input);
  pcpu::MemoryFault fault;
  require(fixture.memory->store(fixture.main, kSource + 0x28U, 0xffffffffU, 4U, fault),
          "cached dirty command 17 source store rejected");
  start_command17_at(fixture);
  require_pending_diagnostic(fixture, kSource, 0U, 17U);
  auto mutated_physical = input;
  mutated_physical[0x50U] ^= 1U;
  install_bytes(*fixture.memory, kSource, mutated_physical);
  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, 0x14U) == 0U,
          "command 17 did not use physical source snapshot captured at start");
  std::uint32_t cached_digest_word = 0U;
  require(fixture.memory->load(fixture.main, kSource + 0x28U, 4U,
                               cached_digest_word, fault) &&
              cached_digest_word == 0xffffffffU,
          "command 17 implicitly invalidated cached source line");
  ack_completed(fixture);
}

void command17_signature_mismatch_schedules_result5_without_output() {
  Fixture fixture(8U, false, true);
  auto input = command17_input();
  input[0x28U] ^= 1U;
  const std::vector<std::uint8_t> destination_seed(20U, 0x55U);
  install_bytes(*fixture.memory, kSource, input);
  install_bytes(*fixture.memory, kDestination, destination_seed);
  start_command17_at(fixture);
  require_pending_diagnostic(fixture, kSource, 0U, 17U);
  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, 0x14U) == 5U,
          "command 17 mismatch did not publish KIRK data-invalid result");
  require(read_bytes(*fixture.memory, kDestination, 20U) == destination_seed,
          "command 17 mismatch wrote destination output");
  const auto report = fixture.kirk->last_completed_transaction();
  require(report.has_value() && report->command == 17U && report->result == 5U &&
              report->output_size == 0U &&
              report->public_key_sha256 ==
                  "a75e0288b16d05c6eec54aa548da4d62ce242c0915df74682b78acd21a2eab1a",
          "command 17 mismatch report missing KIRK result fields");
  ack_completed(fixture);
}

void command17_unsupported_inputs_reject_before_effect() {
  Fixture off_curve(8U, false, true);
  auto input = command17_input();
  input[0x27U] ^= 1U;
  install_bytes(*off_curve.memory, kSource, input);
  program_command17(off_curve);
  const auto before_off_curve = off_curve.memory->cosim_checkpoint();
  require(!try_write_reg(*off_curve.memory, off_curve.main, 0x0cU, 1U),
          "command 17 off-curve public key accepted");
  require(before_off_curve == off_curve.memory->cosim_checkpoint(),
          "command 17 off-curve rejection mutated checkpoint");

  Fixture zero_r(8U, false, true);
  input = command17_input();
  std::fill(input.begin() + 0x3cU, input.begin() + 0x50U, 0U);
  install_bytes(*zero_r.memory, kSource, input);
  program_command17(zero_r);
  const auto before_zero_r = zero_r.memory->cosim_checkpoint();
  require(!try_write_reg(*zero_r.memory, zero_r.main, 0x0cU, 1U),
          "command 17 zero R accepted");
  require(before_zero_r == zero_r.memory->cosim_checkpoint(),
          "command 17 zero-R rejection mutated checkpoint");

  Fixture source_overflow(8U, false, true);
  write_reg(*source_overflow.memory, source_overflow.main, 0x10U, 17U);
  write_reg(*source_overflow.memory, source_overflow.main, 0x2cU, 0x09fffffdU);
  const auto before_source = source_overflow.memory->cosim_checkpoint();
  require(!try_write_reg(*source_overflow.memory, source_overflow.main, 0x0cU, 1U),
          "command 17 source range crossing RAM end accepted");
  require(before_source == source_overflow.memory->cosim_checkpoint(),
          "command 17 source-bound rejection mutated checkpoint");
}

void command17_busy_and_deadline_reject_without_mutation() {
  Fixture busy(8U, false, true);
  install_bytes(*busy.memory, kSource, command17_input());
  start_command17_at(busy);
  const auto before_busy = busy.memory->cosim_checkpoint();
  require(!try_write_reg(*busy.memory, busy.main, 0x10U, 17U),
          "busy command 17 register write accepted");
  require(before_busy == busy.memory->cosim_checkpoint(),
          "busy command 17 rejection mutated checkpoint");

  Fixture overflow(4U, false, true);
  install_bytes(*overflow.memory, kSource, command17_input());
  program_command17(overflow);
  overflow.main.retired_cycles = std::numeric_limits<std::uint64_t>::max() - 2U;
  const auto before_overflow = overflow.memory->cosim_checkpoint();
  require(!try_write_reg(*overflow.memory, overflow.main, 0x0cU, 1U),
          "overflowing command 17 deadline accepted");
  require(before_overflow == overflow.memory->cosim_checkpoint(),
          "overflowing command 17 deadline mutated checkpoint");
  overflow.main.runnable = false;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto summary = overflow.scheduler.run(overflow.main, overflow.media,
                                              *overflow.memory, interpreter, 1U,
                                              timing);
  require(summary.reason == pcpu::StopReason::NoRunnableCpu && summary.events == 0U,
          "overflowing command 17 deadline queued an event");
}

void command7_bfc_dma_schedules_exact_output_and_reports_static_profile() {
  Fixture fixture(6U, false, false, true, true);
  const auto input = command7_input90();
  const auto expected = command7_output90();
  install_bytes(*fixture.memory, kBfcSource, input);
  install_bytes(*fixture.memory, kBfcDestination,
                std::vector<std::uint8_t>(expected.size(), 0xeeU));

  start_command7_at(fixture, kBfcSource, kBfcDestination);
  require_pending_diagnostic(fixture, kBfcSource, kBfcDestination, 7U);
  const auto pending = fixture.kirk->diagnostic_state();
  require(pending.static_key_profile_identity ==
              "synthetic-kirk-static-keys-v1" &&
              pending.command7_key_sha256 ==
                  "a8faed6abbf35c12a4b26e40f6feb19d736d90045c83b9f9a31f638d323e6811" &&
              pending.command1_key_sha256 ==
                  "a8faed6abbf35c12a4b26e40f6feb19d736d90045c83b9f9a31f638d323e6811",
          "pending command 7 did not expose static key profile hashes");
  require(read_bytes(*fixture.memory, kBfcDestination,
                     static_cast<std::uint32_t>(expected.size())) ==
              std::vector<std::uint8_t>(expected.size(), 0xeeU),
          "command 7 wrote output before deadline");

  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, 0x14U) == 0U,
          "command 7 success did not publish KIRK result 0");
  require(read_bytes(*fixture.memory, kBfcDestination,
                     static_cast<std::uint32_t>(expected.size())) == expected,
          "command 7 BFC output mismatch");
  const auto report = fixture.kirk->last_completed_transaction();
  require(report.has_value() && report->command == 7U && report->result == 0U &&
              report->source == kBfcSource &&
              report->destination == kBfcDestination &&
              report->input_size == input.size() &&
              report->output_size == expected.size() &&
              report->static_key_profile_identity ==
                  "synthetic-kirk-static-keys-v1" &&
              report->static_key_evidence_identity ==
                  "OpenSSL synthetic CMD7/CMD1 key-profile evidence" &&
              report->command7_key_sha256 ==
                  "a8faed6abbf35c12a4b26e40f6feb19d736d90045c83b9f9a31f638d323e6811",
          "command 7 report missing static profile or DMA fields");
  ack_completed(fixture);
}

void command1_main_ram_partial_snapshot_and_cache_staleness() {
  Fixture fixture(5U, false, false, false, true);
  const auto input = command1_input31();
  const auto expected = command1_output31();
  install_bytes(*fixture.memory, kSource, input);

  pcpu::MemoryFault fault;
  std::uint32_t cached_destination = 0U;
  require(fixture.memory->load(fixture.main, kSource, 4U, cached_destination, fault),
          "failed to populate cached command 1 destination line");
  require(fixture.memory->store(fixture.main, kSource + 0x90U, 0xffffffffU, 4U,
                                fault),
          "failed to dirty cached command 1 source line");

  start_command1_at(fixture, kSource, kSource);
  require_pending_diagnostic(fixture, kSource, kSource, 1U);
  require(read_bytes(*fixture.memory, kSource,
                     static_cast<std::uint32_t>(expected.size())) ==
              std::vector<std::uint8_t>(input.begin(),
                                        input.begin() +
                                            static_cast<std::ptrdiff_t>(
                                                expected.size())),
          "command 1 wrote output before deadline");

  auto mutated = input;
  mutated[0x90U] ^= 0x7fU;
  install_bytes(*fixture.memory, kSource, mutated);
  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, 0x14U) == 0U,
          "command 1 success did not publish KIRK result 0");
  const auto final_bytes = read_bytes(*fixture.memory, kSource,
                                      static_cast<std::uint32_t>(input.size()));
  require(std::equal(final_bytes.begin(),
                     final_bytes.begin() +
                         static_cast<std::ptrdiff_t>(expected.size()),
                     expected.begin(), expected.end()),
          "command 1 did not publish exact truncated body output");
  require(std::equal(final_bytes.begin() +
                         static_cast<std::ptrdiff_t>(expected.size()),
                     final_bytes.end(),
                     mutated.begin() + static_cast<std::ptrdiff_t>(expected.size()),
                     mutated.end()),
          "command 1 overwrote bytes beyond exact body size");
  require(device_word(*fixture.memory, kSource) != cached_destination,
          "command 1 physical destination did not change");
  std::uint32_t stale_destination = 0U;
  require(fixture.memory->load(fixture.main, kSource, 4U, stale_destination, fault) &&
              stale_destination == cached_destination,
          "command 1 implicitly invalidated stale cached destination line");
  const auto report = fixture.kirk->last_completed_transaction();
  require(report.has_value() && report->command == 1U && report->result == 0U &&
              report->source == kSource && report->destination == kSource &&
              report->input_size == input.size() &&
              report->output_size == expected.size() &&
              report->static_key_profile_identity ==
                  "synthetic-kirk-static-keys-v1" &&
              report->command1_key_sha256 ==
                  "a8faed6abbf35c12a4b26e40f6feb19d736d90045c83b9f9a31f638d323e6811",
          "command 1 report missing static profile or DMA fields");
  ack_completed(fixture);
}

void command7_kirk_error_results_schedule_without_output() {
  Fixture invalid_mode(4U, false, false, true, true);
  auto input = command7_input90();
  write_le32(input, 0U, 4U);
  install_bytes(*invalid_mode.memory, kBfcSource, input);
  install_bytes(*invalid_mode.memory, kBfcDestination,
                std::vector<std::uint8_t>(0x90U, 0x44U));
  start_command7_at(invalid_mode, kBfcSource, kBfcDestination);
  run_until_event(invalid_mode);
  require(read_reg(*invalid_mode.memory, invalid_mode.main, 0x14U) == 2U,
          "command 7 invalid mode did not publish result 2");
  require(read_bytes(*invalid_mode.memory, kBfcDestination, 0x90U) ==
              std::vector<std::uint8_t>(0x90U, 0x44U),
          "command 7 invalid mode wrote output");

  Fixture zero_body(4U, false, false, true, true);
  input = command7_input90();
  write_le32(input, 0x10U, 0U);
  install_bytes(*zero_body.memory, kBfcSource, input);
  install_bytes(*zero_body.memory, kBfcDestination,
                std::vector<std::uint8_t>(0x90U, 0x33U));
  start_command7_at(zero_body, kBfcSource, kBfcDestination);
  run_until_event(zero_body);
  require(read_reg(*zero_body.memory, zero_body.main, 0x14U) == 16U,
          "command 7 zero body did not publish result 16");
  require(read_bytes(*zero_body.memory, kBfcDestination, 0x90U) ==
              std::vector<std::uint8_t>(0x90U, 0x33U),
          "command 7 zero body wrote output");
}

void command7_unsupported_inputs_reject_before_event_or_checkpoint_mutation() {
  Fixture fixture(4U, false, false, true, true);
  auto input = command7_input90();
  input[0x0cU] = 0x44U;
  install_bytes(*fixture.memory, kBfcSource, input);
  install_bytes(*fixture.memory, kBfcDestination, std::vector<std::uint8_t>(0x90U, 0x55U));
  program_command7(fixture, kBfcSource, kBfcDestination);
  const auto before = fixture.memory->cosim_checkpoint();
  require(!try_write_reg(*fixture.memory, fixture.main, 0x0cU, 1U),
          "unsupported command 7 seed accepted");
  require(before == fixture.memory->cosim_checkpoint(),
          "unsupported command 7 rejection mutated checkpoint");
  fixture.main.runnable = false;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto summary = fixture.scheduler.run(fixture.main, fixture.media,
                                             *fixture.memory, interpreter, 1U,
                                             timing);
  require(summary.events == 0U, "unsupported command 7 queued an event");
}

void command1_kirk_error_results_schedule_without_output() {
  Fixture invalid_mode(4U, false, false, false, true);
  auto input = command1_input31();
  write_le32(input, 0x60U, 2U);
  install_bytes(*invalid_mode.memory, kSource, input);
  install_bytes(*invalid_mode.memory, kDestination,
                std::vector<std::uint8_t>(0x40U, 0x99U));
  start_command1_at(invalid_mode, kSource, kDestination);
  run_until_event(invalid_mode);
  require(read_reg(*invalid_mode.memory, invalid_mode.main, 0x14U) == 2U,
          "command 1 invalid mode did not publish result 2");
  require(read_bytes(*invalid_mode.memory, kDestination, 0x40U) ==
              std::vector<std::uint8_t>(0x40U, 0x99U),
          "command 1 invalid mode wrote output");

  Fixture zero_body(4U, false, false, false, true);
  input = command1_input31();
  write_le32(input, 0x70U, 0U);
  install_bytes(*zero_body.memory, kSource, input);
  install_bytes(*zero_body.memory, kDestination,
                std::vector<std::uint8_t>(0x40U, 0x88U));
  start_command1_at(zero_body, kSource, kDestination);
  run_until_event(zero_body);
  require(read_reg(*zero_body.memory, zero_body.main, 0x14U) == 16U,
          "command 1 zero body did not publish result 16");
  require(read_bytes(*zero_body.memory, kDestination, 0x40U) ==
              std::vector<std::uint8_t>(0x40U, 0x88U),
          "command 1 zero body wrote output");

  Fixture header_bad(4U, false, false, false, true);
  input = command1_input31();
  input[0x6cU] ^= 0x40U;
  install_bytes(*header_bad.memory, kSource, input);
  install_bytes(*header_bad.memory, kDestination, std::vector<std::uint8_t>(0x40U, 0x77U));
  start_command1_at(header_bad, kSource, kDestination);
  run_until_event(header_bad);
  require(read_reg(*header_bad.memory, header_bad.main, 0x14U) == 3U,
          "command 1 header CMAC mismatch did not publish result 3");
  require(read_bytes(*header_bad.memory, kDestination, 0x40U) ==
              std::vector<std::uint8_t>(0x40U, 0x77U),
          "command 1 header CMAC failure wrote output");

  Fixture body_bad(4U, false, false, false, true);
  input = command1_input31();
  input[0x90U] ^= 0x80U;
  install_bytes(*body_bad.memory, kSource, input);
  install_bytes(*body_bad.memory, kDestination, std::vector<std::uint8_t>(0x40U, 0x66U));
  start_command1_at(body_bad, kSource, kDestination);
  run_until_event(body_bad);
  require(read_reg(*body_bad.memory, body_bad.main, 0x14U) == 4U,
          "command 1 body CMAC mismatch did not publish result 4");
  require(read_bytes(*body_bad.memory, kDestination, 0x40U) ==
              std::vector<std::uint8_t>(0x40U, 0x66U),
          "command 1 body CMAC failure wrote output");
}

void command7_and_command1_require_static_profile_and_latency() {
  Fixture no_profile(4U, false, false, true, false);
  install_bytes(*no_profile.memory, kBfcSource, command7_input90());
  program_command7(no_profile, kBfcSource, kBfcDestination);
  const auto before_no_profile = no_profile.memory->cosim_checkpoint();
  require(!try_write_reg(*no_profile.memory, no_profile.main, 0x0cU, 1U),
          "command 7 accepted missing static key profile");
  require(before_no_profile == no_profile.memory->cosim_checkpoint(),
          "missing static profile rejection mutated checkpoint");

  pcpu::CooperativeScheduler scheduler;
  auto cfg = config();
  cfg.static_keys = static_key_profile();
  auto device = std::make_unique<pdev::KirkDevice>(cfg, scheduler);
  auto& kirk = *device;
  auto memory = std::make_unique<pmem::MachineMemory>(
      psprecomp::machine::MachineProfile::locked_01g_661(0U),
      pmem::CacheProfile{}, std::move(device));
  pcpu::CpuState main{pcpu::CoreId::Main, kCode};
  install_bytes(*memory, kSource, command1_input31());
  write_reg(*memory, main, 0x10U, 1U);
  write_reg(*memory, main, 0x2cU, kSource);
  write_reg(*memory, main, 0x30U, kDestination);
  const auto before_no_latency = memory->cosim_checkpoint();
  require(!try_write_reg(*memory, main, 0x0cU, 1U),
          "command 1 accepted missing static latency");
  require(before_no_latency == memory->cosim_checkpoint(),
          "missing static latency rejection mutated checkpoint");
  require(!kirk.diagnostic_state().pending,
          "missing static latency queued a command");
}

void command1_unsupported_and_overflow_inputs_reject_before_scheduling() {
  Fixture flags(4U, false, false, false, true);
  auto input = command1_input31();
  write_reg(*flags.memory, flags.main, 0x10U, 1U);
  install_bytes(*flags.memory, kSource, input);
  input[0x68U] = 1U;
  install_bytes(*flags.memory, kSource, input);
  write_reg(*flags.memory, flags.main, 0x2cU, kSource);
  write_reg(*flags.memory, flags.main, 0x30U, kDestination);
  const auto before_flags = flags.memory->cosim_checkpoint();
  require(!try_write_reg(*flags.memory, flags.main, 0x0cU, 1U),
          "unsupported command 1 wipe flag accepted");
  require(before_flags == flags.memory->cosim_checkpoint(),
          "unsupported command 1 rejection mutated checkpoint");

  Fixture overflow(4U, false, false, false, true);
  input = command1_input31();
  write_le32(input, 0x70U, 0xfffffff0U);
  write_le32(input, 0x74U, 0xfffffff0U);
  install_bytes(*overflow.memory, kSource, input);
  program_command1(overflow, kSource, kDestination);
  const auto before_overflow = overflow.memory->cosim_checkpoint();
  require(!try_write_reg(*overflow.memory, overflow.main, 0x0cU, 1U),
          "overflow-sized command 1 source accepted");
  require(before_overflow == overflow.memory->cosim_checkpoint(),
          "overflow-sized command 1 rejection mutated checkpoint");
}

void command7_and_command1_range_faults_reject_before_scheduling() {
  Fixture bfc_cross(4U, false, false, true, true);
  auto header = command7_input90();
  header.resize(0x14U);
  const std::uint32_t crossing_bfc = pmem::kPostIplBootDataWindowPhysicalBase +
      pmem::kPostIplBootDataWindowMinimumReachedExtent - 0x14U;
  install_bytes(*bfc_cross.memory, crossing_bfc, header);
  program_command7(bfc_cross, crossing_bfc, kBfcDestination);
  const auto before_bfc = bfc_cross.memory->cosim_checkpoint();
  require(!try_write_reg(*bfc_cross.memory, bfc_cross.main, 0x0cU, 1U),
          "command 7 BFC body crossing accepted");
  require(before_bfc == bfc_cross.memory->cosim_checkpoint(),
          "command 7 BFC range rejection mutated checkpoint");
  bfc_cross.main.runnable = false;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  auto summary = bfc_cross.scheduler.run(bfc_cross.main, bfc_cross.media,
                                         *bfc_cross.memory, interpreter, 1U,
                                         timing);
  require(summary.events == 0U, "command 7 BFC range fault queued an event");

  Fixture dest_cross(4U, false, false, false, true);
  install_bytes(*dest_cross.memory, kSource, command1_input31());
  const std::uint32_t crossing_destination = 0x09fffff0U;
  program_command1(dest_cross, kSource, crossing_destination);
  const auto before_dest = dest_cross.memory->cosim_checkpoint();
  require(!try_write_reg(*dest_cross.memory, dest_cross.main, 0x0cU, 1U),
          "command 1 destination crossing accepted");
  require(before_dest == dest_cross.memory->cosim_checkpoint(),
          "command 1 destination range rejection mutated checkpoint");
  dest_cross.main.runnable = false;
  summary = dest_cross.scheduler.run(dest_cross.main, dest_cross.media,
                                     *dest_cross.memory, interpreter, 1U,
                                     timing);
  require(summary.events == 0U, "command 1 destination range fault queued an event");
}

void static_key_profile_changes_checkpoint_without_serializing_raw_keys() {
  pcpu::CooperativeScheduler left_scheduler;
  auto left_config = config(4U, false, false, true);
  pdev::KirkDevice left(left_config, left_scheduler);
  pcpu::CooperativeScheduler right_scheduler;
  auto right_config = config(4U, false, false, true);
  right_config.static_keys = static_key_profile("synthetic-kirk-static-keys-v2");
  pdev::KirkDevice right(right_config, right_scheduler);
  require(left.checkpoint() != right.checkpoint(),
          "static key profile identity did not affect checkpoint");

  pcpu::CooperativeScheduler mutated_scheduler;
  auto mutated_config = config(4U, false, false, true);
  mutated_config.static_keys->command7_seed43_key[0] ^= 0xffU;
  pdev::KirkDevice mutated(mutated_config, mutated_scheduler);
  require(left.checkpoint() != mutated.checkpoint(),
          "static key bytes did not affect checkpoint digest");
  require(!contains_subsequence(left.checkpoint(),
                                left_config.static_keys->command7_seed43_key) &&
              !contains_subsequence(left.checkpoint(),
                                    left_config.static_keys->command1_keyslot2_key),
          "KIRK checkpoint serialized raw static key bytes");
}

void checkpoint_discriminator_tracks_command15_layout() {
  pcpu::CooperativeScheduler scheduler;
  pdev::KirkDevice device(config(4U, false, false, false, true), scheduler);
  const auto checkpoint = device.checkpoint();
  const std::vector<std::uint8_t> expected{'K', 'I', 'R', 'K',
                                           'D', 'E', 'V', '3'};
  require(checkpoint.size() >= expected.size() &&
              std::equal(expected.begin(), expected.end(), checkpoint.begin()),
          "KIRK checkpoint discriminator did not advance to KIRKDEV3");
}

void binding_is_one_time() {
  pcpu::CooperativeScheduler scheduler;
  auto device = std::make_unique<pdev::KirkDevice>(config(), scheduler);
  auto& kirk = *device;
  auto first = std::make_unique<pmem::MachineMemory>(
      psprecomp::machine::MachineProfile::locked_01g_661(0U), pmem::CacheProfile{},
      std::move(device));
  auto second = std::make_unique<pmem::MachineMemory>(
      psprecomp::machine::MachineProfile::locked_01g_661(0U));
  bool rejected = false;
  try {
    kirk.bind_memory(*second);
  } catch (const std::logic_error&) {
    rejected = true;
  }
  require(rejected, "KIRK device rebind to another MachineMemory accepted");
  static_cast<void>(first);
}

void unbound_event_validation_rejects() {
  pcpu::CooperativeScheduler scheduler;
  pdev::KirkDevice kirk(config(), scheduler);
  const pcpu::ScheduledEvent event{4U, 0U, pcpu::CoreId::Main,
                                   pdev::kKirkCommand8CompleteEventKind, 1U};
  require(!kirk.before_event_delivery(event),
          "unbound KIRK device accepted an event delivery");
}

void wrong_event_rejected_before_removal() {
  Fixture fixture;
  install_input(*fixture.memory);
  fixture.scheduler.schedule(4U, pcpu::CoreId::Main,
                             pdev::kKirkCommand8CompleteEventKind, 0x1234U);
  start_command8(fixture);
  const auto before = fixture.memory->cosim_checkpoint();
  fixture.main.runnable = false;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto rejected = fixture.scheduler.run(fixture.main, fixture.media,
                                              *fixture.memory, interpreter, 1U,
                                              timing, fixture.kirk);
  require(rejected.reason == pcpu::StopReason::BarrierRejected,
          "spoofed event was not rejected");
  require(before == fixture.memory->cosim_checkpoint(),
          "spoofed event mutated or removed pending device state");
  require(read_reg(*fixture.memory, fixture.main, 0x1cU) == 0U,
          "spoofed event completed KIRK");
}

void kirk_hook_rejects_interrupt_admission_and_preserves_pending_interrupt() {
  constexpr std::uint32_t kIe = 1U;
  constexpr std::uint32_t kIp2 = 1U << 10U;
  Fixture fixture;
  fixture.main.pc = 0x08024000U;
  fixture.main.next_pc = fixture.main.pc + 4U;
  fixture.main.cop0.status = kIe | kIp2;
  fixture.main.cop0.cause = kIp2;
  fixture.main.interrupt_control_valid = true;
  fixture.main.interrupt_control_enabled = true;
  const auto before = fixture.main;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto rejected = fixture.scheduler.run(fixture.main, fixture.media,
                                              *fixture.memory, interpreter, 1U,
                                              timing, fixture.kirk);
  require(rejected.reason == pcpu::StopReason::BarrierRejected &&
              rejected.interrupts == 0U && rejected.events == 0U &&
              rejected.instructions == 0U,
          "KIRK hook authorized interrupt admission");
  require(fixture.main.pc == before.pc &&
              fixture.main.next_pc == before.next_pc &&
              fixture.main.cop0.status == before.cop0.status &&
              fixture.main.cop0.cause == before.cop0.cause &&
              fixture.main.pending_exception == before.pending_exception,
          "KIRK hook rejection changed pending interrupt state");
}

void event_scheduled_during_run_requires_hooks_before_delivery() {
  Fixture fixture(1U);
  install_input(*fixture.memory);
  const std::array<std::uint32_t, 8U> code{
      i_word(0x0fU, 0U, 8U, 0xbde0U),
      i_word(0x09U, 0U, 9U, 8U),
      i_word(0x2bU, 8U, 9U, 0x10U),
      i_word(0x0fU, 0U, 10U, kSource >> 16U),
      i_word(0x0dU, 10U, 10U, kSource),
      i_word(0x2bU, 8U, 10U, 0x2cU),
      i_word(0x0fU, 0U, 11U, kDestination >> 16U),
      i_word(0x0dU, 11U, 11U, kDestination),
  };
  pcpu::MemoryFault fault;
  for (std::size_t index = 0U; index < code.size(); ++index) {
    require(fixture.memory->device_write(
                kCode + static_cast<std::uint32_t>(index * 4U), code[index],
                4U, fault),
            "install no-hook event fixture");
  }
  require(fixture.memory->device_write(kCode + 32U,
                                       i_word(0x2bU, 8U, 11U, 0x30U), 4U,
                                       fault) &&
              fixture.memory->device_write(
                  kCode + 36U, i_word(0x09U, 0U, 12U, 1U), 4U, fault) &&
              fixture.memory->device_write(
                  kCode + 40U, i_word(0x2bU, 8U, 12U, 0x0cU), 4U, fault),
          "install no-hook start fixture");

  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto rejected = fixture.scheduler.run(fixture.main, fixture.media,
                                              *fixture.memory, interpreter,
                                              20U, timing);
  require(rejected.reason == pcpu::StopReason::BarrierRejected,
          "event scheduled during a no-hook run was not rejected");
  require(read_reg(*fixture.memory, fixture.main, 0x1cU) == 0U,
          "no-hook rejection completed pending KIRK event");
  fixture.main.runnable = false;
  const auto drained = fixture.scheduler.run(fixture.main, fixture.media,
                                             *fixture.memory, interpreter, 1U,
                                             timing, fixture.kirk);
  require(drained.events == 1U, "pending no-hook event was removed");
}

void deadline_overflow_rejects_without_checkpoint_or_event_mutation() {
  Fixture fixture(4U);
  install_input(*fixture.memory);
  write_reg(*fixture.memory, fixture.main, 0x10U, 8U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, kSource);
  write_reg(*fixture.memory, fixture.main, 0x30U, kDestination);
  fixture.main.retired_cycles = std::numeric_limits<std::uint64_t>::max() - 2U;
  const auto before = fixture.memory->cosim_checkpoint();
  require(!try_write_reg(*fixture.memory, fixture.main, 0x0cU, 1U),
          "overflowing KIRK deadline accepted");
  require(before == fixture.memory->cosim_checkpoint(),
          "overflowing deadline mutated device checkpoint");
  fixture.main.runnable = false;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto summary = fixture.scheduler.run(fixture.main, fixture.media,
                                             *fixture.memory, interpreter, 1U,
                                             timing);
  require(summary.reason == pcpu::StopReason::NoRunnableCpu &&
              summary.events == 0U,
          "overflowing deadline queued an event");
}

void dma_uses_physical_backing_without_cache_coherence_side_effects() {
  Fixture fixture;
  install_input(*fixture.memory, command8_input(), 0x11111111U);
  pcpu::MemoryFault fault;
  require(fixture.memory->store(fixture.main, kSource + 0x14U, 0xffffffffU, 4U, fault),
          "cached dirty source store rejected");
  std::uint32_t stale_destination = 0U;
  require(fixture.memory->load(fixture.main, kDestination, 4U, stale_destination, fault) &&
              stale_destination == 0x11111111U,
          "failed to populate stale destination cache line");
  start_command8(fixture);
  run_until_event(fixture);
  const auto expected = plaintext_fixture();
  const auto expected_word = static_cast<std::uint32_t>(expected[0]) |
      (static_cast<std::uint32_t>(expected[1]) << 8U) |
      (static_cast<std::uint32_t>(expected[2]) << 16U) |
      (static_cast<std::uint32_t>(expected[3]) << 24U);
  require(device_word(*fixture.memory, kDestination) == expected_word,
          "KIRK did not read the original physical input backing");
  std::uint32_t cached_destination = 0U;
  require(fixture.memory->load(fixture.main, kDestination, 4U, cached_destination, fault) &&
              cached_destination == 0x11111111U,
          "KIRK completion implicitly invalidated a cached destination line");
}

void captured_command15_uses_physical_backing_without_cache_flush() {
  Fixture fixture(4U, false, false, false, false, true);
  const auto input = command15_input();
  const auto output = command15_output();
  constexpr std::uint32_t kStaleDestinationWord = 0x11111111U;
  install_bytes(*fixture.memory, kSource, input);
  for (std::uint32_t offset = 0U; offset < 0x40U; offset += 4U) {
    pcpu::MemoryFault seed_fault;
    require(fixture.memory->device_write(kDestination + offset,
                                         kStaleDestinationWord, 4U,
                                         seed_fault),
            "seed command 15 destination backing");
  }

  pcpu::MemoryFault fault;
  require(fixture.memory->store(fixture.main, kSource, 0xffffffffU, 4U, fault),
          "cached dirty command 15 source store rejected");
  std::uint32_t stale_destination = 0U;
  require(fixture.memory->load(fixture.main, kDestination, 4U,
                               stale_destination, fault) &&
              stale_destination == kStaleDestinationWord,
          "failed to populate stale command 15 destination line");

  program_command15(fixture);
  write_reg(*fixture.memory, fixture.main, 0x0cU, 1U);
  run_until_event(fixture);
  require(read_bytes(*fixture.memory, kDestination,
                     static_cast<std::uint32_t>(output.size())) == output,
          "captured command 15 did not read the original physical source backing");
  std::uint32_t cached_destination = 0U;
  require(fixture.memory->load(fixture.main, kDestination, 4U,
                               cached_destination, fault) &&
              cached_destination == kStaleDestinationWord,
          "captured command 15 implicitly invalidated a cached destination line");
}

void in_place_command8_uses_start_snapshot_and_preserves_remainder() {
  constexpr std::uint32_t kInPlace = 0x08014000U;
  Fixture fixture(5U);
  const auto original_input = command8_input();
  install_bytes(*fixture.memory, kInPlace, original_input);
  start_command8_at(fixture, kInPlace, kInPlace);
  require_pending_diagnostic(fixture, kInPlace, kInPlace);
  require(read_bytes(*fixture.memory, kInPlace, 0xe4U) == original_input,
          "in-place command mutated source before deadline");

  auto mutated = command8_input();
  mutated[0x14U] ^= 0xffU;
  install_bytes(*fixture.memory, kInPlace, mutated);
  require(read_bytes(*fixture.memory, kInPlace, 0xe4U) == mutated,
          "failed to mutate in-place source after start");

  run_until_event(fixture);
  const auto final_bytes = read_bytes(*fixture.memory, kInPlace, 0xe4U);
  const auto expected_plaintext = plaintext_fixture();
  require(std::equal(final_bytes.begin(),
                     final_bytes.begin() +
                         static_cast<std::ptrdiff_t>(expected_plaintext.size()),
                     expected_plaintext.begin(), expected_plaintext.end()),
          "in-place command did not write full plaintext output");
  require(std::equal(final_bytes.begin() + 0xd0U, final_bytes.end(),
                     mutated.begin() + 0xd0U, mutated.end()),
          "in-place command overwrote bytes beyond fixed CMD8 output");
  require(read_reg(*fixture.memory, fixture.main, 0x1cU) == 1U,
          "in-place command did not delay completion until event");
  const auto report = fixture.kirk->last_completed_command8();
  require(report.has_value() && report->source == kInPlace &&
              report->destination == kInPlace,
          "in-place transaction report did not preserve source/destination");
}

class StopAtReturn final : public pcpu::InstructionBoundary {
 public:
  bool stop_before(pcpu::CoreId, const pcpu::CpuState& state) noexcept override {
    return state.pc == kReturnPc;
  }
};

void install_guest_poll_program(pmem::MachineMemory& memory) {
  const std::array<std::uint32_t, 19U> code{
      i_word(0x0fU, 0U, 8U, 0xbde0U),
      i_word(0x0fU, 0U, 9U, kSource >> 16U),
      i_word(0x0dU, 9U, 9U, kSource),
      i_word(0x2bU, 8U, 9U, 0x2cU),
      i_word(0x0fU, 0U, 10U, kDestination >> 16U),
      i_word(0x0dU, 10U, 10U, kDestination),
      i_word(0x2bU, 8U, 10U, 0x30U),
      i_word(0x09U, 0U, 11U, 8U),
      i_word(0x2bU, 8U, 11U, 0x10U),
      i_word(0x09U, 0U, 12U, 1U),
      i_word(0x2bU, 8U, 12U, 0x0cU),
      i_word(0x23U, 8U, 13U, 0x1cU),
      i_word(0x04U, 13U, 0U, 0xfffeU),
      0U,
      i_word(0x23U, 8U, 16U, 0x14U),
      i_word(0x23U, 8U, 17U, 0x1cU),
      i_word(0x2bU, 8U, 17U, 0x28U),
      r_word(31U, 0x08U),
      0U,
  };
  pcpu::MemoryFault fault;
  for (std::size_t index = 0U; index < code.size(); ++index) {
    require(memory.device_write(kCode + static_cast<std::uint32_t>(index * 4U),
                                code[index], 4U, fault),
            "install guest poll program");
  }
}

void real_guest_poll_loop_completes_command8() {
  Fixture fixture(3U);
  install_input(*fixture.memory, command8_input(), 0x22222222U);
  install_guest_poll_program(*fixture.memory);
  fixture.main.pc = kCode;
  fixture.main.next_pc = kCode + 4U;
  fixture.main.write_gpr(31U, kReturnPc);
  StopAtReturn boundary;
  pcpu::Interpreter interpreter;
  pcpu::InstructionTiming timing;
  const auto summary = fixture.scheduler.run(fixture.main, fixture.media,
                                             *fixture.memory, interpreter, 100U,
                                             timing, fixture.kirk, &boundary);
  require(summary.reason == pcpu::StopReason::InstructionBoundary,
          "guest poll program did not reach return boundary");
  require(summary.events == 1U, "guest poll program did not receive completion event");
  require(fixture.main.read_gpr(16U) == 0U, "guest observed nonzero KIRK result");
  require(fixture.main.read_gpr(17U) == 1U, "guest did not observe phase1 completion");
  require(read_reg(*fixture.memory, fixture.main, 0x1cU) == 0U,
          "guest ack did not clear phase");
  const auto expected = plaintext_fixture();
  const auto expected_word = static_cast<std::uint32_t>(expected[0]) |
      (static_cast<std::uint32_t>(expected[1]) << 8U) |
      (static_cast<std::uint32_t>(expected[2]) << 16U) |
      (static_cast<std::uint32_t>(expected[3]) << 24U);
  require(device_word(*fixture.memory, kDestination) == expected_word,
          "guest-run KIRK output mismatch");
}

// ---------------------------------------------------------------------------
// memlmd asynchronous KIRK command interface (group A, beads-tud.25.8).
// Register order and values are memlmd.c:2242-2265 (01g async transport) with
// memlmd_02.c:16-26 for the names and hardware.h:88-90 for the status bits.
// ---------------------------------------------------------------------------

constexpr std::uint32_t kRegisterError = 0x08U;
constexpr std::uint32_t kRegisterStart = 0x0cU;
constexpr std::uint32_t kRegisterCommand = 0x10U;
constexpr std::uint32_t kRegisterResult = 0x14U;
constexpr std::uint32_t kRegisterStatus = 0x1cU;
constexpr std::uint32_t kRegisterInitAsync = 0x20U;
constexpr std::uint32_t kRegisterEndAsync = 0x24U;
constexpr std::uint32_t kRegisterCommandEnd = 0x28U;
constexpr std::uint32_t kArmPhase1 = 0x33U;
constexpr std::uint32_t kIntcBank0Enable = 0x1c300008U;
constexpr std::uint32_t kKirkSourceBit = 0x01000000U;
constexpr const char* kMeasuredProfile = "psp-1000-hw-kirk-async-irq-20260912";
constexpr const char* kCommand17NullDestinationProfile =
    "psp-1000-hw-kirk-cmd17-null-destination-20260922";

pdev::KirkDeviceConfig async_config(const bool command11 = false,
                                    const char* const identity = kMeasuredProfile) {
  auto result = config(4U, command11);
  pdev::KirkAsyncInterfaceProfile async;
  async.profile_identity = identity;
  async.evidence_identity =
      "unit fixture standing in for HW-KIRK-ASYNC-IRQ-001; measured start-clears-"
      "status, (status & arm) != 0 interrupt predicate and bitwise acknowledge";
  result.async_interface = std::move(async);
  return result;
}

pdev::KirkDeviceConfig command17_null_destination_config(const bool command11) {
  auto result = async_config(command11);
  result.command17_latency_cycles = 8U;
  result.command17_timing_evidence =
      "test positive command 17 guest-time latency; hardware cycle timing unqualified";
  result.command17_null_destination_profile =
      pdev::KirkCommand17NullDestinationProfile{
          kCommand17NullDestinationProfile,
          "HW-KIRK-CMD17-DESTINATION-20260922 API capture; no-output contract"};
  return result;
}

// A real INTC endpoint in its qualified state, initialized exactly the way
// InterruptMan does it on the canonical path (BC300008 = 0x21c8000f, which
// carries bit 24 inside the variable mask).
struct IntcEndpoint final {
  pmem::BootInterruptController controller{
      pmem::BootInterruptControllerProfile::InterruptManInit01g};
  pcpu::CpuState state{pcpu::CoreId::Main, 0x88000000U};

  IntcEndpoint() {
    state.interrupt_control_valid = true;
    state.interrupt_control_enabled = false;
    pcpu::MemoryFault fault;
    require(controller.write(state, kIntcBank0Enable, 4U, 0x21c8000fU, fault),
            "qualified INTC bank0 enable write was rejected");
    require(controller.enabled_mask(0U) == 0x01c80000U,
            "INTC bank0 enable mask did not carry IRQ 24");
  }
};

std::string rejection_detail(pmem::MachineMemory& memory, pcpu::CpuState& state,
                             const std::uint32_t offset, const bool store,
                             const std::uint32_t value = 0U) {
  pcpu::MemoryFault fault;
  std::uint32_t read_value = 0U;
  const bool accepted =
      store ? memory.store(state, kKirk + offset, value, 4U, fault)
            : memory.load(state, kKirk + offset, 4U, read_value, fault);
  require(!accepted, "expected a rejected KIRK access");
  return fault.message;
}

void program_command8_async(Fixture& fixture,
                            const std::uint32_t arm = kArmPhase1) {
  install_input(*fixture.memory);
  write_reg(*fixture.memory, fixture.main, kRegisterCommand, 8U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, kSource);
  write_reg(*fixture.memory, fixture.main, 0x30U, kDestination);
  write_reg(*fixture.memory, fixture.main, kRegisterInitAsync, arm);
  write_reg(*fixture.memory, fixture.main, kRegisterStart, 1U);
}

void program_command8_polling(Fixture& fixture) {
  install_input(*fixture.memory);
  write_reg(*fixture.memory, fixture.main, kRegisterCommand, 8U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, kSource);
  write_reg(*fixture.memory, fixture.main, 0x30U, kDestination);
  write_reg(*fixture.memory, fixture.main, kRegisterStart, 1U);
}

void async_registers_stay_rejected_without_the_profile() {
  Fixture fixture;
  install_input(*fixture.memory);
  // The firmware reaches 0x20 only after command, source and destination.
  write_reg(*fixture.memory, fixture.main, kRegisterCommand, 8U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, kSource);
  write_reg(*fixture.memory, fixture.main, 0x30U, kDestination);
  for (const auto offset : {kRegisterError, kRegisterInitAsync, kRegisterEndAsync}) {
    const auto initial = fixture.memory->cosim_checkpoint();
    require(rejection_detail(*fixture.memory, fixture.main, offset, true, 0x33U) ==
                "unsupported KIRK MMIO register write",
            "async register write changed its pre-profile rejection message");
    require(fixture.memory->cosim_checkpoint() == initial,
            "rejected async register write mutated a profile-off device");
  }
  const auto before_phase2 = fixture.memory->cosim_checkpoint();
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterStart, true, 2U) ==
              "unsupported KIRK start phase",
          "phase 2 start changed its pre-profile rejection message");
  require(fixture.memory->cosim_checkpoint() == before_phase2,
          "rejected phase 2 start mutated a profile-off device");

  Fixture plain;
  Fixture async(async_config());
  const auto async_checkpoint = async.kirk->checkpoint();
  const auto off_checkpoint = plain.kirk->checkpoint();
  require(async_checkpoint.size() > off_checkpoint.size() &&
              std::equal(off_checkpoint.begin(), off_checkpoint.end(),
                         async_checkpoint.begin()),
          "async profile state is not a pure suffix of the profile-off checkpoint");
}

// HW-KIRK-ASYNC-IRQ-001 h14: every measured row sampled 0x1C == 0 between the
// start write and the completion, and the completion published 0x01 with
// result 0.
void start_clears_the_status_pattern_until_completion() {
  Fixture fixture(async_config());
  IntcEndpoint intc;
  fixture.kirk->bind_interrupt_sink(intc.controller);
  program_command8_async(fixture);
  require(read_reg(*fixture.memory, fixture.main, kRegisterStatus) == 0U,
          "started async command published a status before completion");
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterResult, false) ==
              "KIRK command result is valid only after completed phase1",
          "started async command published a result before completion");
  require(!fixture.kirk->interrupt_line_asserted() &&
              intc.controller.pending_mask(0U) == 0U,
          "started async command asserted IRQ 24 before completion");
  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, kRegisterStatus) == 1U &&
              read_reg(*fixture.memory, fixture.main, kRegisterResult) == 0U,
          "completed async command did not publish status 0x01 and result 0");
}

void measured_async_sequence_asserts_and_clears_intc_bit24() {
  Fixture fixture(async_config());
  IntcEndpoint intc;
  fixture.kirk->bind_interrupt_sink(intc.controller);
  program_command8_async(fixture);
  const auto armed = fixture.kirk->diagnostic_state();
  require(armed.arm_pattern_valid && armed.arm_pattern == kArmPhase1 &&
              armed.async_stage == pdev::KirkAsyncStage::Started,
          "async arm did not reach the started stage");
  run_until_event(fixture);
  require(fixture.kirk->interrupt_line_asserted() &&
              intc.controller.pending_mask(0U) == kKirkSourceBit &&
              intc.controller.masked_pending(0U) == kKirkSourceBit &&
              intc.controller.kirk_delivery_candidate(),
          "completion did not raise INTC bank0 bit 24 with arm 0x33");
  write_reg(*fixture.memory, fixture.main, kRegisterCommandEnd, 1U);
  require(!fixture.kirk->interrupt_line_asserted() &&
              intc.controller.pending_mask(0U) == 0U &&
              read_reg(*fixture.memory, fixture.main, kRegisterStatus) == 0U,
          "acknowledging the status did not clear it and drop the line");
  const auto acked = fixture.kirk->diagnostic_state();
  require(acked.async_stage == pdev::KirkAsyncStage::Acknowledged &&
              acked.arm_pattern_valid && acked.arm_pattern == kArmPhase1,
          "acknowledged async command lost its armed pattern");
  write_reg(*fixture.memory, fixture.main, kRegisterEndAsync, kArmPhase1);
  const auto ended = fixture.kirk->diagnostic_state();
  require(ended.async_stage == pdev::KirkAsyncStage::Idle &&
              !ended.arm_pattern_valid && ended.arm_pattern == 0U &&
              !ended.interrupt_line_asserted,
          "end async processing pattern did not return the interface to idle");
}

// HW-KIRK-ASYNC-IRQ-001 Q1/Q8: the line is (status & arm) != 0. The probe armed
// 0x33 and 0x01 (both assert), 0x00 (does not) and the polled shape with no
// 0x20 write at all (does not). The model admits only the two words the
// firmware writes to 0x20, so the non-overlapping case is exercised with the
// phase-2 arm 2 against the phase-1 status 0x01.
void irq_assertion_follows_status_and_arm_pattern() {
  {
    Fixture fixture(async_config());
    IntcEndpoint intc;
    fixture.kirk->bind_interrupt_sink(intc.controller);
    program_command8_async(fixture, 0x02U);
    run_until_event(fixture);
    require(read_reg(*fixture.memory, fixture.main, kRegisterStatus) == 1U,
            "non-overlapping arm changed the published status");
    require(!fixture.kirk->interrupt_line_asserted() &&
                intc.controller.pending_mask(0U) == 0U,
            "arm 2 asserted IRQ 24 against status 0x01");
    write_reg(*fixture.memory, fixture.main, kRegisterCommandEnd, 1U);
    require(!fixture.kirk->interrupt_line_asserted(),
            "acknowledging a never-asserted line raised it");
  }
  {
    Fixture fixture(async_config());
    IntcEndpoint intc;
    fixture.kirk->bind_interrupt_sink(intc.controller);
    program_command8_polling(fixture);
    run_until_event(fixture);
    require(!fixture.kirk->interrupt_line_asserted() &&
                intc.controller.pending_mask(0U) == 0U,
            "an unarmed polled completion asserted IRQ 24");
    require(read_reg(*fixture.memory, fixture.main, kRegisterStatus) == 1U,
            "unarmed polled completion did not publish its status");
    ack_completed(fixture);
    require(intc.controller.pending_mask(0U) == 0U,
            "polled acknowledgement disturbed the INTC latch");
  }
}

// HW-KIRK-ASYNC-IRQ-001 Q7: 0x28 is a bitwise clear and the line follows the
// same predicate, so a mask that shares no bit with the status is admitted and
// changes nothing.
void bitwise_acknowledge_cases_are_pinned() {
  {
    Fixture fixture(async_config());
    IntcEndpoint intc;
    fixture.kirk->bind_interrupt_sink(intc.controller);
    program_command8_async(fixture);
    run_until_event(fixture);
    write_reg(*fixture.memory, fixture.main, kRegisterCommandEnd, 0x10U);
    require(read_reg(*fixture.memory, fixture.main, kRegisterStatus) == 1U &&
                read_reg(*fixture.memory, fixture.main, kRegisterResult) == 0U &&
                fixture.kirk->interrupt_line_asserted() &&
                intc.controller.pending_mask(0U) == kKirkSourceBit &&
                fixture.kirk->diagnostic_state().async_stage ==
                    pdev::KirkAsyncStage::Completed,
            "acknowledging 0x10 against status 0x01 changed something");
    require(rejection_detail(*fixture.memory, fixture.main, kRegisterCommandEnd,
                             true, 0U) ==
                "KIRK ack requires a nonzero acknowledgement mask",
            "an empty acknowledgement mask was admitted");
    write_reg(*fixture.memory, fixture.main, kRegisterCommandEnd, 0x01U);
    require(read_reg(*fixture.memory, fixture.main, kRegisterStatus) == 0U &&
                !fixture.kirk->interrupt_line_asserted() &&
                intc.controller.pending_mask(0U) == 0U &&
                fixture.kirk->diagnostic_state().async_stage ==
                    pdev::KirkAsyncStage::Acknowledged,
            "acknowledging the status did not clear status, line and stage");
    require(rejection_detail(*fixture.memory, fixture.main, kRegisterCommandEnd,
                             true, 1U) ==
                "KIRK ack requires the completed phase pattern",
            "ack of an already-cleared status was admitted");
  }
  {
    Fixture fixture(async_config());
    IntcEndpoint intc;
    fixture.kirk->bind_interrupt_sink(intc.controller);
    program_command8_async(fixture);
    run_until_event(fixture);
    write_reg(*fixture.memory, fixture.main, kRegisterCommandEnd, 0x33U);
    require(read_reg(*fixture.memory, fixture.main, kRegisterStatus) == 0U &&
                !fixture.kirk->interrupt_line_asserted() &&
                intc.controller.pending_mask(0U) == 0U,
            "the superset mask 0x33 did not clear status, line and pending");
  }
}

void async_order_violations_reject_without_mutation() {
  Fixture fixture(async_config());
  IntcEndpoint intc;
  fixture.kirk->bind_interrupt_sink(intc.controller);
  install_input(*fixture.memory);
  write_reg(*fixture.memory, fixture.main, kRegisterCommand, 8U);
  write_reg(*fixture.memory, fixture.main, 0x2cU, kSource);
  write_reg(*fixture.memory, fixture.main, 0x30U, kDestination);
  auto initial = fixture.memory->cosim_checkpoint();

  require(rejection_detail(*fixture.memory, fixture.main, kRegisterEndAsync, true,
                           kArmPhase1) ==
              "KIRK end async processing pattern requires a completed and "
              "acknowledged asynchronous command",
          "end async pattern was admitted before any arm");
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterInitAsync, true,
                           1U) ==
              "KIRK init async processing pattern admits only the "
              "source-observed 0x33 and 2",
          "init async pattern admitted an unobserved value");
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterStart, true, 2U) ==
              "KIRK phase 2 start requires a completed status with NEEDPHASE2 "
              "(0x10); the model never produces it (hardware capture required)",
          "phase 2 start was admitted without NEEDPHASE2");
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterError, true, 1U) ==
              "KIRK error clear requires a completed command with a nonzero result",
          "error clear was admitted without a failed command");
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterError, true, 2U) ==
              "KIRK incomplete-processing error register admits only the "
              "source-observed value 1",
          "error register admitted a value the firmware never writes");
  require(fixture.memory->cosim_checkpoint() == initial,
          "rejected async ordering writes mutated device state");

  write_reg(*fixture.memory, fixture.main, kRegisterInitAsync, kArmPhase1);
  initial = fixture.memory->cosim_checkpoint();
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterInitAsync, true,
                           kArmPhase1) ==
              "KIRK init async processing pattern requires an idle, unarmed "
              "command interface",
          "init async pattern was admitted twice");
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterEndAsync, true,
                           kArmPhase1) ==
              "KIRK end async processing pattern requires a completed and "
              "acknowledged asynchronous command",
          "end async pattern was admitted before the command started");
  require(fixture.memory->cosim_checkpoint() == initial,
          "rejected re-arm mutated device state");

  write_reg(*fixture.memory, fixture.main, kRegisterStart, 1U);
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterEndAsync, true,
                           kArmPhase1) ==
              "KIRK end async processing pattern while a command is pending",
          "end async pattern was admitted while a command was pending");
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterCommandEnd, true,
                           1U) == "KIRK ack while command is pending",
          "acknowledgement was admitted while a command was pending");
  run_until_event(fixture);
  write_reg(*fixture.memory, fixture.main, kRegisterCommandEnd, 1U);
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterEndAsync, true,
                           2U) ==
              "KIRK end async processing pattern must repeat the armed pattern",
          "end async pattern accepted a word other than the armed one");
  write_reg(*fixture.memory, fixture.main, kRegisterEndAsync, kArmPhase1);
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterEndAsync, true,
                           kArmPhase1) ==
              "KIRK end async processing pattern requires a completed and "
              "acknowledged asynchronous command",
          "end async pattern was admitted twice");
}

void error_clear_admits_only_the_post_failure_write() {
  Fixture fixture(async_config(true));
  IntcEndpoint intc;
  fixture.kirk->bind_interrupt_sink(intc.controller);
  const std::vector<std::uint8_t> input{0U, 0U, 0U, 0U};
  install_bytes(*fixture.memory, kSource, input);
  start_command11_at(fixture, kSource, kDestination);
  run_until_event(fixture);
  require(read_reg(*fixture.memory, fixture.main, kRegisterResult) == 0x10U,
          "zero-size command 11 did not publish a nonzero result");
  write_reg(*fixture.memory, fixture.main, kRegisterCommandEnd, 1U);
  write_reg(*fixture.memory, fixture.main, kRegisterError, 1U);
  const auto state = fixture.kirk->diagnostic_state();
  require(state.error_signal_valid && state.error_signal == 1U,
          "admitted error clear was not recorded");
  require(rejection_detail(*fixture.memory, fixture.main, kRegisterError, false) ==
              "unsupported KIRK MMIO register read",
          "error register readback was admitted");
}

void async_checkpoints_are_deterministic_and_identity_sensitive() {
  Fixture left(async_config());
  Fixture right(async_config());
  IntcEndpoint left_intc;
  IntcEndpoint right_intc;
  left.kirk->bind_interrupt_sink(left_intc.controller);
  right.kirk->bind_interrupt_sink(right_intc.controller);
  program_command8_async(left);
  program_command8_async(right);
  require(left.memory->cosim_checkpoint() == right.memory->cosim_checkpoint(),
          "equivalent armed async checkpoints diverged");
  run_until_event(left);
  run_until_event(right);
  require(left.memory->cosim_checkpoint() == right.memory->cosim_checkpoint(),
          "equivalent completed async checkpoints diverged");
  require(left_intc.controller.checkpoint() == right_intc.controller.checkpoint(),
          "equivalent INTC source latches diverged");

  Fixture other(async_config(false, "test-only-other-kirk-async-identity-v1"));
  require(left.kirk->checkpoint() != other.kirk->checkpoint(),
          "async profile identity is missing from the device checkpoint");
}

void pending_checkpoint_is_repeatable() {
  Fixture left;
  Fixture right;
  install_input(*left.memory);
  install_input(*right.memory);
  start_command8(left);
  start_command8(right);
  require(left.memory->cosim_checkpoint() == right.memory->cosim_checkpoint(),
          "equivalent pending KIRK checkpoints diverged");
}

}  // namespace

int main() {
  try {
    constructor_requires_explicit_identity_and_latency();
    completion_is_scheduled_and_atomic();
    malformed_start_has_no_device_or_output_mutation();
    command15_programming_accepts_and_start_fails_closed_without_mutation();
    kirk_dma_initializes_unknown_scratch_but_cannot_read_unknown_source();
    captured_command15_schedules_exact_one_use_transaction();
    captured_command15_mismatch_rejects_without_mutation_or_event();
    captured_command15_register_mismatch_rejects_without_mutation();
    captured_command15_in_place_alias_uses_start_snapshot();
    busy_and_unknown_transactions_reject_without_mutation();
    invalid_dma_register_writes_reject_without_mutation();
    command11_config_is_optional_but_strict_when_present();
    command17_config_is_optional_but_strict_when_present();
    command17_null_destination_profile_requires_dependencies();
    command17_null_destination_is_opt_in_and_command_specific();
    command17_null_destination_succeeds_without_output();
    command17_null_destination_requires_idle_unarmed_interface();
    command17_null_destination_does_not_change_other_command_dma();
    command11_requires_explicit_runtime_profile();
    command11_hashes_physical_body_and_reports_transaction();
    zero_size_command11_completes_with_result_and_no_output_write();
    command11_bounds_reject_without_event_or_output_mutation();
    in_place_command11_uses_start_snapshot();
    command11_dma_uses_physical_backing_without_cache_flush();
    command11_in_place_bfc_output_and_cpu_visibility();
    command17_source_bfc_cpu_device_visibility();
    kirk_bfc_crossings_reject_without_effects();
    kirk_dma_register_rejects_unconfigured_bfc_and_aliases();
    command17_requires_explicit_runtime_profile();
    command17_success_reports_without_destination_or_output();
    command17_uses_physical_start_snapshot_without_cache_flush();
    command17_signature_mismatch_schedules_result5_without_output();
    command17_unsupported_inputs_reject_before_effect();
    command17_busy_and_deadline_reject_without_mutation();
    command7_bfc_dma_schedules_exact_output_and_reports_static_profile();
    command1_main_ram_partial_snapshot_and_cache_staleness();
    command7_kirk_error_results_schedule_without_output();
    command7_unsupported_inputs_reject_before_event_or_checkpoint_mutation();
    command1_kirk_error_results_schedule_without_output();
    command7_and_command1_require_static_profile_and_latency();
    command1_unsupported_and_overflow_inputs_reject_before_scheduling();
    command7_and_command1_range_faults_reject_before_scheduling();
    static_key_profile_changes_checkpoint_without_serializing_raw_keys();
    checkpoint_discriminator_tracks_command15_layout();
    binding_is_one_time();
    unbound_event_validation_rejects();
    wrong_event_rejected_before_removal();
    kirk_hook_rejects_interrupt_admission_and_preserves_pending_interrupt();
    event_scheduled_during_run_requires_hooks_before_delivery();
    deadline_overflow_rejects_without_checkpoint_or_event_mutation();
    dma_uses_physical_backing_without_cache_coherence_side_effects();
    captured_command15_uses_physical_backing_without_cache_flush();
    in_place_command8_uses_start_snapshot_and_preserves_remainder();
    real_guest_poll_loop_completes_command8();
    pending_checkpoint_is_repeatable();
    async_registers_stay_rejected_without_the_profile();
    start_clears_the_status_pattern_until_completion();
    measured_async_sequence_asserts_and_clears_intc_bit24();
    irq_assertion_follows_status_and_arm_pattern();
    bitwise_acknowledge_cases_are_pinned();
    async_order_violations_reject_without_mutation();
    error_clear_admits_only_the_post_failure_write();
    async_checkpoints_are_deterministic_and_identity_sensitive();
    std::cout << "KIRK command 8/11 device tests passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "KIRK command 8/11 device tests failed: " << error.what() << '\n';
    return 1;
  }
}
